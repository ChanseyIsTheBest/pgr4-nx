#!/usr/bin/env python3
"""pgr4-nx (2026-12-04): Renut's Direct3D device offsets, from Beautiful Katamari's layout (XDK 2.0.5632) to Project
Gotham Racing 4's (XDK 2.0.6132 QFE 4). halo3-nx's tools/renut_device_offsets_halo3.py (from pacman-nx's tool; credit both):
Halo 3 is the same XDK (2.0.6132 QFE 0) and its zones were measured on 491 same-shape function pairs there. Checked on
this game (out/layout_measure.py on the hook map's 74 Direct3D pairs of equal length, docs/pgr4-notes.md "The device
layout"): no shift for 122 offsets up to 13440, +8 from 13492 (the command buffer) to 22248, +16 at 22260-22264 (the
behavior flags), the allocation 22400 bytes (Direct3D_CreateDevice sub_826CD270 `li r4,128; li r3,22400`): Halo 3's.

Every literal katamari-nx moved carries its N&B (title update 3) value in the comment: `katamari-nx: X->Y`. The new
value comes from Y by the zones below. Masks and sizes on those lines are left alone: only literals equal to Y are
rewritten, and the line's comment says `pgr4-nx: Y->new`.

  python -P tools/renut_device_offsets_pgr4.py [--dry-run]
"""
import argparse
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GPU = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu')
PAIR = re.compile(r'katamari-nx: ?((?:0x[0-9A-Fa-f]+|\d+)->(?:0x[0-9A-Fa-f]+|\d+)(?:, ?(?:0x[0-9A-Fa-f]+|\d+)->(?:0x[0-9A-Fa-f]+|\d+))*)')
ONE = re.compile(r'(0x[0-9A-Fa-f]+|\d+)->(0x[0-9A-Fa-f]+|\d+)')

# Katamari -> Halo 3 = PGR4 (XDK 2.0.6132). (first, last, delta)
ZONES = [
    (0, 13428, 0),        # 72 literals measured up to InKickOff 13216; VerticesRingEnd 13428 (DrawVerticesUP sub_8217E098 `lwz r11,13428(r31)`)
    (13480, 22248, 8),    # the export count 13480->13488 (BeginExport sub_8215D7E0), CommandBuffer 13492->13500 ... gamma 22244->22252
    (22252, 22271, 16),   # BehaviorFlags 22264->22280
]
EXPLICIT = {22272: 22400}  # kDeviceAllocSize: Direct3D_CreateDevice (Halo 3 sub_825BE498, PGR4 sub_826CD270) `li r3,22400; li r4,128`


def h3(y):
    if y in EXPLICIT:
        return EXPLICIT[y]
    for lo, hi, d in ZONES:
        if lo <= y <= hi:
            return y + d
    return None


def respell(old, new):
    return f'0x{new:X}' if old.lower().startswith('0x') else str(new)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dry-run', action='store_true')
    a = ap.parse_args()
    changed_lines = unplaced = 0
    report = []
    for d, _, fs in os.walk(GPU):
        for f in fs:
            if not f.endswith(('.cpp', '.h', '.inc')):
                continue
            p = os.path.join(d, f)
            t = open(p, encoding='utf-8', errors='surrogateescape', newline='').read()
            lines = t.split('\n')
            dirty = False
            for i, line in enumerate(lines):
                if 'pgr4-nx:' in line:
                    continue
                m = PAIR.search(line)
                if not m:
                    continue
                code, sep, comment = line.partition('//')
                notes = []
                for xs, ys in ONE.findall(m.group(1)):
                    x, y = int(xs, 0), int(ys, 0)
                    if x >= 0x10000:  # a guest data address: tools/renut_hook_remap_pgr4.py
                        continue
                    new = h3(y)
                    if new is None:
                        unplaced += 1
                        report.append(f'NO ZONE {f}:{i + 1} N&B {x} Katamari {y}: {line.strip()[:90]}')
                        continue
                    if new == y:
                        continue
                    rx = re.compile(r'(?<![0-9A-Za-z_.])' + re.escape(ys) + r'(?:[uU])?(?![0-9A-Za-z_.])')
                    if rx.search(code):
                        code = rx.sub(respell(ys, new), code, count=1)
                        notes.append(f'{ys}->{respell(ys, new)}')
                    else:
                        report.append(f'NOT IN CODE {f}:{i + 1} {ys}: {code.strip()[:90]}')
                if notes:
                    lines[i] = code + sep + comment.rstrip('\r') + ' (pgr4-nx: ' + ', '.join(notes) + ')' + ('\r' if line.endswith('\r') else '')
                    dirty = True
                    changed_lines += 1
            if dirty and not a.dry_run:
                open(p, 'w', encoding='utf-8', errors='surrogateescape', newline='').write('\n'.join(lines))
    print(f'{changed_lines} lines rewritten, {unplaced} values with no zone')
    print('\n'.join(report))


if __name__ == '__main__':
    main()
