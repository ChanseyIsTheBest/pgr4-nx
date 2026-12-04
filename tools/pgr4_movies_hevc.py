#!/usr/bin/env python3
"""pgr4-nx (2026-12-04; pgr3-nx's tools/pgr3_movies_hevc.py, 2026-12-01): every Bink movie of the game as NAME.bik.hevc (tools/bik_hevc_pack.py, kameo-nx's constant-quality
ladder: NVENC, CQ 32 down until the mean PSNR reaches 40 dB, kept Bink when that needs 90 % of its size or more), each
checked (--check: every byte outside the video data as it was, every tag in place, the PSNR), then ZXC-packed
(out/zxcb_pack.exe, level 7, 512 KB blocks) as NAME.bik.hevc.lz4b when that saves anything.

Game data: the output never goes into git or anywhere public.

  python tools/pgr4_movies_hevc.py GAME_FOLDER OUT_FOLDER [--jobs 2]
"""
import argparse
import concurrent.futures
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def one(game, out, rel):
    src = os.path.join(game, rel)
    dst = os.path.join(out, rel + '.hevc')
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    tool = os.path.join(ROOT, 'tools', 'bik_hevc_pack.py')
    r = subprocess.run([sys.executable, '-P', tool, src, dst, '--encoder', 'hevc_nvenc', '--cq', '32', '--mean-psnr',
                        '40', '--keep-above', '0.9'], capture_output=True, text=True)
    if r.returncode == 3 or not os.path.exists(dst):
        return rel, 'kept Bink', os.path.getsize(src), 0, (r.stdout + r.stderr).strip().splitlines()[-1:]
    c = subprocess.run([sys.executable, '-P', tool, src, dst, '--check'], capture_output=True, text=True)
    lines = c.stdout.strip().splitlines()
    ok = c.returncode == 0 and any('differ: 0' in l for l in lines) and any('tags not where they should be: 0' in l for l in lines)
    if not ok:
        os.remove(dst)
        return rel, 'CHECK FAILED', os.path.getsize(src), 0, lines[-3:]
    packed = dst + '.lz4b'
    p = subprocess.run([os.path.join(ROOT, 'out', 'zxcb_pack.exe'), dst, packed, '7', '512'], capture_output=True,
                       text=True)
    final = dst
    if p.returncode == 0 and os.path.exists(packed) and os.path.getsize(packed) < os.path.getsize(dst):
        os.remove(dst)
        final = packed
    elif os.path.exists(packed):
        os.remove(packed)
    return rel, 'H.265', os.path.getsize(src), os.path.getsize(final), [l for l in lines if 'PSNR' in l][-1:]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('game')
    ap.add_argument('out')
    ap.add_argument('--jobs', type=int, default=2)
    a = ap.parse_args()
    movies = []
    for d, _, files in os.walk(a.game):
        for f in files:
            if f.lower().endswith('.bik'):
                movies.append(os.path.relpath(os.path.join(d, f), a.game))
    movies.sort(key=lambda r: -os.path.getsize(os.path.join(a.game, r)))
    total_in = total_out = 0
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as ex:
        for rel, what, size_in, size_out, note in ex.map(lambda r: one(a.game, a.out, r), movies):
            total_in += size_in
            total_out += size_out if size_out else size_in
            print(f'{rel}: {what}, {size_in / 1e6:.1f} -> {(size_out or size_in) / 1e6:.1f} MB {" ".join(note)}',
                  flush=True)
    print(f'pgr4_movies_hevc: {len(movies)} movies, {total_in / 1e6:.1f} MB -> {total_out / 1e6:.1f} MB')


if __name__ == '__main__':
    main()
