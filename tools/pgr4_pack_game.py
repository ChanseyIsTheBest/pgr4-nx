#!/usr/bin/env python3
"""pgr4-nx (2026-12-04, the user: "LZ4 everything"; pgr3-nx's tools/pgr3_pack_game.py, its user: "zxc compress movies and
L4Z compress everything else anyways"): a game folder for the port made from the extracted disc and the re-encoded
media, as the web installer would make it:

  - the Bink movies as their H.265 stand-ins (tools/pgr4_movies_hevc.py: NAME.bik.hevc, ZXC-packed as
    NAME.bik.hevc.lz4b when that is smaller), the originals left out (a plain NAME beside its stand-in wins);
  - the music as Ogg Opus stand-ins (tools/pgr4_music_opus.py: NAME.wma.opus / NAME.mp3.opus), the originals left out;
  - pgr4-nx: the sound banks as their Opus stand-ins (the installer's test/xmop_node.mjs with lib/baf.js: NAME.baf.xmop),
    LZ4-packed as NAME.baf.xmop.lz4b like everything else, the originals left out;
  - default.xex, gw.xex and the title update's .xexp as they are (never packed);
  - files under --min-pack (64 KB) as they are;
  - everything else LZ4-packed (tools/lz4b_pack.py: LZ4 HC level 9 in 256 KB blocks) as NAME.lz4b, whether it saves
    or not (the user's choice; the game's data is compressed already: 97.5-99.3 % in the samples measured).

A file kept as it is becomes a hard link to the original (no space, and never written through: the tool only links,
packs into new files and copies). The destination must not exist yet.

Game data: the destination never goes into git or anywhere public.

  python tools/pgr4_pack_game.py GAME MOVIES_HEVC MUSIC_OPUS DEST [--banks BANKS_XMOP] [--jobs 6] [--min-pack 65536]
      [--no-lz4]
"""
import argparse
import concurrent.futures
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASIS = {'default.xex', 'gw.xex', 'default.xexp', 'gw.xexp'}


def place(src, dst):
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    try:
        os.link(src, dst)
    except OSError:
        shutil.copy2(src, dst)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('game')
    ap.add_argument('movies')
    ap.add_argument('music')
    ap.add_argument('dest')
    ap.add_argument('--banks', default=None, help='the bank stand-ins (NAME.baf.xmop), game paths')
    ap.add_argument('--jobs', type=int, default=6)
    ap.add_argument('--min-pack', type=int, default=65536)
    ap.add_argument('--no-lz4', action='store_true', help='link the other files as they are (a quick test folder)')
    a = ap.parse_args()
    if os.path.exists(a.dest):
        sys.exit(f'{a.dest} exists: give a new folder')
    jobs = []
    counts = {'movie': 0, 'music': 0, 'bank': 0, 'asis': 0, 'small': 0, 'lz4': 0, 'plain': 0}
    for d, _, files in os.walk(a.game):
        for f in files:
            src = os.path.join(d, f)
            rel = os.path.relpath(src, a.game)
            low = f.lower()
            out = os.path.join(a.dest, rel)
            if low.endswith('.bik'):
                for suffix in ('.hevc.lz4b', '.hevc'):
                    s = os.path.join(a.movies, rel + suffix)
                    if os.path.exists(s):
                        place(s, out + suffix)
                        counts['movie'] += 1
                        break
                else:
                    place(src, out)
                    counts['plain'] += 1
                continue
            if low.endswith(('.wma', '.mp3')):
                s = os.path.join(a.music, rel + '.opus')
                if os.path.exists(s):
                    place(s, out + '.opus')
                    counts['music'] += 1
                else:
                    place(src, out)
                    counts['plain'] += 1
                continue
            if low.endswith('.baf') and a.banks and os.path.exists(os.path.join(a.banks, rel + '.xmop')):
                s = os.path.join(a.banks, rel + '.xmop')  # pgr4-nx: the stand-in, LZ4-packed below
                counts['bank'] += 1
                jobs.append((s, out + '.xmop.lz4b'))
                continue
            if low in ASIS:
                place(src, out)
                counts['asis'] += 1
                continue
            if a.no_lz4 or os.path.getsize(src) < a.min_pack:
                place(src, out)
                counts['small' if not a.no_lz4 else 'plain'] += 1
                continue
            jobs.append((src, out + '.lz4b'))
    print(f'pgr4_pack_game: {counts}; {len(jobs)} files to pack with LZ4', flush=True)

    def pack(job):
        src, dst = job
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        r = subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'lz4b_pack.py'), 'pack', '--level', '9',
                            '--block', '262144', src, dst], capture_output=True, text=True)
        if r.returncode != 0 or not os.path.exists(dst):
            if os.path.exists(dst):
                os.remove(dst)
            place(src, dst[:-len('.lz4b')])
            return src, os.path.getsize(src), os.path.getsize(src), False
        return src, os.path.getsize(src), os.path.getsize(dst), True

    total_in = total_out = 0
    failed = 0
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as ex:
        for src, size_in, size_out, ok in ex.map(pack, jobs):
            total_in += size_in
            total_out += size_out
            failed += not ok
    counts['lz4'] = len(jobs) - failed
    print(f'pgr4_pack_game: LZ4 {total_in / 1e6:.1f} MB -> {total_out / 1e6:.1f} MB ({failed} kept plain after an error); '
          f'{counts}')


if __name__ == '__main__':
    main()
