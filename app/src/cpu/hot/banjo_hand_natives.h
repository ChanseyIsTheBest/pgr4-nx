// banjo-nx - hand-written native versions of hot guest functions (CPU enhancements banjo_hand_*).
//
// The localized copies of tools/localize_native.py keep a function's own statements; these replace the statements:
// the XDK C runtime's memcpy and memset and Direct3D's two shader float-constant writers, written from what the
// routines do. They are sa2-nx's natives (app/src/cpu/hot/n_827F05C0.h, n_827EFEA0.h, n_d3d_constants.h, GPL-3.0;
// the memcpy came there from masseffect-nx's n_82AC4AF0.h): tools/crt_signatures.py of sa2-nx finds the same three C
// runtime routines in Banjo's image (unique matches), and the two constant writers are the same instructions with
// the same two offsets. Banjo's own additions are the two writers of Direct3D's state flush (namespace flush below).
// What is different here is how they are used and checked:
//
//   * Each is a template on the store policy of banjo_hot_common.h, so the guard's logged form records what it is
//     about to write like any generated copy (no hand-written list of written ranges).
//   * tools/localize_native.py puts them IN FRONT of the generated copy of the same function wherever that copy is
//     used: as a hook of its own, and inside every other function's copy that contains it (app/src/cpu/hot/hand.txt).
//     Inside a caller's copy the call is inlined: no hook, no hand-over of every register (on the Switch that
//     hand-over is what made copies with real calls slower than their originals).
//   * A native returns false to DECLINE a call it does not cover (nothing written yet): the generated copy of the
//     original then runs, in the same place.
//   * The registers the original leaves behind as scratch (hand.txt gives them per function; tools/localize_native.py
//     takes them from the original's own statements) are NOT reproduced: the natives write no register. Those
//     registers are left out of the guard's register compare for every hook whose copy contains the native. Sound
//     because they are caller-saved scratch of assembly routines and of a callee the callers reach through the
//     normal calling convention: a caller that read one after the call would get a different value, would act on
//     it, and the guard would see that in everything else it compares.
//
// ARM (the A57 is where this has to pay, and sa2-nx's first native Direct3D layer lost there for reasons no PC run
// showed: docs/api-renderer.md of sa2-nx, section 6): nothing here is per thread (no thread_local: a function call on
// the Switch), nothing copies a context, no loop keeps a count where a store could alias it, nothing is byte-swapped
// word by word (the copies are guest order to guest order), and sizes up to 128 bytes (memcpy; 64 for memset) are
// moved with overlapping 16/8/4/2-byte loads and stores without a call into the C library. In a PC run of title,
// menus, intro and gameplay 62 % of the 21.9 million memcpy calls were under 64 bytes and 21 % were 64 to 127; 46 %
// of the memsets were 4 to 7 bytes; 98 % of the 26 million constant uploads were 1 to 7 vectors.
//
// Guest function addresses may be named in this folder only (tools/direct_calls.py and tools/localize_native.py
// read every other source's addresses as hooked functions; these four are hooked, by app/src/cpu/hot/localized.txt).
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

#include <rex/ppc/context.h>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

#include "cpu/banjo_hot_common.h"
// blur-nx (2026-11-12; port 96): the natives' fmadds / fnmsubs take the generated code's form (tools/fma_single.py
// writes it into the pch; a file without the pch gets the same definition here).
#ifndef REX_FMADDS
#include <rex/ppc/fma_single.h>
#define REX_FMADDS(a, b, c) rex::ppc::FmaddsSingle((a), (b), (c))
#endif
#include <rex/ppc/diet_ops.h>  // katamari-nx: rex::ppc::SingleToDoublePure
#include <rex/ppc/vec_batch2.h>  // game-code idea 147: DpProd, DpPair, DpQuad, DpSum
#include <rex/ppc/vec_matrix.h>  // and VecMatRow
#include "cpu/hot/renut_pack.h"  // port 687: renut::pack::Pack2101010 (tools/pack2101010_neon.py)

// katamari-nx: the in-run A/B's target in its off half (renut_engine/gpu/banjo_renut_tuning.cpp).
#if defined(SSASR_NO_AB)
#include "renut_engine/gpu/ssasr_no_ab.h"
#else
#include <atomic>
#include <rex/latched_switch.h>  // port 459
namespace banjo::renut_gpu {
extern std::atomic<int> g_ab_off;
}  // namespace banjo::renut_gpu
#endif
// pgr4-nx (2026-12-16): the SDK library natives' groups, a bit each: set, off (cpu/hot/sdk/pgr4_sdk_natives.h).
namespace banjo::renut_gpu {
extern int g_pgr4_sdk_off;
int Pgr4SdkInit();
// pgr4-nx (2026-12-16): the faster library natives (cpu/hot/fast/), a bit each: set, off. Bit 63: not read yet.
extern uint64_t g_pgr4_fast_off;
uint64_t Pgr4FastInit();
// pgr4-nx (2026-12-16): bytes the LZX decoder was asked for so far (the in-run A/B reads the loaders' time per decoded KB)
extern uint64_t g_pgr4_lzx_bytes;
}  // namespace banjo::renut_gpu

namespace banjo::hand {

// The natives' own keys (banjo_hot_guest.cpp), each read once: 0 not read yet, 1 off, 2 on.
// katamari-nx: kMatCopy / kMatMul / kMatTranslation are Beautiful Katamari's (the end of this file); kMemset serves its
// C runtime memset too. N&B's other natives stay for reference: hand.txt does not list them here, so they never compile.
enum : uint32_t {
  kMemcpy = 0,
  kMemset = 1,
  kConstants = 2,
  kFlush = 3,
  kAudioFilter = 4,
  kXAudioMix = 5,
  kMatCopy = 6,
  kMatMul = 7,
  kMatTranslation = 8,
  kMatIdentity = 9,
  kMatCompare = 10,
  kCopyWords = 11,
  kStringHash = 12,
  kVec4Update = 13,
  kMatProduct = 14,
  kVecSet = 15,
  kSphereBox = 16,
  kRotate = 17,
  kTransform = 18,
  kIntegrate = 19,
  kSine = 20,
  kXformChain = 21,  // katamari-nx (2026-11-01, rc10): sub_82277E70
  kBoxTest = 22,     // sub_82265C08
  kXlateMul = 23,    // sub_8223A970
  // pgr4-nx (2026-12-04, the user: "I want 15 natives on the game threads"; app/src/cpu/hot/hand.txt has each one's
  // console evidence): Project Gotham Racing 4's own natives, at the end of this file.
  kP4Fill = 24,           // sub_828D8CA0: byte fill
  kP4ZeroBlocks = 25,     // sub_8280F230: 1 KB blocks cleared by dcbz128
  kP4Copy1K = 26,         // sub_827FF840: 1 KB copy behind eight dcbz
  kP4Deinterleave = 27,   // sub_82929768: four interleaved channels to four planar ones, with a gain ramp
  kP4Planes6 = 28,        // sub_822C2278: a bound against six planes
  kP4Planes12 = 29,       // sub_822C2198: a bound against twelve planes
  kP4ParticlesA = 30,     // sub_82855030: a 112-byte record update
  kP4ParticlesB = 31,     // sub_828550E8: a 112-byte record update with a scalar step
  kP4MatUnaligned = 32,   // sub_826E1EB8: 4x4 product of unaligned matrices
  kP4VecEstimates = 33,   // sub_828551B8
  kP4BitTables = 34,      // sub_823C64A0
  kP4VecAdd1K = 35,      // sub_827E3878: 1 KB of floats, r3 = r4 + r5
  kP4Constraints = 36,    // sub_824B1BC8
  kP4VecMadd1K = 37,     // sub_827E3AC0: 1 KB of floats, r3 = r4 + s * r5
  kP4Constants = 38,     // sub_826C9908 / sub_826C99F0: Direct3D's shader float-constant writers
  // The user's ten more (2026-12-04): kP4Constraints above (sub_824B1BC8) and these.
  kP4Transpose = 39,     // sub_826E2048: unaligned 4x4 transpose
  kP4Filter = 40,        // sub_82817EA0: one-pole audio filter
  kP4TreeNext = 41,      // sub_828CCA40: red-black tree iterator step
  kP4MatConvert = 42,    // sub_822C31D0: 4x4 copy with the w column made (0, 0, 0, 1)
  kP4Sampler = 43,       // sub_82343198 / sub_82343348: a texture stage's two filters
  kP4Memset = 44,        // sub_826A50F0: the game's VMX memset
  kP4Project = 45,       // sub_822BFEA8: world to screen
  kP4FrustumBuild = 46,  // sub_822C18E0: six frustum planes of a matrix
  kP4WordCopy = 47,      // sub_828D8238: the small C runtime memcpy (blur-nx's n_82954218)
  // pgr4-nx (2026-12-08, the user: "15 hand-written natives for the CPU core that is busiest with audio work"):
  // app/src/cpu/hot/pgr4_hand_audio.h.
  kP4Biquad = 48,        // sub_8280B878: the mixer's biquad
  kP4ZeroKBlocks = 49, // sub_827E35D0: r4 kilobytes cleared
  kP4Ramp = 50,       // sub_827E3D10: a 1 KB gain ramp
  kP4Upmix = 51,      // sub_8280DBD8: an XAudio submix effect
  kP4BlockCheck = 52, // sub_8280C500: a 1 KB block finite and in range
  kP4Finite = 53,     // sub_828D8C78: _finite of f1
  // pgr4-nx (2026-12-08, round 2 of the audio natives): app/src/cpu/hot/pgr4_hand_reverb.h, pgr4_hand_audio2.h.
  kP4Reverb = 54,     // XAudio's reverb (banjo-nx's native of the same library routine)
  kP4RampMix = 55,    // XAudio's ramped channel mix (banjo-nx's native of the same routine)
  kP4XMemCpy = 56,    // XMCORE's XMemCpy
  kP4Pcm16 = 57,      // int16 PCM to float (blur-nx's native of the same routine)
  // pgr4-nx (2026-12-08, round 3 of the audio natives): app/src/cpu/hot/pgr4_hand_audio3.h.
  kP4Clear5K = 58,    // a stream buffer's 1 KB copies out and its 5 KB clear
  kP4VoicePos = 59,   // a voice's play position step
  kP4PitchClamp = 60, // a voice's pitch clamp
  kNatives = 61
};
extern uint8_t g_state[kNatives];
uint8_t Init(uint32_t which);
[[gnu::always_inline]] inline bool On(uint32_t which) {
  const uint8_t state = g_state[which];
  if (state == 2) [[likely]] return true;
  return state == 0 && Init(which) == 2;
}

namespace detail {

// 16 bytes through a register (any alignment; one NEON load or store on the A57).
struct B16 {
  uint8_t b[16];
};
[[gnu::always_inline]] inline B16 L16(const uint8_t* p) {
  B16 v;
  std::memcpy(v.b, p, 16);
  return v;
}
[[gnu::always_inline]] inline void S16(uint8_t* p, const B16& v) { std::memcpy(p, v.b, 16); }

// 1 <= n <= 64; all loads before all stores (memmove semantics for dst <= src overlap).
[[gnu::always_inline]] inline void CopySmall(uint8_t* d, const uint8_t* s, uint32_t n) {
  if (n >= 16) {
    if (n > 32) {
      const B16 a = L16(s), b = L16(s + 16), c = L16(s + n - 32), e = L16(s + n - 16);
      S16(d, a);
      S16(d + 16, b);
      S16(d + n - 32, c);
      S16(d + n - 16, e);
    } else {
      const B16 a = L16(s), e = L16(s + n - 16);
      S16(d, a);
      S16(d + n - 16, e);
    }
  } else if (n >= 8) {
    uint64_t a, e;
    std::memcpy(&a, s, 8);
    std::memcpy(&e, s + n - 8, 8);
    std::memcpy(d, &a, 8);
    std::memcpy(d + n - 8, &e, 8);
  } else if (n >= 4) {
    uint32_t a, e;
    std::memcpy(&a, s, 4);
    std::memcpy(&e, s + n - 4, 4);
    std::memcpy(d, &a, 4);
    std::memcpy(d + n - 4, &e, 4);
  } else if (n >= 2) {
    uint16_t a, e;
    std::memcpy(&a, s, 2);
    std::memcpy(&e, s + n - 2, 2);
    std::memcpy(d, &a, 2);
    std::memcpy(d + n - 2, &e, 2);
  } else {
    *d = *s;
  }
}

// 64 < n <= 128; all loads before all stores. (Banjo's calls: a fifth are 64 to 127 bytes.)
[[gnu::always_inline]] inline void CopyMedium(uint8_t* d, const uint8_t* s, uint32_t n) {
  const B16 a = L16(s), b = L16(s + 16), c = L16(s + 32), e = L16(s + 48);
  const B16 f = L16(s + n - 64), g = L16(s + n - 48), h = L16(s + n - 32), i = L16(s + n - 16);
  S16(d, a);
  S16(d + 16, b);
  S16(d + 32, c);
  S16(d + 48, e);
  S16(d + n - 64, f);
  S16(d + n - 48, g);
  S16(d + n - 32, h);
  S16(d + n - 16, i);
}

// 1 <= n <= 64, every byte = v.
[[gnu::always_inline]] inline void FillSmall(uint8_t* d, uint8_t v, uint32_t n) {
  if (n >= 16) {
    B16 x;
    std::memset(x.b, v, 16);
    S16(d, x);
    S16(d + n - 16, x);
    if (n > 32) {
      S16(d + 16, x);
      S16(d + n - 32, x);
    }
  } else {
    const uint64_t x = uint64_t(v) * 0x0101010101010101ull;
    if (n >= 8) {
      std::memcpy(d, &x, 8);
      std::memcpy(d + n - 8, &x, 8);
    } else if (n >= 4) {
      std::memcpy(d, &x, 4);
      std::memcpy(d + n - 4, &x, 4);
    } else if (n >= 2) {
      std::memcpy(d, &x, 2);
      std::memcpy(d + n - 2, &x, 2);
    } else {
      *d = v;
    }
  }
}

// [a, a + n) is one stretch of host memory: it does not wrap around 4 GB and (on hosts with the physical-view
// offset) does not cross its boundary. n >= 1.
[[gnu::always_inline]] inline bool Straight(uint32_t a, uint32_t n) {
  if (uint64_t(a) + n > 0x100000000ull) return false;
  return ::banjo::hot::PhysOff(a) == ::banjo::hot::PhysOff(a + n - 1u);
}

// sasrt-nx (2026-11-11, port 74; its idea 57, sasrt-nx's of 2026-11-08): the four stvewx of one vector at e0, e0 + 4,
// e0 + 8, e0 + 12 (e0 4-aligned), merged by tools/localize_native.py (merge_vector_stores): word j of [e0, e0 + 16) gets
// the vector's lane 3 - (((e0 >> 2) + j) & 3) (the generated code's lane-by-address form); with the host's lane order
// that is the vector rotated by (e0 >> 2) & 3 lanes, then one byte-swapped 16-byte store, and the four card marks of
// the four stores (REX_CARD as this header is read: before banjo_hot_prelude.h's card runs, so they mark at once).
// false: the logged form's run is over (nothing written).
template <class S>
[[gnu::always_inline]] inline bool StoreWordsOfVector(uint8_t* base, S& s, uint32_t e0, const PPCVRegister& v) {
  if (!s.Note(e0, 16u)) return false;
  simde__m128i h = simde_mm_load_si128((const simde__m128i*)v.u8);
  switch ((e0 >> 2) & 3u) {
    case 1:
      h = simde_mm_shuffle_epi32(h, 0x93);  // lanes (3, 0, 1, 2)
      break;
    case 2:
      h = simde_mm_shuffle_epi32(h, 0x4E);  // lanes (2, 3, 0, 1)
      break;
    case 3:
      h = simde_mm_shuffle_epi32(h, 0x39);  // lanes (1, 2, 3, 0)
      break;
    default:
      break;
  }
  simde_mm_storeu_si128((simde__m128i*)REX_RAW_ADDR(e0), REX_BSWAP128(h));
  REX_CARD(e0);
  REX_CARD(e0 + 4u);
  REX_CARD(e0 + 8u);
  REX_CARD(e0 + 12u);
  return true;
}

}  // namespace detail

// sub_82C111C0 - XDK C runtime memcpy: r3 = dst, r4 = src, r5 = n (its 32-bit part); returns r3 as it came.
//
// The original stores r3 at -8(r1) first (a real store: it reloads r3 from there at every return), then copies
// FORWARD: a byte head up to 8-byte dst alignment, then 128-byte blocks / doublewords / words / bytes chosen by the
// alignment of src; dcbt / dcbtst are hints. Facts used:
//   * every size and address is the 32-bit part (cmplw, rlwinm, ea = u32 + u32);
//   * no loop reads past src + n or writes past dst + n;
//   * within each unit all loads precede its stores and units run upward: for dst <= src the result is memmove's,
//     for ranges that do not overlap a plain copy. For dst > src with dst - src < n the forward copy smears bytes it
//     already copied: DECLINED;
//   * n == 0 copies nothing (the save of r3 still happens).
// Also declined: ranges that wrap around 4 GB, and a destination that covers the save slot (the original would then
// return what was copied over it).
// Scratch the original leaves and this does not reproduce (hand.txt): r0, r4-r12.
namespace n_82C111C0 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!On(kMemcpy)) [[unlikely]] return false;
  const uint32_t dst = ctx.r3.u32, src = ctx.r4.u32, n = ctx.r5.u32, slot = ctx.r1.u32 - 8u;
  s.Hand(kMemcpy, n);
  if (n) {
    if (uint32_t(dst - src - 1u) < n - 1u) [[unlikely]] return false;  // dst > src, dst - src < n
    if (!detail::Straight(dst, n) || !detail::Straight(src, n)) [[unlikely]] return false;
    if (uint64_t(uint32_t(slot + 7u - dst)) < uint64_t(n) + 7u) [[unlikely]] return false;  // dst covers the slot
  }
  if (!s.Note(slot, 8)) [[unlikely]] return true;
  const uint64_t saved = __builtin_bswap64(ctx.r3.u64);
  std::memcpy(::banjo::hot::Raw(base, slot), &saved, 8);
  if (n == 0) return true;
  if (!s.Note(dst, n)) [[unlikely]] return true;
  ::banjo::hot::Card(base, dst, n);
  uint8_t* d = ::banjo::hot::Raw(base, dst);
  const uint8_t* p = ::banjo::hot::Raw(base, src);
  if (n <= 64) {
    detail::CopySmall(d, p, n);
  } else if (n <= 128) {
    detail::CopyMedium(d, p, n);
  } else if (uint32_t(src - dst) < n) {
    std::memmove(d, p, n);  // dst < src (or equal), overlapping: the forward copy is memmove
  } else {
    std::memcpy(d, p, n);
  }
  return true;
}

}  // namespace n_82C111C0

// sub_82C116F0 - XDK C runtime memset: r3 = dst, r4 = value (its low byte), r5 = n; r3 is not written.
//
// The original (ori r6,r3,0; ctr = n + 1): single bytes until r6 is 4-aligned or n is used up, the low byte of r4
// replicated into a word, 16-byte blocks of four stw, up to three stw, up to three stb. Every store writes that byte,
// each byte of [dst, dst + n) exactly once, nothing outside, and nothing is read. Facts used:
//   * ctr = r5 + 1 is 64-bit: with anything in the upper half of r5 the head loop could run past n: DECLINED;
//   * ranges that wrap around 4 GB are declined.
// Scratch not reproduced (hand.txt): r0, r4, r5, r6.
namespace n_82C116F0 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!On(kMemset)) [[unlikely]] return false;
  if (ctx.r5.u64 >> 32) [[unlikely]] return false;
  const uint32_t dst = ctx.r3.u32, n = ctx.r5.u32;
  s.Hand(kMemset, n);
  if (n == 0) return true;
  if (!detail::Straight(dst, n)) [[unlikely]] return false;
  if (!s.Note(dst, n)) [[unlikely]] return true;
  ::banjo::hot::Card(base, dst, n);
  uint8_t* d = ::banjo::hot::Raw(base, dst);
  if (n <= 64) {
    detail::FillSmall(d, ctx.r4.u8, n);
  } else {
    std::memset(d, int(ctx.r4.u8), n);
  }
  return true;
}

}  // namespace n_82C116F0

// Direct3D's two shader float-constant writers (called for every constant upload of every draw):
//   sub_821FE108: r3 = device, r4 = first constant, r5 = source (any alignment), r6 = count of 16-byte vectors,
//                 r7 = 64-bit dirty bits. Destination ((r3 + (r4 + 120) * 16) & ~15) + 16 k; dirty mask at r3 + 0.
//   sub_821FE230: the same with (r4 + 376) and the dirty mask at r3 + 8.
// The originals copy four vectors per iteration, then one per iteration: lvlx + lvrx + vor is an unaligned 16-byte
// load (lvrx at an aligned address loads nothing), stvx128 an aligned store, dcbt are hints; then ld / or r7 / std on
// the dirty mask. Facts used:
//   * every address is the 32-bit part. The counters here are 32-bit compares (addic. / cmplwi), but r9 = r6 is
//     decremented as 64 bits: a count with anything in its upper half is DECLINED;
//   * the four-at-a-time loop loads its four vectors before it stores them: ranges that overlap are DECLINED, as are
//     ranges that wrap around 4 GB;
//   * the dirty mask is read after the copy, in the same order here;
//   * the base game's originals saved r31 at -8(r1) first (eight zero bytes, the local r31); title update 3's
//     compile of them saves nothing (count loop on ctr, r8 for the third offset), so nothing is written there.
// Scratch not reproduced (hand.txt): r4, r5, r6, r8-r11, v0, v10-v13.
namespace constants {

template <class S>
[[gnu::always_inline]] inline bool Upload(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s,
                                          uint32_t first, uint32_t mask_offset) {
  if (!On(kConstants)) [[unlikely]] return false;
  if (ctx.r6.u64 >> 32) [[unlikely]] return false;
  const uint32_t count = ctx.r6.u32, src = ctx.r5.u32, mask = ctx.r3.u32 + mask_offset;
  const uint32_t dst = (((ctx.r4.u32 + first) << 4) + ctx.r3.u32) & ~15u;
  s.Hand(kConstants, count);
  if (mask > 0xFFFFFFF7u) [[unlikely]] return false;
  if (count > 0x0FFFFFFFu) [[unlikely]] return false;
  const uint32_t bytes = count << 4;
  if (count) {
    if (!detail::Straight(dst, bytes) || !detail::Straight(src, bytes)) [[unlikely]] return false;
    if (uint32_t(src - dst) < bytes || uint32_t(dst - src) < bytes) [[unlikely]] return false;
  }
  // (Title update 3, banjo-nx 2026-10-29: its writers save no register, so the base's eight zero bytes at r1 - 8 are
  // not written; the guard found them as the one difference of the PC run's 64-call checks.)
  if (count) {
    if (!s.Note(dst, bytes)) [[unlikely]] return true;
    ::banjo::hot::Card(base, dst, bytes);
    uint8_t* d = ::banjo::hot::Raw(base, dst);
    const uint8_t* p = ::banjo::hot::Raw(base, src);
    if (count <= 8) {
      const uint8_t* const end = p + bytes;  // (a pointer cursor: no store here can alias the loop's bound)
      do {
        detail::S16(d, detail::L16(p));
        d += 16;
        p += 16;
      } while (p != end);
    } else {
      std::memcpy(d, p, bytes);
    }
  }
  if (!s.Note(mask, 8)) [[unlikely]] return true;
  ::banjo::hot::Card(base, mask, 8);
  uint64_t m;
  std::memcpy(&m, ::banjo::hot::Raw(base, mask), 8);
  m |= __builtin_bswap64(ctx.r7.u64);
  std::memcpy(::banjo::hot::Raw(base, mask), &m, 8);
  return true;
}

}  // namespace constants

namespace n_821FE108 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  return constants::Upload(ctx, base, s, 120, 0);
}
}  // namespace n_821FE108

namespace n_821FE230 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  return constants::Upload(ctx, base, s, 376, 8);
}
}  // namespace n_821FE230

// Direct3D's state flush, the two functions that turn dirty bits into PM4 packets in the command buffer (called by
// the flush of every draw, once per dirty block of state):
//   sub_821FBC70: r3 = device, r4 = 64 dirty bits (bit 63 first), r5 = register number of the first bit, r6 = the
//                 shadow words (word i belongs to bit i). For every run of set bits: a type-0 header
//                 ((length - 1) << 16 | register) and the run's words, appended after the write pointer at device + 48
//                 (which names the last word written); the new pointer is stored at the end.
//   sub_821FC1C8: the same for the float constants, one bit per block of four vectors (16 registers, 64 bytes): the
//                 run is first padded with type-2 packets (0x80000000) so that its vectors land 16-aligned (the
//                 original stores them with stvx), then header ((16 * blocks - 1) << 16 | register) and the blocks.
// Facts used:
//   * both reload the buffer's limit (device + 52) for every run and call Direct3D's "more space" function when a
//     run does not fit: a call in which a run could fail is DECLINED before anything is written (Runs below);
//   * no dirty bit at all is declined (the originals would then write a run of length 0 and loop);
//   * words go from guest memory to guest memory unchanged: no byte order is touched;
//   * the constants' source must be 16-aligned and the write pointer a multiple of 4 (the vector loads and stores
//     round their addresses down): otherwise declined;
//   * the buffer between the write pointer and its limit must not overlap the shadow words or the device's two
//     pointer words (declined), and no address may be near the top of the 4 GB;
//   * the originals' prologue links a stack frame (stwu r1,-144 / -176): the old stack pointer is stored at the new
//     one unless the build elides the back chain (REX_BACK_CHAIN_ELIDE, off in the shipped build). Their saves of the
//     non-volatile registers are not stores in the generated code (those registers are locals of the function).
// Scratch not reproduced (hand.txt): r4-r12, and v0, v11-v13 for the constants. r1 and r3 end as they came.
namespace flush {

[[gnu::always_inline]] inline uint32_t Load32(uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, ::banjo::hot::Raw(base, a), 4);
  return __builtin_bswap32(v);
}
[[gnu::always_inline]] inline void Store32(uint8_t* p, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, 4);
}
// [a, a + n) and [b, b + m) share a byte (n, m >= 1; neither wraps).
[[gnu::always_inline]] inline bool Overlap(uint32_t a, uint32_t n, uint32_t b, uint32_t m) {
  return uint64_t(a) < uint64_t(b) + m && uint64_t(b) < uint64_t(a) + n;
}

// kUnit: bytes per dirty bit (4: register words, 64: constant blocks). kFrame: the original's frame size.
//
// One pass, no register saved for it, and only the tests exactness needs. (The first version checked every run in a
// pass of its own and compared the exact ranges: 131 A57 instructions for a call with one short run, where the
// recompiled original takes 152 on average. A second, in one pass but with every pair of ranges tested, still took
// 119. Measured with tools/hot_arm_compare.py and the Switch build's disassembly; none of it showed on the PC.)
//   * the runs are written into the window between the write pointer and the buffer's limit, so that window as a
//     whole is what must not touch the 64 shadow units, the device's two pointer words or the frame word;
//   * a run that does not fit is where the original calls for more space. Whether any run could fail is decided
//     up front from the number of dirty bits alone: n bits make at most n runs, each at most 16 bytes of padding and
//     header besides its words, so with start + 16 n + (bytes of n units) + 12 below the limit every run passes the
//     original's own test and none of them is tested again. Otherwise the call is DECLINED before anything is
//     written (about 1 call in 1000 in a PC run; the original runs, with its call for space). (Handing the rest of
//     the bits to the original at the first run that fails is also exact, but those calls reach a call the guard
//     cannot repeat, so that path would have run unchecked.)
template <class S, uint32_t kUnit, uint32_t kFrame>
[[gnu::always_inline]] inline bool Runs(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!On(kFlush)) [[unlikely]] return false;
  uint64_t m = ctx.r4.u64;
  if (m == 0) [[unlikely]] return false;
  const uint32_t device = ctx.r3.u32, reg0 = ctx.r5.u32, src = ctx.r6.u32, frame = ctx.r1.u32 - kFrame;
  constexpr uint32_t kShadow = 64u * kUnit;  // the shadow bytes 64 dirty bits can name (256 or 4096)
  // No address near the top of the 4 GB, so no sum below wraps.
  if (device > 0xFFFFE000u || frame > 0xFFFFE000u || src > 0xFFFFE000u) [[unlikely]] return false;
  if (kUnit == 64 && (src & 15u)) [[unlikely]] return false;
  // The original's first store, the frame's back chain, comes before it reads anything. Made here before the checks
  // that need the buffer's pointers: should one of them decline, the original starts by storing the same word.
#if !defined(REX_BACK_CHAIN_ELIDE)
  if (!s.Note(frame, 4)) [[unlikely]] return true;
  Store32(::banjo::hot::Raw(base, frame), ctx.r1.u32);  // stwu r1,-frame(r1)
#endif
  const uint32_t start = Load32(base, device + 48), limit = Load32(base, device + 52);
  constexpr uint32_t kWordsPerBit = kUnit / 4;
  const uint32_t bits = uint32_t(__builtin_popcountll(m));
  // Every run fits as the original judges it (above); this also says limit > start + 12.
  if (uint64_t(start) + 16u * bits + 4u * kWordsPerBit * bits + 12u >= limit) [[unlikely]] return false;
  if (limit > 0xFFFFFFE0u || (kUnit == 64 && (start & 3u))) [[unlikely]] return false;
  // Every word written lies in [start + 4, limit + 8): a run is only written when its last word is below limit.
  // That window must not touch the shadow units (they are read while it is written) nor the device's two pointer
  // words (the original reads the limit again for every run and stores the pointer at the end). The frame word
  // needs no test: it is written before everything else, here as there.
  const uint32_t window = limit - start + 8u;
  if (Overlap(start, window, src, kShadow) || Overlap(start, window, device + 48, 8)) [[unlikely]] return false;
  if (::banjo::hot::PhysOff(start) != ::banjo::hot::PhysOff(limit + 7u) ||
      ::banjo::hot::PhysOff(src) != ::banjo::hot::PhysOff(src + kShadow - 1u))
    [[unlikely]] return false;
  s.Hand(kFlush, bits);
  uint8_t* const buffer = ::banjo::hot::Raw(base, start);  // the word the write pointer names
  const uint8_t* const shadow = ::banjo::hot::Raw(base, src);
  uint32_t wp = start;
  uint32_t bit = 0;  // the dirty bit the top of m stands for
  do {
    const uint32_t zeros = uint32_t(__builtin_clzll(m));
    m <<= zeros;
    bit += zeros;
    const uint32_t length = ~m ? uint32_t(__builtin_clzll(~m)) : 64u;
    const uint32_t words = length * kWordsPerBit, bytes = words * 4u;
    // (sub_821FBC70's test, wp + 4 * length < limit, and sub_821FC1C8's, wp + 4 * (16 * blocks + 3) < limit, hold
    // for every run: decided above.)
    uint32_t pads = 0;
    if (kUnit == 64) {
      const uint32_t at = wp & 15u;  // 8: the header lands on 12 already
      pads = at == 4 ? 1u : at == 0 ? 2u : at == 12 ? 3u : 0u;
    }
    const uint32_t run_bytes = 4u * pads + 4u + bytes;
    if (!s.Note(wp + 4u, run_bytes)) [[unlikely]] return true;
    ::banjo::hot::Card(base, wp + 4u, run_bytes);
    uint8_t* d = buffer + (wp - start) + 4;
    for (uint32_t k = 0; k < pads; ++k) {
      Store32(d, 0x80000000u);
      d += 4;
    }
    Store32(d, (((words - 1u) << 16) & 0xFFFF0000u) | (reg0 + bit * kWordsPerBit));
    d += 4;
    const uint8_t* p = shadow + size_t(bit) * kUnit;
    if (bytes <= 64) {
      detail::CopySmall(d, p, bytes);
    } else {
      std::memcpy(d, p, bytes);
    }
    wp += run_bytes;
    bit += length;
    m = length == 64 ? 0 : m << length;
  } while (m);
  if (!s.Note(device + 48, 4)) [[unlikely]] return true;
  ::banjo::hot::Card(base, device + 48, 4);
  Store32(::banjo::hot::Raw(base, device + 48), wp);
  return true;
}

}  // namespace flush

namespace n_821FBC70 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  return flush::Runs<S, 4, 144>(ctx, base, s);
}
}  // namespace n_821FBC70

namespace n_821FC1C8 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  return flush::Runs<S, 64, 176>(ctx, base, s);
}
}  // namespace n_821FC1C8

// XAudio's per-voice state-variable filter, sub_82B6B258 (banjo-nx 2026-10-23, the user's request: hand-optimise the
// audio thread; the hottest guest function of that thread, a fifth of it in the console's city profile).
//   r3 = the filter, r4 = the voice's frame buffer. It calls XAudioFrameBuffer::GetProcessingData (0x8264E7B0), which
//   copies the buffer's words +12, +16, +20 to its stack frame (+80): byte +81 is the channel count, +88 the samples
//   (256 floats a channel, a channel every 1024 bytes). With byte filter+24 set, the six channels' state (low at
//   +32, band at +56, a float each) is zeroed first. Then for each channel and sample, with q at +28, frequency at
//   +80 and the mode at +20 (> 0 high-pass, < 0 low-pass, 0 band-pass):
//     d = x - low; high = -(fma(q, band, -d)); band += freq * high; low += freq * band; x = the mode's output
//   each a float result of a double multiply-add (as the generated code computes fnmsubs / fmadds).
// The original stores band, low and the sample at every sample and reloads q, the frequency, the mode and the buffer
// pointer every time, each a byte-swapped guest access (nothing it writes can alias them: declined otherwise). Here
// the state stays in registers and the channels run side by side, a scalar chain each (ChannelsN). Bit-identical: the
// same double operations in the same order, rounded to float where the original rounds (-0.0 included: the negation
// follows the multiply-add as there); flush to zero off as the original sets it.
// Stores made as the original's (its frame: LR save, the save slot of r31, a local of the copy so 0, the back chain,
// GetProcessingData's three words), so the guard compares everything. Declined: no buffer object, more than 6
// channels, a buffer that overlaps the filter's words or the frame, a range that is not one stretch of memory.
// Scratch not reproduced (hand.txt): r4-r12, f0, f10-f13. r1 ends as it came, r3 = 0.
namespace audio_filter {

[[gnu::always_inline]] inline uint32_t Load32(uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, ::banjo::hot::Raw(base, a), 4);
  return __builtin_bswap32(v);
}
[[gnu::always_inline]] inline float LoadF(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  v = __builtin_bswap32(v);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}
[[gnu::always_inline]] inline void StoreF(uint8_t* p, float f) {
  uint32_t v;
  std::memcpy(&v, &f, 4);
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, 4);
}
[[gnu::always_inline]] inline void Store32(uint8_t* p, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, 4);
}
[[gnu::always_inline]] inline bool Overlap(uint32_t a, uint32_t n, uint32_t b, uint32_t m) {
  return uint64_t(a) < uint64_t(b) + m && uint64_t(b) < uint64_t(a) + n;
}

template <int kMode, uint32_t N>
[[gnu::always_inline]] inline void ChannelsN(uint8_t* samples, float q, float freq, float* low, float* band) {
  float l[N], b[N];
  for (uint32_t c = 0; c < N; ++c) {
    l[c] = low[c];
    b[c] = band[c];
  }
  // banjo-nx (2026-10-23, batch 6): high = -h with h = float(fma(q, band, -d)) (rounding is symmetric: float(-x) is
  // -float(x)), and freq * high = (-freq) * h exactly, so the band update takes h and -freq: the negation leaves the
  // chain each sample waits on (one instruction of its latency). The same values, -0.0 included; a NaN's sign is the
  // only bit that can differ, as with the reverb (real audio has none).
  const double dq = double(q), dfreq = double(freq), ndfreq = -dfreq;
  for (uint32_t i = 0; i < 256; ++i) {
    for (uint32_t c = 0; c < N; ++c) {
      uint8_t* at = samples + 1024u * c + 4u * i;
      const double d = double(LoadF(at) - l[c]);                        // fsubs
      // renut-ultimate (2026-11-12, port 96): REX_FMADDS, the generated code's form of these (rounded once in single
      // precision; tools/fma_single.py); its negated forms are (-REX_FMADDS), so h keeps its meaning.
      const float h = float(REX_FMADDS(dq, double(b[c]), -d));          // fnmsubs before its negation
      b[c] = float(REX_FMADDS(ndfreq, double(h), double(b[c])));        // fmadds: freq * high + band
      l[c] = float(REX_FMADDS(dfreq, double(b[c]), double(l[c])));      // fmadds
      StoreF(at, kMode > 0 ? -h : kMode < 0 ? l[c] : b[c]);
    }
  }
  for (uint32_t c = 0; c < N; ++c) {
    low[c] = l[c];
    band[c] = b[c];
  }
}

template <int kMode>
[[gnu::always_inline]] inline void Channels(uint8_t* samples, uint32_t nch, float q, float freq, float* low,
                                            float* band) {
  switch (nch) {
  case 1: ChannelsN<kMode, 1>(samples, q, freq, low, band); break;
  case 2: ChannelsN<kMode, 2>(samples, q, freq, low, band); break;
  case 3: ChannelsN<kMode, 3>(samples, q, freq, low, band); break;
  case 4: ChannelsN<kMode, 4>(samples, q, freq, low, band); break;
  case 5: ChannelsN<kMode, 5>(samples, q, freq, low, band); break;
  default: ChannelsN<kMode, 6>(samples, q, freq, low, band); break;
  }
}

template <class S>
[[gnu::always_inline]] inline bool Run(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!On(kAudioFilter)) [[unlikely]] return false;
  const uint32_t self = ctx.r3.u32, fb = ctx.r4.u32, sp = ctx.r1.u32, frame = sp - 112u;
  if (fb == 0 || self > 0xFFFFE000u || fb > 0xFFFFE000u || sp > 0xFFFFE000u || sp < 0x1000u) [[unlikely]]
    return false;
  // GetProcessingData's three words (+12, +16, +20 of the buffer object).
  const uint32_t w0 = Load32(base, fb + 12), w1 = Load32(base, fb + 16), samples = Load32(base, fb + 20);
  const uint32_t nch = (w0 >> 16) & 0xFFu;  // byte +81 of the frame: the word's second byte
  if (nch > 6) [[unlikely]] return false;
  if (::banjo::hot::PhysOff(self + 20) != ::banjo::hot::PhysOff(self + 83) ||
      ::banjo::hot::PhysOff(frame) != ::banjo::hot::PhysOff(sp - 1))
    [[unlikely]] return false;
  const uint32_t bytes = 1024u * nch;
  if (nch) {
    if (samples > 0xFFFFFFFFu - bytes || ::banjo::hot::PhysOff(samples) != ::banjo::hot::PhysOff(samples + bytes - 1) ||
        Overlap(samples, bytes, self + 20, 64) || Overlap(samples, bytes, frame, 112))
      [[unlikely]] return false;
  }
  s.Hand(kAudioFilter, nch);
  // The frame, as the original makes it (each store unless the build elides it).
#if !defined(REX_LR_MOVES_ELIDE)
  if (!s.Note(sp - 8, 4)) [[unlikely]] return true;
  Store32(::banjo::hot::Raw(base, sp - 8), uint32_t(ctx.lr));
#endif
#if !defined(REX_NV_SAVES_ELIDE)
  if (!s.Note(sp - 16, 8)) [[unlikely]] return true;
  std::memset(::banjo::hot::Raw(base, sp - 16), 0, 8);  // r31 is a local of the copy: its save writes 0
#endif
#if !defined(REX_BACK_CHAIN_ELIDE)
  if (!s.Note(frame, 4)) [[unlikely]] return true;
  Store32(::banjo::hot::Raw(base, frame), sp);
#endif
  if (!s.Note(frame + 80, 12)) [[unlikely]] return true;
  ::banjo::hot::Card(base, frame + 80, 12);
  uint8_t* const out = ::banjo::hot::Raw(base, frame + 80);
  Store32(out, w0);
  Store32(out + 4, w1);
  Store32(out + 8, samples);
  uint8_t* const f = ::banjo::hot::Raw(base, self);
  float low[6], band[6];
  if (f[24] != 0) {
    ctx.fpscr.disableFlushMode();
    if (!s.Note(self + 32, 48)) [[unlikely]] return true;
    ::banjo::hot::Card(base, self + 32, 48);
    std::memset(f + 32, 0, 48);  // the constant at 0x820062F8: 0.0f
  }
  if (nch) {
    ctx.fpscr.disableFlushMode();
    for (uint32_t c = 0; c < nch; ++c) {
      low[c] = LoadF(f + 32 + 4 * c);
      band[c] = LoadF(f + 56 + 4 * c);
    }
    const float q = LoadF(f + 28), freq = LoadF(f + 80);
    const int32_t mode = int32_t(Load32(base, self + 20));
    if (!s.Note(samples, bytes) || !s.Note(self + 32, 4 * nch) || !s.Note(self + 56, 4 * nch)) [[unlikely]]
      return true;
    ::banjo::hot::Card(base, samples, bytes);
    ::banjo::hot::Card(base, self + 32, 4 * nch);
    ::banjo::hot::Card(base, self + 56, 4 * nch);
    uint8_t* const p = ::banjo::hot::Raw(base, samples);
    if (mode > 0)
      Channels<1>(p, nch, q, freq, low, band);
    else if (mode < 0)
      Channels<-1>(p, nch, q, freq, low, band);
    else
      Channels<0>(p, nch, q, freq, low, band);
    for (uint32_t c = 0; c < nch; ++c) {
      StoreF(f + 32 + 4 * c, low[c]);
      StoreF(f + 56 + 4 * c, band[c]);
    }
  }
  ctx.r3.u64 = 0;
  return true;
}

}  // namespace audio_filter

namespace n_82B6B258 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  return audio_filter::Run(ctx, base, s);
}
}  // namespace n_82B6B258

// XAudio's ramped channel mix, rex_XAudioMixFrameBufferChannel (banjo-nx 2026-10-23, batch 6, the user's request: the
// audio mixer further): the loop of XAUDIO::CRouterEffect::Process, a sixth of the audio thread in the console's city
// profile. r3 = the destination channel, r4 = the source channel (256 big-endian floats each), r5 = the gain at the
// first sample (a vector, address rounded down to 16), r6 = the gain step per sample (likewise). The original (hand
// written VMX): saves r31 at -8(r1) (a local of the copy, so 0: the save writes 0 unless the build elides it), sets the
// flush-to-zero mode, makes the four lanes' gains g0 = gain, g1 = g0 + s, g2 = g0 + 2s, g3 = g0 + (2s + s) and the step
// 4s = 2s + 2s, then for 16 blocks of 64 bytes loads the source's four vectors and the destination's four, computes
// dst_k = src_k * g_k + dst_k (vmaddfp as the generated code's REX_VMADDFP makes it, tools/vmx_float_macros.py: one fused
// multiply-add on AArch64 with REX_VMX_FUSED_MADD (CMake SASRT_VMX_FUSED_MADD, ON), a multiply then an add without it
// and on the PC; port 420) and stores the four, and adds 4s to each gain. Here: the same operations on the same
// values, a block at a time in the same order (all of a block's loads before its stores: the same result where the
// channels overlap), each guest float byte-reversed once,
// the destination's store cards marked once for its 1024 bytes instead of at each vector store. Declined (the copy
// runs): a channel not 16-byte aligned, a range that is not one stretch of memory.
// Scratch not reproduced (hand.txt): r3-r10, v0-v13. r1 ends as it came.
namespace n_rex_XAudioMixFrameBufferChannel {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!On(kXAudioMix)) [[unlikely]] return false;
  const uint32_t dst = ctx.r3.u32, src = ctx.r4.u32, gain = ctx.r5.u32 & ~15u, step = ctx.r6.u32 & ~15u;
  if (((dst | src) & 15u) || !detail::Straight(dst, 1024) || !detail::Straight(src, 1024) ||
      !detail::Straight(gain, 16) || !detail::Straight(step, 16)) [[unlikely]]
    return false;
  s.Hand(kXAudioMix, 256);
#if !defined(REX_NV_SAVES_ELIDE)
  {
    const uint32_t slot = ctx.r1.u32 - 8u;  // std r31,-8(r1): the local r31, zero
    if (!s.Note(slot, 8)) [[unlikely]] return true;
    std::memset(::banjo::hot::Raw(base, slot), 0, 8);
  }
#endif
  ctx.fpscr.enableFlushMode();
  if (!s.Note(dst, 1024)) [[unlikely]] return true;
  ::banjo::hot::Card(base, dst, 1024);
  uint8_t* d = ::banjo::hot::Raw(base, dst);
  const uint8_t* p = ::banjo::hot::Raw(base, src);
#if defined(__aarch64__)
  auto load = [](const uint8_t* at) { return vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(at))); };
  auto store = [](uint8_t* at, float32x4_t v) { vst1q_u8(at, vrev32q_u8(vreinterpretq_u8_f32(v))); };
  const float32x4_t sv = load(::banjo::hot::Raw(base, step));
  const float32x4_t s2 = vaddq_f32(sv, sv);
  float32x4_t g0 = load(::banjo::hot::Raw(base, gain));
  float32x4_t g1 = vaddq_f32(g0, sv);
  float32x4_t g2 = vaddq_f32(g0, s2);
  float32x4_t g3 = vaddq_f32(g0, vaddq_f32(s2, sv));
  const float32x4_t s4 = vaddq_f32(s2, s2);
  // Port 420 (2026-11-30; Theft4-NX's fused XAudio mix, its U10 commit 0aff3265): vmaddfp as REX_VMADDFP makes it in
  // this build. With REX_VMX_FUSED_MADD the generated code's vmaddfp is one fused multiply-add (rex_vmaddfp_fused_, one
  // rounding, as the 360's), and the native made a multiply then an add: in the lanes where the two round differently
  // the mix differed from the generated code's. Without the define (SASRT_VMX_FUSED_MADD OFF), the multiply then the
  // add, as before. tools/tests/xaudio_mix_fma_test.cpp checks both forms.
#if defined(REX_VMX_FUSED_MADD)
  auto madd = [](float32x4_t a, float32x4_t g, float32x4_t b) { return vfmaq_f32(b, a, g); };
#else
  auto madd = [](float32x4_t a, float32x4_t g, float32x4_t b) { return vaddq_f32(vmulq_f32(a, g), b); };
#endif
  for (uint32_t block = 0; block < 16; ++block, d += 64, p += 64) {
    const float32x4_t a0 = load(p), a1 = load(p + 16), a2 = load(p + 32), a3 = load(p + 48);
    const float32x4_t b0 = load(d), b1 = load(d + 16), b2 = load(d + 32), b3 = load(d + 48);
    store(d, madd(a0, g0, b0));
    store(d + 16, madd(a1, g1, b1));
    store(d + 32, madd(a2, g2, b2));
    store(d + 48, madd(a3, g3, b3));
    g0 = vaddq_f32(g0, s4);
    g1 = vaddq_f32(g1, s4);
    g2 = vaddq_f32(g2, s4);
    g3 = vaddq_f32(g3, s4);
  }
#else
  // PC: lane by lane, each a float multiply then an add (the build does not contract them; REX_VMADDFP is the unfused
  // form off AArch64 whatever REX_VMX_FUSED_MADD says).
  auto load = [](const uint8_t* at, float out[4]) {
    for (uint32_t k = 0; k < 4; ++k)
      out[k] = audio_filter::LoadF(at + 4 * k);
  };
  float sv[4], g[4][4], s4[4];
  load(::banjo::hot::Raw(base, step), sv);
  load(::banjo::hot::Raw(base, gain), g[0]);
  for (uint32_t k = 0; k < 4; ++k) {
    const float s2 = sv[k] + sv[k];
    g[1][k] = g[0][k] + sv[k];
    g[2][k] = g[0][k] + s2;
    g[3][k] = g[0][k] + (s2 + sv[k]);
    s4[k] = s2 + s2;
  }
  for (uint32_t block = 0; block < 16; ++block, d += 64, p += 64) {
    float a[4][4], b[4][4];
    for (uint32_t v = 0; v < 4; ++v) {
      load(p + 16 * v, a[v]);
      load(d + 16 * v, b[v]);
    }
    for (uint32_t v = 0; v < 4; ++v) {
      for (uint32_t k = 0; k < 4; ++k) {
        const float product = a[v][k] * g[v][k];
        audio_filter::StoreF(d + 16 * v + 4 * k, product + b[v][k]);
        g[v][k] = g[v][k] + s4[k];
      }
    }
  }
#endif
  return true;
}

}  // namespace n_rex_XAudioMixFrameBufferChannel

// ---------------------------------------------------------------------------------------------------------------------
// katamari-nx (2026-10-30): Beautiful Katamari's hand-written natives. Chosen from the PC sampling profile of title,
// menus, intro and the first gameplay (docs/katamari-notes.md, "Hot functions"): the hottest guest functions that are
// pure data transforms, whose result can be written exactly from what the generated code does. The tree walkers of
// ranks 3-5 (virtual calls, a scene graph) are left to the localized copies (localized.txt).
//
// Every one reproduces EVERY register its original writes (hand.txt: exact= names all of them), so the guard compares
// everything, and calls the same flush-mode switch at the same point. They decline (the generated copy runs) where
// the generated code's result is not a plain copy: a single-precision signalling NaN (the generated lfs / stfs pair
// widens to double and back, which quiets it on both hosts), a destination ahead of an overlapping source, a range
// that is not one stretch of memory.

namespace katamari {

// The in-run A/B's target 69 (renut_engine/gpu/banjo_renut_tuning.cpp) sends Katamari's natives back to the generated
// copies for its off half.
[[gnu::always_inline]] inline bool KOn(uint32_t which) {
  return On(which) && ::banjo::renut_gpu::g_ab_off.load(std::memory_order_relaxed) != 69;
}

// A guest float word (big-endian in memory) that the generated code's float -> double -> float would change: a
// signalling NaN (exponent all ones, quiet bit clear, mantissa not zero).
[[gnu::always_inline]] inline bool Snan(uint32_t w) { return (w & 0x7FC00000u) == 0x7F800000u && (w & 0x003FFFFFu); }

[[gnu::always_inline]] inline uint32_t LoadW(const uint8_t* p) {
  uint32_t w;
  std::memcpy(&w, p, 4);
  return __builtin_bswap32(w);
}

// lfs as the processed generated code makes it (codegen fp_copy_pairs: rex::ppc::SingleToDoublePure): the value
// double(float) gives with the flush mode off, without reading or touching the mode.
[[gnu::always_inline]] inline double WidenF(uint32_t w) { return ::rex::ppc::SingleToDoublePure(w); }

// A 16-byte guest vector at any address into the register layout of the generated code (the lvlx + lvrx + vor of an
// unaligned load, or one lvx: u8[15 - i] = byte i), and back (stvlx + stvrx: byte i = u8[15 - i]).
[[gnu::always_inline]] inline simde__m128i Reverse16(simde__m128i v) {
  return simde_mm_shuffle_epi8(v, simde_mm_set_epi8(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15));
}
[[gnu::always_inline]] inline simde__m128i LoadV(const uint8_t* p) {
  return Reverse16(simde_mm_loadu_si128(reinterpret_cast<const simde__m128i*>(p)));
}
[[gnu::always_inline]] inline void StoreV(uint8_t* p, simde__m128i v) {
  simde_mm_storeu_si128(reinterpret_cast<simde__m128i*>(p), Reverse16(v));
}
[[gnu::always_inline]] inline simde__m128i Dp(simde__m128i a, simde__m128i b) {
  return simde_mm_castps_si128(simde_mm_dp_ps(simde_mm_castsi128_ps(a), simde_mm_castsi128_ps(b), 0xFF));
}
[[gnu::always_inline]] inline void PutV(PPCVRegister& r, simde__m128i v) {
  simde_mm_store_si128(reinterpret_cast<simde__m128i*>(r.u8), v);
}
// renut-ultimate (2026-12-13, game-code idea 147; rex/ppc/vec_matrix.h): row b of a matrix product, whose four elements the
// original makes as dot products with the columns of a (its rows transposed by vmrghw / vmrglw): the same products and the
// same sums in the same order, lane by lane, from a's rows as they lie. RENUT_HAND_MATRIX_DOTS: the dot products, as before.
// Pair: vmrghw of two of those dot products, for the registers the originals leave behind.
[[gnu::always_inline]] inline simde__m128i MatRow(simde__m128i b, simde__m128i a0, simde__m128i a1, simde__m128i a2,
                                                  simde__m128i a3) {
  return simde_mm_castps_si128(::rex::ppc::VecMatRow(simde_mm_castsi128_ps(b), simde_mm_castsi128_ps(a3), simde_mm_castsi128_ps(a2),
                                                     simde_mm_castsi128_ps(a1), simde_mm_castsi128_ps(a0)));
}
[[gnu::always_inline]] inline simde__m128i DpPair(simde__m128i a, simde__m128i x, simde__m128i y) {
  return simde_mm_castps_si128(::rex::ppc::DpPair(::rex::ppc::DpProd<0xFF>(simde_mm_castsi128_ps(a), simde_mm_castsi128_ps(x)),
                                                  ::rex::ppc::DpProd<0xFF>(simde_mm_castsi128_ps(a), simde_mm_castsi128_ps(y))));
}
// Idea 148: one of four guest float words a signalling NaN (Snan(uint32_t) of each): a mask, all ones in its lane.
[[gnu::always_inline]] inline simde__m128i SnanLanes(simde__m128i w) {
  const simde__m128i exp = simde_mm_cmpeq_epi32(simde_mm_and_si128(w, simde_mm_set1_epi32(0x7FC00000)), simde_mm_set1_epi32(0x7F800000));
  const simde__m128i none = simde_mm_cmpeq_epi32(simde_mm_and_si128(w, simde_mm_set1_epi32(0x003FFFFF)), simde_mm_setzero_si128());
  return simde_mm_andnot_si128(none, exp);
}
// Any bit of m set. (Not a movemask of it: that sees the bytes' top bits only, and the box test's flags are 0x80000000 and
// 0x40000000; the PC's guard run of 2026-12-13 found that.)
[[gnu::always_inline]] inline bool AnyLane(simde__m128i m) {
#if defined(__aarch64__)
  return vmaxvq_u32(vreinterpretq_u32_s64(simde__m128i_to_neon_i64(m))) != 0;
#else
  return simde_mm_testz_si128(m, m) == 0;
#endif
}
// The same for sixteen guest words at p, not byte-swapped: the masks are.
[[gnu::always_inline]] inline bool SnanBytes(const uint8_t* p) {
  const simde__m128i exp = simde_mm_set1_epi32(0x0000C07F), inf = simde_mm_set1_epi32(0x0000807F);
  const simde__m128i mant = simde_mm_set1_epi32(int32_t(0xFFFF3F00u)), zero = simde_mm_setzero_si128();
  simde__m128i any = zero;
  for (int k = 0; k < 4; ++k) {
    const simde__m128i w = simde_mm_loadu_si128(reinterpret_cast<const simde__m128i*>(p + 16 * k));
    any = simde_mm_or_si128(any, simde_mm_andnot_si128(simde_mm_cmpeq_epi32(simde_mm_and_si128(w, mant), zero),
                                                       simde_mm_cmpeq_epi32(simde_mm_and_si128(w, exp), inf)));
  }
  return AnyLane(any);
}

// The 4x4 multiply of sub_827598C0 / sub_82759780 (the same 76 instructions, the first operand's address in r3 or
// r5): rows a0..a3 of the first matrix (transposed in registers by vmrghw / vmrglw), rows b0..b3 of the second,
// sixteen vmsum4fp128 (simde_mm_dp_ps, mask 0xFF, as the generated code computes them) and the result's rows stored to
// r3. All eight loads come before the first store, as in the original (in-place calls are fine). Every register the
// original writes back is written with the value it leaves: r8-r10 and v0-v13 (r11 and v29-v31 are locals of the
// generated function since non_argument_as_local / non_volatile_as_local, 2026-10-30 evening).
template <class S>
[[gnu::always_inline]] inline bool MatMul(PPCContext& __restrict ctx, uint8_t* base, S& s, uint32_t a_va,
                                          uint32_t which) {
  if (!KOn(which)) [[unlikely]] return false;
  const uint32_t dst = ctx.r3.u32, b_va = ctx.r4.u32;
  if (!detail::Straight(dst, 64) || !detail::Straight(a_va, 64) || !detail::Straight(b_va, 64)) [[unlikely]]
    return false;
  s.Hand(which, 64);
  const uint8_t* pa = ::banjo::hot::Raw(base, a_va);
  const uint8_t* pb = ::banjo::hot::Raw(base, b_va);
  // The generated statements, in their order, on locals (vmrghw vD,vA,vB = unpackhi_epi32(vB, vA) in this layout).
#if !defined(RENUT_HAND_MATRIX_DOTS)
  const simde__m128i a0 = LoadV(pa), a1 = LoadV(pa + 16), a2 = LoadV(pa + 32), a3 = LoadV(pa + 48);
  const simde__m128i b0 = LoadV(pb), b1 = LoadV(pb + 16), b2 = LoadV(pb + 32), b3 = LoadV(pb + 48);
  // a's columns, for the registers the original leaves (v1-v10: dot products and their merges).
  const simde__m128i t8 = simde_mm_unpackhi_epi32(a2, a0), t6 = simde_mm_unpacklo_epi32(a2, a0);
  const simde__m128i t7 = simde_mm_unpackhi_epi32(a3, a1), t5 = simde_mm_unpacklo_epi32(a3, a1);
  const simde__m128i c10 = simde_mm_unpackhi_epi32(t7, t8), c9 = simde_mm_unpackhi_epi32(t5, t6);
  const simde__m128i c8 = simde_mm_unpacklo_epi32(t7, t8), c7 = simde_mm_unpacklo_epi32(t5, t6);
  ctx.fpscr.enableFlushMode();
  const simde__m128i v0 = MatRow(b0, a0, a1, a2, a3), v13 = MatRow(b1, a0, a1, a2, a3);
  const simde__m128i v12 = MatRow(b2, a0, a1, a2, a3), v11 = MatRow(b3, a0, a1, a2, a3);
  const simde__m128i v1 = Dp(b0, c8), v2 = Dp(b1, c9), v3 = Dp(b0, c9), v4 = Dp(b2, c10);
  const simde__m128i v5 = DpPair(b2, c7, c8), v6 = DpPair(b1, c9, c10);
  const simde__m128i v7 = Dp(b3, c7), v8 = Dp(b3, c8), v9 = Dp(b3, c9), v10 = DpPair(b3, c7, c8);
#else
  simde__m128i v12 = LoadV(pa), v11 = LoadV(pa + 16), v10 = LoadV(pa + 32), v9 = LoadV(pa + 48);
  simde__m128i v0 = LoadV(pb), v13 = LoadV(pb + 16);
  simde__m128i v8 = simde_mm_unpackhi_epi32(v10, v12);
  simde__m128i v6 = simde_mm_unpacklo_epi32(v10, v12);
  simde__m128i v7 = simde_mm_unpackhi_epi32(v9, v11);
  simde__m128i v5 = simde_mm_unpacklo_epi32(v9, v11);
  v12 = LoadV(pb + 32);
  v11 = LoadV(pb + 48);
  v10 = simde_mm_unpackhi_epi32(v7, v8);
  v9 = simde_mm_unpackhi_epi32(v5, v6);
  v8 = simde_mm_unpacklo_epi32(v7, v8);
  v7 = simde_mm_unpacklo_epi32(v5, v6);
  ctx.fpscr.enableFlushMode();
  v6 = Dp(v0, v10);
  simde__m128i v3 = Dp(v0, v9);
  simde__m128i v1 = Dp(v0, v8);
  v0 = Dp(v0, v7);
  v5 = Dp(v13, v10);
  simde__m128i v2 = Dp(v13, v9);
  const simde__m128i v31 = Dp(v13, v8);
  v13 = Dp(v13, v7);
  simde__m128i v4 = Dp(v12, v10);
  const simde__m128i v30 = Dp(v12, v7);
  const simde__m128i v29 = Dp(v12, v8);
  v12 = Dp(v12, v9);
  v7 = Dp(v11, v7);
  v8 = Dp(v11, v8);
  v9 = Dp(v11, v9);
  v11 = Dp(v11, v10);
  v10 = simde_mm_unpackhi_epi32(v3, v6);
  v0 = simde_mm_unpackhi_epi32(v0, v1);
  v6 = simde_mm_unpackhi_epi32(v2, v5);
  v0 = simde_mm_unpackhi_epi32(v0, v10);
  v13 = simde_mm_unpackhi_epi32(v13, v31);
  v5 = simde_mm_unpackhi_epi32(v30, v29);
  v12 = simde_mm_unpackhi_epi32(v12, v4);
  v13 = simde_mm_unpackhi_epi32(v13, v6);
  v10 = simde_mm_unpackhi_epi32(v7, v8);
  v12 = simde_mm_unpackhi_epi32(v5, v12);
  v11 = simde_mm_unpackhi_epi32(v9, v11);
  v11 = simde_mm_unpackhi_epi32(v10, v11);
#endif
  if (!s.Note(dst, 64)) [[unlikely]] return true;
  ::banjo::hot::Card(base, dst, 64);
  uint8_t* d = ::banjo::hot::Raw(base, dst);
  StoreV(d, v0);
  StoreV(d + 16, v13);
  StoreV(d + 32, v12);
  StoreV(d + 48, v11);
  ctx.r8.s64 = 64;
  ctx.r9.s64 = 16;
  ctx.r10.s64 = 32;
  PutV(ctx.v0, v0);
  PutV(ctx.v1, v1);
  PutV(ctx.v2, v2);
  PutV(ctx.v3, v3);
  PutV(ctx.v4, v4);
  PutV(ctx.v5, v5);
  PutV(ctx.v6, v6);
  PutV(ctx.v7, v7);
  PutV(ctx.v8, v8);
  PutV(ctx.v9, v9);
  PutV(ctx.v10, v10);
  PutV(ctx.v11, v11);
  PutV(ctx.v12, v12);
  PutV(ctx.v13, v13);
  return true;
}

}  // namespace katamari

// sub_82759C98 - a 4x4 float matrix copy: r3 = destination, r4 = source; sixteen lfs f0 / stfs f0 pairs, word by
// word upward (the hottest guest function of the PC profile: 5.2 % of every busy sample, called for each matrix the
// game copies). Here: the 64 bytes as they are (a word copy upward is memmove's result for dst <= src). No register
// is written: with non_argument_as_local (2026-10-30 evening) f0 is a local of the generated function; the flush mode
// is not touched (the processed original's lfs /
// stfs pairs are mode-free since the post-codegen passes: the PC guard found the first version switching it). Declined: a destination ahead of an overlapping source (the
// original then copies words it already wrote), a signalling NaN among the words (the generated widening quiets it).
namespace n_82759C98 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kMatCopy)) [[unlikely]] return false;
  const uint32_t dst = ctx.r3.u32, src = ctx.r4.u32;
  if (uint32_t(dst - src - 1u) < 63u) [[unlikely]] return false;  // dst > src, dst - src < 64
  if (!detail::Straight(dst, 64) || !detail::Straight(src, 64)) [[unlikely]] return false;
  const uint8_t* p = ::banjo::hot::Raw(base, src);
#if !defined(RENUT_HAND_SNAN_WORDS)  // game-code idea 148: the test on the words as they lie (big-endian)
  if (katamari::SnanBytes(p)) [[unlikely]] return false;
#else
  uint32_t nan = 0;
  for (uint32_t k = 0; k < 16; ++k) nan |= uint32_t(katamari::Snan(katamari::LoadW(p + 4 * k)));
  if (nan) [[unlikely]] return false;
#endif
  s.Hand(kMatCopy, 64);
  if (!s.Note(dst, 64)) [[unlikely]] return true;
  ::banjo::hot::Card(base, dst, 64);
  detail::CopySmall(::banjo::hot::Raw(base, dst), p, 64);
  return true;
}

}  // namespace n_82759C98

// sub_827598C0 - 4x4 matrix multiply in place: r3 = r3 x r4 (first operand at r3). katamari::MatMul above.
namespace n_827598C0 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  return katamari::MatMul(ctx, base, s, ctx.r3.u32, kMatMul);
}

}  // namespace n_827598C0

// sub_82759780 - the same multiply with three operands: r3 = r5 x r4. katamari::MatMul above.
namespace n_82759780 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  return katamari::MatMul(ctx, base, s, ctx.r5.u32, kMatMul);
}

}  // namespace n_82759780

// sub_82759D20 - a translation matrix: r3 = identity with the last row (x, y, z, 1) from the three floats at r4. The
// original loads 1.0 and 0.0 from the image's constants (0x82000B38 / 0x82000B34: read here too, not assumed) and
// stores through f13 / f0, so f13 = the one at its end (f0 and r11 are locals of the generated function since the
// register-diet codegen of 2026-10-30 evening).
// Declined: a signalling NaN among the five words, a destination that overlaps the three source floats (the original
// interleaves those loads with its stores).
namespace n_82759D20 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kMatTranslation)) [[unlikely]] return false;
  const uint32_t dst = ctx.r3.u32, src = ctx.r4.u32;
  if (!detail::Straight(dst, 64) || !detail::Straight(src, 12)) [[unlikely]] return false;
  if (uint32_t(src - dst) < 64u || uint32_t(dst - src) < 12u) [[unlikely]] return false;
  if (uint32_t(0x82000B34u + 7u - dst) < 64u + 7u) [[unlikely]] return false;  // dst covers the two constants
  const uint32_t one = katamari::LoadW(::banjo::hot::Raw(base, 0x82000B38u));
  const uint32_t zero = katamari::LoadW(::banjo::hot::Raw(base, 0x82000B34u));
  const uint8_t* p = ::banjo::hot::Raw(base, src);
  const uint32_t x = katamari::LoadW(p), y = katamari::LoadW(p + 4), z = katamari::LoadW(p + 8);
  if (katamari::Snan(one) | katamari::Snan(zero) | katamari::Snan(x) | katamari::Snan(y) | katamari::Snan(z))
    [[unlikely]] return false;
  s.Hand(kMatTranslation, 64);
  // Each word goes out as float(double(float)) of its own bits: the same bits for every value but a signalling NaN.
  const uint32_t words[16] = {one, zero, zero, zero, zero, one, zero, zero, zero, zero, one, zero, x, y, z, one};
  if (!s.Note(dst, 64)) [[unlikely]] return true;
  ::banjo::hot::Card(base, dst, 64);
  uint8_t* d = ::banjo::hot::Raw(base, dst);
  for (uint32_t k = 0; k < 16; ++k) {
    const uint32_t be = __builtin_bswap32(words[k]);
    std::memcpy(d + 4 * k, &be, 4);
  }
  ctx.f13.f64 = katamari::WidenF(one);  // r11 and f0 are locals of the generated function (2026-10-30 evening)
  return true;
}

}  // namespace n_82759D20

// sub_827E7A40 - Beautiful Katamari's XDK C runtime memset: the same 40 instructions as banjo-nx's sub_82C116F0
// (compared word for word, 2026-10-30), so the same native (n_82C116F0 above) under the banjo_hand_memset key.
namespace n_827E7A40 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  return n_82C116F0::Native(ctx, base, s);
}

}  // namespace n_827E7A40

// ---------------------------------------------------------------------------------------------------------------------
// katamari-nx (2026-10-30 evening): five more, chosen from the Ryujinx (ARM) profile of the package rc1
// (docs/katamari-notes.md, "Hot functions on ARM").

// sub_827E6F50 - Beautiful Katamari's XDK C runtime memcpy. Another XDK build than N&B's sub_82C111C0 (the block loops
// are scheduled differently), with the same contract, read from its 278 instructions: `std r3,-8(r1)` first and
// `ld r3,-8(r1)` at each of its four returns; a byte or word head up to 8-byte destination alignment, then 128-byte
// blocks, doublewords, words or bytes by the source's alignment, every unit's loads ahead of its stores and the units
// upward (for dst <= src the result is memmove's); sizes and addresses their 32-bit parts. So banjo-nx's native
// (n_82C111C0, sa2-nx's) under the banjo_hand_memcpy key: it declines a forward overlap, ranges that wrap and a
// destination over the save slot, writes the slot as the original does and leaves r3 as the original returns it.
namespace n_827E6F50 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  return n_82C111C0::Native(ctx, base, s);
}

}  // namespace n_827E6F50

// sub_827595D0 - the identity matrix: r3 = 16 words, 1.0 on the diagonal and 0.0 elsewhere, from the image's constants
// (0x82000B38 / 0x82000B34, the translation builder's). f13 = 1.0 at its end (f0 and r11 are locals of the generated
// function since 2026-10-30 evening); no flush-mode switch in the processed original. Declined: a destination over the two constants.
namespace n_827595D0 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kMatIdentity)) [[unlikely]] return false;
  const uint32_t dst = ctx.r3.u32;
  if (!detail::Straight(dst, 64)) [[unlikely]] return false;
  if (uint32_t(0x82000B34u + 7u - dst) < 64u + 7u) [[unlikely]] return false;  // dst covers the two constants
  const uint32_t one = katamari::LoadW(::banjo::hot::Raw(base, 0x82000B38u));
  const uint32_t zero = katamari::LoadW(::banjo::hot::Raw(base, 0x82000B34u));
  if (katamari::Snan(one) | katamari::Snan(zero)) [[unlikely]] return false;
  s.Hand(kMatIdentity, 64);
  if (!s.Note(dst, 64)) [[unlikely]] return true;
  ::banjo::hot::Card(base, dst, 64);
  uint8_t* d = ::banjo::hot::Raw(base, dst);
  const uint32_t be_one = __builtin_bswap32(one), be_zero = __builtin_bswap32(zero);
  for (uint32_t k = 0; k < 16; ++k) std::memcpy(d + 4 * k, (k % 5 == 0) ? &be_one : &be_zero, 4);
  ctx.f13.f64 = katamari::WidenF(one);  // r11 and f0 are locals of the generated function (2026-10-30 evening)
  return true;
}

}  // namespace n_827595D0

// sub_82759A00 - two 4x4 matrices equal within a tolerance: r3 = 1 when |b[k] - a[k]| < eps for all sixteen floats
// (a at r3, b at r4, eps the image constant 0x350637BD, folded in the processed original), else 0 at the first k that
// is not. Each step, as the original: fsubs (REX_FSUBS, the same expression), the single stored to the red-zone word
// at -16(r1), its sign bit cleared there, read back and compared. So the word at -16(r1) ends as the last |difference|
// (written once here; the guard compares memory), f13 as it widened, f12 as the last a[k] (from k = 1) and r3 = 0 / 1
// (f0 and r11 are locals of the generated function); the flush mode switched off first, as the original does. cr6 is a local of the
// generated function (not written back). Declined: a red-zone word inside either matrix (the original's stores there
// would change what it reads next).
namespace n_82759A00 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!katamari::KOn(kMatCompare)) [[unlikely]] return false;
  const uint32_t a_va = ctx.r3.u32, b_va = ctx.r4.u32, slot = ctx.r1.u32 - 16u;
  if (!detail::Straight(a_va, 64) || !detail::Straight(b_va, 64) || !detail::Straight(slot, 4)) [[unlikely]]
    return false;
  if (uint32_t(slot + 3u - a_va) < 64u + 3u || uint32_t(slot + 3u - b_va) < 64u + 3u) [[unlikely]] return false;
  s.Hand(kMatCompare, 64);
  ctx.fpscr.disableFlushMode();
  const uint8_t* pa = ::banjo::hot::Raw(base, a_va);
  const uint8_t* pb = ::banjo::hot::Raw(base, b_va);
  const uint32_t eps_bits = 0x350637BDu;
  float eps_f;
  std::memcpy(&eps_f, &eps_bits, 4);
  const double eps = double(eps_f);  // f0 in the original
  uint32_t k = 0, masked = 0;
  double a_k = 0.0, abs_k = 0.0;
  bool all = true;
  for (;; ++k) {
    float fa, fb;
    const uint32_t wa = katamari::LoadW(pa + 4 * k), wb = katamari::LoadW(pb + 4 * k);
    std::memcpy(&fa, &wa, 4);
    std::memcpy(&fb, &wb, 4);
    a_k = double(fa);
    const double diff = REX_FSUBS(double(fb), a_k);
    const float single = float(diff);
    uint32_t bits;
    std::memcpy(&bits, &single, 4);
    masked = bits & 0x7FFFFFFFu;
    float abs_f;
    std::memcpy(&abs_f, &masked, 4);
    abs_k = double(abs_f);
    if (!(abs_k < eps)) {
      all = false;
      break;
    }
    if (k == 15) break;
  }
  if (!s.Note(slot, 4)) [[unlikely]] return true;
  const uint32_t be = __builtin_bswap32(masked);
  std::memcpy(::banjo::hot::Raw(base, slot), &be, 4);
  ctx.f13.f64 = abs_k;
  if (k != 0) ctx.f12.f64 = a_k;
  ctx.r3.u64 = all ? 1u : 0u;  // f0 and r11 are locals of the generated function (2026-10-30 evening)
  return true;
}

}  // namespace n_82759A00

// sub_827E73A8 - a C runtime copy of r5 bytes from r4 to r3 (r3 is not written): single bytes until the destination
// cursor is 4-aligned (ctr = r5 + 1 bounds them), then words (lwz, or four lbz assembled when the source is not
// aligned: the same bytes), then up to three bytes; every unit loaded before it is stored, upward. Declined: anything
// in the upper half of r5 (ctr is 64-bit), a destination ahead of an overlapping source, ranges that wrap. Scratch it
// leaves and this does not reproduce (the guard skips them): r0, r4-r10, ctr.
namespace n_827E73A8 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kCopyWords)) [[unlikely]] return false;
  if (ctx.r5.u64 >> 32) [[unlikely]] return false;
  const uint32_t dst = ctx.r3.u32, src = ctx.r4.u32, n = ctx.r5.u32;
  s.Hand(kCopyWords, n);
  if (n == 0) return true;
  if (uint32_t(dst - src - 1u) < n - 1u) [[unlikely]] return false;  // dst > src, dst - src < n
  if (!detail::Straight(dst, n) || !detail::Straight(src, n)) [[unlikely]] return false;
  if (!s.Note(dst, n)) [[unlikely]] return true;
  ::banjo::hot::Card(base, dst, n);
  uint8_t* d = ::banjo::hot::Raw(base, dst);
  const uint8_t* p = ::banjo::hot::Raw(base, src);
  if (n <= 64)
    detail::CopySmall(d, p, n);
  else if (n <= 128)
    detail::CopyMedium(d, p, n);
  else
    std::memmove(d, p, n);  // dst < src overlapping (the forward copy is memmove's then) or apart
  return true;
}

}  // namespace n_827E73A8

// sub_8266AF60 - Jenkins' one-at-a-time hash of the NUL-terminated string whose address is the word at r3: for each byte
// h += c, h += h << 10, h ^= h >> 6; then h += h << 3, h ^= h >> 11, h += h << 15. In 64-bit registers as the original
// (the adds are 64-bit, every shift a 32-bit rlwinm), so r3 and r9 keep the carries above bit 31 the original keeps.
// The original leaves r3 (the hash), r8, r9 and r10 (leaf locals written back at its return; r8 untouched for the empty
// string); r11 is a local of the generated function. Declined: a string in the physical-address range (the generated
// code's loads there go through another view on the PC) or one longer than 64 KB (the walk stops there).
namespace n_8266AF60 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kStringHash)) [[unlikely]] return false;
  const uint32_t at = ctx.r3.u32;
  if (!detail::Straight(at, 4)) [[unlikely]] return false;
  const uint32_t str = katamari::LoadW(::banjo::hot::Raw(base, at));
  if (str >= 0xDFFF0000u) [[unlikely]] return false;
  const uint8_t* p = ::banjo::hot::Raw(base, str);
  uint64_t r8 = ctx.r8.u64, r9 = 0, r10 = p[0];
  uint32_t k = 0;
  while (r10 != 0) {
    r9 = r10 + r9;
    ++k;
    r8 = uint32_t(uint32_t(r9) << 10);
    r9 = r8 + r9;
    if (k >= 0x10000u) [[unlikely]] return false;  // nothing written yet
    r10 = p[k];
    r8 = uint32_t(r9) >> 6;
    r9 = r8 ^ r9;
  }
  s.Hand(kStringHash, k);
  uint64_t r11 = uint32_t(uint32_t(r9) << 3);
  r11 = r9 + r11;
  r10 = uint32_t(r11) >> 11;
  r11 = r10 ^ r11;
  r10 = uint32_t(uint32_t(r11) << 15);
  ctx.r3.u64 = r10 + r11;
  ctx.r8.u64 = r8;
  ctx.r9.u64 = r9;
  ctx.r10.u64 = r10;
  return true;
}

}  // namespace n_8266AF60

// sub_8271FAD0 - a 4-float parameter set with change detection: element r4 (-1: nothing) of the table at
// [[r3 + 372] + 16], 72 bytes each. When the four floats at r5 differ from the element's first four (fcmpu: a NaN
// differs, -0.0 equals 0.0), or they are equal but the word at +64 is not 4, the element gets the four floats (each
// quieted as the processed original's lfs / stfs pairs give it: QuietSingleBits), +64 = 4 and the halfword at +68 one
// more; otherwise nothing is written. As the processed original: the flush mode switched off after the -1 test; r10,
// f12 and f13 left as it leaves them (f12 only from the second compare on); f0 and r11 are its locals. Declined:
// source and element overlapping, ranges that are not one stretch of memory.
namespace n_8271FAD0 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!katamari::KOn(kVec4Update)) [[unlikely]] return false;
  if (ctx.r4.s32 == -1) return true;
  const uint32_t holder = ctx.r3.u32 + 372u, src = ctx.r5.u32;
  if (!detail::Straight(holder, 4) || !detail::Straight(src, 16)) [[unlikely]] return false;
  const uint32_t table_ptr = katamari::LoadW(::banjo::hot::Raw(base, holder)) + 16u;
  if (!detail::Straight(table_ptr, 4)) [[unlikely]] return false;
  const uint64_t r10a = uint32_t(ctx.r4.u32 << 3);
  const uint64_t r10b = ctx.r4.u64 + r10a;
  const uint32_t offset = uint32_t(uint32_t(r10b) << 3);
  const uint32_t el = uint32_t(uint64_t(katamari::LoadW(::banjo::hot::Raw(base, table_ptr))) + offset);
  if (!detail::Straight(el, 70)) [[unlikely]] return false;
  if (uint32_t(src - el) < 70u || uint32_t(el - src) < 16u) [[unlikely]] return false;
  ctx.fpscr.disableFlushMode();
  s.Hand(kVec4Update, 16);
  const uint8_t* ps = ::banjo::hot::Raw(base, src);
  uint8_t* pe = ::banjo::hot::Raw(base, el);
  uint32_t ws[4], we[4];
  for (uint32_t k = 0; k < 4; ++k) {
    ws[k] = katamari::LoadW(ps + 4 * k);
    we[k] = katamari::LoadW(pe + 4 * k);
  }
  auto widen = [](uint32_t w) {
    float f;
    std::memcpy(&f, &w, 4);
    return double(f);  // the original's double(REX_LOAD_D_F32(...)) with the flush mode off
  };
  bool equal = true;
  uint32_t k = 0;
  for (; k < 4; ++k) {
    ctx.f13.f64 = widen(we[k]);
    if (k) ctx.f12.f64 = widen(ws[k]);
    if (!(ctx.f13.f64 == (k ? ctx.f12.f64 : widen(ws[0])))) {
      equal = false;
      break;
    }
  }
  if (equal) {
    const uint32_t state = katamari::LoadW(pe + 64);
    if (state == 4u) {
      ctx.r10.u64 = state;
      return true;
    }
  }
  if (!s.Note(el, 16) || !s.Note(el + 64u, 6)) [[unlikely]] return true;
  ::banjo::hot::Card(base, el, 70);
  for (uint32_t i = 0; i < 4; ++i) {
    const uint32_t be = __builtin_bswap32(::rex::ppc::QuietSingleBits(ws[i]));
    std::memcpy(pe + 4 * i, &be, 4);
  }
  const uint32_t four = __builtin_bswap32(4u);
  std::memcpy(pe + 64, &four, 4);
  uint16_t count;
  std::memcpy(&count, pe + 68, 2);
  const uint64_t next = uint64_t(__builtin_bswap16(count)) + 1u;
  const uint16_t be16 = __builtin_bswap16(uint16_t(next));
  std::memcpy(pe + 68, &be16, 2);
  ctx.r10.u64 = next;
  return true;
}

}  // namespace n_8271FAD0

// ---------------------------------------------------------------------------------------------------------------------
// katamari-nx (2026-10-31): seven more natives, the user's request "hand optimise the top 7 functions of your choice".
// Chosen from the console profile of rc3 (builds/2026-10-31_0030_rc3_dlc_full, handheld clocks, two levels): the
// hottest guest functions that are pure data transforms with no guest call. (The hottest of all either call other
// guest functions, are already natives through their callees, are interlocked reference counts the guard cannot
// compare, or are the movie and audio codecs.) Unlike the first Katamari natives these follow banjo-nx's rule for
// scratch: the volatile registers the original leaves behind are not reproduced (hand.txt names the ones that are),
// so the work is the guest memory, the return value and the host flush mode, which the guard compares as before.

namespace katamari {

// [a, a + n) and [b, b + m) share a byte (n, m >= 1; neither wraps: callers test Straight first).
[[gnu::always_inline]] inline bool Overlap(uint32_t a, uint32_t n, uint32_t b, uint32_t m) {
  return uint32_t(a - b) < m || uint32_t(b - a) < n;
}

[[gnu::always_inline]] inline void StoreW(uint8_t* p, uint32_t w) {
  const uint32_t be = __builtin_bswap32(w);
  std::memcpy(p, &be, 4);
}

[[gnu::always_inline]] inline uint32_t FloatBits(double d) {
  const float f = float(d);  // d is already a single-precision value: exact in either flush mode
  uint32_t w;
  std::memcpy(&w, &f, 4);
  return w;
}

[[gnu::always_inline]] inline double Round1(double d) { return double(float(d)); }

// The host's flush-mode switch is an `msr fpcr` with no memory operand, so the compiler may move arithmetic on
// values it holds in registers across it. Each native puts this barrier right after a switch and reads the inputs
// of the arithmetic that must follow the switch from memory after it (and writes what must precede a switch to
// memory before it).
// Game-code idea 190 (2026-12-13): with the one flush mode set at each thread's start (REX_FPCR_ONE_MODE and
// REX_FPCR_SET_AT_START) there is no switch, so nothing to keep in order: the barrier and the two below are empty. They made
// GCC copy every pinned value that is used again (99 % of the vector register copies of Katamari's game code were the
// transform chain's, 1.3 % of all its instructions) and read guest memory again after each.
#if defined(REX_FPCR_ONE_MODE) && defined(REX_FPCR_SET_AT_START)
#define KATAMARI_NO_MODE_SWITCH 1
#endif
#if defined(KATAMARI_NO_MODE_SWITCH)
[[gnu::always_inline]] inline void Fence() {}
#else
[[gnu::always_inline]] inline void Fence() { __asm__ __volatile__("" ::: "memory"); }
#endif

// For a value that lives only in registers (a local whose address the compiler sees does not escape), the barrier
// above does not order it: this ties the value to the point where it stands, in order with the switch.
template <class T>
[[gnu::always_inline]] inline void Pin([[maybe_unused]] T& x) {
#if defined(KATAMARI_NO_MODE_SWITCH)
#elif defined(__aarch64__)
  __asm__ __volatile__("" : "+w"(x));
#elif defined(__x86_64__) || defined(_M_X64)
  __asm__ __volatile__("" : "+x"(x));
#endif
}
[[gnu::always_inline]] inline void PinW([[maybe_unused]] uint32_t& x) {
#if !defined(KATAMARI_NO_MODE_SWITCH)
  __asm__ __volatile__("" : "+r"(x));
#endif
}

}  // namespace katamari

// sub_827596B0 - 4x4 matrix product r3 = r4 x r5: the rows of r4 dotted with the columns of r5 (the second operand
// transposed in registers by vmrghw / vmrglw, sixteen vmsum4fp128 as simde_mm_dp_ps). The original's statements in
// their order, on locals; all eight loads come before the first store (in place is fine), the addresses rounded down
// to 16 bytes as lvx128 / stvx128 do. Scratch not reproduced (hand.txt): r9, r10, v0-v13. The flush mode is switched
// on where the original switches it.
namespace n_827596B0 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!katamari::KOn(kMatProduct)) [[unlikely]] return false;
  const uint32_t dst = ctx.r3.u32 & ~15u, a = ctx.r4.u32 & ~15u, b = ctx.r5.u32 & ~15u;
  if (!detail::Straight(dst, 64) || !detail::Straight(a, 64) || !detail::Straight(b, 64)) [[unlikely]] return false;
  s.Hand(kMatProduct, 64);
  using katamari::Dp;
  using katamari::LoadV;
  const uint8_t* pa = ::banjo::hot::Raw(base, a);
  const uint8_t* pb = ::banjo::hot::Raw(base, b);
  // The original switches the mode before its first vmsum4fp128; the loads and merges do not depend on it, so the
  // switch comes first here and everything is read after it.
  ctx.fpscr.enableFlushMode();
  katamari::Fence();
#if !defined(RENUT_HAND_MATRIX_DOTS)
  const simde__m128i b0 = LoadV(pb), b1 = LoadV(pb + 16), b2 = LoadV(pb + 32), b3 = LoadV(pb + 48);
  const simde__m128i row0 = katamari::MatRow(LoadV(pa), b0, b1, b2, b3), row1 = katamari::MatRow(LoadV(pa + 16), b0, b1, b2, b3);
  const simde__m128i row2 = katamari::MatRow(LoadV(pa + 32), b0, b1, b2, b3), row3 = katamari::MatRow(LoadV(pa + 48), b0, b1, b2, b3);
#else
  simde__m128i v11 = LoadV(pb), v0 = LoadV(pa), v10 = LoadV(pb + 16), v9 = LoadV(pb + 32), v8 = LoadV(pb + 48);
  simde__m128i v5 = simde_mm_unpacklo_epi32(v9, v11);
  simde__m128i v7 = simde_mm_unpackhi_epi32(v9, v11);
  simde__m128i v13 = LoadV(pa + 16);
  simde__m128i v6 = simde_mm_unpackhi_epi32(v8, v10);
  simde__m128i v12 = LoadV(pa + 32);
  simde__m128i v4 = simde_mm_unpacklo_epi32(v8, v10);
  v11 = LoadV(pa + 48);
  v10 = simde_mm_unpackhi_epi32(v6, v7);
  v9 = simde_mm_unpacklo_epi32(v6, v7);
  v8 = simde_mm_unpackhi_epi32(v4, v5);
  v7 = simde_mm_unpacklo_epi32(v4, v5);
  v6 = Dp(v0, v10);
  v5 = Dp(v0, v9);
  v4 = Dp(v0, v8);
  v0 = Dp(v0, v7);
  simde__m128i v3 = Dp(v13, v9);
  const simde__m128i v2 = Dp(v13, v7);
  const simde__m128i v1 = Dp(v13, v8);
  v13 = Dp(v13, v10);
  v6 = simde_mm_unpackhi_epi32(v4, v6);
  v4 = Dp(v12, v9);
  v0 = simde_mm_unpackhi_epi32(v0, v5);
  v9 = Dp(v11, v9);
  v5 = simde_mm_unpackhi_epi32(v2, v3);
  v3 = Dp(v12, v8);
  v8 = Dp(v11, v8);
  v0 = simde_mm_unpackhi_epi32(v0, v6);
  v6 = Dp(v12, v7);
  v12 = Dp(v12, v10);
  v13 = simde_mm_unpackhi_epi32(v1, v13);
  v7 = Dp(v11, v7);
  v11 = Dp(v11, v10);
  const simde__m128i row0 = v0;
  const simde__m128i row1 = simde_mm_unpackhi_epi32(v5, v13);
  v10 = simde_mm_unpackhi_epi32(v6, v4);
  v13 = simde_mm_unpackhi_epi32(v3, v12);
  v12 = simde_mm_unpackhi_epi32(v7, v9);
  v0 = simde_mm_unpackhi_epi32(v8, v11);
  const simde__m128i row2 = simde_mm_unpackhi_epi32(v10, v13);
  const simde__m128i row3 = simde_mm_unpackhi_epi32(v12, v0);
#endif
  if (!s.Note(dst, 64)) [[unlikely]] return true;
  ::banjo::hot::Card(base, dst, 64);
  uint8_t* d = ::banjo::hot::Raw(base, dst);
  katamari::StoreV(d, row0);
  katamari::StoreV(d + 16, row1);
  katamari::StoreV(d + 32, row2);
  katamari::StoreV(d + 48, row3);
  return true;
}

}  // namespace n_827596B0

// sub_8270FE40 - four 16-byte vectors (r4, r5, r6, r7) into the object at r3 + 4168 ... 4231, the single in f1 at
// r3 + 4232, and bit 0 set in the word at r3 + 3604. The original: sixteen lfs / stfs pairs (a signalling NaN comes
// out quiet: rex::ppc::QuietSingleBits, as the processed generated code does), the flag word read, the flush mode off,
// f1 stored, the flag written back. Here the sixteen words, the single and the flag go in three writes. Declined: a
// source that overlaps either destination (the original's word-by-word order would then show). No register written
// (f0 and r11 are locals of the generated function).
namespace n_8270FE40 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!katamari::KOn(kVecSet)) [[unlikely]] return false;
  const uint32_t obj = ctx.r3.u32, dst = obj + 4168u, flag = obj + 3604u;
  const uint32_t src[4] = {ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32};
  if (!detail::Straight(dst, 68) || !detail::Straight(flag, 4)) [[unlikely]] return false;
  for (uint32_t k = 0; k < 4; ++k) {
    if (!detail::Straight(src[k], 16) || katamari::Overlap(src[k], 16, dst, 68) ||
        katamari::Overlap(src[k], 16, flag, 4)) [[unlikely]]
      return false;
  }
  s.Hand(kVecSet, 72);
  uint32_t w[17];
  for (uint32_t k = 0; k < 4; ++k) {
    const uint8_t* p = ::banjo::hot::Raw(base, src[k]);
    for (uint32_t j = 0; j < 4; ++j) w[4 * k + j] = ::rex::ppc::QuietSingleBits(katamari::LoadW(p + 4 * j));
  }
  const uint32_t flag_word = katamari::LoadW(::banjo::hot::Raw(base, flag)) | 1u;
  ctx.fpscr.disableFlushMode();
  katamari::Fence();
  w[16] = katamari::FloatBits(ctx.f1.f64);  // read after the switch: the original's stfs runs with the mode off
  if (!s.Note(dst, 68) || !s.Note(flag, 4)) [[unlikely]] return true;
  ::banjo::hot::Card(base, dst, 68);
  ::banjo::hot::Card(base, flag, 4);
  uint8_t* d = ::banjo::hot::Raw(base, dst);
  for (uint32_t k = 0; k < 17; ++k) katamari::StoreW(d + 4 * k, w[k]);
  katamari::StoreW(::banjo::hot::Raw(base, flag), flag_word);
  return true;
}

}  // namespace n_8270FE40

// sub_82316A78 - the worker threads' sphere test against a box (10 % of each of the four job threads on the console):
// r3 = 1 when the length of the point at r4 is below 2/3 of the length of the box's diagonal (r3's box: the word at
// r3 + 4 is its offset from r3; corners at +0 and +16), else 0. The original goes back and forth between the scalar
// unit (the point's length, the diagonal's components, flush mode off) and the vector unit (the diagonal's length by
// vmsum3fp128 and a Newton step of vrsqrtefp, flush mode on): four or five writes of the host's FPCR a call. Here no
// mode switch in the middle: the scalar steps through the rex::ppc *AnyMode helpers (the flush-off result in either
// mode) and the vector steps in whatever mode the host is in, which gives the original's flush-on results exactly when
// no denormal input or result can occur; where one could (a component of the diagonal below 2^-63 that is not zero, a
// squared length below 2^-124 or above 2^120, a point length below 2^-126) the call is declined before anything is
// written. The mode ends on, as in the original, with at most one switch. The stack temporary at r1 - 16 (the three
// components, then the vector over them) ends as the vector, written once; the stack pointer must be 16-aligned (the
// vector store rounds down), else declined. Scratch not reproduced (hand.txt): f9-f13, v0, v8-v13.
namespace n_82316A78 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!katamari::KOn(kSphereBox)) [[unlikely]] return false;
  const uint32_t obj = ctx.r3.u32, pt = ctx.r4.u32, sp = ctx.r1.u32;
  if (sp & 15u) [[unlikely]] return false;
  const uint32_t tmp = sp - 16u;
  if (!detail::Straight(obj + 4u, 4) || !detail::Straight(pt, 12) || !detail::Straight(tmp, 16)) [[unlikely]]
    return false;
  const uint32_t box = obj + katamari::LoadW(::banjo::hot::Raw(base, obj + 4u));
  if (!detail::Straight(box, 28)) [[unlikely]] return false;
  const uint8_t* pp = ::banjo::hot::Raw(base, pt);
  const uint8_t* pb = ::banjo::hot::Raw(base, box);
  using ::rex::ppc::SingleToDoublePure;
  // The point's length (fmuls / fmadds / fmadds / fsqrts with the flush mode off).
  const double y = ::rex::ppc::SingleToDoubleAnyMode(katamari::LoadW(pp + 4));
  const double yy = ::rex::ppc::MulSingleAnyMode(y, y);
  const double x = ::rex::ppc::SingleToDoubleAnyMode(katamari::LoadW(pp));
  const double z = SingleToDoublePure(katamari::LoadW(pp + 8));
  // renut-ultimate (2026-11-12, port 96): the rounding is REX_FMADDS (the generated code's fmadds form); the exact
  // sums still decide the declines (a denormal sum: rounding is monotonic, so REX_FMADDS's result is a normal float
  // or zero exactly where the exact sum is).
  const double s1 = std::fma(x, x, yy);
  if (s1 != 0.0 && std::fabs(s1) < 0x1p-126) [[unlikely]] return false;
  const double xy = REX_FMADDS(x, x, yy);
  const double s2 = std::fma(z, z, xy);
  if (s2 != 0.0 && std::fabs(s2) < 0x1p-126) [[unlikely]] return false;
  const double dist = REX_FSQRTS(REX_FMADDS(z, z, xy));
  // The diagonal (fsubs with the flush mode off).
  const double d0 = ::rex::ppc::SubSingleAnyMode(SingleToDoublePure(katamari::LoadW(pb + 16)),
                                                 SingleToDoublePure(katamari::LoadW(pb)));
  const double d1 = ::rex::ppc::SubSingleAnyMode(SingleToDoublePure(katamari::LoadW(pb + 20)),
                                                 SingleToDoublePure(katamari::LoadW(pb + 4)));
  const double d2 = ::rex::ppc::SubSingleAnyMode(SingleToDoublePure(katamari::LoadW(pb + 24)),
                                                 SingleToDoublePure(katamari::LoadW(pb + 8)));
  // The vector the original loads back from the stack: the three components and the fourth word as it was.
  alignas(16) uint8_t vbuf[16];
  katamari::StoreW(vbuf, katamari::FloatBits(d0));
  katamari::StoreW(vbuf + 4, katamari::FloatBits(d1));
  katamari::StoreW(vbuf + 8, katamari::FloatBits(d2));
  std::memcpy(vbuf + 12, ::banjo::hot::Raw(base, tmp + 12u), 4);
  const simde__m128 v13 = simde_mm_castsi128_ps(katamari::LoadV(vbuf));
  const simde__m128 v0 = simde_mm_dp_ps(v13, v13, 0xEF);
  if (!ctx.fpscr.flushModeIsOn()) {
    const double d[3] = {d0, d1, d2};
    for (double c : d)
      if (c != 0.0 && std::fabs(c) < 0x1p-63) [[unlikely]] return false;
    float l;
    simde_mm_store_ss(&l, v0);
    if ((l > 0.0f && l < 0x1p-124f) || l > 0x1p120f) [[unlikely]] return false;
  }
  const simde__m128 half = simde_mm_mul_ps(simde_mm_cvtepi32_ps(simde_mm_set1_epi32(1)),
                                           simde_mm_castsi128_ps(simde_mm_set1_epi32(int(0x3F000000))));
  const simde__m128 est = simde_mm_div_ps(simde_mm_set1_ps(1), simde_mm_sqrt_ps(v0));
  const simde__m128 v9 = simde_mm_mul_ps(v0, half);
  const simde__m128 v11 = simde_mm_cmpeq_ps(v0, simde_mm_castsi128_ps(simde_mm_set1_epi32(0)));
  const simde__m128 v8 = simde_mm_mul_ps(est, est);
  const simde__m128 v12 = simde_mm_xor_ps(simde_mm_sub_ps(simde_mm_mul_ps(v9, v8), half),
                                          simde_mm_castsi128_ps(simde_mm_set1_epi32(int(0x80000000))));
  const simde__m128 step = simde_mm_add_ps(simde_mm_mul_ps(est, v12), est);
  const simde__m128 len = simde_mm_mul_ps(v0, step);
  const simde__m128i out = REX_VSEL(simde_mm_castps_si128(v11), simde_mm_castps_si128(len), simde_mm_castps_si128(v0));
  alignas(16) uint8_t obuf[16];
  katamari::StoreV(obuf, out);
  const double f12 = SingleToDoublePure(katamari::LoadW(obuf));
  const double third2 = SingleToDoublePure(REX_RO_CFG_U32(0x820563DC, 0x3F2AAAABu, REX_LOAD_U32(0x820563DCu)));
  const double limit = ::rex::ppc::MulSingleAnyMode(f12, third2);
  PPCCRRegister cr6{};
  ::rex::ppc::CompareAnyMode(cr6, dist, limit);
  s.Hand(kSphereBox, 16);
  ctx.r3.u64 = cr6.lt ? 1u : 0u;
  if (!s.Note(tmp, 16)) [[unlikely]] return true;
  ::banjo::hot::Card(base, tmp, 16);
  std::memcpy(::banjo::hot::Raw(base, tmp), obuf, 16);
  katamari::Fence();  // everything above in the entry mode
  ctx.fpscr.enableFlushMode();
  return true;
}

}  // namespace n_82316A78

// sub_8275A828 - r6 three-vectors at r4 turned by the 3x3 part of the 4x4 matrix at r3 into r5 (twelve bytes each;
// four at a time, then one at a time, the same arithmetic). The original reads the nine matrix elements again for
// every vector (a store could change them); here they are read once, after checking that the output does not overlap
// the matrix (else declined), and each vector is read, turned and written in the original's order, so outputs that
// overlap the inputs give what the original gives. Arithmetic as generated, with the flush mode off as the original
// switches it before its loops (when there is a vector at all): out.x = R(fma(m0, x, R(fma(m32, z, R(m16 y))))),
// out.y the same with m20, m36, m4, out.z = R(fma(y, m24, R(fma(m8, x, R(z m40))))), R the rounding to single.
// A negative or very large count is declined (the original's unsigned tail count would run on). Scratch not
// reproduced (hand.txt): r7-r10, f9-f13.
namespace n_8275A828 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!katamari::KOn(kRotate)) [[unlikely]] return false;
  const uint32_t mtx = ctx.r3.u32, in = ctx.r4.u32, out = ctx.r5.u32;
  const int32_t n = ctx.r6.s32;
  if (n < 0 || n > 65536) [[unlikely]] return false;
  if (n == 0) return true;
  const uint32_t bytes = 12u * uint32_t(n);
  if (!detail::Straight(mtx, 44) || !detail::Straight(in, bytes) || !detail::Straight(out, bytes) ||
      katamari::Overlap(out, bytes, mtx, 44)) [[unlikely]]
    return false;
  s.Hand(kRotate, bytes);
  ctx.fpscr.disableFlushMode();
  katamari::Fence();
  const uint8_t* pm = ::banjo::hot::Raw(base, mtx);
  auto m = [&](uint32_t off) { return ::rex::ppc::SingleToDoublePure(katamari::LoadW(pm + off)); };
  const double m0 = m(0), m4 = m(4), m8 = m(8), m16 = m(16), m20 = m(20), m24 = m(24), m32 = m(32), m36 = m(36),
               m40 = m(40);
  if (!s.Note(out, bytes)) [[unlikely]] return true;
  ::banjo::hot::Card(base, out, bytes);
  const uint8_t* pi = ::banjo::hot::Raw(base, in);
  uint8_t* po = ::banjo::hot::Raw(base, out);
  using katamari::Round1;
  for (uint32_t k = 0; k < uint32_t(n); ++k, pi += 12, po += 12) {
    const double x = ::rex::ppc::SingleToDoublePure(katamari::LoadW(pi));
    const double y = ::rex::ppc::SingleToDoublePure(katamari::LoadW(pi + 4));
    const double z = ::rex::ppc::SingleToDoublePure(katamari::LoadW(pi + 8));
    // renut-ultimate (2026-11-12, port 96): the fmadds as REX_FMADDS (the generated code's form)
    const double ox = REX_FMADDS(m0, x, REX_FMADDS(m32, z, REX_FMULS(m16, y)));
    katamari::StoreW(po, katamari::FloatBits(ox));
    const double oy = REX_FMADDS(x, m4, REX_FMADDS(m36, z, REX_FMULS(m20, y)));
    katamari::StoreW(po + 4, katamari::FloatBits(oy));
    const double oz = REX_FMADDS(y, m24, REX_FMADDS(m8, x, REX_FMULS(z, m40)));
    katamari::StoreW(po + 8, katamari::FloatBits(oz));
  }
  return true;
}

}  // namespace n_8275A828

// sub_8275AA88 - r6 points at r4 transformed by the 4x4 matrix at r3 into r5, divided by w unless w is exactly 1
// (a |w| below 5e-7, 0x350637BD, is replaced by +5e-7). The original has four loops for this (pairs, a tail, a four-
// wide loop the pairs leave nothing for, and a separate path when r4 == r5); each point gets the same arithmetic,
// x = R(R(fma(m0, x, R(fma(m32, z, R(m16 y))))) + m48) and so on, w = R(R(fma(m44, z, R(fma(m12, x, R(m28 y))))) +
// m60), then 1/w as fdivs and three fmuls. The pairs loop reads both points before it writes either, so outputs that
// overlap the inputs could differ from one point at a time: declined, as are r4 == r5 (the other path) and an output
// over the matrix. Stack: the prologue's two saves (the link register's low word at r1 - 8, the zeroed local r31 at
// r1 - 16) and |w| of the last point divided at r1 - 160 (the original clears the sign through memory), as the
// original leaves them. Flush mode off, as the original switches it at once. Scratch not reproduced (hand.txt): r7-r10,
// f1-f13, lr (the epilogue's mtlr reloads the saved word).
namespace n_8275AA88 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!katamari::KOn(kTransform)) [[unlikely]] return false;
  const uint32_t mtx = ctx.r3.u32, in = ctx.r4.u32, out = ctx.r5.u32, sp = ctx.r1.u32;
  const uint32_t n = ctx.r6.u32;
  if (in == out || n > 65536u) [[unlikely]] return false;
  const uint32_t bytes = 12u * n, frame = sp - 160u;
  if (!detail::Straight(mtx, 64) || !detail::Straight(frame, 160)) [[unlikely]] return false;
  if (n && (!detail::Straight(in, bytes) || !detail::Straight(out, bytes) || katamari::Overlap(in, bytes, out, bytes) ||
            katamari::Overlap(out, bytes, mtx, 64) || katamari::Overlap(out, bytes, frame, 160))) [[unlikely]]
    return false;
  s.Hand(kTransform, bytes);
  ctx.fpscr.disableFlushMode();
  katamari::Fence();
  const uint8_t* pm = ::banjo::hot::Raw(base, mtx);
  auto m = [&](uint32_t off) { return ::rex::ppc::SingleToDoublePure(katamari::LoadW(pm + off)); };
  const double m0 = m(0), m4 = m(4), m8 = m(8), m12 = m(12), m16 = m(16), m20 = m(20), m24 = m(24), m28 = m(28),
               m32 = m(32), m36 = m(36), m40 = m(40), m44 = m(44), m48 = m(48), m52 = m(52), m56 = m(56),
               m60 = m(60);
  const double one = ::rex::ppc::SingleToDoublePure(REX_RO_U32(0x82000B38, 0x3F800000));
  const double eps = ::rex::ppc::SingleToDoublePure(REX_RO_U32(0x820050F4, 0x350637BD));
  if (!s.Note(frame + 144u, 16) || (n && !s.Note(out, bytes))) [[unlikely]] return true;
  uint8_t* pf = ::banjo::hot::Raw(base, frame);
  katamari::StoreW(pf + 152, uint32_t(ctx.lr));  // stw r12,-8(r1): the link register as the original reads it
  std::memset(pf + 144, 0, 8);                   // std r31,-16(r1): the local r31, never set before
  if (!n) return true;
  ::banjo::hot::Card(base, out, bytes);
  const uint8_t* pi = ::banjo::hot::Raw(base, in);
  uint8_t* po = ::banjo::hot::Raw(base, out);
  using katamari::Round1;
  bool temp_written = false;
  uint32_t temp_bits = 0;
  for (uint32_t k = 0; k < n; ++k, pi += 12, po += 12) {
    const double x = ::rex::ppc::SingleToDoublePure(katamari::LoadW(pi));
    const double y = ::rex::ppc::SingleToDoublePure(katamari::LoadW(pi + 4));
    const double z = ::rex::ppc::SingleToDoublePure(katamari::LoadW(pi + 8));
    // renut-ultimate (2026-11-12, port 96): the fmadds as REX_FMADDS (the generated code's form)
    const double ox = REX_FADDS(REX_FMADDS(m0, x, REX_FMADDS(m32, z, REX_FMULS(m16, y))), m48);
    const double oy = REX_FADDS(REX_FMADDS(m4, x, REX_FMADDS(m36, z, REX_FMULS(m20, y))), m52);
    const double oz = REX_FADDS(REX_FMADDS(m8, x, REX_FMADDS(m40, z, REX_FMULS(m24, y))), m56);
    double w = REX_FADDS(REX_FMADDS(m44, z, REX_FMADDS(m12, x, REX_FMULS(m28, y))), m60);
    if (w == one) {
      katamari::StoreW(po, katamari::FloatBits(ox));
      katamari::StoreW(po + 4, katamari::FloatBits(oy));
      katamari::StoreW(po + 8, katamari::FloatBits(oz));
      continue;
    }
    temp_bits = katamari::FloatBits(w) & 0x7FFFFFFFu;
    temp_written = true;
    if (::rex::ppc::SingleToDoublePure(temp_bits) < eps) w = eps;
    const double inv = REX_FDIVS(one, w);
    katamari::StoreW(po, katamari::FloatBits(REX_FMULS(ox, inv)));
    katamari::StoreW(po + 4, katamari::FloatBits(REX_FMULS(oy, inv)));
    katamari::StoreW(po + 8, katamari::FloatBits(REX_FMULS(oz, inv)));
  }
  if (temp_written) {
    if (!s.Note(frame, 4)) [[unlikely]] return true;
    katamari::StoreW(pf, temp_bits);
  }
  return true;
}

}  // namespace n_8275AA88

// sub_8276E3D8 - the integration step of r6 bodies (96 bytes each in the array whose address is the word at r3 + 16):
// the byte at r3 + 169 toggled (which of two 32-byte slots of a body is read and which is written), then for each body
// seven fmadds (the position and the rotation, slot += rate x f1 with the rates at +64 ... +88), the written rotation
// normalised (four fmuls by 1 / sqrt of the sum of squares, as fsqrts / fdivs) and f2 stored at +28 of the written
// slot. The original reads the array's address again after every store (a store could change it); here it is read
// once, after checking that the array does not overlap the object's first 170 bytes (else declined); the toggle must
// leave 0 or 1 (the two slot offsets it selects), else declined. The prologue's save of the local r31 (zero) at r1 - 8
// is written as the original writes it. Flush mode off before the loop as in the original (when there is a body).
// Scratch not reproduced (hand.txt): r4-r10, f9-f13.
namespace n_8276E3D8 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!katamari::KOn(kIntegrate)) [[unlikely]] return false;
  const uint32_t obj = ctx.r3.u32, sp = ctx.r1.u32;
  const int32_t n = ctx.r4.s32;
  if (n > 65536) [[unlikely]] return false;
  if (!detail::Straight(obj, 170) || !detail::Straight(sp - 8u, 8)) [[unlikely]] return false;
  const uint8_t* po = ::banjo::hot::Raw(base, obj);
  const uint8_t toggled = uint8_t(po[169] ^ 1u);
  if (toggled > 1u) [[unlikely]] return false;
  const uint32_t arr = katamari::LoadW(po + 16);
  const uint32_t bytes = n > 0 ? 96u * uint32_t(n) : 0u;
  if (n > 0 && (!detail::Straight(arr, bytes) || katamari::Overlap(arr, bytes, obj, 170) ||
                katamari::Overlap(arr, bytes, sp - 8u, 8))) [[unlikely]]
    return false;
  // The two slot offsets (the original's two paths on the low byte of r7 give the same pair, swapped).
  const bool by_toggle = (ctx.r7.u32 & 0xFFu) != 0;
  const uint32_t write_slot = (by_toggle ? toggled : uint32_t(toggled == 0)) << 5;
  const uint32_t read_slot = (by_toggle ? uint32_t(toggled == 0) : toggled) << 5;
  s.Hand(kIntegrate, bytes);
  if (!s.Note(sp - 8u, 8) || !s.Note(obj + 169u, 1) || (n > 0 && !s.Note(arr, bytes))) [[unlikely]] return true;
  std::memset(::banjo::hot::Raw(base, sp - 8u), 0, 8);  // std r31,-8(r1): the local r31, never set before
  ::banjo::hot::Card(base, obj + 169u, 1);
  ::banjo::hot::Raw(base, obj)[169] = toggled;
  if (n <= 0) return true;
  ::banjo::hot::Card(base, arr, bytes);
  ctx.fpscr.disableFlushMode();
  katamari::Fence();
  const double one = double(std::bit_cast<float>(uint32_t(REX_RO_U32(0x82000B38, 0x3F800000))));
  const double dt = ctx.f1.f64;
  const double f2 = ctx.f2.f64;
  uint8_t* body = ::banjo::hot::Raw(base, arr);
  auto F = [](const uint8_t* p) { return double(std::bit_cast<float>(katamari::LoadW(p))); };
  using katamari::Round1;
  for (int32_t k = 0; k < n; ++k, body += 96) {
    const uint8_t* rd = body + read_slot;
    uint8_t* wr = body + write_slot;
    // Positions (three) and rotation (four): slot + rate x dt, in the original's order.
    for (uint32_t c = 0; c < 7; ++c) {
      const double v = REX_FMADDS(F(body + 64 + 4 * c), dt, F(rd + 4 * c));  // port 96: the generated form
      katamari::StoreW(wr + 4 * c, katamari::FloatBits(v));
    }
    const double q1 = F(wr + 4);
    double sum = REX_FMULS(q1, q1);
    const double q0 = F(wr), q2 = F(wr + 8), q3 = F(wr + 12);
    sum = REX_FMADDS(q0, q0, sum);  // renut-ultimate (2026-11-12, port 96): the fmadds as REX_FMADDS
    sum = REX_FMADDS(q2, q2, sum);
    sum = REX_FMADDS(q3, q3, sum);
    const double inv = REX_FDIVS(one, REX_FSQRTS(sum));
    katamari::StoreW(wr, katamari::FloatBits(REX_FMULS(q0, inv)));
    katamari::StoreW(wr + 4, katamari::FloatBits(REX_FMULS(q1, inv)));
    katamari::StoreW(wr + 8, katamari::FloatBits(REX_FMULS(q2, inv)));
    katamari::StoreW(wr + 12, katamari::FloatBits(REX_FMULS(q3, inv)));
    katamari::StoreW(wr + 28, katamari::FloatBits(f2));
  }
  return true;
}

}  // namespace n_8276E3D8

// sub_824E97F0 - the game's sine: f1 = sin(f1). The angle reduced by a multiple of 2 pi (the sign of the angle
// copied onto pi by rlwimi, the integer part of (angle + pi) / 2 pi by fctiwz through the stack, fnmsubs), then the
// odd powers up to the 23rd in three vectors and three vmsum4fp128 with the coefficient vectors at 0x82000AA0 ...
// 0x82000AC0, added as the original adds them. The original's flush-mode switches are kept (the reduction with the
// mode off, the polynomial with it on: its smallest terms are denormals for ordinary small angles, where the mode
// decides the result); what is gone is the traffic: the stack temporaries are written once, as they end (three
// vectors at r1 - 48, r1 - 32, r1 - 16; the stack pointer must be 16-aligned, else declined), and nothing goes
// through the context. Scratch not reproduced (hand.txt): r9, r10, f12, f13, v0, v9-v13.
namespace n_824E97F0 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!katamari::KOn(kSine)) [[unlikely]] return false;
  const uint32_t sp = ctx.r1.u32;
  if ((sp & 15u) || !detail::Straight(sp - 48u, 48)) [[unlikely]] return false;
  s.Hand(kSine, 48);
  // stfs f1,-48(r1); the sign of the stored single onto pi (0x40490FDB) by rlwimi.
  const uint32_t angle_bits = std::bit_cast<uint32_t>(::rex::ppc::DoubleToSingleAnyMode(ctx.f1.f64));
  const uint32_t pi_bits = (angle_bits & 0x80000000u) | 0x40490FDBu;
  const double two_pi = ::rex::ppc::SingleToDoubleAnyMode(REX_RO_U32(0x820050B8, 0x40C90FDB));
  ctx.fpscr.disableFlushMode();
  katamari::Fence();
  const double angle = ctx.f1.f64;
  const double signed_pi = double(std::bit_cast<float>(pi_bits));
  const double shifted = double(float(signed_pi + angle));
  const double turns = REX_FMULS(shifted, double(std::bit_cast<float>(uint32_t(REX_RO_U32(0x82005148, 0x3E22F983)))));
  const double whole = double(float(double(int64_t(int32_t(::rex::ppc::fctiwz(turns))))));
  const double r = (-REX_FMADDS(whole, two_pi, -angle));  // fnmsubs (port 96: the generated form)
  const double r2 = REX_FMULS(r, r);
  const double r3 = REX_FMULS(r2, r);
  // The three stfs with the mode still off (a denormal single would be flushed by the conversion with it on).
  uint32_t w1 = katamari::FloatBits(r), w2 = katamari::FloatBits(r2), w3 = katamari::FloatBits(r3);
  katamari::PinW(w1);
  katamari::PinW(w2);
  katamari::PinW(w3);
  alignas(16) uint8_t pw[16];
  katamari::StoreW(pw, 0x3F800000u);  // QuietSingleBits(1.0f)
  katamari::StoreW(pw + 4, w1);
  katamari::StoreW(pw + 8, w2);
  katamari::StoreW(pw + 12, w3);
  const simde__m128 c0 = simde_mm_castsi128_ps(REX_RO_V128(0x82000AA0, 0x3F800000BE2AAAABull, 0x3C088889B9500D01ull));
  const simde__m128 c1 = simde_mm_castsi128_ps(REX_RO_V128(0x82000AB0, 0x3638EF1DB2D7322Bull, 0x2F309231AB573F9Full));
  const simde__m128 c2 = simde_mm_castsi128_ps(REX_RO_V128(0x82000AC0, 0x274A963CA317A4DAull, 0x1EB8DC789A3B0DA1ull));
  simde__m128 v0 = simde_mm_castsi128_ps(katamari::LoadV(pw));
  ctx.fpscr.enableFlushModeUnconditional();
  katamari::Pin(v0);  // the vector arithmetic below after the switch
  simde__m128 v13 = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(v0), 0xAA));
  v0 = simde_mm_mul_ps(v0, v0);
  v0 = simde_mm_mul_ps(v0, v13);
  const simde__m128 v9 = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(v0), 0x0));
  const simde__m128 v10 = simde_mm_dp_ps(v0, c0, 0xFF);
  v13 = simde_mm_mul_ps(v9, v13);
  v0 = simde_mm_mul_ps(v0, v13);
  v13 = simde_mm_mul_ps(v0, v13);
  v0 = simde_mm_dp_ps(v0, c1, 0xFF);
  v13 = simde_mm_dp_ps(v13, c2, 0xFF);
  alignas(16) uint8_t out[48];
  katamari::StoreV(out, simde_mm_castps_si128(v13));
  katamari::StoreV(out + 16, simde_mm_castps_si128(v0));
  katamari::StoreV(out + 32, simde_mm_castps_si128(v10));
  const double a = ::rex::ppc::SingleToDoublePure(katamari::LoadW(out + 16));
  const double b = ::rex::ppc::SingleToDoublePure(katamari::LoadW(out));
  const double c = ::rex::ppc::SingleToDoublePure(katamari::LoadW(out + 32));
  ctx.f1.f64 = ::rex::ppc::AddSingleAnyMode(::rex::ppc::AddSingleAnyMode(b, a), c);
  if (!s.Note(sp - 48u, 48)) [[unlikely]] return true;
  ::banjo::hot::Card(base, sp - 48u, 48);
  std::memcpy(::banjo::hot::Raw(base, sp - 48u), out, 48);
  return true;
}

}  // namespace n_824E97F0

}  // namespace banjo::hand

// katamari-nx (2026-11-01, rc10): the transform chain's check key (banjo_hot_guest.cpp).
#include <bit>
#include <string>
#include <type_traits>
#include <rex/cvar.h>
#include "me/me_verify.h"  // the "[verify]" line's counts
REXCVAR_DECLARE(bool, katamari_hand_transform_chain_verify);
REXCVAR_DECLARE(bool, banjo_cpu_verify);  // banjo_enhancements.cpp: every CPU enhancement checks every use

namespace banjo::hand {

// renut-ultimate (2026-12-13, game-code idea 188; tools/hand_live_out.py): the registers anything reads after a native's
// guest function returns, proven over the whole program (tools/reg_liveness.py; what the machine copies go by). In the form
// that runs (Fast) a native leaves those only, so the work for the others goes away with them; the forms the guard and
// the checks compare leave everything, as does RENUT_HAND_ALL_REGISTERS (CMake RENUT_HAND_LIVE_ONLY=OFF).
template <uint32_t F>
struct HandLive {
  static constexpr uint32_t r = 0xFFFFFFFFu, f = 0xFFFFFFFFu, v = 0xFFFFFFFFu;
};
}  // namespace banjo::hand
#if !defined(RENUT_HAND_ALL_REGISTERS) && __has_include("hand_live_out.h")
#include "hand_live_out.h"  // app/generated
#endif
namespace banjo::hand {
// A build with the guard's forms (the PC) compares the form that runs too, byte for byte, so there a native that a copy can
// hold leaves everything (kGuarded); the transform chain, which no guard can compare, has its own check of its lean form.
#if !defined(BANJO_HOT_GUARD_FORMS) || BANJO_HOT_GUARD_FORMS
inline constexpr bool kGuarded = true;
#else
inline constexpr bool kGuarded = false;
#endif
template <uint32_t F, bool All>
inline constexpr uint32_t kLeaveV = All ? 0xFFFFFFFFu : HandLive<F>::v;
#if defined(RENUT_HAND_ALL_REGISTERS)
inline constexpr bool kLeaveFrames = true;
#else
inline constexpr bool kLeaveFrames = false;  // a native's dead stack frame (below the caller's r1) in the form that runs
#endif

// ---------------------------------------------------------------------------------------------------------------------
// katamari-nx (2026-11-01, the user's request after the rc9 console run: "optimise these two sub_82277E70 and
// sub_822683D0 by hand"). docs/katamari-notes.md, "rc10".

// sub_82277E70 - an object's world transform (25 % of the main thread in the rc9 run's slowest stage, the M71_KDXSE
// one, where the main thread set the frame rate). After two real calls (sub_822889D8, sub_82275268: both make
// indirect calls, so the guard cannot repeat this function and has never compared it) it builds up to two 4x4
// matrices from up to five others, through the natives above: a copy of a constant matrix, three or four in-place
// multiplies, a 3x3 rotation of one or two vectors, two "translate then multiply" calls (sub_8223A970: copy, translation
// matrix, multiply) and four copies. Each of those natives loads its matrices from guest memory (byte-swapped), writes
// the result back (byte-swapped, cards marked), and the multiply writes all fourteen vector registers it used to the
// context: on the A57 the next native's loads of what the last one just stored stall (store forwarding fails from
// word stores to a 16-byte load), and the context stores fill the store buffer. Here the same operations run on
// registers: every matrix is loaded once, each product is the multiply native's own sixteen dot products in its own
// order (MatMulRegs below, the same statements as katamari::MatMul), the vector rotation and the adds are the rotation
// native's and the generated code's formulas, each in the flush mode the original runs it in (the products with the
// mode on, the rotation and the adds with it off), and every location the original writes ends with the bytes the
// original leaves there: the matrices, the vectors, the stack temporaries (also the copies' and the translate calls'
// frames: zeros for the saved non-volatile registers, the link register, the back chains) and the cards. Registers:
// what the copy of the original writes back (r1, f11-f13) and what its natives leave in the context (r3-r6, r8-r10,
// v0-v13 of the last multiply), with the flush mode the last multiply sets.
//
// Not covered (the reference path below runs instead: the existing natives in the original's order, each falling
// back to its generated original as in the copy): a matrix or vector the original copies through lfs / stfs that holds
// a signalling NaN (those pairs quiet it), an object or stack range that is not plain memory, inputs from the other
// objects (the parent at +1788, the one at +1728) that overlap what is written, and any of the four natives switched
// off. Before the two real calls only the stack range is tested (nothing has run then: declining runs the copy).
//
// The check (no guard can compare this function): katamari_hand_transform_chain_verify (on in configs/
// renut_verify.toml) runs both the register path and the reference path on every call from the same state after the
// two real calls and compares every byte either writes and every register; without it, the first 2000 calls of the
// run and then one in 256. A difference logs "[hot] DIFFERENCE sub_82277E70", keeps the reference path's result and
// switches the register path off for the rest of the run.
namespace n_82277E70 {

REX_EXTERN(sub_822889D8);
REX_EXTERN(sub_82275268);
REX_EXTERN(sub_82759C98);
REX_EXTERN(sub_827598C0);
REX_EXTERN(sub_82759D20);
REX_EXTERN(sub_8275A828);

using V = simde__m128i;
struct M4 {
  V r[4];
};

constexpr uint32_t kIdentityVa = 0x82AEC618u;  // the constant the original copies first (lis r11,-32081; addi -14824)
constexpr uint32_t kOneVa = 0x82000B38u;       // the translation native's constants (n_82759D20)
constexpr uint32_t kZeroVa = 0x82000B34u;      // and the zero the original stores at 208..216 (REX_RO_CFG of 2868)

[[gnu::always_inline]] inline uint32_t L32(uint8_t* base, uint32_t va) { return katamari::LoadW(::banjo::hot::Raw(base, va)); }
[[gnu::always_inline]] inline uint32_t L8(uint8_t* base, uint32_t va) { return *::banjo::hot::Raw(base, va); }
[[gnu::always_inline]] inline M4 LoadM(uint8_t* base, uint32_t va) {
  const uint8_t* p = ::banjo::hot::Raw(base, va);
  return {{katamari::LoadV(p), katamari::LoadV(p + 16), katamari::LoadV(p + 32), katamari::LoadV(p + 48)}};
}
[[gnu::always_inline]] inline void StoreM(uint8_t* base, uint32_t va, const M4& m) {
  uint8_t* p = ::banjo::hot::Raw(base, va);
  for (int k = 0; k < 4; ++k) katamari::StoreV(p + 16 * k, m.r[k]);
}
// Word k (the guest's order) of row r: lane 3 - k of the register layout.
[[gnu::always_inline]] inline uint32_t Word(const M4& m, int r, int k) {
  alignas(16) uint32_t t[4];
  simde_mm_store_si128(reinterpret_cast<V*>(t), m.r[r]);
  return t[3 - k];
}
[[gnu::always_inline]] inline V Row(uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3) {
  return simde_mm_set_epi32(int32_t(w0), int32_t(w1), int32_t(w2), int32_t(w3));
}
[[gnu::always_inline]] inline bool Snan(const M4& m) {
#if !defined(RENUT_HAND_SNAN_WORDS)  // game-code idea 148
  V any4 = katamari::SnanLanes(m.r[0]);
  for (int r = 1; r < 4; ++r) any4 = simde_mm_or_si128(any4, katamari::SnanLanes(m.r[r]));
  return katamari::AnyLane(any4);
#endif
  uint32_t any = 0;
  for (int r = 0; r < 4; ++r)
    for (int k = 0; k < 4; ++k) any |= uint32_t(katamari::Snan(Word(m, r, k)));
  return any != 0;
}

// katamari::MatMul's statements on registers: out = a x b (a the first operand: the rows at r3 for sub_827598C0),
// with the fourteen vector registers it leaves when regs is given. The flush mode must be on.
[[gnu::always_inline]] inline M4 MatMulRegs(const M4& a, const M4& b, V* regs) {
#if !defined(RENUT_HAND_MATRIX_DOTS)
  // game-code idea 147: the rows without the transposition; the columns and the dot products only for the registers.
  M4 o;
  for (int k = 0; k < 4; ++k) o.r[k] = katamari::MatRow(b.r[k], a.r[0], a.r[1], a.r[2], a.r[3]);
  if (regs) {
    const V t8 = simde_mm_unpackhi_epi32(a.r[2], a.r[0]), t6 = simde_mm_unpacklo_epi32(a.r[2], a.r[0]);
    const V t7 = simde_mm_unpackhi_epi32(a.r[3], a.r[1]), t5 = simde_mm_unpacklo_epi32(a.r[3], a.r[1]);
    const V c10 = simde_mm_unpackhi_epi32(t7, t8), c9 = simde_mm_unpackhi_epi32(t5, t6);
    const V c8 = simde_mm_unpacklo_epi32(t7, t8), c7 = simde_mm_unpacklo_epi32(t5, t6);
    regs[0] = o.r[0];
    regs[1] = katamari::Dp(b.r[0], c8);
    regs[2] = katamari::Dp(b.r[1], c9);
    regs[3] = katamari::Dp(b.r[0], c9);
    regs[4] = katamari::Dp(b.r[2], c10);
    regs[5] = katamari::DpPair(b.r[2], c7, c8);
    regs[6] = katamari::DpPair(b.r[1], c9, c10);
    regs[7] = katamari::Dp(b.r[3], c7);
    regs[8] = katamari::Dp(b.r[3], c8);
    regs[9] = katamari::Dp(b.r[3], c9);
    regs[10] = katamari::DpPair(b.r[3], c7, c8);
    regs[11] = o.r[3];
    regs[12] = o.r[2];
    regs[13] = o.r[1];
  }
  return o;
#else
  using katamari::Dp;
  V v12 = a.r[0], v11 = a.r[1], v10 = a.r[2], v9 = a.r[3];
  V v0 = b.r[0], v13 = b.r[1];
  V v8 = simde_mm_unpackhi_epi32(v10, v12);
  V v6 = simde_mm_unpacklo_epi32(v10, v12);
  V v7 = simde_mm_unpackhi_epi32(v9, v11);
  V v5 = simde_mm_unpacklo_epi32(v9, v11);
  v12 = b.r[2];
  v11 = b.r[3];
  v10 = simde_mm_unpackhi_epi32(v7, v8);
  v9 = simde_mm_unpackhi_epi32(v5, v6);
  v8 = simde_mm_unpacklo_epi32(v7, v8);
  v7 = simde_mm_unpacklo_epi32(v5, v6);
  v6 = Dp(v0, v10);
  V v3 = Dp(v0, v9);
  V v1 = Dp(v0, v8);
  v0 = Dp(v0, v7);
  v5 = Dp(v13, v10);
  V v2 = Dp(v13, v9);
  const V v31 = Dp(v13, v8);
  v13 = Dp(v13, v7);
  V v4 = Dp(v12, v10);
  const V v30 = Dp(v12, v7);
  const V v29 = Dp(v12, v8);
  v12 = Dp(v12, v9);
  v7 = Dp(v11, v7);
  v8 = Dp(v11, v8);
  v9 = Dp(v11, v9);
  v11 = Dp(v11, v10);
  v10 = simde_mm_unpackhi_epi32(v3, v6);
  v0 = simde_mm_unpackhi_epi32(v0, v1);
  v6 = simde_mm_unpackhi_epi32(v2, v5);
  v0 = simde_mm_unpackhi_epi32(v0, v10);
  v13 = simde_mm_unpackhi_epi32(v13, v31);
  v5 = simde_mm_unpackhi_epi32(v30, v29);
  v12 = simde_mm_unpackhi_epi32(v12, v4);
  v13 = simde_mm_unpackhi_epi32(v13, v6);
  v10 = simde_mm_unpackhi_epi32(v7, v8);
  v12 = simde_mm_unpackhi_epi32(v5, v12);
  v11 = simde_mm_unpackhi_epi32(v9, v11);
  v11 = simde_mm_unpackhi_epi32(v10, v11);
  if (regs) {
    regs[0] = v0;
    regs[1] = v1;
    regs[2] = v2;
    regs[3] = v3;
    regs[4] = v4;
    regs[5] = v5;
    regs[6] = v6;
    regs[7] = v7;
    regs[8] = v8;
    regs[9] = v9;
    regs[10] = v10;
    regs[11] = v11;
    regs[12] = v12;
    regs[13] = v13;
  }
  return {{v0, v13, v12, v11}};
#endif
}

// n_82759D20's matrix: the identity with the last row (x, y, z, 1), the words as they are.
[[gnu::always_inline]] inline M4 Translation(uint32_t one, uint32_t zero, const uint32_t v[3]) {
  return {{Row(one, zero, zero, zero), Row(zero, one, zero, zero), Row(zero, zero, one, zero), Row(v[0], v[1], v[2], one)}};
}

// n_8275A828 for one vector (its formulas; the flush mode must be off): the 3x3 part of m turns (x, y, z).
[[gnu::always_inline]] inline void Rotate(const M4& m, const uint32_t in[3], uint32_t out[3]) {
  using ::rex::ppc::SingleToDoublePure;
  using katamari::Round1;
  double m0 = SingleToDoublePure(Word(m, 0, 0)), m4 = SingleToDoublePure(Word(m, 0, 1)),
         m8 = SingleToDoublePure(Word(m, 0, 2)), m16 = SingleToDoublePure(Word(m, 1, 0)),
         m20 = SingleToDoublePure(Word(m, 1, 1)), m24 = SingleToDoublePure(Word(m, 1, 2)),
         m32 = SingleToDoublePure(Word(m, 2, 0)), m36 = SingleToDoublePure(Word(m, 2, 1)),
         m40 = SingleToDoublePure(Word(m, 2, 2));
  double x = SingleToDoublePure(in[0]), y = SingleToDoublePure(in[1]), z = SingleToDoublePure(in[2]);
  katamari::Pin(m0); katamari::Pin(m4); katamari::Pin(m8); katamari::Pin(m16); katamari::Pin(m20);
  katamari::Pin(m24); katamari::Pin(m32); katamari::Pin(m36); katamari::Pin(m40);
  katamari::Pin(x); katamari::Pin(y); katamari::Pin(z);
  // renut-ultimate (2026-11-12, port 96): the fmadds as REX_FMADDS (the generated code's form)
  double ox = REX_FMADDS(m0, x, REX_FMADDS(m32, z, REX_FMULS(m16, y)));
  double oy = REX_FMADDS(x, m4, REX_FMADDS(m36, z, REX_FMULS(m20, y)));
  double oz = REX_FMADDS(y, m24, REX_FMADDS(m8, x, REX_FMULS(z, m40)));
  katamari::Pin(ox); katamari::Pin(oy); katamari::Pin(oz);
  out[0] = katamari::FloatBits(ox);
  out[1] = katamari::FloatBits(oy);
  out[2] = katamari::FloatBits(oz);
}

// The flush-mode switches, with every value the following arithmetic reads tied to the point after the switch.
template <class... T>
[[gnu::always_inline]] inline void ModeOn(PPCContext& ctx, T&... xs) {
  ctx.fpscr.enableFlushMode();
  katamari::Fence();
  (katamari::Pin(xs), ...);
}
template <class... T>
[[gnu::always_inline]] inline void ModeOff(PPCContext& ctx, T&... xs) {
  ctx.fpscr.disableFlushMode();
  katamari::Fence();
  (katamari::Pin(xs), ...);
}
[[gnu::always_inline]] inline void PinM(M4& m) {
  for (auto& r : m.r) katamari::Pin(r);
}

// The stack and the call state after the two real calls, which both paths start from.
struct Entry {
  PPCRegister r31;     // the object (r3 on entry)
  PPCRegister r1;      // the frame (r1 - 304), as the calls left ctx.r1
  PPCRegister f11, f12, f13;
  uint64_t lr;
};

// sub_8223A970's frame writes (its copy with the store-elide options off, as both builds compile it): the link
// register's low word at r1 - 8, its two non-volatile saves (zero: they are locals of the generated function), the
// back chain at r1 - 176; then lr = that word again.
[[gnu::always_inline]] inline void TranslateFrame(PPCContext& ctx, uint8_t* base, uint32_t r1) {
  const uint32_t lr = uint32_t(ctx.lr);
  katamari::StoreW(::banjo::hot::Raw(base, r1 - 8), lr);
  std::memset(::banjo::hot::Raw(base, r1 - 24), 0, 16);
  katamari::StoreW(::banjo::hot::Raw(base, r1 - 176), r1);
  ctx.lr = uint64_t(lr);
}

// THE REFERENCE PATH: the copy's statements after the two real calls (app/generated/hot/n_82277E70.h), with the
// natives it calls and, where one declines, the generated original through its hook.
inline void Reference(PPCContext& ctx, uint8_t* base, const Entry& e) {
  ::banjo::hot::Fast s;
  const PPCRegister r31 = e.r31;
  PPCRegister l_r1 = e.r1, l_r3, l_r4, l_r5, l_r6;
  PPCRegister l_f11 = e.f11, l_f12 = e.f12, l_f13 = e.f13;
  l_r5 = ctx.r5;
  l_r6 = ctx.r6;
  PPCRegister r26{}, r27{}, r28{}, r29{}, r30{}, r11{};
  double f0, f29, f30, f31;
  auto copy = [&](PPCRegister d, PPCRegister src) {
    ctx.r3 = d;
    ctx.r4 = src;
    if (!::banjo::hand::n_82759C98::Native(ctx, base, s)) sub_82759C98(ctx, base);
  };
  auto mul = [&](PPCRegister d, PPCRegister b) {
    ctx.r3 = d;
    ctx.r4 = b;
    if (!::banjo::hand::n_827598C0::Native(ctx, base, s)) sub_827598C0(ctx, base);
  };
  auto rotate = [&](PPCRegister m, PPCRegister v) {
    ctx.r3 = m;
    ctx.r4 = v;
    ctx.r5 = v;
    ctx.r6.s64 = 1;
    if (!::banjo::hand::n_8275A828::Native(ctx, base, s)) sub_8275A828(ctx, base);
    l_f11 = ctx.f11;
    l_f12 = ctx.f12;
    l_f13 = ctx.f13;
  };
  auto translate = [&](PPCRegister m, PPCRegister v) {  // sub_8223A970, its copy inlined
    const uint32_t f = l_r1.u32 - 176;
    TranslateFrame(ctx, base, l_r1.u32);
    PPCRegister tmp;
    PPCRegister fr = l_r1;  // l_r1.u32 = ea, then l_r1.s64 + 80: the copy's own arithmetic
    fr.u32 = f;
    tmp.s64 = fr.s64 + 80;
    copy(tmp, m);
    ctx.r3 = m;
    ctx.r4 = v;
    if (!::banjo::hand::n_82759D20::Native(ctx, base, s)) sub_82759D20(ctx, base);
    mul(m, tmp);
    l_f13 = ctx.f13;
  };
  auto ld32 = [&](uint32_t va) { return L32(base, va); };
  auto st32 = [&](uint32_t va, uint32_t w) { katamari::StoreW(::banjo::hot::Raw(base, va), w); };
  auto stc = [&](uint32_t va, uint32_t w) {  // BANJO_HOT_STORE_D_U32_C
    st32(va, w);
    ::banjo::hot::Card(base, va, 4);
  };
  auto fbits = [](double d) {
    const float f = float(d);
    return std::bit_cast<uint32_t>(f);
  };
  auto ldf = [&](uint32_t va) { return double(std::bit_cast<float>(ld32(va))); };  // double(REX_LOAD_D_F32)

  r11.s64 = -2102460416;
  r30.s64 = r31.s64 + 320;
  l_r4.s64 = r11.s64 + -14824;
  copy(r30, l_r4);
  r11.u64 = ld32(r31.u32 + 1728);
  const bool x = r11.u32 != 0 && L8(base, r31.u32 + 1678) != 0;
  if (x) {
    st32(l_r1.u32 + 96, ::rex::ppc::QuietSingleBits(ld32(r31.u32 + 1660)));
    l_r3.s64 = l_r1.s64 + 160;
    st32(l_r1.u32 + 100, ::rex::ppc::QuietSingleBits(ld32(r31.u32 + 1664)));
    st32(l_r1.u32 + 104, ::rex::ppc::QuietSingleBits(ld32(r31.u32 + 1668)));
    l_r4.s64 = r11.s64 + 1596;
    copy(l_r3, l_r4);
    ctx.fpscr.disableFlushMode();
    katamari::Fence();
    f31 = ldf(l_r1.u32 + 208);
    f30 = ldf(l_r1.u32 + 212);
    f29 = ldf(l_r1.u32 + 216);
    const uint32_t zero = ::rex::ppc::QuietSingleBits(ld32(kZeroVa));
    st32(l_r1.u32 + 208, zero);
    st32(l_r1.u32 + 212, zero);
    st32(l_r1.u32 + 216, zero);
    l_r4.s64 = l_r1.s64 + 160;
    ctx.r10.u64 = 1;  // l_r10 = r29 & 0xFF, passed to the first multiply (which writes 32 over it)
    mul(r30, l_r4);
    r27.s64 = r31.s64 + 256;
    mul(r30, r27);
    r26.s64 = r31.s64 + 192;
    mul(r30, r26);
    PPCRegister s96;
    s96.s64 = l_r1.s64 + 96;
    PPCRegister s160;
    s160.s64 = l_r1.s64 + 160;
    rotate(s160, s96);
    l_r5 = s96;
    l_r6.s64 = 1;
    r28.u64 = ld32(r31.u32 + 1788);
    ctx.fpscr.disableFlushMode();
    katamari::Fence();
    f0 = ldf(l_r1.u32 + 96);
    l_f13.f64 = ldf(l_r1.u32 + 100);
    l_f12.f64 = ldf(l_r1.u32 + 104);
    f0 = double(float(f31 + f0));
    l_f13.f64 = double(float(f30 + l_f13.f64));
    l_f12.f64 = double(float(f29 + l_f12.f64));
    if (r28.u32 != 0) {
      stc(r31.u32 + 1504, fbits(f0));
      st32(l_r1.u32 + 80, fbits(f0));
      st32(l_r1.u32 + 84, fbits(l_f13.f64));
      stc(r31.u32 + 1508, fbits(l_f13.f64));
      stc(r31.u32 + 1512, fbits(l_f12.f64));
      st32(l_r1.u32 + 88, fbits(l_f12.f64));
      st32(l_r1.u32 + 128, ::rex::ppc::QuietSingleBits(ld32(r28.u32 + 100)));
      st32(l_r1.u32 + 132, ::rex::ppc::QuietSingleBits(ld32(r28.u32 + 104)));
      st32(l_r1.u32 + 136, ::rex::ppc::QuietSingleBits(ld32(r28.u32 + 108)));
      if (L8(base, r28.u32 + 150) != 1) {
        PPCRegister s128;
        s128.s64 = l_r1.s64 + 128;
        ctx.f12 = l_f12;
        ctx.f13 = l_f13;
        rotate(r30, s128);
        l_r5 = s128;
      }
      ctx.fpscr.disableFlushMode();
      katamari::Fence();
      for (uint32_t k = 0; k < 3; ++k) {
        l_f13.f64 = ldf(l_r1.u32 + 80 + 4 * k);
        f0 = ldf(l_r1.u32 + 128 + 4 * k);
        f0 = REX_FADDS(f0, l_f13.f64);
        st32(l_r1.u32 + 80 + 4 * k, fbits(f0));
      }
      mul(r30, r28);
      PPCRegister s80;
      s80.s64 = l_r1.s64 + 80;
      ctx.f13 = l_f13;
      translate(r30, s80);
      r29.s64 = r31.s64 + 1596;
      copy(r29, s160);
      mul(r29, r27);
      mul(r29, r26);
      mul(r29, r28);
      translate(r29, s80);
    } else {
      r28.s64 = r31.s64 + 1504;
      stc(r28.u32 + 0, fbits(f0));
      stc(r28.u32 + 4, fbits(l_f13.f64));
      stc(r28.u32 + 8, fbits(l_f12.f64));
      ctx.f13 = l_f13;
      translate(r30, r28);
      r29.s64 = r31.s64 + 1596;
      copy(r29, s160);
      mul(r29, r27);
      mul(r29, r26);
      const uint32_t w60 = ld32(r29.u32 + 60);
      const uint32_t w0 = ld32(r28.u32), w1 = ld32(r28.u32 + 4), w2 = ld32(r28.u32 + 8);
      l_f13.f64 = ::rex::ppc::SingleToDoublePure(w0);
      l_f12.f64 = ::rex::ppc::SingleToDoublePure(w1);
      l_f11.f64 = ::rex::ppc::SingleToDoublePure(w2);
      stc(r29.u32 + 48, ::rex::ppc::QuietSingleBits(w0));
      stc(r29.u32 + 52, ::rex::ppc::QuietSingleBits(w1));
      stc(r29.u32 + 56, ::rex::ppc::QuietSingleBits(w2));
      stc(r29.u32 + 60, ::rex::ppc::QuietSingleBits(w60));
    }
  } else {
    r26.s64 = r31.s64 + 256;
    ctx.r10.u64 = 0;  // l_r10 = r29 & 0xFF = 0, passed to the first multiply (which writes 32 over it)
    mul(r30, r26);
    r29.u64 = ld32(r31.u32 + 1788);
    if (r29.u32 != 0) {
      r27.s64 = r31.s64 + 192;
      mul(r30, r27);
      for (uint32_t k = 0; k < 3; ++k) {
        st32(l_r1.u32 + 112 + 4 * k, ::rex::ppc::QuietSingleBits(ld32(r31.u32 + 1504 + 4 * k)));
      }
      for (uint32_t k = 0; k < 3; ++k) {
        st32(l_r1.u32 + 144 + 4 * k, ::rex::ppc::QuietSingleBits(ld32(r29.u32 + 100 + 4 * k)));
      }
      if (L8(base, r29.u32 + 150) != 1) {
        PPCRegister s144;
        s144.s64 = l_r1.s64 + 144;
        rotate(r30, s144);
      }
      ctx.fpscr.disableFlushMode();
      katamari::Fence();
      for (uint32_t k = 0; k < 3; ++k) {
        l_f13.f64 = ldf(l_r1.u32 + 112 + 4 * k);
        f0 = ldf(l_r1.u32 + 144 + 4 * k);
        f0 = REX_FADDS(f0, l_f13.f64);
        st32(l_r1.u32 + 112 + 4 * k, fbits(f0));
      }
      mul(r30, r29);
      PPCRegister s112;
      s112.s64 = l_r1.s64 + 112;
      ctx.f13 = l_f13;
      translate(r30, s112);
      r28.s64 = r31.s64 + 1596;
      copy(r28, r26);
      mul(r28, r27);
      mul(r28, r29);
      translate(r28, s112);
    } else {
      r28.s64 = r31.s64 + 192;
      mul(r30, r28);
      r27.s64 = r31.s64 + 1504;
      translate(r30, r27);
      r29.s64 = r31.s64 + 1596;
      copy(r29, r26);
      mul(r29, r28);
      translate(r29, r27);
    }
  }
  PPCRegister o64;
  o64.s64 = r31.s64 + 64;
  copy(r31, r30);
  copy(o64, r30);
  l_r1.s64 = l_r1.s64 + 304;
  ctx.f11 = l_f11;
  ctx.f12 = l_f12;
  ctx.f13 = l_f13;
  ctx.r1 = l_r1;
}

// THE REGISTER PATH. false = not covered and nothing written (the reference path runs instead). The four paths are
// the copy's: x = the object at +1728 is set and byte 1678 is not 0 (paths 1 and 2), b = the parent at +1788 (paths 1
// and 3 have one).
// All: every register and every byte of the original's stack frame, for the check; else (game-code idea 188) the live
// registers and what lies outside the frame, which is gone when the function returns.
template <bool All>
inline bool Registers(PPCContext& ctx, uint8_t* base, const Entry& e) {
  constexpr uint32_t kV = kLeaveV<0x82277E70u, All>;
  constexpr bool kFrame = All || kLeaveFrames;
  using katamari::KOn;
  using katamari::Overlap;
  using katamari::Pin;
  using katamari::PinW;
  using ::rex::ppc::QuietSingleBits;
  using ::rex::ppc::SingleToDoublePure;
  if (!KOn(kMatCopy) || !KOn(kMatMul) || !KOn(kMatTranslation) || !KOn(kRotate)) return false;
  const uint32_t O = e.r31.u32, R = e.r1.u32, F = R - 176;
  if (!detail::Straight(O, 1792) || !detail::Straight(F, 400)) return false;
  // What the original writes: four of the object's matrices, its three floats at 1504 and the stack [F, R + 224).
  auto written = [&](uint32_t va, uint32_t n) {
    return Overlap(va, n, O, 128) || Overlap(va, n, O + 320, 64) || Overlap(va, n, O + 1504, 12) ||
           Overlap(va, n, O + 1596, 64) || Overlap(va, n, F, 400);
  };
  const uint32_t a = L32(base, O + 1728);
  const bool x = a != 0 && L8(base, O + 1678) != 0;
  const uint32_t b = L32(base, O + 1788);
  if (x && (!detail::Straight(a + 1596, 64) || written(a + 1596, 64))) return false;
  if (b != 0 && (!detail::Straight(b, 152) || written(b, 152))) return false;
  const uint32_t one = L32(base, kOneVa), zero = L32(base, kZeroVa);
  if (katamari::Snan(one) || katamari::Snan(zero)) return false;
  M4 c = LoadM(base, kIdentityVa);
  if (Snan(c)) return false;
  M4 m256 = LoadM(base, O + 256), m192 = LoadM(base, O + 192), bm{}, s{};
  if (b != 0) bm = LoadM(base, b);
  uint32_t t0 = 0, t1 = 0, t2 = 0, v96[3] = {}, o96[3] = {};
  uint32_t first[3] = {};  // path x: the three sums the original writes to o + 1504 (and to r1 + 80 in path 1)
  uint32_t vec[3] = {};    // the translate calls' vector: r1 + 80 (path 1), o + 1504 (2, 4), r1 + 112 (3)
  uint32_t aux[3] = {};    // r1 + 128 (path 1), r1 + 144 (path 3): the parent's vector, turned or not
  bool turned = false;
  if (x) {
    s = LoadM(base, a + 1596);
    if (Snan(s)) return false;
    t0 = Word(s, 3, 0);
    t1 = Word(s, 3, 1);
    t2 = Word(s, 3, 2);
    const uint32_t z = QuietSingleBits(zero);
    s.r[3] = Row(z, z, z, Word(s, 3, 3));
    for (uint32_t k = 0; k < 3; ++k) v96[k] = QuietSingleBits(L32(base, O + 1660 + 4 * k));
  } else {
    if (Snan(m256)) return false;  // copied to o + 1596 through lfs / stfs pairs
    if (b == 0) {
      for (uint32_t k = 0; k < 3; ++k) vec[k] = L32(base, O + 1504 + 4 * k);
      if (katamari::Snan(vec[0]) | katamari::Snan(vec[1]) | katamari::Snan(vec[2])) return false;
    }
  }
  if (b != 0)
    for (uint32_t k = 0; k < 3; ++k) aux[k] = QuietSingleBits(L32(base, b + 100 + 4 * k));
  const bool turn = b != 0 && L8(base, b + 150) != 1;

  // First half. Path x: three products (mode on), the rotation of the vector at 1660 and the adds (mode off).
  M4 r30;
  PPCRegister f12 = e.f12;
  if (x) {
    ModeOn(ctx);
    PinM(c), PinM(s), PinM(m256), PinM(m192);
    r30 = MatMulRegs(c, s, nullptr);
    r30 = MatMulRegs(r30, m256, nullptr);
    r30 = MatMulRegs(r30, m192, nullptr);
    PinM(r30);
    ModeOff(ctx);
    PinM(r30), PinM(s);
    PinW(t0), PinW(t1), PinW(t2);
    for (auto& w : aux) PinW(w);
    Rotate(s, v96, o96);
    double f0 = double(std::bit_cast<float>(o96[0]));
    double g13 = double(std::bit_cast<float>(o96[1]));
    double g12 = double(std::bit_cast<float>(o96[2]));
    const double f31 = double(std::bit_cast<float>(t0)), f30 = double(std::bit_cast<float>(t1)),
                 f29 = double(std::bit_cast<float>(t2));
    f0 = double(float(f31 + f0));
    g13 = double(float(f30 + g13));
    g12 = double(float(f29 + g12));
    Pin(f0), Pin(g13), Pin(g12);
    first[0] = katamari::FloatBits(f0);
    first[1] = katamari::FloatBits(g13);
    first[2] = katamari::FloatBits(g12);
    if (b != 0) {
      f12.f64 = g12;
      if (turn) {
        Rotate(r30, aux, aux);
        turned = true;
      }
      for (uint32_t k = 0; k < 3; ++k) {
        PinW(aux[k]);
        double sum = REX_FADDS(double(std::bit_cast<float>(aux[k])), double(std::bit_cast<float>(first[k])));
        Pin(sum);
        vec[k] = katamari::FloatBits(sum);
      }
    } else {
      vec[0] = first[0], vec[1] = first[1], vec[2] = first[2];
    }
  } else {
    // Paths 3 and 4: two products; path 3 then turns the parent's vector and adds o + 1504 (mode off).
    ModeOn(ctx);
    PinM(c), PinM(m256), PinM(m192);
    r30 = MatMulRegs(c, m256, nullptr);
    r30 = MatMulRegs(r30, m192, nullptr);
    if (b != 0) {
      for (uint32_t k = 0; k < 3; ++k) vec[k] = QuietSingleBits(L32(base, O + 1504 + 4 * k));
      PinM(r30);
      ModeOff(ctx);
      PinM(r30);
      for (auto& w : aux) PinW(w);
      for (auto& w : vec) PinW(w);
      if (turn) {
        Rotate(r30, aux, aux);
        turned = true;
      }
      for (uint32_t k = 0; k < 3; ++k) {
        PinW(aux[k]);
        double sum = REX_FADDS(double(std::bit_cast<float>(aux[k])), double(std::bit_cast<float>(vec[k])));
        Pin(sum);
        vec[k] = katamari::FloatBits(sum);
      }
    }
  }
  const uint32_t vec_kept[3] = {vec[0], vec[1], vec[2]};  // r1 + 112 in path 3 holds the sums (vec), see below

  // Second half, mode on: the parent's product, the first translate call (T x the matrix as it was), the second
  // matrix (o + 1596) and its translate call.
  ModeOn(ctx);
  PinM(r30), PinM(bm), PinM(s), PinM(m256), PinM(m192);
  for (auto& w : vec) PinW(w);
  const M4 tr = Translation(one, zero, vec);
  V regs[14];
  if (b != 0) r30 = MatMulRegs(r30, bm, nullptr);
  M4 tmp = r30;
  r30 = MatMulRegs(tr, tmp, nullptr);
  M4 last;
  if (x) {
    last = MatMulRegs(s, m256, nullptr);  // the copy of r1 + 160, then its products
    if (b != 0) {
      last = MatMulRegs(last, m192, nullptr);
      last = MatMulRegs(last, bm, nullptr);
      tmp = last;
      last = MatMulRegs(tr, tmp, regs);
    } else {
      last = MatMulRegs(last, m192, regs);  // path 2: no second translate call; tmp stays the first call's
    }
  } else {
    last = MatMulRegs(m256, m192, nullptr);  // the copy of o + 256, then its products
    if (b != 0) last = MatMulRegs(last, bm, nullptr);
    tmp = last;
    last = MatMulRegs(tr, tmp, regs);
  }
  for (int k = 0; k < 14; ++k)
    if (kV >> k & 1) Pin(regs[k]);
  PinM(r30), PinM(last), PinM(tmp);
  if (x && b == 0) {  // path 2: the original rewrites the last row of o + 1596 from o + 1504 and its own w
    last.r[3] = Row(QuietSingleBits(first[0]), QuietSingleBits(first[1]), QuietSingleBits(first[2]),
                    QuietSingleBits(Word(last, 3, 3)));
  }

  // The writes: every location the original writes, with the bytes it leaves there, and its cards.
  using ::banjo::hot::Card;
  uint8_t* sp = ::banjo::hot::Raw(base, R);
  StoreM(base, O + 320, r30);
  Card(base, O + 320, 64);
  StoreM(base, O + 1596, last);
  Card(base, O + 1596, 64);
  if constexpr (kFrame) {
    StoreM(base, F + 80, tmp);  // the last translate call's frame: its copy of the matrix, then its saves
    Card(base, F + 80, 64);
    TranslateFrame(ctx, base, R);
  } else {
    ctx.lr = uint64_t(uint32_t(ctx.lr));  // TranslateFrame's
  }
  if (x) {
    if constexpr (kFrame) {
      for (uint32_t k = 0; k < 3; ++k) katamari::StoreW(sp + 96 + 4 * k, o96[k]);
      Card(base, R + 96, 12);
      StoreM(base, R + 160, s);
      Card(base, R + 160, 64);
    }
    uint8_t* p = ::banjo::hot::Raw(base, O + 1504);
    for (uint32_t k = 0; k < 3; ++k) katamari::StoreW(p + 4 * k, first[k]);
    Card(base, O + 1504, 12);
    if (kFrame && b != 0) {
      for (uint32_t k = 0; k < 3; ++k) katamari::StoreW(sp + 80 + 4 * k, vec_kept[k]);
      for (uint32_t k = 0; k < 3; ++k) katamari::StoreW(sp + 128 + 4 * k, aux[k]);
      if (turned) Card(base, R + 128, 12);
    }
  } else if (kFrame && b != 0) {
    for (uint32_t k = 0; k < 3; ++k) katamari::StoreW(sp + 112 + 4 * k, vec_kept[k]);
    for (uint32_t k = 0; k < 3; ++k) katamari::StoreW(sp + 144 + 4 * k, aux[k]);
    if (turned) Card(base, R + 144, 12);
  }
  StoreM(base, O, r30);
  Card(base, O, 64);
  StoreM(base, O + 64, r30);
  Card(base, O + 64, 64);

  // The registers the copy and its natives leave.
  ctx.r3.s64 = e.r31.s64 + 64;
  ctx.r4.s64 = e.r31.s64 + 320;
  if (x) {
    ctx.r5.s64 = e.r1.s64 + (turned ? 128 : 96);
    ctx.r6.s64 = 1;
  } else if (turned) {
    ctx.r5.s64 = e.r1.s64 + 144;
    ctx.r6.s64 = 1;
  }
  ctx.r8.s64 = 64;
  ctx.r9.s64 = 16;
  ctx.r10.s64 = 32;
  PPCVRegister* v[14] = {&ctx.v0, &ctx.v1, &ctx.v2, &ctx.v3, &ctx.v4, &ctx.v5, &ctx.v6,
                         &ctx.v7, &ctx.v8, &ctx.v9, &ctx.v10, &ctx.v11, &ctx.v12, &ctx.v13};
  for (int k = 0; k < 14; ++k)
    if (kV >> k & 1) katamari::PutV(*v[k], regs[k]);
  if (x && b == 0) {
    ctx.f13.f64 = SingleToDoublePure(first[0]);
    ctx.f12.f64 = SingleToDoublePure(first[1]);
    ctx.f11.f64 = SingleToDoublePure(first[2]);
  } else {
    ctx.f13.f64 = katamari::WidenF(one);
    ctx.f12 = (x && b != 0) ? f12 : e.f12;
    ctx.f11 = e.f11;
  }
  ctx.r1.s64 = e.r1.s64 + 304;
  return true;
}

// Run both paths from the same state, keep the reference path's, compare. false = the register path did not cover
// this call (the reference path must run).
inline std::atomic<uint32_t> g_calls{0};
inline std::atomic<uint64_t> g_compared{0};
inline std::atomic<bool> g_off{false};

inline bool Check(PPCContext& ctx, uint8_t* base, const Entry& e) {
  const uint32_t O = e.r31.u32, F = e.r1.u32 - 176;
  if (!detail::Straight(O, 1792) || !detail::Straight(F, 400)) return false;
  const uint32_t at[5] = {O, O + 320, O + 1504, O + 1596, F};
  const uint32_t len[5] = {128, 64, 12, 64, 400};
  uint8_t before[668], fast[668];
  for (uint32_t k = 0, off = 0; k < 5; off += len[k], ++k) std::memcpy(before + off, ::banjo::hot::Raw(base, at[k]), len[k]);
  const uint32_t hw = ctx.fpscr.getcsr();
  PPCContext c = ctx;
  if (!Registers<true>(c, base, e)) return false;
  const uint32_t hw_fast = c.fpscr.getcsr();
  for (uint32_t k = 0, off = 0; k < 5; off += len[k], ++k) {
    std::memcpy(fast + off, ::banjo::hot::Raw(base, at[k]), len[k]);
    std::memcpy(::banjo::hot::Raw(base, at[k]), before + off, len[k]);
  }
  // Game-code idea 188: the form that runs (the live registers, no frame), from the same state, against the full form: the
  // four ranges outside the frame and every live register.
  std::string diff;
  ctx.fpscr.setcsr(hw);
  PPCContext lean = ctx;
  if (!Registers<false>(lean, base, e)) diff = "the form that runs declined";
  for (uint32_t k = 0, off = 0; k < 5; off += len[k], ++k) {
    if (k < 4 && diff.empty() && std::memcmp(fast + off, ::banjo::hot::Raw(base, at[k]), len[k]) != 0)
      diff = fmt::format("the form that runs leaves other bytes in the range at {:#010x}", at[k]);
    std::memcpy(::banjo::hot::Raw(base, at[k]), before + off, len[k]);
  }
  {
    using Live = HandLive<0x82277E70u>;
    const PPCRegister* ra[11] = {&c.r0, &c.r1, &c.r2, &c.r3, &c.r4, &c.r5, &c.r6, &c.r7, &c.r8, &c.r9, &c.r10};
    const PPCRegister* rb[11] = {&lean.r0, &lean.r1, &lean.r2, &lean.r3, &lean.r4, &lean.r5, &lean.r6, &lean.r7, &lean.r8, &lean.r9, &lean.r10};
    for (int k = 0; k < 11 && diff.empty(); ++k)
      if ((Live::r >> k & 1) && ra[k]->u64 != rb[k]->u64) diff = fmt::format("the form that runs leaves another r{}", k);
    const PPCRegister* fa[3] = {&c.f11, &c.f12, &c.f13};
    const PPCRegister* fb[3] = {&lean.f11, &lean.f12, &lean.f13};
    for (int k = 0; k < 3 && diff.empty(); ++k)
      if ((Live::f >> (11 + k) & 1) && fa[k]->u64 != fb[k]->u64) diff = fmt::format("the form that runs leaves another f{}", 11 + k);
    const PPCVRegister* xa[14] = {&c.v0, &c.v1, &c.v2, &c.v3, &c.v4, &c.v5, &c.v6, &c.v7, &c.v8, &c.v9, &c.v10, &c.v11, &c.v12, &c.v13};
    const PPCVRegister* xb[14] = {&lean.v0, &lean.v1, &lean.v2, &lean.v3, &lean.v4, &lean.v5, &lean.v6, &lean.v7, &lean.v8, &lean.v9, &lean.v10, &lean.v11, &lean.v12, &lean.v13};
    for (int k = 0; k < 14 && diff.empty(); ++k)
      if ((Live::v >> k & 1) && std::memcmp(xa[k]->u8, xb[k]->u8, 16) != 0) diff = fmt::format("the form that runs leaves another v{}", k);
    if (diff.empty() && (c.lr != lean.lr || (c.fpscr.csr ^ lean.fpscr.csr) & ::rex::ppc::FPSCRRegister::GuestMask))
      diff = "the form that runs leaves another lr or flush mode";
  }
  ctx.fpscr.setcsr(hw);
  Reference(ctx, base, e);
  const uint32_t hw_ref = ctx.fpscr.getcsr();
  for (uint32_t k = 0, off = 0; k < 5 && diff.empty(); off += len[k], ++k) {
    const uint8_t* now = ::banjo::hot::Raw(base, at[k]);
    for (uint32_t i = 0; i < len[k]; ++i)
      if (now[i] != fast[off + i]) {
        diff = fmt::format("memory {:#010x} register path {:#04x} reference {:#04x}", at[k] + i, fast[off + i], now[i]);
        break;
      }
  }
  auto reg = [&](const char* name, uint64_t a, uint64_t r) {
    if (diff.empty() && a != r) diff = fmt::format("{} register path {:#x} reference {:#x}", name, a, r);
  };
  reg("r1", c.r1.u64, ctx.r1.u64);
  reg("r3", c.r3.u64, ctx.r3.u64);
  reg("r4", c.r4.u64, ctx.r4.u64);
  reg("r5", c.r5.u64, ctx.r5.u64);
  reg("r6", c.r6.u64, ctx.r6.u64);
  reg("r8", c.r8.u64, ctx.r8.u64);
  reg("r9", c.r9.u64, ctx.r9.u64);
  reg("r10", c.r10.u64, ctx.r10.u64);
  reg("f11", c.f11.u64, ctx.f11.u64);
  reg("f12", c.f12.u64, ctx.f12.u64);
  reg("f13", c.f13.u64, ctx.f13.u64);
  reg("lr", c.lr, ctx.lr);
  reg("flush mode", c.fpscr.csr & ::rex::ppc::FPSCRRegister::GuestMask, ctx.fpscr.csr & ::rex::ppc::FPSCRRegister::GuestMask);
  reg("host flush mode", hw_fast & ::rex::ppc::FPSCRRegister::GuestMask, hw_ref & ::rex::ppc::FPSCRRegister::GuestMask);
  const PPCVRegister* va[14] = {&c.v0, &c.v1, &c.v2, &c.v3, &c.v4, &c.v5, &c.v6, &c.v7, &c.v8, &c.v9, &c.v10, &c.v11, &c.v12, &c.v13};
  const PPCVRegister* vb[14] = {&ctx.v0, &ctx.v1, &ctx.v2, &ctx.v3, &ctx.v4, &ctx.v5, &ctx.v6, &ctx.v7, &ctx.v8, &ctx.v9, &ctx.v10, &ctx.v11, &ctx.v12, &ctx.v13};
  for (int k = 0; k < 14 && diff.empty(); ++k)
    if (std::memcmp(va[k]->u8, vb[k]->u8, 16) != 0) diff = fmt::format("v{} differs", k);
  if (!diff.empty()) {
    g_off.store(true, std::memory_order_relaxed);
    REXLOG_ERROR("[hot] DIFFERENCE sub_82277E70 (katamari_hand_transform_chain): {}; object {:#010x}; the reference "
                 "path's result kept, the register path off for the rest of the run", diff, O);
    ::me::native::VerifyDifference();
    return true;
  }
  ::me::native::g_verify_native_checks.fetch_add(1, std::memory_order_relaxed);
  const uint64_t n = g_compared.fetch_add(1, std::memory_order_relaxed) + 1;
  if (n == 1000 || (n & ((uint64_t(1) << 18) - 1)) == 0)
    REXLOG_INFO("[hot] sub_82277E70 (hand, transform chain): {} calls compared with the reference path, 0 differences", n);
  return true;
}

[[gnu::noinline]] inline bool Run(PPCContext& ctx, uint8_t* base) {
  const PPCRegister r1_in = ctx.r1;
  PPCRegister r1 = r1_in;
  r1.u32 = r1_in.u32 - 304;
  if (!detail::Straight(r1.u32 - 176, 480)) return false;  // nothing written yet: the copy runs
  // The copy's prologue: the three saves of f29-f31 (zero: locals of the generated function), the back chain.
  std::memset(::banjo::hot::Raw(base, r1_in.u32 - 80), 0, 24);
  katamari::StoreW(::banjo::hot::Raw(base, r1.u32), r1_in.u32);
  const PPCRegister r31 = ctx.r3;
  ctx.r1 = r1;
  sub_822889D8(ctx, base);
  ctx.r3 = r31;
  sub_82275268(ctx, base);
  const Entry e{r31, ctx.r1, ctx.f11, ctx.f12, ctx.f13, ctx.lr};
  if (!g_off.load(std::memory_order_relaxed)) {
    // Port 459: latched without a guard (a hot function: a load-acquire a call before).
    static std::atomic<int8_t> verify_latch{0};
    const bool verify = ::rex::LatchedFlag(
        verify_latch, [] { return REXCVAR_GET(katamari_hand_transform_chain_verify) || REXCVAR_GET(banjo_cpu_verify); });
    // (game-code idea 188: a load and a store, not an atomic add: 0.3 % of Katamari's main thread on the console. Two
    // threads here at once may count one call for two.)
    const uint32_t n = g_calls.load(std::memory_order_relaxed);
    g_calls.store(n + 1, std::memory_order_relaxed);
    if (verify || n < 2000 || (n & 255) == 0) {
      if (Check(ctx, base, e)) return true;
    } else if (Registers<false>(ctx, base, e)) {
      return true;
    }
  }
  Reference(ctx, base, e);
  return true;
}

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if constexpr (!std::is_same_v<S, ::banjo::hot::Fast>) {
    return false;  // the guard's logged forms and the counting form: the copy, which stops at the first real call
  } else {
    if (!katamari::KOn(kXformChain)) [[unlikely]] return false;
    return Run(ctx, base);
  }
}

}  // namespace n_82277E70

// sub_8223A970 - "translate, then multiply" (57 call sites; twice in every call of sub_82277E70's register path's
// reference): r3 = T(x, y, z at r4) x r3 as it was. The original copies r3 to its frame (r1 - 176 + 80) with the copy
// native, builds the translation matrix at r3 with the translation native and multiplies in place with the multiply
// native: two matrix stores read back at once by the next native. Here: the matrix loaded once, T and the product in
// registers (katamari::MatMul's statements, n_82277E70::MatMulRegs), then the bytes the original leaves: its frame
// (the link register's low word at r1 - 8, the two zero saves, the back chain, the copy of the matrix at frame + 80
// and its card) and the product with its card. Registers as the copy leaves them: f13 (the translation native's),
// r8-r10 and v0-v13 (the multiply's), r3 (the matrix), r4 (frame + 80), r1, lr (its own low word). Flush mode on.
// Declined (nothing written; the copy runs): one of the three natives off, a range that is not plain memory, a
// signalling NaN in the matrix (the copy native declines it), in the vector or the constants (the translation native
// declines them), the matrix, the vector and the frame overlapping each other, the matrix over the two constants.
namespace n_8223A970 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  using katamari::KOn;
  using katamari::Overlap;
  if (!KOn(kXlateMul) || !KOn(kMatCopy) || !KOn(kMatTranslation) || !KOn(kMatMul)) [[unlikely]] return false;
  const uint32_t m = ctx.r3.u32, v = ctx.r4.u32, r1 = ctx.r1.u32, f = r1 - 176;
  if (!detail::Straight(f, 176) || !detail::Straight(m, 64) || !detail::Straight(v, 12)) [[unlikely]] return false;
  if (Overlap(m, 64, v, 12) || Overlap(m, 64, f, 176) || Overlap(v, 12, f, 176)) [[unlikely]] return false;
  if (uint32_t(n_82277E70::kZeroVa + 7u - m) < 64u + 7u) [[unlikely]] return false;
  const uint32_t one = n_82277E70::L32(base, n_82277E70::kOneVa), zero = n_82277E70::L32(base, n_82277E70::kZeroVa);
  uint32_t vec[3] = {n_82277E70::L32(base, v), n_82277E70::L32(base, v + 4), n_82277E70::L32(base, v + 8)};
  if (katamari::Snan(one) | katamari::Snan(zero) | katamari::Snan(vec[0]) | katamari::Snan(vec[1]) |
      katamari::Snan(vec[2])) [[unlikely]]
    return false;
  n_82277E70::M4 old = n_82277E70::LoadM(base, m);
  if (n_82277E70::Snan(old)) [[unlikely]] return false;
  s.Hand(kXlateMul, 64);
  if (!s.Note(r1 - 24, 24) || !s.Note(f, 4) || !s.Note(f + 80, 64) || !s.Note(m, 64)) [[unlikely]] return true;
  // Game-code idea 188: in the form that runs, the live registers only and no dead frame (f: gone at the return).
  constexpr bool kAll = kGuarded || !std::is_same_v<S, ::banjo::hot::Fast>;
  constexpr uint32_t kV = kLeaveV<0x8223A970u, kAll>;
  if constexpr (kAll || kLeaveFrames) {
    n_82277E70::TranslateFrame(ctx, base, r1);
    n_82277E70::StoreM(base, f + 80, old);
    ::banjo::hot::Card(base, f + 80, 64);
  } else {
    ctx.lr = uint64_t(uint32_t(ctx.lr));
  }
  ctx.fpscr.enableFlushMode();
  katamari::Fence();
  n_82277E70::PinM(old);
  for (auto& w : vec) katamari::PinW(w);
  n_82277E70::V regs[14];
  n_82277E70::M4 r = n_82277E70::MatMulRegs(n_82277E70::Translation(one, zero, vec), old, regs);
  for (int k = 0; k < 14; ++k)
    if (kV >> k & 1) katamari::Pin(regs[k]);
  n_82277E70::PinM(r);
  ::banjo::hot::Card(base, m, 64);
  n_82277E70::StoreM(base, m, r);
  ctx.f13.f64 = katamari::WidenF(one);
  ctx.r8.s64 = 64;
  ctx.r9.s64 = 16;
  ctx.r10.s64 = 32;
  PPCVRegister* vr[14] = {&ctx.v0, &ctx.v1, &ctx.v2, &ctx.v3, &ctx.v4, &ctx.v5, &ctx.v6,
                          &ctx.v7, &ctx.v8, &ctx.v9, &ctx.v10, &ctx.v11, &ctx.v12, &ctx.v13};
  for (int k = 0; k < 14; ++k)
    if (kV >> k & 1) katamari::PutV(*vr[k], regs[k]);
  PPCRegister fr = ctx.r1;
  fr.u32 = f;
  ctx.r4.s64 = fr.s64 + 80;
  fr.s64 = fr.s64 + 176;
  ctx.r1 = fr;
  return true;
}

}  // namespace n_8223A970

// sub_82265C08 - the visibility manager's box test (the hot loop of sub_822683D0, 21 % of the main thread in the rc9
// run's slowest stage, and of five more functions of the same manager): the matrix the caller passed in r3-r10 and
// copied to its frame at r1 + 80 is transposed and multiplied with the one at r1 + 80; then for each of the box's
// eight corners (16 bytes each from the pointer the caller left at r1 + 148: object + 1168 in sub_822683D0) the corner
// goes to r1 - 16, its w is overwritten with 1.0 (stfs to r1 - 4), it is loaded back, transformed (four vmsum4fp128),
// stored to r1 - 16 again and tested against its w (vcmpbfp); the outcodes are ANDed; all clear -> 0 (visible), else
// after eight corners 1 (outside one plane). Two things on the A57: the corner's store, the 4-byte store into it and
// the 16-byte load of the same bytes fail store forwarding in every iteration (one of the two hottest loads of the
// main thread), and the corners themselves miss the cache: the manager walks every object of the stage through the
// link at +1500 and touches each one's fields cold.
// Here: the statements of the processed copy (app/generated/hot/n_822683D0.h, f_sub_82265C08) in their order on locals,
// the corner's w put in the register (lane 0 of the generated layout is the guest's word 3), the eight-corner loop's
// four loop-invariant merges done once, the stack at r1 - 16 written once with what the last iteration leaves there
// (the transformed corner) and its card marked, every other store as the copy makes it. Registers: r3 and what the
// copy writes back (r8, r9, r10, v0-v13). Flush mode on, as the copy sets it.
// And, before the work: the next object of the walk (the word at corners + 332, object + 1500) is read when it is on
// the corners' own 4 KB page (the page is mapped: the corners are read from it) and its hot lines are prefetched
// (+64 and +128: its matrix; +1152 to +1280: its corners; +1408, +1472, +1536: the fields the walk reads first). A
// prefetch changes no result; it only overlaps the next object's cache misses with this one's work.
// Declined: r1 not 16-byte aligned (the copy's lvx / stvx at r1 - 16 would round down).
namespace n_82265C08 {

using V = simde__m128i;
[[gnu::always_inline]] inline V LdV(uint8_t* base, uint32_t ea) {  // lvx128 as generated: aligned, byte-reversed
  return REX_BSWAP128(simde_mm_load_si128(reinterpret_cast<const V*>(::banjo::hot::Raw(base, ea & ~0xFu))));
}
[[gnu::always_inline]] inline void StV(uint8_t* base, uint32_t ea, V v) {
  simde_mm_store_si128(reinterpret_cast<V*>(::banjo::hot::Raw(base, ea & ~0xFu)), REX_BSWAP128(v));
}
[[gnu::always_inline]] inline V Dp(V a, V b) {
  return simde_mm_castps_si128(simde_mm_dp_ps(simde_mm_castsi128_ps(a), simde_mm_castsi128_ps(b), 0xFF));
}
[[gnu::always_inline]] inline V Hi(V a, V b) { return simde_mm_unpackhi_epi32(a, b); }
[[gnu::always_inline]] inline V Lo(V a, V b) { return simde_mm_unpacklo_epi32(a, b); }

[[gnu::always_inline, maybe_unused]] inline void PrefetchNext(uint8_t* base, uint32_t corners) {
  if ((corners & 0xFFFu) + 336u > 0x1000u) return;  // the link is on another page: not read
  const uint32_t next = katamari::LoadW(::banjo::hot::Raw(base, corners + 332));
  if (next == 0) return;
  static constexpr uint32_t kLines[] = {64, 128, 1152, 1216, 1280, 1408, 1472, 1536};
  for (const uint32_t off : kLines) __builtin_prefetch(::banjo::hot::Raw(base, next + off), 0, 3);
}

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!katamari::KOn(kBoxTest)) [[unlikely]] return false;
  const uint32_t r1 = ctx.r1.u32;
  if (r1 & 0xFu) [[unlikely]] return false;
  if (!detail::Straight(r1 - 16, 16 + 152)) [[unlikely]] return false;
  const uint32_t corners = katamari::LoadW(::banjo::hot::Raw(base, r1 + 148));
  if (!detail::Straight(corners & ~0xFu, 8 * 16)) [[unlikely]] return false;
  // What the walk over the objects reads next: the game's rule at this load (tools/prefetch_ahead.py; the census charges the
  // corners' lines to it), or without rules the next object through its link.
  if constexpr (std::is_same_v<S, ::banjo::hot::Fast>) {
#if defined(RENUT_PREFETCH_AHEAD) && defined(REX_PF_SITE_82265D50)
    REX_PF_SITE_82265D50(corners);
#else
    PrefetchNext(base, corners);
#endif
  }
  s.Hand(kBoxTest, 8 * 16);
  // The argument stores (std r3-r10 to the caller's parameter area, 16 .. 79), in the copy's order.
  if (!s.Note(r1 + 16, 64)) [[unlikely]] return true;
  uint8_t* sp = ::banjo::hot::Raw(base, r1);
  auto std64 = [&](uint32_t off, uint64_t v) {
    const uint64_t be = __builtin_bswap64(v);
    std::memcpy(sp + off, &be, 8);
  };
  // Game-code idea 188: the form that runs leaves the live registers only, and not the parameter area (this function's own,
  // dead at its return) nor the last corner at r1 - 16.
  constexpr bool kAll = kGuarded || !std::is_same_v<S, ::banjo::hot::Fast>;
  constexpr uint32_t kV = kLeaveV<0x82265C08u, kAll>;
  constexpr bool kFrame = kAll || kLeaveFrames;
  if constexpr (kFrame) {
    std64(64, ctx.r9.u64);
    std64(72, ctx.r10.u64);
    std64(56, ctx.r8.u64);
    std64(16, ctx.r3.u64);
    std64(24, ctx.r4.u64);
    std64(32, ctx.r5.u64);
    std64(40, ctx.r6.u64);
    std64(48, ctx.r7.u64);
  }
  // The matrix those stores make, from the registers: a 16-byte load of two 8-byte stores just made waits for both to
  // reach the cache on the A57 (no forwarding).
  const V arg0 = simde_mm_set_epi64x(ctx.r3.s64, ctx.r4.s64), arg1 = simde_mm_set_epi64x(ctx.r5.s64, ctx.r6.s64);
  const V arg2 = simde_mm_set_epi64x(ctx.r7.s64, ctx.r8.s64), arg3 = simde_mm_set_epi64x(ctx.r9.s64, ctx.r10.s64);
  // The static constant (0xC0000000 x3, 0) at 0x82C64EF0, built on the first call (flag bit 0 of 0x82C64F00).
  PPCRegister r8;
  r8.s64 = int64_t(-2100953088) + 20208;
  const uint32_t flag = katamari::LoadW(::banjo::hot::Raw(base, 0x82C64F00u));
  V v13;
  if ((flag & 1u) == 0) {
    if (!s.Note(r1 - 16, 16) || !s.Note(0x82C64F00u, 4) || !s.Note(0x82C64EF0u, 16)) [[unlikely]] return true;
    katamari::StoreW(sp - 16, 0xC0000000u);
    katamari::StoreW(sp - 12, 0xC0000000u);
    katamari::StoreW(sp - 8, 0xC0000000u);
    katamari::StoreW(sp - 4, 0u);
    katamari::StoreW(::banjo::hot::Raw(base, 0x82C64F00u), flag | 1u);
    ::banjo::hot::Card(base, 0x82C64F00u, 4);
    v13 = LdV(base, r1 - 16);
    ::banjo::hot::Card(base, 0x82C64EF0u, 16);
    StV(base, 0x82C64EF0u, v13);
  } else {
    v13 = LdV(base, 0x82C64EF0u);
  }
  // The pre-loop part, as the copy's statements.
  V v0 = arg2;
  V v10 = arg0;
  V v12 = Hi(v0, v10);
  v10 = Lo(v0, v10);
  V v8 = arg3;
  V v7 = arg1;
  V v11 = Hi(v8, v7);
  V v6 = Lo(v8, v7);
  v0 = Hi(v11, v12);
  V v9 = LdV(base, r1 + 80);
  v12 = Lo(v11, v12);
  v11 = Hi(v6, v10);
  v10 = Lo(v6, v10);
  ctx.fpscr.enableFlushMode();
  katamari::Fence();
#if !defined(RENUT_HAND_MATRIX_DOTS)
  katamari::Pin(v9), katamari::Pin(v10), katamari::Pin(v11);
#else
  katamari::Pin(v0), katamari::Pin(v9), katamari::Pin(v10), katamari::Pin(v11), katamari::Pin(v12);
#endif
#if !defined(RENUT_HAND_MATRIX_DOTS)
  V v5;
  // game-code idea 147 (katamari::MatRow): the product's rows and each corner's transform without the transpositions and
  // without pairwise adds; the dot products only for the registers the original leaves. m0..m3: the product's rows.
  const V a0 = arg0, a1 = arg1, a2 = arg2, a3 = arg3;
  const V b1 = LdV(base, r1 + 96);
  V m0 = katamari::MatRow(v9, a0, a1, a2, a3), m1 = katamari::MatRow(b1, a0, a1, a2, a3);
  V m2 = katamari::MatRow(LdV(base, r1 + 112), a0, a1, a2, a3), m3 = katamari::MatRow(LdV(base, r1 + 128), a0, a1, a2, a3);
  const V v1 = Dp(b1, v10), v2 = Dp(v9, v11);
  const V v3 = simde_mm_setzero_si128();  // REX_RO_V128(0x82012ED0, 0, 0): the constant all zero
  const V sign = simde_mm_set1_epi32(int(0x80000000)), bit30 = simde_mm_set1_epi32(int(0x40000000));
  const uint8_t* pc = ::banjo::hot::Raw(base, corners & ~0xFu);
  uint32_t r9 = 8, r10 = 0, r3 = 1;
  V corner{}, t{};
  // The corner's lane 0 (the guest's word 3) is 1.0 every time: its product with m3 once.
  V one = simde_mm_set1_epi32(0x3F800000);
  katamari::Pin(one);
  const simde__m128 w3 = simde_mm_mul_ps(simde_mm_castsi128_ps(one), simde_mm_castsi128_ps(m3));
  for (;;) {
    corner = REX_BSWAP128(simde_mm_load_si128(reinterpret_cast<const V*>(pc)));
    pc += 16;
    const simde__m128 c = simde_mm_castsi128_ps(corner);
    const simde__m128 lo = simde_mm_add_ps(w3, simde_mm_mul_ps(::rex::ppc::VecSplatLane<1>(c), simde_mm_castsi128_ps(m2)));
    const simde__m128 hi = simde_mm_add_ps(simde_mm_mul_ps(::rex::ppc::VecSplatLane<2>(c), simde_mm_castsi128_ps(m1)),
                                           simde_mm_mul_ps(::rex::ppc::VecSplatLane<3>(c), simde_mm_castsi128_ps(m0)));
    const simde__m128 out = simde_mm_add_ps(lo, hi);
    t = simde_mm_castps_si128(out);  // what this iteration leaves at r1 - 16
    const simde__m128 w = ::rex::ppc::VecSplatLane<0>(out);
    const V above = simde_mm_and_si128(simde_mm_castps_si128(simde_mm_cmpgt_ps(out, w)), sign);
    const V below = simde_mm_and_si128(
        simde_mm_castps_si128(simde_mm_cmplt_ps(out, simde_mm_xor_ps(w, simde_mm_castsi128_ps(sign)))), bit30);
    v13 = simde_mm_and_si128(v13, simde_mm_or_si128(above, below));
    if (!katamari::AnyLane(v13)) {
      r10 = 0x80u;
      r3 = 0;
      break;
    }
    if (--r9 == 0) break;
  }
  v0 = simde_mm_cmpeq_epi32(v13, v3);
  // The registers: the last corner's dot products with the product's columns, and the rows.
  const V c5 = Hi(Hi(m3, m1), Hi(m2, m0)), c4 = Hi(Lo(m3, m1), Lo(m2, m0));
  corner = simde_mm_insert_epi32(corner, int32_t(0x3F800000), 0);
  v5 = Dp(corner, c4);
  v10 = Dp(corner, c5);
  v11 = katamari::DpPair(corner, c4, c5);
  v12 = simde_mm_shuffle_epi32(t, 0x0);
  v6 = m3, v7 = m2, v8 = m1, v9 = m0;
#else
  v6 = Dp(v9, v0);
  V v5 = Dp(v9, v12);
  V v2 = Dp(v9, v11);
  v8 = LdV(base, r1 + 96);
  katamari::Pin(v8);
  v9 = Dp(v9, v10);
  V v4 = Dp(v8, v12);
  V v3 = Dp(v8, v0);
  V v1 = Dp(v8, v10);
  v8 = Dp(v8, v11);
  v7 = LdV(base, r1 + 112);
  katamari::Pin(v7);
  const V v30 = Dp(v7, v12);
  const V v31 = Dp(v7, v10);
  const V v29 = Dp(v7, v11);
  v7 = Dp(v7, v0);
  v6 = Hi(v2, v6);
  v9 = Hi(v9, v5);
  v5 = Hi(v1, v4);
  v9 = Hi(v9, v6);
  v6 = LdV(base, r1 + 128);
  katamari::Pin(v6);
  v10 = Dp(v6, v10);
  v12 = Dp(v6, v12);
  v8 = Hi(v8, v3);
  v11 = Dp(v6, v11);
  v0 = Dp(v6, v0);
  v4 = Hi(v31, v30);
  v7 = Hi(v29, v7);
  v8 = Hi(v5, v8);
  v3 = simde_mm_setzero_si128();  // REX_RO_V128(0x82012ED0, 0, 0): the constant all zero
  v7 = Hi(v4, v7);
  v12 = Hi(v10, v12);
  v0 = Hi(v11, v0);
  v6 = Hi(v12, v0);
  // The loop. Its first four merges depend only on v6-v9: done once (the same values every iteration).
  const V m0 = Hi(v7, v9), m12 = Hi(v6, v8), m10 = Lo(v6, v8), m11 = Lo(v7, v9);
  const V c5 = Hi(m12, m0), c12 = Lo(m12, m0), c4 = Hi(m10, m11), c11 = Lo(m10, m11);
  const uint8_t* pc = ::banjo::hot::Raw(base, corners & ~0xFu);
  uint32_t r9 = 8, r10 = 0, r3 = 1;
  V t{};
  for (;;) {
    const V corner = REX_BSWAP128(simde_mm_load_si128(reinterpret_cast<const V*>(pc)));
    pc += 16;
    v0 = simde_mm_insert_epi32(corner, int32_t(0x3F800000), 0);  // stfs 1.0 to r1 - 4: the guest's word 3
    katamari::Pin(v0);
    v10 = Dp(v0, c5);
    v12 = Dp(v0, c12);
    v5 = Dp(v0, c4);
    v0 = Dp(v0, c11);
    v11 = Hi(v5, v10);
    v0 = Hi(v0, v12);
    v0 = Hi(v0, v11);
    v12 = simde_mm_shuffle_epi32(v0, 0x0);
    t = v0;  // what this iteration leaves at r1 - 16
    const V vtemp = simde_mm_castps_si128(simde_mm_and_ps(
        simde_mm_cmpgt_ps(simde_mm_castsi128_ps(v0), simde_mm_castsi128_ps(v12)),
        simde_mm_castsi128_ps(simde_mm_set1_epi32(int(0x80000000)))));
    v0 = simde_mm_castps_si128(simde_mm_and_ps(
        simde_mm_cmplt_ps(simde_mm_castsi128_ps(v0),
                          simde_mm_xor_ps(simde_mm_castsi128_ps(v12), simde_mm_castsi128_ps(simde_mm_set1_epi32(int(0x80000000))))),
        simde_mm_castsi128_ps(simde_mm_set1_epi32(int(0x40000000)))));
    v0 = simde_mm_or_si128(vtemp, v0);
    v13 = simde_mm_and_si128(v13, v0);
    v0 = simde_mm_cmpeq_epi32(v13, v3);
    const bool all = simde_mm_movemask_ps(simde_mm_castsi128_ps(v0)) == 0xF;
    r10 = all ? 0x80u : 0u;
    if (all) {
      r3 = 0;
      break;
    }
    if (--r9 == 0) break;
  }
#endif
  // r1 - 16: the copy stores the corner, its w, and the transformed corner there in every iteration (and marks the
  // stack page's card): the last transformed corner is what stays.
  if constexpr (kFrame) {
    if (!s.Note(r1 - 16, 16)) [[unlikely]] return true;
    ::banjo::hot::Card(base, r1 - 16, 16);
    StV(base, r1 - 16, t);
  }
  ctx.r3.s64 = r3;
  ctx.r8 = r8;
  ctx.r9.s64 = r9;
  ctx.r10.u64 = r10;
  using katamari::PutV;
  if constexpr (kV >> 0 & 1) PutV(ctx.v0, v0);
  if constexpr (kV >> 1 & 1) PutV(ctx.v1, v1);
  if constexpr (kV >> 2 & 1) PutV(ctx.v2, v2);
  if constexpr (kV >> 3 & 1) PutV(ctx.v3, v3);
  if constexpr (kV >> 4 & 1) PutV(ctx.v4, c4);
  if constexpr (kV >> 5 & 1) PutV(ctx.v5, v5);
  if constexpr (kV >> 6 & 1) PutV(ctx.v6, v6);
  if constexpr (kV >> 7 & 1) PutV(ctx.v7, v7);
  if constexpr (kV >> 8 & 1) PutV(ctx.v8, v8);
  if constexpr (kV >> 9 & 1) PutV(ctx.v9, v9);
  if constexpr (kV >> 10 & 1) PutV(ctx.v10, v10);
  if constexpr (kV >> 11 & 1) PutV(ctx.v11, v11);
  if constexpr (kV >> 12 & 1) PutV(ctx.v12, v12);
  if constexpr (kV >> 13 & 1) PutV(ctx.v13, v13);
  return true;
}

}  // namespace n_82265C08

// ====================================================================================================================
// pgr4-nx (2026-12-04, the user: "I want 15 natives on the game threads ... write all 15 natives first please"):
// Project Gotham Racing 4's own hand-written natives. Chosen from the two console profiles of 2026-12-04 (the front
// end, Shanghai and Tokyo at night; out/console_logs/2026-12-04_run1 and _run2): the hottest functions of the game
// threads that call nothing (leaves: no guest call for the guard to stop at), each written from its generated copy
// (app/generated/hot/n_<ADDR>.h) and checked against the original's statements by the guards of the hooks that contain
// it. Every one writes back each register its copy writes back, with the value the copy leaves (hand.txt exact= names
// them all, so the guard compares them all), keeps the flush mode as the copy leaves it, and declines (the copy runs)
// on every input it does not handle exactly as the copy does. hand.txt has each one's console evidence.
namespace pgr4 {

// A guest word / byte stored as the generated code stores it (big-endian), and a guest word / half loaded.
[[gnu::always_inline]] inline void PutW(uint8_t* base, uint32_t a, uint32_t v) {
  const uint32_t be = __builtin_bswap32(v);
  std::memcpy(::banjo::hot::Raw(base, a), &be, 4);
}
[[gnu::always_inline]] inline uint32_t GetW(uint8_t* base, uint32_t a) { return katamari::LoadW(::banjo::hot::Raw(base, a)); }
[[gnu::always_inline]] inline uint16_t GetH(uint8_t* base, uint32_t a) {
  uint16_t h;
  std::memcpy(&h, ::banjo::hot::Raw(base, a), 2);
  return __builtin_bswap16(h);
}
// [a, a + n) and [b, b + m) share a byte (neither wraps: callers have checked detail::Straight).
[[gnu::always_inline]] inline bool Overlap(uint32_t a, uint32_t n, uint32_t b, uint32_t m) {
  return uint32_t(b - a) < n || uint32_t(a - b) < m;
}

}  // namespace pgr4

// sub_828D8CA0 - a byte fill: r3 = destination, the low byte of r4 the value, r5 the count (its 32-bit part). The
// original stores single bytes up to 4-byte alignment (at most r5 of them), then 16-byte blocks of four words, then up
// to three words, then up to three bytes: r5 bytes in all, every store marking its card. Here: one fill and one card
// pass over the same bytes. Registers as the copy leaves them: r4 with its low half the byte four times (rlwimi twice,
// the high half kept), r5 less the head bytes, r6 past the last word (the tail bytes are stored at r6 + 0..2 without
// moving it). Declined: counts over 64 MB (a 32-bit count near 4 GB also wraps the original's ctr) and a range that
// wraps or crosses the PC's physical view.
namespace n_828D8CA0 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4Fill)) [[unlikely]] return false;
  const uint32_t dst = ctx.r3.u32, n = ctx.r5.u32;
  if (n > (64u << 20)) [[unlikely]] return false;
  if (n && !detail::Straight(dst, n)) [[unlikely]] return false;
  const uint32_t align = (4u - (dst & 3u)) & 3u;
  const uint32_t head = n < align ? n : align;
  const uint32_t rest = n - head;
  const uint8_t b = ctx.r4.u8;
  s.Hand(kP4Fill, n);
  if (n) {
    if (!s.Note(dst, n)) [[unlikely]] return true;
    std::memset(::banjo::hot::Raw(base, dst), b, n);
    ::banjo::hot::Card(base, dst, n);
  }
  const uint64_t lo16 = uint64_t(b) * 0x0101u;
  ctx.r4.u64 = (ctx.r4.u64 & 0xFFFFFFFF00000000ull) | (lo16 << 16) | lo16;
  ctx.r5.u64 = ctx.r5.u64 - head;
  ctx.r6.u64 = ctx.r3.u64 + head + uint64_t(rest >> 4) * 16u + uint64_t((rest >> 2) & 3u) * 4u;
  return true;
}

}  // namespace n_828D8CA0

// sub_8280F230 - clears an object's buffer in 1 KB blocks: r3 = the object; its word +48 the buffer (0: only the byte
// +13 is cleared), +24 the number of blocks. Each block is eight dcbz128 (each clears the 128-byte line holding its
// address, so block i clears [(buffer & ~127) + 1024 i, + 1024)), the loop's two variables kept in the stack words
// r1 - 12 (the next block's number, stored 0 first) and r1 - 16 (the block's address), the base, the count and those
// words read again after every clear. Here: one clear of the whole range and one card pass, the two stack words as the
// loop leaves them, then the byte +13. r9 = 0 and r10 = the count, as the copy leaves them (neither when the buffer is
// 0). Declined: over 4096 blocks, ranges that wrap or cross the physical view, and a cleared range that covers the
// words the loop reads again (+24, +48, r1 - 16 .. r1 - 9): the original would then read the cleared values.
namespace n_8280F230 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4ZeroBlocks)) [[unlikely]] return false;
  const uint32_t obj = ctx.r3.u32, sp = ctx.r1.u32;
  if (!detail::Straight(obj, 52) || !detail::Straight(sp - 16u, 8)) [[unlikely]] return false;
  const uint32_t buf = pgr4::GetW(base, obj + 48);
  if (buf == 0) {
    s.Hand(kP4ZeroBlocks, 0);
    if (!s.Note(obj + 13, 1)) [[unlikely]] return true;
    *::banjo::hot::Raw(base, obj + 13) = 0;
    ::banjo::hot::Card(base, obj + 13, 1);
    return true;
  }
  const uint32_t count = pgr4::GetW(base, obj + 24);
  if (count > 4096u) [[unlikely]] return false;
  const uint32_t z0 = buf & ~127u, zlen = count * 1024u;
  if (count) {
    if (!detail::Straight(z0, zlen)) [[unlikely]] return false;
    if (pgr4::Overlap(z0, zlen, obj + 48, 4) || pgr4::Overlap(z0, zlen, obj + 24, 4) ||
        pgr4::Overlap(z0, zlen, sp - 16u, 8)) [[unlikely]]
      return false;
  }
  s.Hand(kP4ZeroBlocks, zlen);
  if (!s.Note(sp - 12u, 4)) [[unlikely]] return true;
  pgr4::PutW(base, sp - 12u, count);  // 0 stored first, then each block's next number: the count stays
  if (count) {
    if (!s.Note(sp - 16u, 4)) [[unlikely]] return true;
    pgr4::PutW(base, sp - 16u, buf + (count - 1u) * 1024u);
    if (!s.Note(z0, zlen)) [[unlikely]] return true;
    std::memset(::banjo::hot::Raw(base, z0), 0, zlen);
    ::banjo::hot::Card(base, z0, zlen);
  }
  if (!s.Note(obj + 13, 1)) [[unlikely]] return true;
  *::banjo::hot::Raw(base, obj + 13) = 0;
  ::banjo::hot::Card(base, obj + 13, 1);
  ctx.r9.s64 = 0;
  ctx.r10.u64 = count;
  return true;
}

}  // namespace n_8280F230

// sub_827FF840 - copies 1 KB: r3 = destination, r4 = source, both 16-byte aligned in every call seen. The original
// first clears the eight 32-byte lines at (r3 + 128 k) & ~31 (dcbz; prefetches of the source beside them), then copies
// four 256-byte rounds of sixteen vectors (all sixteen loaded, then stored). With r3 16 bytes past a 32-byte line the
// first clear also takes the 16 bytes below r3; every other cleared byte is copied over after. Here: those 16 bytes,
// then one copy and one card pass. Registers as the copy leaves them: r3 and r4 1024 further, r6-r9 its last offsets,
// v0-v13 the last round's first fourteen vectors (v30 / v31, the other two, are its locals). Declined: an address not
// 16-byte aligned, ranges that wrap or cross the physical view, a source overlapping what is written.
namespace n_827FF840 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4Copy1K)) [[unlikely]] return false;
  const uint32_t dst = ctx.r3.u32, src = ctx.r4.u32;
  if (((dst | src) & 15u) != 0) [[unlikely]] return false;
  const uint32_t w0 = dst & ~31u, wlen = dst + 1024u - w0;
  if (!detail::Straight(w0, wlen) || !detail::Straight(src, 1024)) [[unlikely]] return false;
  if (pgr4::Overlap(w0, wlen, src, 1024)) [[unlikely]] return false;
  s.Hand(kP4Copy1K, 1024);
  if (!s.Note(w0, wlen)) [[unlikely]] return true;
  const uint8_t* const p = ::banjo::hot::Raw(base, src);
  if (w0 != dst) std::memset(::banjo::hot::Raw(base, w0), 0, dst - w0);
  std::memcpy(::banjo::hot::Raw(base, dst), p, 1024);
  ::banjo::hot::Card(base, w0, wlen);
  ctx.r3.s64 = ctx.r3.s64 + 1024;
  ctx.r4.s64 = ctx.r4.s64 + 1024;
  ctx.r6.s64 = 176;
  ctx.r7.s64 = 192;
  ctx.r8.s64 = 208;
  ctx.r9.s64 = 224;
  using katamari::LoadV;
  using katamari::PutV;
  const uint8_t* const q = p + 768;
  PutV(ctx.v0, LoadV(q));
  PutV(ctx.v13, LoadV(q + 16));
  PutV(ctx.v12, LoadV(q + 32));
  PutV(ctx.v11, LoadV(q + 48));
  PutV(ctx.v10, LoadV(q + 64));
  PutV(ctx.v9, LoadV(q + 80));
  PutV(ctx.v8, LoadV(q + 96));
  PutV(ctx.v7, LoadV(q + 112));
  PutV(ctx.v6, LoadV(q + 128));
  PutV(ctx.v5, LoadV(q + 144));
  PutV(ctx.v4, LoadV(q + 160));
  PutV(ctx.v3, LoadV(q + 176));
  PutV(ctx.v2, LoadV(q + 192));
  PutV(ctx.v1, LoadV(q + 208));
  return true;
}

}  // namespace n_827FF840

// sub_82929768 - the audio thread's deinterleave with a gain ramp: r3 = a stream object. Its source is n frames of
// four floats from +0 + 4 * (byte +13 * word +8), its destination four planar channels 1 KB apart from +20 + 4 * word
// +28, n = min(+4 - +8, +24 - +28) (a signed compare). Each frame's four samples are multiplied by the gain f0 (from
// +36) and the gain steps by (float(+40) - gain) / float(+24 - +28) after every frame (fdivs, fmuls, fadds as the
// generated code computes them, with the flush mode off as the original sets it). Then +8 = min((source end - +0) /
// (4 * byte +13), +4), +28 = min((destination end - +20) / 4, +24), +36 = the gain; the stack doubleword r1 - 16
// keeps the sign-extended frame count (the original's fcfid goes through it). No register is written back (the copy
// writes none: all dead). Declined: a zero byte +13 (the original's divide; trap), n < 1 (the original's do-while would
// run 2^32 times) or over 2^20, ranges that wrap or cross the physical view, and any overlap between the destination,
// the source, the object's 44 bytes and the stack doubleword (the original reads the object and the source between its
// stores).
namespace n_82929768 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4Deinterleave)) [[unlikely]] return false;
  const uint32_t obj = ctx.r3.u32, sp = ctx.r1.u32;
  if (!detail::Straight(obj, 44) || !detail::Straight(sp - 16u, 8)) [[unlikely]] return false;
  if (pgr4::Overlap(obj, 44, sp - 16u, 8)) [[unlikely]] return false;
  const uint32_t w0 = pgr4::GetW(base, obj), w4 = pgr4::GetW(base, obj + 4), w8 = pgr4::GetW(base, obj + 8);
  const uint8_t b13 = *::banjo::hot::Raw(base, obj + 13);
  const uint32_t w20 = pgr4::GetW(base, obj + 20), w24 = pgr4::GetW(base, obj + 24), w28 = pgr4::GetW(base, obj + 28);
  if (b13 == 0) [[unlikely]] return false;
  const uint64_t avail = uint64_t(w4) - uint64_t(w8), room = uint64_t(w24) - uint64_t(w28);
  const uint64_t cnt = int32_t(uint32_t(avail)) < int32_t(uint32_t(room)) ? avail : room;
  const int32_t n = int32_t(uint32_t(cnt));
  if (n < 1 || n > (1 << 20)) [[unlikely]] return false;
  const uint32_t in0 = (uint32_t(int64_t(int32_t(uint32_t(b13))) * int64_t(int32_t(w8))) << 2) + w0;
  const uint32_t out0 = (w28 << 2) + w20;
  const uint32_t in_len = uint32_t(n) * 16u, out_len = 3072u + uint32_t(n) * 4u;
  if (!detail::Straight(in0, in_len) || !detail::Straight(out0, out_len)) [[unlikely]] return false;
  if (pgr4::Overlap(out0, out_len, in0, in_len) || pgr4::Overlap(out0, out_len, obj, 44) ||
      pgr4::Overlap(out0, out_len, sp - 16u, 8) || pgr4::Overlap(in0, in_len, sp - 16u, 8)) [[unlikely]]
    return false;
  s.Hand(kP4Deinterleave, uint32_t(n));
  auto f32 = [&](uint32_t a) {
    const uint32_t w = pgr4::GetW(base, a);
    float f;
    std::memcpy(&f, &w, 4);
    return f;
  };
  auto put = [&](uint32_t a, double v) {
    const float f = float(v);
    uint32_t w;
    std::memcpy(&w, &f, 4);
    pgr4::PutW(base, a, w);
  };
  ctx.fpscr.disableFlushMode();
  double f0 = double(f32(obj + 36));
  const int64_t frames = int64_t(int32_t(uint32_t(room)));
  double f13 = double(f32(obj + 40));
  f13 = REX_FSUBS(f13, f0);
  if (!s.Note(sp - 16u, 8)) [[unlikely]] return true;
  pgr4::PutW(base, sp - 16u, uint32_t(uint64_t(frames) >> 32));
  pgr4::PutW(base, sp - 12u, uint32_t(uint64_t(frames)));
  double f12 = double(frames);
  f12 = double(float(f12));
  f13 = REX_FDIVS(f13, f12);
  for (uint32_t k = 0; k < 4; ++k)
    if (!s.Note(out0 + 1024u * k, uint32_t(n) * 4u)) [[unlikely]] return true;
  uint32_t ip = in0, op = out0;
  for (int32_t i = 0; i < n; ++i) {
    double v = REX_FMULS(double(f32(ip + 12)), f0);
    put(op + 3072, v);
    v = REX_FMULS(double(f32(ip + 8)), f0);
    put(op + 2048, v);
    v = REX_FMULS(double(f32(ip + 4)), f0);
    put(op + 1024, v);
    v = REX_FMULS(double(f32(ip)), f0);
    put(op, v);
    ip += 16;
    op += 4;
    f0 = REX_FADDS(f13, f0);
  }
  ::banjo::hot::Card(base, out0, out_len);
  const uint32_t used = rex::ppc::divwu(ip - w0, uint32_t(b13) << 2);
  const uint32_t new8 = used < w4 ? used : w4;
  const uint32_t filled = (op - w20) >> 2;
  const uint32_t new28 = filled < w24 ? filled : w24;
  if (!s.Note(obj + 8, 4)) [[unlikely]] return true;
  pgr4::PutW(base, obj + 8, new8);
  if (!s.Note(obj + 36, 4)) [[unlikely]] return true;
  put(obj + 36, f0);
  if (!s.Note(obj + 28, 4)) [[unlikely]] return true;
  pgr4::PutW(base, obj + 28, new28);
  ::banjo::hot::Card(base, obj + 8, 32);
  return true;
}

}  // namespace n_82929768

namespace pgr4 {

// A guest vector at a 16-byte aligned address as the generated code holds it (lvx: REX_BSWAP128), as floats.
[[gnu::always_inline]] inline simde__m128 LoadPs(uint8_t* base, uint32_t a) {
  return simde_mm_castsi128_ps(katamari::LoadV(::banjo::hot::Raw(base, a & ~15u)));
}
[[gnu::always_inline]] inline void PutPs(PPCVRegister& r, simde__m128 v) { simde_mm_store_ps(r.f32, v); }
// cr6 of a record-form vector compare (as the generated code sets it) to the bit the copies take: r3 = 1 unless every
// lane of v is all ones ((~((lt << 7) | (gt << 6) | (eq << 5) | (so << 4)) >> 7) & 1).
[[gnu::always_inline]] inline uint64_t NotAllTrue(simde__m128 v) {
  PPCCRRegister cr6{};
  cr6.setFromMask(v, 0xF);
  const uint64_t r11 = ~((uint64_t(cr6.lt) << 7) | (uint64_t(cr6.gt) << 6) | (uint64_t(cr6.eq) << 5) |
                         (uint64_t(cr6.so) << 4));
  return (uint32_t(r11) >> 7) & 0x1u;
}

}  // namespace pgr4

// sub_822C2278 - a bound against the six planes of two global tables (0x82A80FE0: six vectors dotted with v1 over all
// four lanes, 0x82A80F80: six dotted with v2 over three, vmsum4fp128 / vmsum3fp128 as the generated code computes them,
// simde_mm_dp_ps 0xFF / 0xEF, with the flush mode on as the original sets it), merged by vrlimi, compared (vcmpgtfp)
// and reduced: r3 = 1 unless every plane passes. The statements of the copy in its order on locals (no register file
// traffic); the zero word the original stores at r1 - 16 between its loads, the registers it leaves (r9, r10, v0,
// v3-v13). Declined: a stack word inside the tables (the loads after it would read it).
namespace n_822C2278 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4Planes6)) [[unlikely]] return false;
  const uint32_t sp = ctx.r1.u32;
  if (!detail::Straight(sp - 16u, 4) || pgr4::Overlap(sp - 16u, 4, 0x82A80F80u, 0xC0u)) [[unlikely]] return false;
  s.Hand(kP4Planes6, 0);
  using pgr4::LoadPs;
  constexpr uint32_t t1 = 0x82A80FE0u, t2 = 0x82A80F80u;
  const simde__m128 a1 = simde_mm_load_ps(ctx.v1.f32), a2 = simde_mm_load_ps(ctx.v2.f32);
  const simde__m128 l48 = LoadPs(base, t1 + 48), l0 = LoadPs(base, t1);
  ctx.fpscr.enableFlushMode();
  const simde__m128 v10 = simde_mm_dp_ps(l48, a1, 0xFF);
  simde__m128 v7 = simde_mm_dp_ps(l0, a1, 0xFF);
  if (!s.Note(sp - 16u, 4)) [[unlikely]] return true;
  pgr4::PutW(base, sp - 16u, 0);
  simde__m128 v9 = simde_mm_dp_ps(LoadPs(base, t1 + 32), a1, 0xFF);
  const simde__m128 v8 = simde_mm_dp_ps(LoadPs(base, t1 + 16), a1, 0xFF);
  const simde__m128 v6 = simde_mm_dp_ps(LoadPs(base, t2 + 48), a2, 0xEF);
  simde__m128 v3 = simde_mm_dp_ps(LoadPs(base, t2), a2, 0xEF);
  simde__m128 v5 = simde_mm_dp_ps(LoadPs(base, t2 + 32), a2, 0xEF);
  v9 = simde_mm_blend_ps(v9, simde_mm_permute_ps(v10, 57), 4);
  const simde__m128 v4 = simde_mm_dp_ps(LoadPs(base, t2 + 16), a2, 0xEF);
  v7 = simde_mm_blend_ps(v7, simde_mm_permute_ps(v8, 57), 4);
  const simde__m128 v31 = simde_mm_dp_ps(LoadPs(base, t1 + 80), a1, 0xFF);
  v7 = simde_mm_blend_ps(v7, simde_mm_permute_ps(v9, 78), 3);
  simde__m128 v13 = simde_mm_dp_ps(LoadPs(base, t1 + 64), a1, 0xFF);
  v5 = simde_mm_blend_ps(v5, simde_mm_permute_ps(v6, 57), 4);
  const simde__m128 v12 = simde_mm_dp_ps(LoadPs(base, t2 + 80), a2, 0xEF);
  v3 = simde_mm_blend_ps(v3, simde_mm_permute_ps(v4, 57), 4);
  simde__m128 v0 = simde_mm_dp_ps(LoadPs(base, t2 + 64), a2, 0xEF);
  v3 = simde_mm_blend_ps(v3, simde_mm_permute_ps(v5, 78), 3);
  v13 = simde_mm_blend_ps(v13, simde_mm_permute_ps(v31, 57), 4);
  v0 = simde_mm_blend_ps(v0, simde_mm_permute_ps(v12, 57), 4);
  v0 = simde_mm_cmpgt_ps(v0, v13);
  v13 = simde_mm_cmpgt_ps(v3, v7);
  v0 = simde_mm_castsi128_ps(simde_mm_or_si128(simde_mm_castps_si128(v13), simde_mm_castps_si128(v0)));
  const simde__m128 v11 = simde_mm_castsi128_ps(simde_mm_set1_epi32(0));
  v0 = simde_mm_cmpeq_ps(v0, v11);
  ctx.r3.u64 = pgr4::NotAllTrue(v0);
  ctx.r9.s64 = 64;
  ctx.r10.s64 = int64_t(-2102919168) + 3968;
  using pgr4::PutPs;
  PutPs(ctx.v0, v0);
  PutPs(ctx.v3, v3);
  PutPs(ctx.v4, v4);
  PutPs(ctx.v5, v5);
  PutPs(ctx.v6, v6);
  PutPs(ctx.v7, v7);
  PutPs(ctx.v8, v8);
  PutPs(ctx.v9, v9);
  PutPs(ctx.v10, v10);
  PutPs(ctx.v11, v11);
  PutPs(ctx.v12, v12);
  PutPs(ctx.v13, v13);
  return true;
}

}  // namespace n_822C2278

// sub_822C2198 - the same test against an object's own twelve vectors (r3 + 80 .. + 256, six dotted with v1 over all
// lanes, six with v2 over three), the statements of the copy in its order on locals; the zero word at r1 - 16 after
// the last load; r4-r9 the offsets it leaves, v0-v13 its vectors. Declined: ranges that wrap or cross the physical view.
namespace n_822C2198 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4Planes12)) [[unlikely]] return false;
  const uint32_t o = ctx.r3.u32, sp = ctx.r1.u32;
  const uint32_t lo = (o + 80u) & ~15u, hi = ((o + 256u) & ~15u) + 16u;
  if (!detail::Straight(lo, hi - lo) || !detail::Straight(sp - 16u, 4)) [[unlikely]] return false;
  s.Hand(kP4Planes12, 0);
  using pgr4::LoadPs;
  const simde__m128 a1 = simde_mm_load_ps(ctx.v1.f32), a2 = simde_mm_load_ps(ctx.v2.f32);
  simde__m128 v0 = LoadPs(base, o + 128), v13 = LoadPs(base, o + 112), v12 = LoadPs(base, o + 96);
  simde__m128 v11 = LoadPs(base, o + 80), v10 = LoadPs(base, o + 224), v9 = LoadPs(base, o + 208);
  simde__m128 v8 = LoadPs(base, o + 192), v7 = LoadPs(base, o + 176);
  ctx.fpscr.enableFlushMode();
  v0 = simde_mm_dp_ps(v0, a1, 0xFF);
  simde__m128 v6 = LoadPs(base, o + 160);
  v7 = simde_mm_dp_ps(v7, a2, 0xEF);
  simde__m128 v4 = LoadPs(base, o + 144);
  v13 = simde_mm_dp_ps(v13, a1, 0xFF);
  v11 = simde_mm_dp_ps(v11, a1, 0xFF);
  simde__m128 v3 = LoadPs(base, o + 256);
  v10 = simde_mm_dp_ps(v10, a2, 0xEF);
  v9 = simde_mm_dp_ps(v9, a2, 0xEF);
  v8 = simde_mm_dp_ps(v8, a2, 0xEF);
  v12 = simde_mm_dp_ps(v12, a1, 0xFF);
  v6 = simde_mm_dp_ps(v6, a1, 0xFF);
  v4 = simde_mm_dp_ps(v4, a1, 0xFF);
  const simde__m128 v1 = LoadPs(base, o + 240);
  v3 = simde_mm_dp_ps(v3, a2, 0xEF);
  if (!s.Note(sp - 16u, 4)) [[unlikely]] return true;
  pgr4::PutW(base, sp - 16u, 0);
  simde__m128 v2 = simde_mm_dp_ps(v1, a2, 0xEF);
  v13 = simde_mm_blend_ps(v13, simde_mm_permute_ps(v0, 57), 4);
  v9 = simde_mm_blend_ps(v9, simde_mm_permute_ps(v10, 57), 4);
  v7 = simde_mm_blend_ps(v7, simde_mm_permute_ps(v8, 57), 4);
  v11 = simde_mm_blend_ps(v11, simde_mm_permute_ps(v12, 57), 4);
  v4 = simde_mm_blend_ps(v4, simde_mm_permute_ps(v6, 57), 4);
  v7 = simde_mm_blend_ps(v7, simde_mm_permute_ps(v9, 78), 3);
  v11 = simde_mm_blend_ps(v11, simde_mm_permute_ps(v13, 78), 3);
  v2 = simde_mm_blend_ps(v2, simde_mm_permute_ps(v3, 57), 4);
  v13 = simde_mm_cmpgt_ps(v7, v11);
  v0 = simde_mm_cmpgt_ps(v2, v4);
  v0 = simde_mm_castsi128_ps(simde_mm_or_si128(simde_mm_castps_si128(v13), simde_mm_castps_si128(v0)));
  const simde__m128 v5 = simde_mm_castsi128_ps(simde_mm_set1_epi32(0));
  v0 = simde_mm_cmpeq_ps(v0, v5);
  ctx.r3.u64 = pgr4::NotAllTrue(v0);
  ctx.r4.s64 = 176;
  ctx.r5.s64 = 192;
  ctx.r6.s64 = 208;
  ctx.r7.s64 = 224;
  ctx.r8.s64 = 240;
  ctx.r9.s64 = 256;
  using pgr4::PutPs;
  PutPs(ctx.v0, v0);
  PutPs(ctx.v1, v1);
  PutPs(ctx.v2, v2);
  PutPs(ctx.v3, v3);
  PutPs(ctx.v4, v4);
  PutPs(ctx.v5, v5);
  PutPs(ctx.v6, v6);
  PutPs(ctx.v7, v7);
  PutPs(ctx.v8, v8);
  PutPs(ctx.v9, v9);
  PutPs(ctx.v10, v10);
  PutPs(ctx.v11, v11);
  PutPs(ctx.v12, v12);
  PutPs(ctx.v13, v13);
  return true;
}

}  // namespace n_822C2198

namespace pgr4 {

// lvlx (the generated code's REX_SHUFFLE_TABLE form) then vspltw 0 (shuffle 0xFF): the word at a in all four lanes.
#define PGR4_LVLX_SPLAT(t)                                                                                          \
  simde_mm_castsi128_ps(simde_mm_shuffle_epi32(                                                                     \
      REX_SHUFFLE_TABLE(simde_mm_load_si128((simde__m128i*)REX_RAW_ADDR((t) & ~0xFu)),                             \
                        &::rex::ppc::VectorMaskL[((t) & 0xFu) * 16]),                                               \
      0xFF))
#define PGR4_LVLX(t)                                                                                                \
  REX_SHUFFLE_TABLE(simde_mm_load_si128((simde__m128i*)REX_RAW_ADDR((t) & ~0xFu)),                                 \
                    &::rex::ppc::VectorMaskL[((t) & 0xFu) * 16])
[[gnu::always_inline]] inline void StorePs(uint8_t* base, uint32_t a, simde__m128 v) {
  katamari::StoreV(::banjo::hot::Raw(base, a & ~15u), simde_mm_castps_si128(v));
}
[[gnu::always_inline]] inline simde__m128 SignMask() { return simde_mm_castsi128_ps(simde_mm_set1_epi32(int(0x80000000u))); }
[[gnu::always_inline]] inline simde__m128 Zero() { return simde_mm_castsi128_ps(simde_mm_set1_epi32(0)); }

}  // namespace pgr4

// sub_82855030 - updates n 112-byte records (r3 = the owner: n at +16, the records at the word +8, read again for
// every record; its vectors +192, +208, +224): for each record the vector at +80 = select(v12 = 0, -(+208) in lane 2,
// splat(+96) > 0) + (+32) * dot3((+224 - +48) * +192, +32) * splat(+96) (vsubfp, vmulfp, vmsum3fp128, vmaddfp as the
// generated code computes them, flush on as the original sets it in the loop). The copy's statements in order on
// locals; registers as it leaves them (r5-r9, v7-v13; with n = 0 r8, r9, v7-v9, v11-v13 and no flush change).
// Declined: over 65536 records, ranges that wrap or cross the physical view, records over the owner's word +8.
namespace n_82855030 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4ParticlesA)) [[unlikely]] return false;
  const uint32_t o = ctx.r3.u32;
  if (!detail::Straight(o + 8u, 4) || !detail::Straight(o + 16u, 4) || !detail::Straight((o + 192u) & ~15u, 48))
    [[unlikely]]
    return false;
  const uint32_t n = pgr4::GetW(base, o + 16);
  const uint32_t recs = pgr4::GetW(base, o + 8);
  if (n > 65536u) [[unlikely]] return false;
  if (n) {
    const uint32_t lo = recs & ~15u, len = 112u * (n - 1u) + 112u + 16u;
    if (!detail::Straight(lo, len) || pgr4::Overlap(lo, len, o + 8u, 4)) [[unlikely]] return false;
  }
  s.Hand(kP4ParticlesA, n);
  using pgr4::LoadPs;
  const simde__m128 v12 = pgr4::Zero();
  const simde__m128 neg = simde_mm_xor_ps(LoadPs(base, o + 208), pgr4::SignMask());
  const simde__m128 v9 = LoadPs(base, o + 224), v8 = LoadPs(base, o + 192);
  const simde__m128 v7 = simde_mm_blend_ps(v12, simde_mm_permute_ps(neg, 228), 4);
  using pgr4::PutPs;
  if (n == 0) {
    ctx.r8.s64 = 192;
    ctx.r9.s64 = 224;
    PutPs(ctx.v7, v7);
    PutPs(ctx.v8, v8);
    PutPs(ctx.v9, v9);
    PutPs(ctx.v11, v7);
    PutPs(ctx.v12, v12);
    PutPs(ctx.v13, v12);
    return true;
  }
  simde__m128 v10{}, v11{}, v13{};
  ctx.fpscr.enableFlushMode();
  uint32_t rec = recs;
  for (uint32_t i = 0; i < n; ++i, rec += 112u) {
    v11 = simde_mm_sub_ps(v9, LoadPs(base, rec + 48));
    simde__m128 v0 = LoadPs(base, rec + 32);
    const uint32_t t = rec + 96u;
    v13 = PGR4_LVLX_SPLAT(t);
    v10 = simde_mm_cmpgt_ps(v13, v12);
    v11 = simde_mm_mul_ps(v11, v8);
    v10 = simde_mm_castsi128_ps(simde_mm_or_si128(
        simde_mm_andnot_si128(simde_mm_castps_si128(v10), simde_mm_castps_si128(v12)),
        simde_mm_and_si128(simde_mm_castps_si128(v10), simde_mm_castps_si128(v7))));
    v11 = simde_mm_dp_ps(v11, v0, 0xEF);
    v0 = simde_mm_mul_ps(v0, v11);
    v0 = simde_mm_mul_ps(v0, v13);
    v0 = simde_mm_add_ps(v10, v0);
    const uint32_t ea = (rec + 80u) & ~15u;
    if (!s.Note(ea, 16)) [[unlikely]] return true;
    pgr4::StorePs(base, ea, v0);
    ::banjo::hot::Card(base, ea, 16);
  }
  ctx.r5.s64 = 48;
  ctx.r6.s64 = 32;
  ctx.r7.s64 = 96;
  ctx.r8.s64 = 80;
  ctx.r9.s64 = int64_t(112) * int64_t(n);
  PutPs(ctx.v7, v7);
  PutPs(ctx.v8, v8);
  PutPs(ctx.v9, v9);
  PutPs(ctx.v10, v10);
  PutPs(ctx.v11, v11);
  PutPs(ctx.v12, v12);
  PutPs(ctx.v13, v13);
  return true;
}

}  // namespace n_82855030

// sub_828550E8 - the integration step of the same records: f1 = the step. The original moves three floats into vectors
// through the stack word r1 - 16 (stfs then lvlx + vspltw: (+32 of the table 0x82C97E48) + 1, f1 * f1, 1 / f1; fadds /
// fmuls / fdivs as the generated code computes them, flush off as the original sets it), then for each of n records
// (n at +16 of r3, the records at the word +8, read again for every record): +16 = the old +0, +0 = +80 * (f1 * f1) +
// (+16 * c - +0 * k) (vmulfp, vnmsubfp, vxor, vmaddfp as the generated code computes them, flush on), +48 = (+0 new -
// +0 old) * (1 / f1). The copy's statements in order on locals; the stack word left as the last stfs left it; registers
// as the copy leaves them (f13, r6-r9, v0, v7-v13; with n = 0 f13, r6-r9, v0, v8-v13). Declined: over 65536 records,
// ranges that wrap or cross the physical view, records over the owner's word +8 or the stack word.
namespace n_828550E8 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4ParticlesB)) [[unlikely]] return false;
  const uint32_t o = ctx.r3.u32, sp = ctx.r1.u32;
  const uint32_t w = sp - 16u;
  if (!detail::Straight(o + 8u, 12) || !detail::Straight(w & ~15u, 16)) [[unlikely]] return false;
  if (pgr4::Overlap(w & ~15u, 16, 0x82C97E60u, 16u)) [[unlikely]] return false;  // the table word's line (+32)
  const uint32_t n = pgr4::GetW(base, o + 16);
  const uint32_t recs = pgr4::GetW(base, o + 8);
  if (n > 65536u) [[unlikely]] return false;
  if (n) {
    const uint32_t lo = recs & ~15u, len = 112u * n + 16u;
    if (!detail::Straight(lo, len) || pgr4::Overlap(lo, len, o + 8u, 4) || pgr4::Overlap(lo, len, w & ~15u, 16))
      [[unlikely]]
      return false;
  }
  s.Hand(kP4ParticlesB, n);
  auto stfs = [&](double v) {
    const float f = float(v);
    uint32_t bits;
    std::memcpy(&bits, &f, 4);
    pgr4::PutW(base, w, bits);
  };
  if (!s.Note(w, 4)) [[unlikely]] return true;
  const uint32_t a = 0x82C97E48u;
  ctx.fpscr.disableFlushMode();
  PPCRegister temp{};
  temp.u32 = REX_RO_U32(0x82258A24, 0x3F800000);
  double f0 = double(temp.f32);
  double f13 = double(REX_LOAD_D_F32(a, 32));
  f13 = REX_FADDS(f13, f0);
  stfs(f13);
  const simde__m128 v11 = PGR4_LVLX_SPLAT(w);
  const double f1 = ctx.f1.f64;
  f13 = REX_FMULS_L(f1, f1);
  f0 = REX_FDIVS_L(f0, f1);
  const simde__m128i raw_v0 = PGR4_LVLX(a + 32u);
  const simde__m128 v10 = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(raw_v0, 0xFF));
  stfs(f13);
  const simde__m128i raw_v13 = PGR4_LVLX(w);
  const simde__m128 v9 = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(raw_v13, 0xFF));
  stfs(f0);
  const simde__m128i raw_v12 = PGR4_LVLX(w);
  const simde__m128 v8 = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(raw_v12, 0xFF));
  ctx.f13.f64 = f13;
  ctx.r6.s64 = ctx.r1.s64 + -16;
  ctx.r7.s64 = ctx.r1.s64 + -16;
  using pgr4::PutPs;
  using katamari::PutV;
  if (n == 0) {
    ctx.r8.s64 = ctx.r1.s64 + -16;
    ctx.r9.s64 = 32;
    PutV(ctx.v0, raw_v0);
    PutPs(ctx.v8, v8);
    PutPs(ctx.v9, v9);
    PutPs(ctx.v10, v10);
    PutPs(ctx.v11, v11);
    PutV(ctx.v12, raw_v12);
    PutV(ctx.v13, raw_v13);
    return true;
  }
  const simde__m128 v7 = pgr4::SignMask();
  simde__m128 v0{}, v12{}, v13{};
  uint64_t r8 = 0;
  for (uint32_t i = 0; i < n; ++i) {
    const uint64_t r11 = uint64_t(pgr4::GetW(base, o + 8)) + uint64_t(112) * i;
    r8 = r11 + 16;
    const uint32_t e = uint32_t(r11);
    const simde__m128i raw = simde_mm_loadu_si128((const simde__m128i*)::banjo::hot::Raw(base, e & ~15u));
    v0 = simde_mm_castsi128_ps(katamari::Reverse16(raw));
    v13 = pgr4::LoadPs(base, e + 80u);
    v12 = pgr4::LoadPs(base, uint32_t(r8));
    ctx.fpscr.enableFlushMode();
    v12 = simde_mm_mul_ps(v12, v10);
    if (!s.Note(uint32_t(r8) & ~15u, 16)) [[unlikely]] return true;
    simde_mm_storeu_si128((simde__m128i*)::banjo::hot::Raw(base, uint32_t(r8) & ~15u), raw);
    ::banjo::hot::Card(base, uint32_t(r8) & ~15u, 16);
    v12 = REX_VNMSUBFP(v0, v11, v12);
    v12 = simde_mm_castsi128_ps(simde_mm_xor_si128(simde_mm_castps_si128(v12), simde_mm_castps_si128(v7)));
    v13 = REX_VMADDFP(v13, v9, v12);
    v0 = simde_mm_sub_ps(v13, v0);
    if (!s.Note(e & ~15u, 16)) [[unlikely]] return true;
    pgr4::StorePs(base, e, v13);
    ::banjo::hot::Card(base, e & ~15u, 16);
    v0 = simde_mm_mul_ps(v0, v8);
    if (!s.Note((e + 48u) & ~15u, 16)) [[unlikely]] return true;
    pgr4::StorePs(base, e + 48u, v0);
    ::banjo::hot::Card(base, (e + 48u) & ~15u, 16);
  }
  ctx.r6.s64 = 80;
  ctx.r7.s64 = 48;
  ctx.r8.u64 = r8;
  ctx.r9.s64 = int64_t(112) * int64_t(n);
  PutPs(ctx.v0, v0);
  PutPs(ctx.v7, v7);
  PutPs(ctx.v8, v8);
  PutPs(ctx.v9, v9);
  PutPs(ctx.v10, v10);
  PutPs(ctx.v11, v11);
  PutPs(ctx.v12, v12);
  PutPs(ctx.v13, v13);
  return true;
}

}  // namespace n_828550E8

// sub_826E1EB8 - a 4x4 float product of two matrices at any alignment, stored at any alignment: r3 = destination,
// r4 = the first operand, r5 = the second (each read with lvx / lvsl / vperm, the last line at +63; transposed with
// vmrghw / vmrglw; sixteen vmsum4fp128, simde_mm_dp_ps 0xFF as the generated code computes them, flush on as the
// original sets it; merged with vmrghw; stored with lvsr / vperm and sixteen stvewx). Every load comes before the first
// store, as in the original. The copy's statements in its order on locals (the permutes and lanes through its own
// macros, so every alignment is the original's); registers as it leaves them (r4-r10, v0-v13). Declined: ranges that
// wrap or cross the physical view.
namespace n_826E1EB8 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4MatUnaligned)) [[unlikely]] return false;
  const uint32_t d = ctx.r3.u32, a = ctx.r4.u32, b = ctx.r5.u32;
  if (!detail::Straight(a & ~15u, ((a + 63u) & ~15u) + 16u - (a & ~15u)) ||
      !detail::Straight(b & ~15u, ((b + 63u) & ~15u) + 16u - (b & ~15u)) ||
      !detail::Straight(d & ~3u, ((d + 60u) & ~3u) + 4u - (d & ~3u))) [[unlikely]]
    return false;
  s.Hand(kP4MatUnaligned, 64);
  using vi = simde__m128i;
  auto L = [&](uint32_t x) { return REX_BSWAP128(simde_mm_load_si128((const vi*)REX_RAW_ADDR(x & ~0xFu))); };
  auto P = [](vi x, vi y, vi c) { return rex::ppc::simde_mm_perm_epi8_(x, y, c); };
  using katamari::Dp;
  vi v6 = L(b);
  vi v0 = simde_mm_load_si128((const vi*)&::rex::ppc::VectorShiftTableL[(b & 0xFu) * 16]);
  vi v7 = simde_mm_load_si128((const vi*)&::rex::ppc::VectorShiftTableL[(a & 0xFu) * 16]);
  vi v2 = L(a);
  vi v13 = L(b + 16u);
  vi v12 = L(b + 32u);
  v6 = P(v6, v13, v0);
  vi v11 = L(b + 48u);
  vi v5 = P(v13, v12, v0);
  vi v3 = L(b + 63u);
  vi v4 = P(v12, v11, v0);
  v3 = P(v11, v3, v0);
  vi v10 = L(a + 16u);
  vi v9 = L(a + 32u);
  v0 = P(v2, v10, v7);
  vi v8 = L(a + 48u);
  v13 = P(v10, v9, v7);
  vi v1 = L(a + 63u);
  v12 = P(v9, v8, v7);
  v11 = P(v8, v1, v7);
  v9 = simde_mm_unpackhi_epi32(v4, v6);
  v8 = simde_mm_unpackhi_epi32(v3, v5);
  v7 = simde_mm_unpacklo_epi32(v4, v6);
  v6 = simde_mm_unpacklo_epi32(v3, v5);
  v10 = simde_mm_unpackhi_epi32(v8, v9);
  v9 = simde_mm_unpacklo_epi32(v8, v9);
  v8 = simde_mm_unpackhi_epi32(v6, v7);
  v7 = simde_mm_unpacklo_epi32(v6, v7);
  ctx.fpscr.enableFlushMode();
  v6 = Dp(v0, v10);
  v3 = Dp(v0, v9);
  const vi v31 = Dp(v0, v8);
  v0 = Dp(v0, v7);
  v5 = Dp(v13, v10);
  v2 = Dp(v13, v9);
  const vi v30 = Dp(v13, v7);
  v13 = Dp(v13, v8);
  v4 = Dp(v12, v10);
  v1 = Dp(v12, v9);
  const vi v29 = Dp(v12, v7);
  v10 = Dp(v11, v10);
  v9 = Dp(v11, v9);
  v12 = Dp(v12, v8);
  v7 = Dp(v11, v7);
  v11 = Dp(v11, v8);
  v8 = simde_mm_unpackhi_epi32(v31, v6);
  v0 = simde_mm_unpackhi_epi32(v0, v3);
  v6 = simde_mm_unpackhi_epi32(v30, v2);
  v5 = simde_mm_unpackhi_epi32(v13, v5);
  v13 = simde_mm_unpackhi_epi32(v0, v8);
  v0 = simde_mm_load_si128((const vi*)&::rex::ppc::VectorShiftTableR[(d & 0xFu) * 16]);
  v3 = simde_mm_unpackhi_epi32(v29, v1);
  v13 = REX_VPERM1(v13, v0);
  v4 = simde_mm_unpackhi_epi32(v12, v4);
  v9 = simde_mm_unpackhi_epi32(v7, v9);
  v10 = simde_mm_unpackhi_epi32(v11, v10);
  v12 = simde_mm_unpackhi_epi32(v6, v5);
  v11 = simde_mm_unpackhi_epi32(v3, v4);
  v10 = simde_mm_unpackhi_epi32(v9, v10);
  v12 = REX_VPERM1(v12, v0);
  v11 = REX_VPERM1(v11, v0);
  v0 = REX_VPERM1(v10, v0);
  PPCVRegister q13, q12, q11, q0;
  katamari::PutV(q13, v13);
  katamari::PutV(q12, v12);
  katamari::PutV(q11, v11);
  katamari::PutV(q0, v0);
  const PPCVRegister* const src[4] = {&q13, &q12, &q11, &q0};
  for (uint32_t k = 0; k < 16; ++k) {
    const uint32_t ea = (d + 4u * k) & ~0x3u;
    if (!s.Note(ea, 4)) [[unlikely]] return true;
    pgr4::PutW(base, ea, REX_LANE_U32(*src[k >> 2], 3 - ((ea & 0xF) >> 2)));
    ::banjo::hot::Card(base, ea, 4);
  }
  ctx.r4.s64 = ctx.r3.s64 + 32;
  ctx.r5.s64 = ctx.r3.s64 + 28;
  ctx.r6.s64 = ctx.r3.s64 + 24;
  ctx.r7.s64 = ctx.r3.s64 + 20;
  ctx.r8.s64 = ctx.r3.s64 + 16;
  ctx.r9.s64 = ctx.r3.s64 + 12;
  ctx.r10.s64 = ctx.r3.s64 + 8;
  using katamari::PutV;
  PutV(ctx.v0, v0);
  PutV(ctx.v1, v1);
  PutV(ctx.v2, v2);
  PutV(ctx.v3, v3);
  PutV(ctx.v4, v4);
  PutV(ctx.v5, v5);
  PutV(ctx.v6, v6);
  PutV(ctx.v7, v7);
  PutV(ctx.v8, v8);
  PutV(ctx.v9, v9);
  PutV(ctx.v10, v10);
  PutV(ctx.v11, v11);
  PutV(ctx.v12, v12);
  PutV(ctx.v13, v13);
  return true;
}

}  // namespace n_826E1EB8

namespace pgr4 {
[[gnu::always_inline]] inline simde__m128 F(simde__m128i v) { return simde_mm_castsi128_ps(v); }
[[gnu::always_inline]] inline simde__m128i I(simde__m128 v) { return simde_mm_castps_si128(v); }
// vsel(a, b, m): b where m, a elsewhere (the generated code's or(andnot(m, a), and(m, b))).
[[gnu::always_inline]] inline simde__m128 Sel(simde__m128 a, simde__m128 b, simde__m128 m) {
  return F(simde_mm_or_si128(simde_mm_andnot_si128(I(m), I(a)), simde_mm_and_si128(I(m), I(b))));
}
// lvx at a 16-byte aligned address, through the generated code's own address macro (every alignment and the physical
// view as the copy has them).
#define PGR4_LVX(t) REX_BSWAP128(simde_mm_load_si128((const simde__m128i*)REX_RAW_ADDR((t) & ~0xFu)))
#define PGR4_STVX(t, v)                                                                                             \
  do {                                                                                                              \
    const uint32_t pgr4_ea_ = (t) & ~0xFu;                                                                          \
    if (!s.Note(pgr4_ea_, 16)) [[unlikely]] return true;                                                           \
    ::banjo::hot::Card(base, pgr4_ea_, 16);                                                                         \
    simde_mm_store_si128((simde__m128i*)REX_RAW_ADDR(pgr4_ea_), REX_BSWAP128(v));                                  \
  } while (0)
}  // namespace pgr4

// sub_828551B8 - the main thread's distance constraints: r4 passes over the r3 + 248 constraints (12 bytes each at the
// word +240: two 16-bit particle numbers, the rest length, the stiffness; particles 112 bytes each at the word +8, their
// inverse mass at +96). Each constraint moves its two particles' positions along their difference by the stiffness
// times the error over the distance (vrsqrtefp and vrefp with one Newton step each, vmsum3fp128, the selects against
// the two thresholds of 0x8224F350 / 0x8224F360), every position read after the previous constraint's stores, as in
// the original. The copy's statements in its order on locals; every access through the copy's own address macros (no
// range to decline); registers as it leaves them (r4-r9, v0-v13; nothing when r4 is 0).
namespace n_828551B8 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4VecEstimates)) [[unlikely]] return false;
  if (ctx.r4.u32 == 0) return true;
  s.Hand(kP4VecEstimates, ctx.r4.u32);
  using pgr4::F;
  using pgr4::I;
  using pgr4::Sel;
  const uint32_t o = ctx.r3.u32;
  uint64_t passes = ctx.r4.u64;
  const uint32_t lim_hi = uint32_t(int32_t(-2111504384 - 3232)), lim_lo = uint32_t(int32_t(-2111504384 - 3248));
  // The registers the copy leaves; those the loops do not reach keep what they came with.
  PPCRegister r6 = ctx.r6, r7 = ctx.r7, r8 = ctx.r8, r9 = ctx.r9;
  simde__m128i v0 = simde_mm_load_si128((const simde__m128i*)ctx.v0.u8);
  simde__m128i v1 = simde_mm_load_si128((const simde__m128i*)ctx.v1.u8);
  simde__m128i v2 = simde_mm_load_si128((const simde__m128i*)ctx.v2.u8);
  simde__m128i v3 = simde_mm_load_si128((const simde__m128i*)ctx.v3.u8);
  simde__m128i v4 = simde_mm_load_si128((const simde__m128i*)ctx.v4.u8);
  simde__m128i v5 = simde_mm_load_si128((const simde__m128i*)ctx.v5.u8);
  simde__m128i v6 = simde_mm_load_si128((const simde__m128i*)ctx.v6.u8);
  simde__m128i v7 = simde_mm_load_si128((const simde__m128i*)ctx.v7.u8);
  simde__m128i v8 = simde_mm_load_si128((const simde__m128i*)ctx.v8.u8);
  simde__m128i v9 = simde_mm_load_si128((const simde__m128i*)ctx.v9.u8);
  simde__m128i v10 = simde_mm_load_si128((const simde__m128i*)ctx.v10.u8);
  simde__m128i v11 = simde_mm_load_si128((const simde__m128i*)ctx.v11.u8);
  simde__m128i v12 = simde_mm_load_si128((const simde__m128i*)ctx.v12.u8);
  simde__m128i v13 = simde_mm_load_si128((const simde__m128i*)ctx.v13.u8);
  do {
    r8.u64 = pgr4::GetW(base, o + 248);
    if (r8.u32 != 0) {
      v0 = simde_mm_set1_epi32(0x1);
      r7.s64 = 0;
      v13 = simde_mm_set1_epi32(0x0);
      v12 = simde_mm_set1_epi32(int(0xFFFFFFFF));
      v1 = simde_mm_set1_epi32(0x3F000000);
      v6 = simde_mm_set1_epi32(0x3F800000);
      v3 = simde_mm_set1_epi32(0x7FFFFFFF);  // vsrw of all ones by 1
      do {
        const uint64_t r11 = r7.u64 + uint64_t(pgr4::GetW(base, o + 240));
        v9 = PGR4_LVX(lim_hi);
        r9.u64 = pgr4::GetW(base, o + 8);
        v2 = PGR4_LVX(lim_lo);
        r8.s64 = r8.s64 + -1;
        r7.s64 = r7.s64 + 12;
        uint64_t r10 = pgr4::GetH(base, uint32_t(r11));
        const uint32_t t31 = uint32_t(r11) + 4u;
        simde__m128i v31 = simde_mm_shuffle_epi32(PGR4_LVLX(t31), 0xFF);
        r6.u64 = pgr4::GetH(base, uint32_t(r11) + 2u);
        r10 = r10 * 112u;
        r6.u64 = r6.u64 * 112u;
        r10 = r10 + r9.u64;
        r9.u64 = r6.u64 + r9.u64;
        v5 = PGR4_LVX(uint32_t(r10));
        v4 = PGR4_LVX(r9.u32);
        ctx.fpscr.enableFlushMode();
        v8 = I(simde_mm_sub_ps(F(v4), F(v5)));
        const uint32_t t0 = uint32_t(r10) + 96u, t11 = r9.u32 + 96u;
        v0 = PGR4_LVLX(t0);
        v11 = PGR4_LVLX(t11);
        v12 = simde_mm_shuffle_epi32(v0, 0xFF);
        v11 = simde_mm_shuffle_epi32(v11, 0xFF);
        v10 = I(simde_mm_add_ps(F(v12), F(v11)));
        v12 = I(simde_mm_blend_ps(F(v12), simde_mm_permute_ps(F(v13), 228), 1));
        v11 = I(simde_mm_blend_ps(F(v11), simde_mm_permute_ps(F(v13), 228), 1));
        v0 = I(simde_mm_dp_ps(F(v8), F(v8), 0xEF));
        v7 = I(REX_VREFP(F(v10)));
        simde__m128i v29 = v10;
        v10 = simde_mm_and_si128(v10, v3);
        simde__m128i v28 = I(simde_mm_cmpgt_ps(F(v10), F(v9)));
        v10 = I(REX_VRSQRTEFP(F(v0)));
        v2 = I(simde_mm_cmpgt_ps(F(v2), F(v0)));
        v29 = I(REX_VNMSUBFP(F(v7), F(v29), F(v6)));
        const simde__m128i v25 = I(simde_mm_cmpgt_ps(F(v0), F(v9)));
        simde__m128i v30 = I(simde_mm_mul_ps(F(v10), F(v10)));
        v7 = I(REX_VMADDFP(F(v7), F(v29), F(v7)));
        v29 = I(simde_mm_mul_ps(F(v10), F(v1)));
        v2 = simde_mm_and_si128(v25, v2);
        v30 = I(REX_VNMSUBFP(F(v0), F(v30), F(v6)));
        v7 = I(Sel(F(v13), F(v7), F(v28)));
        v10 = I(REX_VMADDFP(F(v30), F(v29), F(v10)));
        const uint32_t t30 = uint32_t(r11) + 8u;
        v30 = simde_mm_shuffle_epi32(PGR4_LVLX(t30), 0xFF);
        v10 = I(Sel(F(v13), F(v10), F(v2)));
        v0 = I(simde_mm_mul_ps(F(v0), F(v10)));
        v2 = I(REX_VREFP(F(v0)));
        v10 = v0;
        v28 = simde_mm_and_si128(v0, v3);
        v31 = I(simde_mm_sub_ps(F(v0), F(v31)));
        v9 = I(simde_mm_cmpgt_ps(F(v28), F(v9)));
        v0 = v2;
        v2 = I(simde_mm_mul_ps(F(v30), F(v31)));
        v10 = I(REX_VNMSUBFP(F(v0), F(v10), F(v6)));
        v0 = I(REX_VMADDFP(F(v0), F(v10), F(v0)));
        v0 = I(Sel(F(v13), F(v0), F(v9)));
        v0 = I(simde_mm_mul_ps(F(v2), F(v0)));
        v0 = I(simde_mm_mul_ps(F(v8), F(v0)));
        v12 = I(simde_mm_mul_ps(F(v0), F(v12)));
        v0 = I(simde_mm_mul_ps(F(v0), F(v11)));
        v12 = I(simde_mm_mul_ps(F(v12), F(v7)));
        v0 = I(simde_mm_mul_ps(F(v0), F(v7)));
        v12 = I(simde_mm_add_ps(F(v5), F(v12)));
        v0 = I(simde_mm_sub_ps(F(v4), F(v0)));
        PGR4_STVX(uint32_t(r10), v12);
        PGR4_STVX(r9.u32, v0);
      } while (r8.u32 != 0);
    }
    passes = passes - 1;
  } while (uint32_t(passes) != 0);
  ctx.r4.s64 = int64_t(-2111504384) + -3248;
  ctx.r5.s64 = 96;
  ctx.r6 = r6;
  ctx.r7 = r7;
  ctx.r8 = r8;
  ctx.r9 = r9;
  using katamari::PutV;
  PutV(ctx.v0, v0);
  PutV(ctx.v1, v1);
  PutV(ctx.v2, v2);
  PutV(ctx.v3, v3);
  PutV(ctx.v4, v4);
  PutV(ctx.v5, v5);
  PutV(ctx.v6, v6);
  PutV(ctx.v7, v7);
  PutV(ctx.v8, v8);
  PutV(ctx.v9, v9);
  PutV(ctx.v10, v10);
  PutV(ctx.v11, v11);
  PutV(ctx.v12, v12);
  PutV(ctx.v13, v13);
  return true;
}

}  // namespace n_828551B8

// sub_823C64A0 - the main thread's per-slot table refresh: r3 = the owner. For each of its +288 groups (a flag word
// per group at the word +280, 32 slots each, at most +48 slots in all), each slot whose flag bit is set and whose byte
// (at the word +212, 4 bytes a slot) is not negative gets its 11 words at r3 + 236 rewritten: word k += rotl32(half
// (+324 table, 22 bytes a slot) [min(index, 0) + 11 slot + k], 12), the index clamped between 0 and the table's limit
// (0x82A99FB8) and the slot's own limit (+312, 12 bytes a slot, +8), the clamped pair stored back in the slot's bytes.
// The same loops and the copy's 64-bit and 32-bit arithmetic, structured; every access through the copy's own load and
// store macros (no range to decline: each address is the original's); registers as the copy leaves them (r4-r10).
namespace n_823C64A0 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4BitTables)) [[unlikely]] return false;
  PPCRegister l_r3 = ctx.r3, l_r4 = ctx.r4, l_r5 = ctx.r5, l_r6 = ctx.r6, l_r7 = ctx.r7, l_r8 = ctx.r8, l_r9 = ctx.r9,
              l_r10 = ctx.r10;
  s.Hand(kP4BitTables, 0);
  PPCRegister slot{}, r11{};
  slot.s64 = 0;
  r11.u64 = REX_LOAD_D_U32(l_r3.u32, 288);
  if (r11.s32 > 0) {
    constexpr uint32_t kLimit = 0x82A99F98u;  // r26: -2102788096 - 24680
    PPCRegister group{}, gofs{};
    group.s64 = 0;
    gofs.s64 = 0;
    do {
      PPCRegister flags{};
      flags.u64 = REX_LOAD_U32(gofs.u32 + uint32_t(REX_LOAD_D_U32(l_r3.u32, 280)));
      if (flags.u32 == 0) {
        slot.s64 = slot.s64 + 32;
      } else {
        PPCRegister r31{}, r27{}, r28{};
        r11.u64 = uint32_t(slot.u32 << 1);
        r11.u64 = slot.u64 + r11.u64;
        r31.s64 = static_cast<int64_t>(slot.u64 * static_cast<uint64_t>(11));
        r27.u64 = uint32_t(slot.u32 << 2);
        r28.s64 = static_cast<int64_t>(slot.u64 * static_cast<uint64_t>(22));
        l_r4.u64 = uint32_t(r11.u32 << 2);
        for (int32_t bit = 0; bit < 32; ++bit) {
          if (!(slot.s32 < int32_t(uint32_t(REX_LOAD_D_U32(l_r3.u32, 48))))) break;
          const uint32_t set = flags.u32 & 0x1u;
          flags.u64 = flags.u32 >> 1;
          if (set) {
            r11.u64 = REX_LOAD_D_U32(l_r3.u32, 324);
            r11.u64 = r28.u64 + r11.u64;
            REX_PREFETCH(r11.u32, 0);
            PPCRegister r29{};
            r29.u64 = uint64_t(uint32_t(REX_LOAD_D_U32(l_r3.u32, 212))) + r27.u64;
            r11.u64 = REX_LOAD_D_U8(r29.u32, 0);
            l_r8.s64 = r11.s8;
            if (l_r8.s32 > -1) {
              r11.u64 = REX_LOAD_D_U32(kLimit, 32);
              l_r10.s64 = 0;
              l_r7.u64 = REX_LOAD_D_U32(l_r3.u32, 312);
              l_r9.s64 = l_r3.s64 + 236;
              r11.u64 = r11.u64 - l_r8.u64;
              l_r6.s64 = r11.s32 >> 31;
              r11.u64 = l_r6.u64 & r11.u64;
              l_r7.u64 = l_r7.u64 + l_r4.u64;
              l_r7.u64 = REX_LOAD_D_U32(l_r7.u32, 8);
              l_r8.u64 = r11.u64 + l_r8.u64;
              l_r7.s64 = l_r7.s64 + -1;
              r11.u64 = l_r7.u64 - l_r8.u64;
              l_r7.s64 = r11.s32 >> 31;
              r11.u64 = l_r7.u64 & r11.u64;
              l_r5.u64 = r11.u64 + l_r8.u64;
              r11.u64 = l_r5.u64;
              do {
                l_r7.s64 = r11.s32 >> 31;
                const uint32_t table = uint32_t(REX_LOAD_D_U32(l_r3.u32, 324));
                l_r6.u64 = REX_LOAD_D_U32(l_r9.u32, 0);
                l_r7.u64 = l_r7.u64 & r11.u64;
                r11.s64 = r11.s64 + -1;
                l_r7.u64 = l_r7.u64 + r31.u64;
                l_r7.u64 = l_r7.u64 + l_r10.u64;
                l_r10.s64 = l_r10.s64 + 1;
                l_r7.u64 = uint32_t(l_r7.u32 << 1);
                l_r7.u64 = REX_LOAD_U16(l_r7.u32 + table);
                l_r7.u64 = __builtin_rotateleft32(l_r7.u32, 12);
                l_r7.u64 = l_r7.u64 + l_r6.u64;
                BANJO_HOT_STORE_D_U32_C(l_r9.u32, 0, l_r7.u32);
                if (s.Stopped()) [[unlikely]] return true;
                l_r9.s64 = l_r9.s64 + 4;
              } while (l_r10.s32 < 11);
              BANJO_HOT_STORE_D_U8(r29.u32, 0, l_r8.u8);
              BANJO_HOT_STORE_D_U8(r29.u32, 1, l_r5.u8);
              if (s.Stopped()) [[unlikely]] return true;
              REX_CARD(r29.u32);
              REX_CARD(r29.u32 + 1u);
            }
          }
          slot.s64 = slot.s64 + 1;
          r28.s64 = r28.s64 + 22;
          r27.s64 = r27.s64 + 4;
          l_r4.s64 = l_r4.s64 + 12;
          r31.s64 = r31.s64 + 11;
        }
      }
      r11.u64 = REX_LOAD_D_U32(l_r3.u32, 288);
      group.s64 = group.s64 + 1;
      gofs.s64 = gofs.s64 + 4;
    } while (group.s32 < r11.s32);
  }
  ctx.r4 = l_r4;
  ctx.r5 = l_r5;
  ctx.r6 = l_r6;
  ctx.r7 = l_r7;
  ctx.r8 = l_r8;
  ctx.r9 = l_r9;
  ctx.r10 = l_r10;
  return true;
}

}  // namespace n_823C64A0

// sub_827E3AC0 - 256 floats: r3[i] = r4[i] + s * r5[i], s the float at r6 (lvlx + vspltw), vmaddfp as the generated
// code computes it (flush on as the original sets it). When r3 is neither source the original first clears the eight
// 32-byte lines at (r3 + 128 k) & ~31 (dcbz), so with r3 16 bytes past a line the 16 bytes below it end cleared; then
// four 256-byte rounds, each loading all its sources before its stores (in place, element by element). Here: those 16
// bytes, then the 64 vectors and one card pass. Registers as the copy leaves them (r3-r5 1024 further, r6-r9 its last
// offsets, v0 = s, v1-v13 the last round's results as it holds them). Declined: an address not 16-byte aligned, ranges
// that wrap or cross the physical view, a source that overlaps the destination without being it, s inside what is
// written (the original reads it after its clears).
namespace n_827E3AC0 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4VecMadd1K)) [[unlikely]] return false;
  const uint32_t d = ctx.r3.u32, a = ctx.r4.u32, b = ctx.r5.u32, sv = ctx.r6.u32;
  if (((d | a | b) & 15u) != 0) [[unlikely]] return false;
  const bool clear = a != d && b != d;
  const uint32_t w0 = clear ? (d & ~31u) : d, wlen = d + 1024u - w0;
  if (!detail::Straight(w0, wlen) || !detail::Straight(a, 1024) || !detail::Straight(b, 1024)) [[unlikely]]
    return false;
  if ((a != d && pgr4::Overlap(w0, wlen, a, 1024)) || (b != d && pgr4::Overlap(w0, wlen, b, 1024)) ||
      pgr4::Overlap(w0, wlen, sv & ~15u, 16)) [[unlikely]]
    return false;
  s.Hand(kP4VecMadd1K, 1024);
  if (!s.Note(w0, wlen)) [[unlikely]] return true;
  if (w0 != d) std::memset(::banjo::hot::Raw(base, w0), 0, d - w0);
  const simde__m128 sp = PGR4_LVLX_SPLAT(sv);
  ctx.fpscr.enableFlushMode();
  const uint8_t* const pa = ::banjo::hot::Raw(base, a);
  const uint8_t* const pb = ::banjo::hot::Raw(base, b);
  uint8_t* const pd = ::banjo::hot::Raw(base, d);
  simde__m128 last[16];
  for (uint32_t round = 0; round < 4; ++round) {
    simde__m128 r[16];
    for (uint32_t j = 0; j < 16; ++j) {
      const uint32_t off = round * 256u + j * 16u;
      const simde__m128 va = simde_mm_castsi128_ps(katamari::LoadV(pa + off));
      const simde__m128 vb = simde_mm_castsi128_ps(katamari::LoadV(pb + off));
      r[j] = REX_VMADDFP(sp, vb, va);
    }
    for (uint32_t j = 0; j < 16; ++j) katamari::StoreV(pd + round * 256u + j * 16u, simde_mm_castps_si128(r[j]));
    if (round == 3)
      for (uint32_t j = 0; j < 16; ++j) last[j] = r[j];
  }
  ::banjo::hot::Card(base, w0, wlen);
  ctx.r3.s64 = ctx.r3.s64 + 1024;
  ctx.r4.s64 = ctx.r4.s64 + 1024;
  ctx.r5.s64 = ctx.r5.s64 + 1024;
  ctx.r6.s64 = 160;
  ctx.r7.s64 = 176;
  ctx.r8.s64 = 192;
  ctx.r9.s64 = 208;
  using pgr4::PutPs;
  // The copy's registers after its last round: v1 = +208, v2 = +176, v3 = +160, v4 = +144, v5 = +128, v6 = +112,
  // v7 = +96, v8 = +80, v9 = +64, v10 = +48, v11 = +32, v12 = +224, v13 = +192 (v15 / v16 / v31 its locals).
  PutPs(ctx.v0, sp);
  PutPs(ctx.v1, last[13]);
  PutPs(ctx.v2, last[11]);
  PutPs(ctx.v3, last[10]);
  PutPs(ctx.v4, last[9]);
  PutPs(ctx.v5, last[8]);
  PutPs(ctx.v6, last[7]);
  PutPs(ctx.v7, last[6]);
  PutPs(ctx.v8, last[5]);
  PutPs(ctx.v9, last[4]);
  PutPs(ctx.v10, last[3]);
  PutPs(ctx.v11, last[2]);
  PutPs(ctx.v12, last[14]);
  PutPs(ctx.v13, last[12]);
  return true;
}

}  // namespace n_827E3AC0

// sub_827E3878 - 256 floats: r3[i] = r4[i] + r5[i] (vaddfp, flush on as the original sets it), the same frame as
// sub_827E3AC0 above: the eight dcbz when r3 is neither source (the 16 bytes below a destination 16 bytes past a line
// end cleared), four rounds that load their sources before their stores. Registers as the copy leaves them (r3-r5 1024
// further, r6-r10 its last offsets, v0-v13 the last round's first fourteen results as it holds them: v0 = +0,
// v13 = +16, v12 = +32 ... v1 = +208). Declined as sub_827E3AC0.
namespace n_827E3878 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4VecAdd1K)) [[unlikely]] return false;
  const uint32_t d = ctx.r3.u32, a = ctx.r4.u32, b = ctx.r5.u32;
  if (((d | a | b) & 15u) != 0) [[unlikely]] return false;
  const bool clear = a != d && b != d;
  const uint32_t w0 = clear ? (d & ~31u) : d, wlen = d + 1024u - w0;
  if (!detail::Straight(w0, wlen) || !detail::Straight(a, 1024) || !detail::Straight(b, 1024)) [[unlikely]]
    return false;
  if ((a != d && pgr4::Overlap(w0, wlen, a, 1024)) || (b != d && pgr4::Overlap(w0, wlen, b, 1024))) [[unlikely]]
    return false;
  s.Hand(kP4VecAdd1K, 1024);
  if (!s.Note(w0, wlen)) [[unlikely]] return true;
  if (w0 != d) std::memset(::banjo::hot::Raw(base, w0), 0, d - w0);
  ctx.fpscr.enableFlushMode();
  const uint8_t* const pa = ::banjo::hot::Raw(base, a);
  const uint8_t* const pb = ::banjo::hot::Raw(base, b);
  uint8_t* const pd = ::banjo::hot::Raw(base, d);
  simde__m128 last[16];
  for (uint32_t round = 0; round < 4; ++round) {
    simde__m128 r[16];
    for (uint32_t j = 0; j < 16; ++j) {
      const uint32_t off = round * 256u + j * 16u;
      r[j] = simde_mm_add_ps(simde_mm_castsi128_ps(katamari::LoadV(pa + off)),
                             simde_mm_castsi128_ps(katamari::LoadV(pb + off)));
    }
    for (uint32_t j = 0; j < 16; ++j) katamari::StoreV(pd + round * 256u + j * 16u, simde_mm_castps_si128(r[j]));
    if (round == 3)
      for (uint32_t j = 0; j < 16; ++j) last[j] = r[j];
  }
  ::banjo::hot::Card(base, w0, wlen);
  ctx.r3.s64 = ctx.r3.s64 + 1024;
  ctx.r4.s64 = ctx.r4.s64 + 1024;
  ctx.r5.s64 = ctx.r5.s64 + 1024;
  ctx.r6.s64 = 160;
  ctx.r7.s64 = 176;
  ctx.r8.s64 = 192;
  ctx.r9.s64 = 208;
  ctx.r10.s64 = 224;
  using pgr4::PutPs;
  PutPs(ctx.v0, last[0]);
  PutPs(ctx.v13, last[1]);
  PutPs(ctx.v12, last[2]);
  PutPs(ctx.v11, last[3]);
  PutPs(ctx.v10, last[4]);
  PutPs(ctx.v9, last[5]);
  PutPs(ctx.v8, last[6]);
  PutPs(ctx.v7, last[7]);
  PutPs(ctx.v6, last[8]);
  PutPs(ctx.v5, last[9]);
  PutPs(ctx.v4, last[10]);
  PutPs(ctx.v3, last[11]);
  PutPs(ctx.v2, last[12]);
  PutPs(ctx.v1, last[13]);
  return true;
}

}  // namespace n_827E3878

// sub_826C9908 / sub_826C99F0 - Project Gotham Racing 4's Direct3D shader float-constant writers: the same shape as
// banjo-nx's (constants::Upload above: r3 = device, r4 = first constant, r5 = source at any alignment, r6 = count, r7
// = dirty bits; destination ((r3 + (r4 + 120 or 376) * 16) & ~15), dirty mask at r3 + 0 or + 8; four vectors a turn,
// then one at a time; then ld / or / std). This compile saves r31 at r1 - 8 first (its local: eight zero bytes), made
// here with the copy's own macro (REX_DEAD_SAVE, which the build may elide in both). The registers the original leaves
// are not reproduced (banjo-nx's natives of the same routines: r4-r6, r8-r10, v0, v7-v13 are scratch the callers do not
// read; hand.txt leaves them out of exact=, so the guard does not compare them). Declined as constants::Upload.
namespace n_826C9908 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4Constants)) [[unlikely]] return false;
  REX_DEAD_SAVE(BANJO_HOT_STORE_D_U64(ctx.r1.u32, -8, uint64_t(0)));
  return constants::Upload(ctx, base, s, 120, 0);
}

}  // namespace n_826C9908

namespace n_826C99F0 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4Constants)) [[unlikely]] return false;
  REX_DEAD_SAVE(BANJO_HOT_STORE_D_U64(ctx.r1.u32, -8, uint64_t(0)));
  return constants::Upload(ctx, base, s, 376, 8);
}

}  // namespace n_826C99F0

// ---- pgr4-nx: the user's ten more (2026-12-04, "after you finish the first 15 natives please write another 10") ----

// sub_826E2048 - transposes a 4x4 matrix at any alignment into another at any alignment: r3 = destination, r4 = source
// (lvx / lvsl / vperm reads with the last line at +63; vmrghw / vmrglw; lvsr / vperm and sixteen stvewx stores, all
// loads before the first store). The copy's statements in its order on locals; registers as it leaves them (r4-r10 its
// last store addresses, v0, v7, v9-v13). Declined: ranges that wrap or cross the physical view.
namespace n_826E2048 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4Transpose)) [[unlikely]] return false;
  const uint32_t d = ctx.r3.u32, a = ctx.r4.u32;
  if (!detail::Straight(a & ~15u, ((a + 63u) & ~15u) + 16u - (a & ~15u)) ||
      !detail::Straight(d & ~3u, ((d + 60u) & ~3u) + 4u - (d & ~3u))) [[unlikely]]
    return false;
  s.Hand(kP4Transpose, 64);
  using vi = simde__m128i;
  auto L = [&](uint32_t x) { return REX_BSWAP128(simde_mm_load_si128((const vi*)REX_RAW_ADDR(x & ~0xFu))); };
  auto P = [](vi x, vi y, vi c) { return rex::ppc::simde_mm_perm_epi8_(x, y, c); };
  vi v10 = L(a);
  vi v0 = simde_mm_load_si128((const vi*)&::rex::ppc::VectorShiftTableL[(a & 0xFu) * 16]);
  const vi v7 = simde_mm_load_si128((const vi*)&::rex::ppc::VectorShiftTableR[(d & 0xFu) * 16]);
  vi v13 = L(a + 16u);
  vi v12 = L(a + 32u);
  v10 = P(v10, v13, v0);
  vi v11 = L(a + 48u);
  v13 = P(v13, v12, v0);
  vi v9 = L(a + 63u);
  v12 = P(v12, v11, v0);
  v0 = P(v11, v9, v0);
  v11 = simde_mm_unpackhi_epi32(v12, v10);
  v12 = simde_mm_unpacklo_epi32(v12, v10);
  v10 = simde_mm_unpackhi_epi32(v0, v13);
  v0 = simde_mm_unpacklo_epi32(v0, v13);
  v13 = simde_mm_unpackhi_epi32(v10, v11);
  v11 = simde_mm_unpacklo_epi32(v10, v11);
  v9 = simde_mm_unpacklo_epi32(v0, v12);
  v10 = simde_mm_unpackhi_epi32(v0, v12);
  v0 = REX_VPERM1(v13, v7);
  v13 = REX_VPERM1(v11, v7);
  v11 = REX_VPERM1(v9, v7);
  v12 = REX_VPERM1(v10, v7);
  PPCVRegister q0, q13, q12, q11;
  katamari::PutV(q0, v0);
  katamari::PutV(q13, v13);
  katamari::PutV(q12, v12);
  katamari::PutV(q11, v11);
  const PPCVRegister* const src[4] = {&q0, &q13, &q12, &q11};
  for (uint32_t k = 0; k < 16; ++k) {
    const uint32_t ea = (d + 4u * k) & ~0x3u;
    if (!s.Note(ea, 4)) [[unlikely]] return true;
    pgr4::PutW(base, ea, REX_LANE_U32(*src[k >> 2], 3 - ((ea & 0xF) >> 2)));
    ::banjo::hot::Card(base, ea, 4);
  }
  ctx.r4.s64 = ctx.r3.s64 + 60;
  ctx.r5.s64 = ctx.r3.s64 + 56;
  ctx.r6.s64 = ctx.r3.s64 + 32;
  ctx.r7.s64 = ctx.r3.s64 + 52;
  ctx.r8.s64 = ctx.r3.s64 + 36;
  ctx.r9.s64 = ctx.r3.s64 + 40;
  ctx.r10.s64 = ctx.r3.s64 + 44;
  using katamari::PutV;
  PutV(ctx.v0, v0);
  PutV(ctx.v7, v7);
  PutV(ctx.v9, v9);
  PutV(ctx.v10, v10);
  PutV(ctx.v11, v11);
  PutV(ctx.v12, v12);
  PutV(ctx.v13, v13);
  return true;
}

}  // namespace n_826E2048

// sub_82817EA0 - a one-pole audio filter over r4 floats at r6, in place: y = (x + x_prev) * f1 + y_prev * f2 (fadds,
// fmuls, fmadds as the generated code computes them, flush off as the original sets it), the state (x_prev at r5 + 4,
// y_prev at r5 + 8) read first; four samples a turn while four remain, then one at a time; then the sample at r6 + 4 r4
// gets one more step and the state and that result are stored at r5 + 8 / + 4 / + 0. Every load before the store that
// replaces it, as in the original. Registers as the copy leaves them (f10-f13, r9; f10 / f11 only where its loops
// reach them). Declined: counts over 2^20 or below 0, ranges that wrap or cross the physical view, a state that
// overlaps the samples.
namespace n_82817EA0 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4Filter)) [[unlikely]] return false;
  const int32_t n = ctx.r4.s32;
  const uint32_t st = ctx.r5.u32, x = ctx.r6.u32;
  if (n < 0 || n > (1 << 20)) [[unlikely]] return false;
  const uint32_t xlen = uint32_t(n) * 4u + 4u;
  if (!detail::Straight(x, xlen) || !detail::Straight(st, 12) || pgr4::Overlap(x, xlen, st, 12)) [[unlikely]]
    return false;
  s.Hand(kP4Filter, uint32_t(n));
  if (!s.Note(x, xlen) || !s.Note(st, 12)) [[unlikely]] return true;
  auto ld = [&](uint32_t a) {
    const uint32_t w = pgr4::GetW(base, a);
    float f;
    std::memcpy(&f, &w, 4);
    return double(f);
  };
  auto stf = [&](uint32_t a, double v) {
    const float f = float(v);
    uint32_t w;
    std::memcpy(&w, &f, 4);
    pgr4::PutW(base, a, w);
  };
  const double f1 = ctx.f1.f64, f2 = ctx.f2.f64;
  double f10 = ctx.f10.f64, f11 = ctx.f11.f64, f12, f13;
  ctx.fpscr.disableFlushMode();
  double f0 = ld(st + 4);
  uint64_t r9 = 0;
  f13 = ld(st + 8);
  if (n >= 4) {
    uint32_t turns = ((uint32_t(n) - 4u) >> 2) + 1u;
    r9 = uint32_t(turns << 2);
    uint32_t p = x + 8u;
    do {
      f12 = ld(p - 8);
      f13 = REX_FMULS_L(f13, f2);
      f11 = REX_FADDS(f12, f0);
      f0 = ld(p - 4);
      f13 = REX_FMADDS(f11, f1, f13);
      stf(p - 8, f13);
      f11 = REX_FADDS(f0, f12);
      f12 = ld(p);
      f10 = REX_FMULS_L(f13, f2);
      f13 = REX_FMADDS(f11, f1, f10);
      stf(p - 4, f13);
      f11 = REX_FADDS(f12, f0);
      f0 = ld(p + 4);
      f12 = REX_FADDS(f0, f12);
      f10 = REX_FMULS_L(f13, f2);
      f13 = REX_FMADDS(f11, f1, f10);
      stf(p, f13);
      f11 = REX_FMULS_L(f13, f2);
      f13 = REX_FMADDS(f12, f1, f11);
      stf(p + 4, f13);
      p += 16u;
    } while (--turns != 0);
  }
  if (uint32_t(r9) < uint32_t(n)) {
    uint32_t p = uint32_t(uint32_t(r9) << 2) + x;
    uint32_t left = uint32_t(n) - uint32_t(r9);
    do {
      f12 = ld(p);
      f13 = REX_FMULS_L(f13, f2);
      f11 = REX_FADDS(f12, f0);
      f0 = f12;
      f13 = REX_FMADDS(f11, f1, f13);
      stf(p, f13);
      p += 4u;
    } while (--left != 0);
  }
  const uint32_t last = uint32_t(uint32_t(n) << 2) + x;
  f12 = REX_FMULS_L(f13, f2);
  stf(st + 8, f13);
  stf(st + 4, f0);
  f13 = ld(last);
  f0 = REX_FADDS(f13, f0);
  f0 = REX_FMADDS(f0, f1, f12);
  stf(last, f0);
  stf(st, f0);
  ::banjo::hot::Card(base, x, xlen);
  ::banjo::hot::Card(base, st, 12);
  ctx.f10.f64 = f10;
  ctx.f11.f64 = f11;
  ctx.f12.f64 = f12;
  ctx.f13.f64 = f13;
  ctx.r9.u64 = r9;
  return true;
}

}  // namespace n_82817EA0

// sub_828CCA40 - a red-black tree iterator's step to the next node (r3 = the iterator: +0 the tree, +4 the node; a
// node's +0 left, +4 parent, +8 right, its byte +49 nonzero for the sentinel): into the right subtree's leftmost node,
// or up while the node is its parent's right child. The same loads, compares and stores (the iterator's node word at
// each step up, as the original). Registers as the copy leaves them (r9, r10). Declined (the copy traps): an iterator
// with no tree, or already at the sentinel.
namespace n_828CCA40 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4TreeNext)) [[unlikely]] return false;
  const uint32_t it = ctx.r3.u32;
  if (REX_LOAD_D_U32(it, 0) == 0) [[unlikely]] return false;
  uint32_t r11 = REX_LOAD_D_U32(it, 4);
  if (REX_LOAD_D_U8(r11, 49) != 0) [[unlikely]] return false;
  s.Hand(kP4TreeNext, 0);
  PPCRegister r9 = ctx.r9, r10 = ctx.r10;
  r10.u64 = REX_LOAD_D_U32(r11, 8);
  r9.u64 = REX_LOAD_D_U8(r10.u32, 49);
  if (r9.u32 == 0) {
    r11 = REX_LOAD_D_U32(r10.u32, 0);
    r9.u64 = REX_LOAD_D_U8(r11, 49);
    while (r9.u32 == 0) {
      r10.u64 = r11;
      r11 = REX_LOAD_D_U32(r10.u32, 0);
      r9.u64 = REX_LOAD_D_U8(r11, 49);
    }
    BANJO_HOT_STORE_D_U32_C(it, 4, r10.u32);
    if (s.Stopped()) [[unlikely]] return true;
  } else {
    r11 = REX_LOAD_D_U32(r11, 4);
    r10.u64 = REX_LOAD_D_U8(r11, 49);
    while (r10.u32 == 0) {
      r10.u64 = REX_LOAD_D_U32(it, 4);
      r9.u64 = REX_LOAD_D_U32(r11, 8);
      if (r10.u32 != r9.u32) break;
      BANJO_HOT_STORE_D_U32_C(it, 4, r11);
      if (s.Stopped()) [[unlikely]] return true;
      r11 = REX_LOAD_D_U32(r11, 4);
      r10.u64 = REX_LOAD_D_U8(r11, 49);
    }
    BANJO_HOT_STORE_D_U32_C(it, 4, r11);
    if (s.Stopped()) [[unlikely]] return true;
  }
  ctx.r9 = r9;
  ctx.r10 = r10;
  return true;
}

}  // namespace n_828CCA40

// sub_822C31D0 - copies a 4x4 float matrix (r4) to r3 with its w column made (0, 0, 0, 1): the first three rows'
// words through vector lanes (lvx, vspltw) that the original stores to six 16-byte stack slots below r1 and reads back
// as single floats (lfs / stfs: a signalling NaN quieted), the last row word by word, the 0 and the 1 from the image's
// constants (0x82258A0C / 0x82258A24, through the copy's own read-only macro). Here: the same words without the stack
// round trips, the six stack slots written with what the original leaves in them, the same quieting. Registers as the
// copy leaves them (f12, f13, r9, r10, v0, v9-v13). Declined: ranges that wrap or cross the physical view, and a
// destination over the source or the stack slots, or the source over the slots (the original interleaves them).
namespace n_822C31D0 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4MatConvert)) [[unlikely]] return false;
  const uint32_t d = ctx.r3.u32, a = ctx.r4.u32, sp = ctx.r1.u32;
  const uint32_t alo = a & ~15u, ahi = ((a + 56u) & ~15u) + 16u, slo = (sp - 96u) & ~15u, shi = ((sp - 16u) & ~15u) + 16u;
  if (!detail::Straight(alo, ahi - alo) || !detail::Straight(d, 64) || !detail::Straight(slo, shi - slo)) [[unlikely]]
    return false;
  if (pgr4::Overlap(d, 64, alo, ahi - alo) || pgr4::Overlap(d, 64, slo, shi - slo) ||
      pgr4::Overlap(alo, ahi - alo, slo, shi - slo)) [[unlikely]]
    return false;
  s.Hand(kP4MatConvert, 64);
  using vi = simde__m128i;
  const vi row0 = PGR4_LVX(a), row1 = PGR4_LVX(a + 16u), row2 = PGR4_LVX(a + 32u);
  const vi r0y = simde_mm_shuffle_epi32(row0, 0x55), r0z = simde_mm_shuffle_epi32(row0, 0xAA),
           r0w = simde_mm_shuffle_epi32(row0, 0xFF);
  const vi r1y = simde_mm_shuffle_epi32(row1, 0x55), r1z = simde_mm_shuffle_epi32(row1, 0xAA),
           r1w = simde_mm_shuffle_epi32(row1, 0xFF);
  const vi r2y = simde_mm_shuffle_epi32(row2, 0x55), r2z = simde_mm_shuffle_epi32(row2, 0xAA),
           r2w = simde_mm_shuffle_epi32(row2, 0xFF);
  auto lane = [](vi v) { return uint32_t(simde_mm_cvtsi128_si32(v)); };  // every lane of a splat is the same word
  const uint32_t c0 = REX_RO_CFG_U32(0x82258A0C, 0x0u, REX_LOAD_D_U32(uint32_t(int32_t(-2111438848)), -30196));
  const uint32_t c1 = REX_RO_CFG_U32(0x82258A24, 0x3F800000u, REX_LOAD_D_U32(uint32_t(int32_t(-2111438848)), -30172));
  using rex::ppc::QuietSingleBits;
  const uint32_t words[16] = {QuietSingleBits(lane(r0w)), QuietSingleBits(lane(r0z)), QuietSingleBits(lane(r0y)),
                              QuietSingleBits(c0),        QuietSingleBits(lane(r1w)), QuietSingleBits(lane(r1z)),
                              QuietSingleBits(lane(r1y)), QuietSingleBits(c0),        QuietSingleBits(lane(r2w)),
                              QuietSingleBits(lane(r2z)), QuietSingleBits(lane(r2y)), QuietSingleBits(c0),
                              QuietSingleBits(REX_LOAD_D_U32(a, 48)), QuietSingleBits(REX_LOAD_D_U32(a, 52)),
                              QuietSingleBits(REX_LOAD_D_U32(a, 56)), QuietSingleBits(c1)};
  const uint32_t fb12 = lane(r0w), fb13 = lane(r0z);
  if (!s.Note(d, 64) || !s.Note(slo, shi - slo)) [[unlikely]] return true;
  for (uint32_t k = 0; k < 16; ++k) pgr4::PutW(base, d + 4u * k, words[k]);
  ::banjo::hot::Card(base, d, 64);
  auto slot = [&](uint32_t off, vi v) {
    simde_mm_store_si128((vi*)REX_RAW_ADDR((sp - off) & ~0xFu), REX_BSWAP128(v));
  };
  slot(96, r2w);
  slot(80, r1z);
  slot(64, r1w);
  slot(48, r1y);
  slot(32, r2y);
  slot(16, r2z);
  ctx.f12.f64 = rex::ppc::SingleToDoublePure(fb12);
  ctx.f13.f64 = rex::ppc::SingleToDoublePure(fb13);
  ctx.r9.s64 = -2111438848;
  ctx.r10.s64 = ctx.r4.s64 + 32;
  using katamari::PutV;
  PutV(ctx.v0, r1w);
  PutV(ctx.v9, r1z);
  PutV(ctx.v10, r2z);
  PutV(ctx.v11, r2y);
  PutV(ctx.v12, r2w);
  PutV(ctx.v13, row1);
  return true;
}

}  // namespace n_822C31D0

// sub_82343198 - sets a texture stage's filter: r3 = the device, r4 = the stage, r5 = the mode (5: the stage's own
// default from its +756). Nothing when the stage's +752 holds the mode already; else the fetch constant's 3-bit field
// (bits 10-12 of the word ((r4 + 48) * 24) of the constants at the device's +2008) gets {0, 2, 1, 6}[mode] (above 3:
// 0x7FFFFFFF's bits), the constant's dirty bit (0x8000000000000000 >> (r4 + 32)) is set in the doubleword +24, and +752
// takes the mode. The same loads and stores (the jump table's word is a load the native leaves out: no state). The
// registers as the copy leaves them (r6-r10; r7 alone when nothing changes).
namespace n_82343198 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4Sampler)) [[unlikely]] return false;
  s.Hand(kP4Sampler, 0);
  PPCRegister r4 = ctx.r4, r5 = ctx.r5, r6{}, r7{}, r8{}, r9{}, r10{}, r11{};
  const PPCRegister r3 = ctx.r3;
  if (r5.s32 == 5) {
    r11.u64 = uint32_t(r4.u32 << 3);
    r11.u64 = r4.u64 + r11.u64;
    r11.u64 = uint32_t(r11.u32 << 3);
    r11.u64 = r11.u64 + r3.u64;
    r5.u64 = REX_LOAD_D_U32(r11.u32, 756);
  }
  r11.u64 = uint32_t(r4.u32 << 3);
  r11.u64 = r4.u64 + r11.u64;
  r11.u64 = uint32_t(r11.u32 << 3);
  r7.u64 = r11.u64 + r3.u64;
  r11.u64 = REX_LOAD_D_U32(r7.u32, 752);
  if (r5.s32 == r11.s32) {
    ctx.r7 = r7;
    return true;
  }
  if (r5.u32 > 3) {
    r8.s64 = 2147418112;
    r8.u64 = r8.u64 | 65535;
  } else {
    static constexpr int64_t kField[4] = {0, 2, 1, 6};
    r8.s64 = kField[r5.u32];
  }
  r9.s64 = r4.s64 + 32;
  r11.u64 = REX_LOAD_D_U32(r3.u32, 2008);
  r6.s64 = 1;
  r9.u64 = r9.u64 & 0xFFFFFFFF;
  r6.u64 = __builtin_rotateleft64(r6.u64, 63);
  r10.s64 = r4.s64 + 48;
  r6.u64 = r9.u8 & 0x40 ? 0 : (r6.u64 >> (r9.u8 & 0x7F));
  r9.u64 = uint32_t(r10.u32 << 1);
  r10.u64 = r10.u64 + r9.u64;
  r10.u64 = uint32_t(r10.u32 << 3);
  r9.u64 = REX_LOAD_U32(r10.u32 + r11.u32);
  r9.u64 = (uint32_t(r8.u32 << 10) & 0x1C00u) | (r9.u64 & 0xFFFFFFFFFFFFE3FFull);
  BANJO_HOT_STORE_U32_C(r10.u32 + r11.u32, r9.u32);
  r10.u64 = REX_LOAD_D_U64(r11.u32, 24);
  r10.u64 = r6.u64 | r10.u64;
  BANJO_HOT_STORE_D_U64_C(r11.u32, 24, r10.u64);
  BANJO_HOT_STORE_D_U32_C(r7.u32, 752, r5.u32);
  if (s.Stopped()) [[unlikely]] return true;
  ctx.r6 = r6;
  ctx.r7 = r7;
  ctx.r8 = r8;
  ctx.r9 = r9;
  ctx.r10 = r10;
  return true;
}

}  // namespace n_82343198

// sub_824B1BC8 - a constraint solver's passes (r3 = the solver, r4 = passes, its constraint count at +27668): for each
// constraint, two 16-bit particle numbers (+1728 table), three vmsum3fp128 of its gradient rows (+4032 table) with the
// two particles' vectors (32 bytes each at +26112), a vmaddfp of the error with its scale and bias splats, clamped
// between two more splats (vmaxfp / vminfp), the result stored to +13632 and the four vectors moved by vmaddfp (flush on
// as the original sets it). The pass count and the constraint count go through the stack words r1 - 144 / r1 - 140, as
// in the original. Every access through the copy's own address macros, in its order (particles are shared between
// constraints); registers as the copy leaves them (r7-r9, v1-v13; untouched when r4 is 0 or no constraint runs).
namespace n_824B1BC8 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4Constraints)) [[unlikely]] return false;
  using vi = simde__m128i;
  using pgr4::F;
  using pgr4::I;
  const PPCRegister l_r1 = ctx.r1, l_r3 = ctx.r3;
  PPCRegister l_r4 = ctx.r4, l_r5{}, l_r6{}, l_r7 = ctx.r7, l_r8 = ctx.r8, l_r9 = ctx.r9, l_r10{};
  vi v1 = simde_mm_load_si128((const vi*)ctx.v1.u8), v2 = simde_mm_load_si128((const vi*)ctx.v2.u8),
     v3 = simde_mm_load_si128((const vi*)ctx.v3.u8), v4 = simde_mm_load_si128((const vi*)ctx.v4.u8),
     v5 = simde_mm_load_si128((const vi*)ctx.v5.u8), v6 = simde_mm_load_si128((const vi*)ctx.v6.u8),
     v7 = simde_mm_load_si128((const vi*)ctx.v7.u8), v8 = simde_mm_load_si128((const vi*)ctx.v8.u8),
     v9 = simde_mm_load_si128((const vi*)ctx.v9.u8), v10 = simde_mm_load_si128((const vi*)ctx.v10.u8),
     v11 = simde_mm_load_si128((const vi*)ctx.v11.u8), v12 = simde_mm_load_si128((const vi*)ctx.v12.u8),
     v13 = simde_mm_load_si128((const vi*)ctx.v13.u8);
  s.Hand(kP4Constraints, ctx.r4.u32);
  l_r6.u64 = REX_LOAD_D_U32(l_r3.u32, 27668);
  BANJO_HOT_STORE_D_U32(l_r1.u32, -140, l_r6.u32);
  if (s.Stopped()) [[unlikely]] return true;
  if (l_r4.u32 == 0) return true;
  PPCRegister r16{}, r17{}, r18{}, r19{}, r28{};
  r17.s64 = l_r3.s64 + 1728;
  BANJO_HOT_STORE_D_U32(l_r1.u32, -144, l_r4.u32);
  if (s.Stopped()) [[unlikely]] return true;
  r19.s64 = l_r3.s64 + 4032;
  r18.s64 = l_r3.s64 + 16320;
  r28.s64 = l_r3.s64 + 26112;
  r16.s64 = l_r3.s64 + 13632;
  do {
    if (l_r6.u32 != 0) {
      PPCRegister r11{}, r26{}, r29{}, r30{}, r31{};
      r31.u64 = r16.u64;
      l_r8.u64 = r17.u64;
      l_r9.s64 = r18.s64 + 48;
      l_r7.s64 = l_r3.s64 + 14212;
      r11.s64 = r19.s64 + 32;
      l_r10.s64 = l_r3.s64 + 25536;
      r26.u64 = r18.u64 - r19.u64;
      l_r4.u64 = l_r6.u64;
      do {
        l_r6.u64 = REX_LOAD_D_U16(l_r8.u32, 0);
        const uint32_t t5 = l_r10.u32 + 1536u;
        v5 = I(PGR4_LVLX_SPLAT(t5));
        const uint32_t t4 = l_r10.u32;
        v4 = I(PGR4_LVLX_SPLAT(t4));
        l_r6.s64 = l_r6.s16;
        const uint32_t t3 = l_r7.u32 - 4u;
        v3 = I(PGR4_LVLX_SPLAT(t3));
        l_r5.u64 = REX_LOAD_D_U16(l_r8.u32, 2);
        l_r6.u64 = uint32_t(l_r6.u32 << 5);
        const uint32_t t2 = l_r7.u32;
        v2 = I(PGR4_LVLX_SPLAT(t2));
        l_r5.s64 = l_r5.s16;
        l_r6.u64 = l_r6.u64 + r28.u64;
        v7 = PGR4_LVX(r11.u32 - 32u);
        l_r5.u64 = uint32_t(l_r5.u32 << 5);
        r30.s64 = l_r6.s64 + 16;
        v8 = PGR4_LVX(r11.u32 - 16u);
        l_r5.u64 = l_r5.u64 + r28.u64;
        v9 = PGR4_LVX(r11.u32);
        v6 = PGR4_LVX(r11.u32 + 16u);
        l_r4.s64 = l_r4.s64 + -1;
        v13 = PGR4_LVX(l_r6.u32);
        r29.s64 = l_r5.s64 + 16;
        v1 = v13;
        ctx.fpscr.enableFlushMode();
        v13 = I(simde_mm_dp_ps(F(v7), F(v13), 0xEF));
        v11 = PGR4_LVX(r30.u32);
        l_r8.s64 = l_r8.s64 + 16;
        v8 = I(simde_mm_dp_ps(F(v8), F(v11), 0xEF));
        v12 = PGR4_LVX(l_r5.u32);
        v9 = I(simde_mm_dp_ps(F(v9), F(v12), 0xEF));
        const uint32_t t0 = l_r10.u32 + uint32_t(-11904);
        vi v0 = I(PGR4_LVLX_SPLAT(t0));
        v10 = PGR4_LVX(r29.u32);
        v7 = I(simde_mm_dp_ps(F(v6), F(v10), 0xEF));
        l_r7.s64 = l_r7.s64 + 8;
        l_r10.s64 = l_r10.s64 + 4;
        v13 = I(simde_mm_add_ps(F(v13), F(v8)));
        v13 = I(simde_mm_add_ps(F(v13), F(v9)));
        v13 = I(simde_mm_add_ps(F(v13), F(v7)));
        v13 = I(simde_mm_sub_ps(F(v5), F(v13)));
        v13 = I(REX_VMADDFP(F(v13), F(v4), F(v0)));
        v13 = I(rex::ppc::VMaxFp(F(v3), F(v13)));
        v13 = I(rex::ppc::VMinFp(F(v2), F(v13)));
        v0 = I(simde_mm_sub_ps(F(v13), F(v0)));
        {
          PPCVRegister q;
          katamari::PutV(q, v13);
          const uint32_t ea = r31.u32 & ~0x3u;
          BANJO_HOT_STORE_U32_C(ea, REX_LANE_U32(q, 3 - ((ea & 0xF) >> 2)));
          if (s.Stopped()) [[unlikely]] return true;
        }
        v13 = PGR4_LVX(l_r9.u32 - 48u);
        r31.s64 = r31.s64 + 4;
        v9 = PGR4_LVX(l_r9.u32 - 32u);
        v8 = PGR4_LVX(r26.u32 + r11.u32);
        r11.s64 = r11.s64 + 64;
        v13 = I(REX_VMADDFP(F(v0), F(v13), F(v1)));
        v11 = I(REX_VMADDFP(F(v0), F(v9), F(v11)));
        v12 = I(REX_VMADDFP(F(v0), F(v8), F(v12)));
        PGR4_STVX(l_r6.u32, v13);
        v13 = PGR4_LVX(l_r9.u32);
        l_r9.s64 = l_r9.s64 + 64;
        v0 = I(REX_VMADDFP(F(v0), F(v13), F(v10)));
        PGR4_STVX(r30.u32, v11);
        PGR4_STVX(l_r5.u32, v12);
        PGR4_STVX(r29.u32, v0);
      } while (l_r4.u32 != 0);
      l_r6.u64 = REX_LOAD_D_U32(l_r1.u32, -140);
      l_r4.u64 = REX_LOAD_D_U32(l_r1.u32, -144);
    }
    l_r4.s64 = l_r4.s64 + -1;
    BANJO_HOT_STORE_D_U32(l_r1.u32, -144, l_r4.u32);
    if (s.Stopped()) [[unlikely]] return true;
  } while (l_r4.u32 != 0);
  ctx.r7 = l_r7;
  ctx.r8 = l_r8;
  ctx.r9 = l_r9;
  using katamari::PutV;
  PutV(ctx.v1, v1);
  PutV(ctx.v2, v2);
  PutV(ctx.v3, v3);
  PutV(ctx.v4, v4);
  PutV(ctx.v5, v5);
  PutV(ctx.v6, v6);
  PutV(ctx.v7, v7);
  PutV(ctx.v8, v8);
  PutV(ctx.v9, v9);
  PutV(ctx.v10, v10);
  PutV(ctx.v11, v11);
  PutV(ctx.v12, v12);
  PutV(ctx.v13, v13);
  return true;
}

}  // namespace n_824B1BC8

// sub_82343348 - sub_82343198's sibling for the stage's other filter: the default from +772, the current mode at
// +768, the fetch constant's field in bits 16-18. The same statements with those offsets; registers as the copy leaves
// them (r5-r10; r5 and r7 when nothing changes).
namespace n_82343348 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4Sampler)) [[unlikely]] return false;
  s.Hand(kP4Sampler, 1);
  PPCRegister r4 = ctx.r4, r5 = ctx.r5, r6{}, r7{}, r8{}, r9{}, r10{}, r11{};
  const PPCRegister r3 = ctx.r3;
  if (r5.s32 == 5) {
    r11.u64 = uint32_t(r4.u32 << 3);
    r11.u64 = r4.u64 + r11.u64;
    r11.u64 = uint32_t(r11.u32 << 3);
    r11.u64 = r11.u64 + r3.u64;
    r5.u64 = REX_LOAD_D_U32(r11.u32, 772);
  }
  r11.u64 = uint32_t(r4.u32 << 3);
  r11.u64 = r4.u64 + r11.u64;
  r11.u64 = uint32_t(r11.u32 << 3);
  r7.u64 = r11.u64 + r3.u64;
  r11.u64 = REX_LOAD_D_U32(r7.u32, 768);
  if (r5.s32 == r11.s32) {
    ctx.r5 = r5;
    ctx.r7 = r7;
    return true;
  }
  if (r5.u32 > 3) {
    r8.s64 = 2147418112;
    r8.u64 = r8.u64 | 65535;
  } else {
    static constexpr int64_t kField[4] = {0, 2, 1, 6};
    r8.s64 = kField[r5.u32];
  }
  r9.s64 = r4.s64 + 32;
  r11.u64 = REX_LOAD_D_U32(r3.u32, 2008);
  r6.s64 = 1;
  r9.u64 = r9.u64 & 0xFFFFFFFF;
  r6.u64 = __builtin_rotateleft64(r6.u64, 63);
  r10.s64 = r4.s64 + 48;
  r6.u64 = r9.u8 & 0x40 ? 0 : (r6.u64 >> (r9.u8 & 0x7F));
  r9.u64 = uint32_t(r10.u32 << 1);
  r10.u64 = r10.u64 + r9.u64;
  r10.u64 = uint32_t(r10.u32 << 3);
  r9.u64 = REX_LOAD_U32(r10.u32 + r11.u32);
  r9.u64 = (uint32_t(r8.u32 << 16) & 0x70000u) | (r9.u64 & 0xFFFFFFFFFFF8FFFFull);
  BANJO_HOT_STORE_U32_C(r10.u32 + r11.u32, r9.u32);
  r10.u64 = REX_LOAD_D_U64(r11.u32, 24);
  r10.u64 = r6.u64 | r10.u64;
  BANJO_HOT_STORE_D_U64_C(r11.u32, 24, r10.u64);
  BANJO_HOT_STORE_D_U32_C(r7.u32, 768, r5.u32);
  if (s.Stopped()) [[unlikely]] return true;
  ctx.r5 = r5;
  ctx.r6 = r6;
  ctx.r7 = r7;
  ctx.r8 = r8;
  ctx.r9 = r9;
  ctx.r10 = r10;
  return true;
}

}  // namespace n_82343348

// sub_826A50F0 - the game's VMX memset: r3 = destination, the low byte of r4 the value (rebuilt from its two nibbles
// with lvsl / vslb / vperm for the vector path), r5 = count (its 32-bit part). Under 16 bytes, byte stores; else
// stvlx to 16-byte alignment, 16-byte stores to 128, then 128-byte lines (dcbz128 alone for a zero value; dcbz128 four
// lines ahead and eight 16-byte stores otherwise), 16-byte stores and a closing stvrx: every store inside [r3, r3 +
// r5), every byte the value. Here: one fill and one card pass, as banjo-nx's memset native (n_82C116F0 above). The
// registers it leaves (r4-r10, v0, v12, v13) are C runtime scratch the callers do not read: not reproduced (hand.txt
// leaves them out of exact=, as banjo-nx's memset). Declined: a count with its upper half set, over 64 MB, a range that
// wraps or crosses the physical view.
namespace n_826A50F0 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4Memset)) [[unlikely]] return false;
  if (ctx.r5.u64 >> 32) [[unlikely]] return false;
  const uint32_t dst = ctx.r3.u32, n = ctx.r5.u32;
  if (n > (64u << 20)) [[unlikely]] return false;
  s.Hand(kP4Memset, n);
  if (n == 0) return true;
  if (!detail::Straight(dst, n)) [[unlikely]] return false;
  if (!s.Note(dst, n)) [[unlikely]] return true;
  ::banjo::hot::Card(base, dst, n);
  uint8_t* const d = ::banjo::hot::Raw(base, dst);
  if (n <= 64)
    detail::FillSmall(d, ctx.r4.u8, n);
  else
    std::memset(d, int(ctx.r4.u8), n);
  return true;
}

}  // namespace n_826A50F0

// sub_822BFEA8 - projects a point (r5) to the screen with the view matrix at 0x82A81150: w + f1 stored to r4 + 8; 0
// (r3 = 0) when it lies outside the camera's (+432, +436) range; else 1 / (w + f1) to r4 + 12 and the two screen
// coordinates (x and y over w, scaled by half the viewport's +8 / +12 and offset by its +0 / +4, y negated when the
// byte +458 says so) to r4 + 0 / + 4 (lfs, fmuls, fmadds, fdivs as the generated code computes them, flush off as the
// original sets it; the viewport's integers converted through the stack doublewords r1 - 16 / r1 - 8 as the original
// stores them). The copy's statements in its order on locals; registers as it leaves them (f8-f13, r3, r8-r10; f10-f13
// and r3 when outside).
namespace n_822BFEA8 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4Project)) [[unlikely]] return false;
  s.Hand(kP4Project, 0);
  PPCRegister l_f1 = ctx.f1, l_f8 = ctx.f8, l_f9 = ctx.f9, l_f10 = ctx.f10, l_f11 = ctx.f11, l_f12 = ctx.f12,
              l_f13 = ctx.f13, l_r1 = ctx.r1, l_r3 = ctx.r3, l_r4 = ctx.r4, l_r5 = ctx.r5, l_r8 = ctx.r8,
              l_r9 = ctx.r9, l_r10 = ctx.r10;
  PPCXERRegister xer{};
  PPCCRRegister cr6{};
  PPCRegister r11{}, f0{}, temp{};
  r11.s64 = -2102919168;
  ctx.fpscr.disableFlushMode();
  l_f12.f64 = double(REX_LOAD_D_F32(l_r5.u32, 8));
  l_f11.f64 = double(REX_LOAD_D_F32(l_r5.u32, 0));
  r11.s64 = r11.s64 + 4432;
  l_f10.f64 = double(REX_LOAD_D_F32(l_r5.u32, 4));
  l_f13.f64 = double(REX_LOAD_D_F32(r11.u32, 44));
  l_f12.f64 = REX_FMULS(l_f13.f64, l_f12.f64);
  f0.f64 = double(REX_LOAD_D_F32(r11.u32, 12));
  l_f13.f64 = double(REX_LOAD_D_F32(r11.u32, 28));
  f0.f64 = REX_FMADDS_KNOWN(l_f11.f64, f0.f64, l_f12.f64);
  l_f13.f64 = REX_FMADDS_KNOWN(l_f13.f64, l_f10.f64, f0.f64);
  f0.f64 = double(REX_LOAD_D_F32(r11.u32, 60));
  l_f11.f64 = REX_FADDS(l_f13.f64, f0.f64);
  f0.f64 = REX_FADDS_L(l_f11.f64, l_f1.f64);
  temp.f32 = float(f0.f64);
  BANJO_HOT_STORE_D_U32_C(l_r4.u32, 8, temp.u32);
  if (s.Stopped()) [[unlikely]] return true;
  bool outside = false;
  l_f13.f64 = double(REX_LOAD_D_F32(l_r3.u32, 432));
  cr6.compare(f0.f64, l_f13.f64);
  if (cr6.lt) {
    outside = true;
  } else {
    l_f13.f64 = double(REX_LOAD_D_F32(l_r3.u32, 436));
    cr6.compare(f0.f64, l_f13.f64);
    if (cr6.gt) outside = true;
  }
  if (outside) {
    ctx.f10 = l_f10;
    ctx.f11 = l_f11;
    ctx.f12 = l_f12;
    ctx.f13 = l_f13;
    ctx.r3.s64 = 0;
    return true;
  }
  l_r10.s64 = -2111438848;
  temp.u32 = REX_RO_U32(0x82258A24, 0x3F800000);
  l_f13.f64 = double(temp.f32);
  f0.f64 = REX_FDIVS(l_f13.f64, f0.f64);
  temp.f32 = float(f0.f64);
  BANJO_HOT_STORE_D_U32_C(l_r4.u32, 12, temp.u32);
  l_f9.f64 = double(REX_LOAD_D_F32(l_r5.u32, 8));
  l_r10.u64 = REX_LOAD_D_U8(l_r3.u32, 458);
  l_f10.f64 = double(REX_LOAD_D_F32(r11.u32, 32));
  l_f10.f64 = REX_FMULS(l_f10.f64, l_f9.f64);
  f0.f64 = double(REX_LOAD_D_F32(r11.u32, 0));
  l_f9.f64 = double(REX_LOAD_D_F32(l_r5.u32, 0));
  const bool flip1 = l_r10.u32 != 0;
  l_f12.f64 = double(REX_LOAD_D_F32(r11.u32, 16));
  l_f8.f64 = double(REX_LOAD_D_F32(l_r5.u32, 4));
  f0.f64 = REX_FMADDS_KNOWN(l_f9.f64, f0.f64, l_f10.f64);
  l_f12.f64 = REX_FMADDS_KNOWN(l_f12.f64, l_f8.f64, f0.f64);
  f0.f64 = double(REX_LOAD_D_F32(r11.u32, 48));
  l_f12.f64 = REX_FADDS(l_f12.f64, f0.f64);
  if (flip1) REX_FNEG(l_f12, l_f12);
  l_r8.s64 = -2111438848;
  l_r10.u64 = REX_LOAD_D_U32(l_r3.u32, 8);
  REX_FLUSH_KNOWN_OFF();
  f0.f64 = REX_FDIVS(l_f13.f64, l_f11.f64);
  l_r9.u64 = REX_LOAD_D_U32(l_r3.u32, 0);
  temp.u32 = REX_RO_U32(0x82258A18, 0x3F000000);
  l_f13.f64 = double(temp.f32);
  l_r8.s64 = l_r10.s32;
  xer.ca = (l_r10.s32 < 0) & ((l_r10.u32 & 0x1) != 0);
  l_r10.s64 = l_r10.s32 >> 1;
  temp.s64 = l_r10.s64 + xer.ca;
  l_r10.s64 = temp.s64;
  BANJO_HOT_STORE_D_U64(l_r1.u32, -16, l_r8.u64);
  l_r10.u64 = l_r10.u64 + l_r9.u64;
  l_r10.s64 = l_r10.s32;
  BANJO_HOT_STORE_D_U64(l_r1.u32, -8, l_r10.u64);
  if (s.Stopped()) [[unlikely]] return true;
  l_f11.u64 = REX_SFWD_LOOSE(l_r8.u64, REX_LOAD_D_U64(l_r1.u32, -16));
  l_f11.f64 = double(l_f11.s64);
  l_f10.u64 = l_r10.u64;
  l_f10.f64 = double(l_f10.s64);
  l_f11.f64 = double(float(l_f11.f64));
  l_f10.f64 = double(float(l_f10.f64));
  l_f11.f64 = REX_FMULS(l_f11.f64, f0.f64);
  l_f12.f64 = REX_FMULS(l_f11.f64, l_f12.f64);
  l_f12.f64 = REX_FMADDS_KNOWN(l_f12.f64, l_f13.f64, l_f10.f64);
  temp.f32 = float(l_f12.f64);
  BANJO_HOT_STORE_D_U32_C(l_r4.u32, 0, temp.u32);
  l_f11.f64 = double(REX_LOAD_D_F32(r11.u32, 36));
  l_r10.u64 = REX_LOAD_D_U8(l_r3.u32, 458);
  l_f10.f64 = double(REX_LOAD_D_F32(l_r5.u32, 8));
  l_f10.f64 = REX_FMULS(l_f11.f64, l_f10.f64);
  l_f12.f64 = double(REX_LOAD_D_F32(r11.u32, 4));
  l_f9.f64 = double(REX_LOAD_D_F32(l_r5.u32, 0));
  const bool flip2 = l_r10.u32 != 0;
  l_f11.f64 = double(REX_LOAD_D_F32(r11.u32, 20));
  l_f8.f64 = double(REX_LOAD_D_F32(l_r5.u32, 4));
  l_f12.f64 = REX_FMADDS_KNOWN(l_f9.f64, l_f12.f64, l_f10.f64);
  l_f11.f64 = REX_FMADDS_KNOWN(l_f11.f64, l_f8.f64, l_f12.f64);
  l_f12.f64 = double(REX_LOAD_D_F32(r11.u32, 52));
  l_f12.f64 = REX_FADDS(l_f11.f64, l_f12.f64);
  if (flip2) REX_FNEG(l_f12, l_f12);
  r11.u64 = REX_LOAD_D_U32(l_r3.u32, 12);
  l_r10.u64 = REX_LOAD_D_U32(l_r3.u32, 4);
  l_r3.s64 = 1;
  l_r9.s64 = r11.s32;
  xer.ca = (r11.s32 < 0) & ((r11.u32 & 0x1) != 0);
  r11.s64 = r11.s32 >> 1;
  temp.s64 = r11.s64 + xer.ca;
  r11.s64 = temp.s64;
  BANJO_HOT_STORE_D_U64(l_r1.u32, -8, l_r9.u64);
  r11.u64 = r11.u64 + l_r10.u64;
  r11.s64 = r11.s32;
  BANJO_HOT_STORE_D_U64(l_r1.u32, -16, r11.u64);
  if (s.Stopped()) [[unlikely]] return true;
  l_f11.u64 = REX_SFWD_LOOSE(l_r9.u64, REX_LOAD_D_U64(l_r1.u32, -8));
  l_f11.f64 = double(l_f11.s64);
  l_f10.u64 = r11.u64;
  l_f10.f64 = double(l_f10.s64);
  REX_FLUSH_KNOWN_OFF();
  l_f11.f64 = double(float(l_f11.f64));
  l_f10.f64 = double(float(l_f10.f64));
  f0.f64 = REX_FMULS(l_f11.f64, f0.f64);
  f0.f64 = REX_FMULS(f0.f64, l_f12.f64);
  f0.f64 = REX_FNEG_FUSED(REX_FMADDS_KNOWN(f0.f64, l_f13.f64, -l_f10.f64));
  temp.f32 = float(f0.f64);
  BANJO_HOT_STORE_D_U32_C(l_r4.u32, 4, temp.u32);
  if (s.Stopped()) [[unlikely]] return true;
  ctx.f8 = l_f8;
  ctx.f9 = l_f9;
  ctx.f10 = l_f10;
  ctx.f11 = l_f11;
  ctx.f12 = l_f12;
  ctx.f13 = l_f13;
  ctx.r3 = l_r3;
  ctx.r8 = l_r8;
  ctx.r9 = l_r9;
  ctx.r10 = l_r10;
  return true;
}

}  // namespace n_822BFEA8

// sub_822C18E0 - builds the six frustum planes of a 4x4 matrix (r4) at r3: plane words from sums and differences of
// its columns (fadds / fsubs as the generated code computes them, each with its operands in the original's order, flush
// off as the original sets it; the near plane's three words copied through lfs / stfs, a signalling NaN quieted), then
// each plane's xyz normalised in place (vmsum3fp128, vrsqrtefp with one Newton step, flush on; a zero length keeps the
// plane as it is). Registers as the copy leaves them (f13, r10, v0, v7-v13). Declined: ranges that wrap or cross the
// physical view, a destination over the matrix (the original reads the matrix between its stores).
namespace n_822C18E0 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4FrustumBuild)) [[unlikely]] return false;
  const uint32_t d = ctx.r3.u32, m = ctx.r4.u32;
  if (!detail::Straight(d & ~15u, ((d + 80u) & ~15u) + 16u - (d & ~15u)) || !detail::Straight(m, 64) ||
      pgr4::Overlap(d & ~15u, ((d + 80u) & ~15u) + 16u - (d & ~15u), m, 64)) [[unlikely]]
    return false;
  s.Hand(kP4FrustumBuild, 0);
  auto f = [&](uint32_t off) { return double(REX_LOAD_D_F32(m, off)); };
  ctx.fpscr.disableFlushMode();
  // {destination offset, the first operand's offset, the second's, 1 = add / 0 = subtract}: OP(F(b), F(a)) as the
  // original's "f13 = F(a); f0 = F(b); f0 = OP(f0, f13)".
  static constexpr uint8_t kOps[20][4] = {
      {0, 0, 12, 1},   {4, 28, 16, 1},  {8, 32, 44, 1},  {12, 48, 60, 1}, {16, 12, 0, 0},  {20, 28, 16, 0},
      {24, 44, 32, 0}, {28, 60, 48, 0}, {32, 4, 12, 1},  {36, 28, 20, 1}, {40, 36, 44, 1}, {44, 60, 52, 1},
      {48, 12, 4, 0},  {52, 28, 20, 0}, {56, 44, 36, 0}, {60, 60, 52, 0}, {80, 12, 8, 0},  {84, 28, 24, 0},
      {88, 44, 40, 0}, {92, 60, 56, 0}};
  if (!s.Note(d, 96)) [[unlikely]] return true;
  for (uint32_t k = 0; k < 16; ++k) {
    const double b = f(kOps[k][1]), a = f(kOps[k][2]);
    PPCRegister t{};
    t.f32 = float(kOps[k][3] ? REX_FADDS(b, a) : REX_FSUBS(b, a));
    pgr4::PutW(base, d + kOps[k][0], t.u32);
  }
  for (uint32_t k = 0; k < 4; ++k)
    pgr4::PutW(base, d + 64u + 4u * k, rex::ppc::QuietSingleBits(uint32_t(REX_LOAD_D_U32(m, 8u + 16u * k))));
  for (uint32_t k = 16; k < 20; ++k) {
    const double b = f(kOps[k][1]), a = f(kOps[k][2]);
    PPCRegister t{};
    t.f32 = float(REX_FSUBS(b, a));
    pgr4::PutW(base, d + kOps[k][0], t.u32);
  }
  ::banjo::hot::Card(base, d, 96);
  const double f13 = f(56);
  using pgr4::F;
  using pgr4::I;
  const simde__m128 v10 = pgr4::Zero(), v11 = F(simde_mm_set1_epi32(0x3F000000));
  simde__m128 v0{}, v7{}, v8{}, v9{}, v12{}, v13{};
  for (uint32_t k = 0; k < 6; ++k) {
    const uint32_t p = d + 16u * k;
    v12 = F(PGR4_LVX(p));
    ctx.fpscr.enableFlushMode();
    v0 = simde_mm_dp_ps(v12, v12, 0xEF);
    v13 = REX_VRSQRTEFP(v0);
    v9 = v0;
    v8 = simde_mm_mul_ps(v0, v11);
    v0 = simde_mm_cmpeq_ps(v0, v10);
    v7 = simde_mm_mul_ps(v13, v13);
    v8 = REX_VNMSUBFP(v8, v7, v11);
    v13 = REX_VMADDFP(v13, v8, v13);
    v13 = simde_mm_mul_ps(v12, v13);
    v0 = pgr4::Sel(v13, v9, v0);
    PGR4_STVX(p, I(v0));
  }
  ctx.f13.f64 = f13;
  ctx.r10.s64 = 0;
  using pgr4::PutPs;
  PutPs(ctx.v0, v0);
  PutPs(ctx.v7, v7);
  PutPs(ctx.v8, v8);
  PutPs(ctx.v9, v9);
  PutPs(ctx.v10, v10);
  PutPs(ctx.v11, v11);
  PutPs(ctx.v12, v12);
  PutPs(ctx.v13, v13);
  return true;
}

}  // namespace n_822C18E0

// sub_828D7DB0 - Project Gotham Racing 4's XDK C runtime memcpy (the user, 2026-12-04: "Please make a native for
// memcpy"). tools/crt_signatures.py finds it as sa2-nx's sub_827F05C0 (290 words, a unique match with bangaio-nx's,
// nights-nx's and bejeweled3-nx's databases), the routine banjo-nx's native n_82C111C0 above was written from: the
// same instructions (r3 stored as a doubleword at r1 - 8 first and reloaded at every return; a byte head to 8-byte
// alignment, then 128-byte blocks / doublewords / words / bytes by the source's alignment, forward). So the same
// native: one copy (memmove for an overlap below the destination, the forward copy's result), one card pass, the saved
// r3 written; declined: a destination that overlaps the source above it (the forward copy smears), ranges that wrap or
// cross the physical view, a destination over the save slot. Its key is banjo_hand_memcpy; r3 is left as the original
// leaves it (hand.txt exact=r3), r0 and r4-r12 are the routine's scratch (banjo-nx's, sa2-nx's natives of it).
namespace n_828D7DB0 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  return n_82C111C0::Native(ctx, base, s);
}

}  // namespace n_828D7DB0

// The user, 2026-12-04: "See if you can reuse any natives from n and b or other ports". Every other port's hand.txt
// functions signed in its own image the way tools/crt_signatures.py signs (185 functions of 24 ports) and looked for in
// PGR4's: five matches besides the memcpy above. Two are wired here; the memset sub_828D8CA0 (blur-nx's sub_82953880)
// already has PGR4's own native (kP4Fill); not reused: katamari-nx's sine (the same 63 words as sub_826D8988, but its
// native reads Katamari's constant addresses; 0 console samples here) and Peggle's _stricmp / strstr natives (another
// native system; 4 and 0 samples).

// sub_828D8238 - memcpy(r3 = dst, r4 = src, r5 = n), the C runtime's small forward copy: bytes until dst is
// word-aligned (at most n), then words (lwz / stw, or four lbz merged by rlwimi when the source is not word-aligned),
// the last 0-3 bytes. blur-nx's sub_82954218 (a unique 42-word match), so its native (blur_hand_natives_crt.h): the
// host's moves (the overlapping 16/8/4/2-byte forms up to 128 bytes, memmove above, out of line), one range check and
// one card range a call. Profiles: 129 console samples of its own (localized_bulk.txt), and inlined in the copies of
// sub_82806450 (147 samples, 5 calls) and sub_826A4B88 (78, 1 call) on XT@827FF688.
// Registers: r4 = src + n, r6 = dst + n, r5 = n - the head bytes; with any words: r7 = the last word (big-endian, its
// upper word zero), and when the source after the head is not word-aligned r8 / r9 / r10 = that word's bytes 2 / 1 / 0.
// A forward copy is a memmove unless dst lies inside (src, src + n) (then it repeats what it already copied): declined.
// Declined too: n >= 2^31, ranges that wrap 4 GB or cross the physical-view boundary.
namespace pgr4_crt {
// Above 128 bytes, out of line: many copies inline the native.
[[gnu::noinline]] inline void MoveLarge(uint8_t* d, const uint8_t* s, uint32_t n) { std::memmove(d, s, n); }
}  // namespace pgr4_crt

namespace n_828D8238 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!katamari::KOn(kP4WordCopy)) [[unlikely]] return false;
  const uint64_t d64 = ctx.r3.u64, s64 = ctx.r4.u64, n64 = ctx.r5.u64;
  if (n64 >= 0x80000000ull) [[unlikely]] return false;
  const uint32_t d = uint32_t(d64), src = uint32_t(s64), n = uint32_t(n64);
  if (n != 0) {
    if (!detail::Straight(d, n) || !detail::Straight(src, n)) [[unlikely]] return false;
    if (uint32_t(d - src) - 1u < n - 1u) [[unlikely]] return false;  // src < d < src + n: a forward smear
  }
  const uint32_t mis = d & 3u;
  const uint32_t head = mis ? (n < 4u - mis ? n : 4u - mis) : 0u;
  const uint32_t words = (n - head) >> 2;
  s.Hand(kP4WordCopy, n);
  // The last word's source bytes, read before the copy (the copy may overwrite them when dst < src).
  uint32_t last = 0;
  if (words != 0) {
    const uint8_t* q = ::banjo::hot::Raw(base, src + head + 4u * (words - 1u));
    last = uint32_t(q[0]) << 24 | uint32_t(q[1]) << 16 | uint32_t(q[2]) << 8 | uint32_t(q[3]);
  }
  if (n != 0) {
    if (!s.Note(d, n)) [[unlikely]] return true;
    ::banjo::hot::Card(base, d, n);
    uint8_t* dp = ::banjo::hot::Raw(base, d);
    const uint8_t* sp = ::banjo::hot::Raw(base, src);
    if (n <= 64u)
      detail::CopySmall(dp, sp, n);
    else if (n <= 128u)
      detail::CopyMedium(dp, sp, n);
    else
      pgr4_crt::MoveLarge(dp, sp, n);
  }
  ctx.r4.u64 = s64 + n64;
  ctx.r5.u64 = n64 - head;
  ctx.r6.u64 = d64 + n64;
  if (words != 0) {
    ctx.r7.u64 = last;
    if ((src + head) & 3u) {
      ctx.r8.u64 = (last >> 8) & 0xFFu;
      ctx.r9.u64 = (last >> 16) & 0xFFu;
      ctx.r10.u64 = last >> 24;
    }
  }
  return true;
}

}  // namespace n_828D8238

// sub_828DB5F0 - the XDK C runtime's memmove (r3 = dst, r4 = src, r5 = n, r3 returned): bangaio-nx's sub_82424250 and
// sa2-nx's sub_827EF8B0 (a unique 47-word match). The original: `cmpw cr0,r3,r4; beqlr` (dst == src: nothing, not
// even a store), `bge` to its own backward byte / word copy (dst > src, SIGNED), else a tail call of the memcpy
// sub_828D7DB0 with the same r1 (so memcpy's `std r3,-8(r1)` is in the same slot). So bangaio-nx's native: equal returns
// at once; signed dst < src is the memcpy native exactly (its declines run the generated copy, which tail-calls memcpy
// as the original does); every other call is DECLINED (the backward copy's own order). Key banjo_hand_memcpy (as there).
namespace n_828DB5F0 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!On(kMemcpy)) [[unlikely]] return false;
  const int32_t dst = ctx.r3.s32, src = ctx.r4.s32;
  if (dst == src) return true;
  if (dst > src) return false;
  return n_82C111C0::Native(ctx, base, s);
}

}  // namespace n_828DB5F0

// pgr4-nx (2026-12-08): the audio threads' natives.
#include "cpu/hot/pgr4_hand_audio.h"
// pgr4-nx (2026-12-08, round 2): XAudio's reverb.
#include "cpu/hot/pgr4_hand_reverb.h"
#include "cpu/hot/pgr4_hand_audio2.h"
// pgr4-nx (2026-12-08, round 3).
#include "cpu/hot/pgr4_hand_audio3.h"

// PGR4_NATIVES_NEXT

}  // namespace banjo::hand

// pgr4-nx (2026-12-16): the SDK library natives (C runtime, maths, printf, XAudio, the C++ runtime beside it, Direct3D-side
// maths), cpu/hot/sdk/. Their group switch first: a set bit of g_pgr4_sdk_off turns a group off.
namespace banjo::hand {
[[gnu::always_inline]] inline bool SdkOn(unsigned group) {
  int word = ::banjo::renut_gpu::g_pgr4_sdk_off;
  if (word < 0) [[unlikely]] word = ::banjo::renut_gpu::Pgr4SdkInit();
  return ((unsigned(word) >> group) & 1u) == 0u;
}
// pgr4-nx (2026-12-16): the faster library natives (cpu/hot/fast/): a bit each of g_pgr4_fast_off, set = off; and their
// counters (calls taken, declines, fast-path refusals: the numbers each header's notes list), printed with the [hot] report.
[[gnu::always_inline]] inline bool FastOn(unsigned bit) {
  uint64_t word = ::banjo::renut_gpu::g_pgr4_fast_off;
  if (word >> 63) [[unlikely]] word = ::banjo::renut_gpu::Pgr4FastInit();
  return ((word >> bit) & 1u) == 0u;
}
inline constexpr unsigned kFastStats = 6400;
inline uint64_t g_pgr4_fast_stat[kFastStats];
}  // namespace banjo::hand
#define PGR4_FAST_ON(bit) (::banjo::hand::FastOn(bit))
#define PGR4_FAST_STAT(k) (++::banjo::hand::g_pgr4_fast_stat[(k)])
#include "cpu/hot/sdk/pgr4_sdk_natives.h"
