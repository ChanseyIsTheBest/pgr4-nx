// pgr4-nx (2026-12-18, the user: "can you please fix the audio slider in pgr4 like pgr3", "make sure the default volume is the
// same as pgr3 after the fix similarly"): the game's music volume to the port's music player, as pgr3-nx's
// app/src/cpu/pgr3_music_volume.cpp does for PGR3.
//
// What the game does. Its music (115 WMA songs, Music0 / Music1) plays as XMP title playlists, and it never sets XMP's volume
// (it reads it once: XMPGetVolume through sub_8272F270). Its audio engine (the object sub_82800948 sets up) captures the
// player's output instead (XMPCaptureOutput, message 0x7003D, into the source voice at engine+560) and routes it through a
// submix voice of its own (engine+564); the Music Volume of the audio options, with the pause and the fades, is that submix
// voice's volume, set by
//   sub_827FFBB8(r3 = the engine, f1 = the volume)
// (the sound manager's method sub_827E3190 reaches it; it calls the voice's vtable[8] through sub_82913C48, XAudio's glue).
// On the console the captured music goes through that voice. Here the host's decoder plays the playlist
// (rex/audio/wma_player.cpp) straight to the output at XMP's volume (1.0), so the voice's volume reached nothing and the
// audio options' Music Volume did nothing.
// Only the races' music is an XMP playlist (the console log's "[xmp] playing" comes at a race's start): the menus' music is
// the game's own audio, mixed by the port at the game's voice volumes, so Menu Music Volume works without this hook (the
// slider moved in the options calls nothing here, 2026-12-18's console test).
//
// The hook: the game's function runs as it stood, then the volume it set, times pgr4_music_volume_gain, becomes the host
// player's scale (WmaPlayer::SetTitleScale). Nothing of the game's state is touched.
#include <rex/audio/wma_player.h>
#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>
#include <atomic>
#include <cmath>
#include <cstdint>

REXCVAR_DEFINE_BOOL(pgr4_music_volume, true, "PGR4",
                    "The game's Music Volume setting (and its pause and fade volumes) applied to the music the port plays. "
                    "false: the music at one volume whatever the game says, as before 2026-12-18");
// As PGR3's (pgr3_music_volume_gain): the factor on the game's music volume, the result held at 1.0. The console (2026-12-18,
// Music Volume 8 saved down to 2, then a race): the game's level is 0.006 times the setting squared (8: 0.384, 10: 0.6), and
// it steps a race's music from the old setting to the new one, one step every 2 s (0.294, 0.216, 0.150, 0.096, 0.054, 0.024).
// The user: "make sure the default volume is the same as pgr3 after the fix similarly": 1 / 0.384 puts Music Volume 8 (the
// game's default) at the decoder's full scale, as this port played all music before; 9 and 10 are held there too, the lower
// settings, the pause and the fades keep their shape below it. 1: the game's own level.
REXCVAR_DEFINE_DOUBLE(pgr4_music_volume_gain, 2.604, "PGR4",
                      "pgr4_music_volume: the factor on the game's music volume (the result held at 1.0). 2.604 (the default): "
                      "Music Volume 8 at the decoder's full scale, as this port played all music before; 1: the game's own level");

REX_EXTERN(__imp__sub_827FFBB8);  // the game's music submix volume setter

REX_HOOK_RAW(sub_827FFBB8) {
  const float volume_in = float(ctx.f1.f64);
  __imp__sub_827FFBB8(ctx, base);
  static const bool on = REXCVAR_GET(pgr4_music_volume);
  if (!on) return;
  float volume = volume_in;
  if (!(volume >= 0.0f)) volume = 0.0f;  // (and not a number)
  static const double gain_key = REXCVAR_GET(pgr4_music_volume_gain);
  static const float gain = gain_key >= 0.0 && gain_key <= 16.0 ? float(gain_key) : 1.0f;
  float played = volume * gain;
  if (played > 1.0f) played = 1.0f;  // the decoder's full scale: the player has no headroom to give
  rex::audio::WmaPlayer::SetTitleScale(played);
  // The log (info: a release writes none): the first value and each change of a two-hundredth or more (a fade is about ten
  // calls; the first version logged a twentieth only, which hid a race's own level next to the menus').
  static std::atomic<float> logged{-1.0f};
  const float last = logged.load(std::memory_order_relaxed);
  if (last < 0.0f || std::fabs(volume - last) >= 0.005f) {
    logged.store(volume, std::memory_order_relaxed);
    REXLOG_INFO("[pgr4] the game's music volume: {:.3f}, played at {:.3f}", volume, played);
  }
}
