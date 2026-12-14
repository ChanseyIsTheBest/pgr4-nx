#!/usr/bin/env python3
"""pgr4-nx (2026-12-14, for the web installer's shader list): more predicted pipelines from a recorded pipeline list, in
tools/deko3d_variant_predict.py's format (for tools/deko3d_variant_cache.py --predicted).

The predictor guesses the draws of shaders no recording drew. On Project Gotham Racing 4 nearly every variant a later
session asked for was a shader drawn before, in a combination not seen yet: another set of plain textures (constant
926), another boolean or alpha state (903, 901). Here each recorded draw of a pixel shader is written again with every
value that the same shader was seen with at one of those constants, one constant at a time; a second group (the other
draw states) gets a lower score.

Measured on the user's own card's list (4,768 records, 12-05 to 12-14), its first three quarters against the 124 stage
variants that came later: the predictor alone 4 % (score 0.0908) to 6.5 % (all of it); crossed 51 % (the first group) and
65 % (both).

    python tools/deko3d_variant_cross.py --list pipeline_list.bin --out cross.txt [--merge predicted.txt]
--merge: the predictor's lines go into the output too, with their own scores."""
import argparse
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import deko3d_variant_cache as vc  # noqa: E402

LIKELY = ((926,), (903,), (901,))
OTHER = ((990,), (1133,), (1142,), (1157,), (1158,), (909,), (929,), (1128,), (1129,), (1130,))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--list', action='append', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--merge', default='')
    ap.add_argument('--likely', type=float, default=0.5, help='the score of the first group')
    ap.add_argument('--other', type=float, default=0.1, help='the score of the second')
    ap.add_argument('--most', type=int, default=64, help='a constant with more values than this at one shader is left alone')
    a = ap.parse_args()
    records = set()
    for path in a.list:
        for (vs, ps), spec in vc.read_list(path, True, primary_only=True):
            if int(ps, 16):
                records.add((vs, ps, tuple(sorted(spec.items()))))
    by = collections.defaultdict(list)
    for vs, ps, spec in records:
        by[ps].append((vs, dict(spec)))
    best = {}
    for score, groups in ((a.likely, LIKELY), (a.other, OTHER)):
        for ps, draws in by.items():
            for group in groups:
                values = {tuple(d.get(k) for k in group) for _, d in draws}
                if not 2 <= len(values) <= a.most:
                    continue
                for vs, d in draws:
                    for value in values:
                        s = {k: v for k, v in d.items() if k not in group}
                        s.update((k, v) for k, v in zip(group, value) if v is not None)
                        made = (vs, ps, tuple(sorted(s.items())))
                        if made not in records and score > best.get(made, 0):
                            best[made] = score
    n = 0
    with open(a.out, 'w', encoding='utf-8', newline='\n') as f:
        if a.merge:
            for line in open(a.merge, encoding='utf-8'):
                f.write(line)
                n += 1
        for (vs, ps, spec), score in sorted(best.items(), key=lambda x: (-x[1], x[0])):
            f.write('vs %s ps %s score=%.4f %s\n' % (vs, ps, score, ' '.join('%d=%d' % (k, v) for k, v in spec)))
    print('deko3d_variant_cross: %d recorded draws of %d pixel shaders; %d crossed pipelines%s -> %s' % (
        len(records), len(by), len(best), ', %d of the predictor' % n if a.merge else '', a.out))


if __name__ == '__main__':
    main()
