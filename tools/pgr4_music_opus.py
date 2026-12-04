#!/usr/bin/env python3
"""pgr4-nx (2026-12-04; pgr3-nx's tools/pgr3_music_opus.py, 2026-12-01; PGR4: 115 WMA / MP3 in Game\Audio\Music0-1). pgr3-nx's: the game's music (the radio's 202 WMA files, the front end's 7 MP3) as Ogg Opus stand-ins,
NAME.wma.opus / NAME.mp3.opus, which the title playlist player (sdk/src/audio/wma_player.cpp) plays in place of NAME
(it tries NAME.opus first). The game reads the songs only by the names its TitlePlaylists.ini lists and hands them to
XMP, so the originals can be left out of a game folder that has the stand-ins.

ffmpeg's libopus, 48 kHz stereo VBR, --kbps (96 by default) for both the WMA (160 kbit/s WMA v2) and the MP3 (256 kbit/s).
The first set (2026-12-01 06:20) was 112 / 128 kbit/s: 1,123.2 -> 770.9 MB; the user expected more, so 96 (Opus's
usual point for stereo music near the source; lower risks a second lossy encode's artefacts on the radio's rock).
A file whose Opus is not smaller stays as it is.

Game data: the output never goes into git or anywhere public.

  python tools/pgr4_music_opus.py GAME_FOLDER OUT_FOLDER [--kbps 96] [--jobs 6] [--ffmpeg C:/ffmpeg/ffmpeg.exe]
"""
import argparse
import concurrent.futures
import os
import subprocess

EXTENSIONS = ('.wma', '.mp3')


def one(ffmpeg, game, out, rel, kbps):
    src = os.path.join(game, rel)
    dst = os.path.join(out, rel + '.opus')
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    rate = f'{kbps}k'
    r = subprocess.run([ffmpeg, '-v', 'error', '-y', '-i', src, '-vn', '-map_metadata', '-1', '-ac', '2', '-ar', '48000',
                        '-c:a', 'libopus', '-b:a', rate, '-vbr', 'on', '-application', 'audio', dst],
                       capture_output=True, text=True)
    if r.returncode != 0 or not os.path.exists(dst):
        return rel, 'FAILED ' + r.stderr.strip()[-200:], os.path.getsize(src), 0
    if os.path.getsize(dst) >= os.path.getsize(src):
        os.remove(dst)
        return rel, 'kept (not smaller)', os.path.getsize(src), 0
    return rel, 'opus ' + rate, os.path.getsize(src), os.path.getsize(dst)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('game')
    ap.add_argument('out')
    ap.add_argument('--kbps', type=int, default=96)
    ap.add_argument('--jobs', type=int, default=6)
    ap.add_argument('--ffmpeg', default='C:/ffmpeg/ffmpeg.exe')
    a = ap.parse_args()
    songs = []
    for d, _, files in os.walk(a.game):
        for f in files:
            if os.path.splitext(f)[1].lower() in EXTENSIONS:
                songs.append(os.path.relpath(os.path.join(d, f), a.game))
    songs.sort()
    total_in = total_out = 0
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as ex:
        for rel, what, size_in, size_out in ex.map(lambda r: one(a.ffmpeg, a.game, a.out, r, a.kbps), songs):
            total_in += size_in
            total_out += size_out or size_in
            print(f'{rel}: {what}, {size_in / 1e6:.2f} -> {(size_out or size_in) / 1e6:.2f} MB', flush=True)
    print(f'pgr4_music_opus: {len(songs)} songs, {total_in / 1e6:.1f} MB -> {total_out / 1e6:.1f} MB')


if __name__ == '__main__':
    main()
