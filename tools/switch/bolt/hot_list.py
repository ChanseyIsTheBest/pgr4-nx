#!/usr/bin/env python3
"""pgr4-nx (2026-12-12, the user: "Commit, install, then BOLT"): which functions llvm-bolt instruments, as a list for
-funcs-file-no-regex (docs/bolt-switch.md, "The run", step 2; docs/pgr4-notes.md, "BOLT, the fair test"). Instrumenting
every function needs far more memory and makes the recording race much slower. Three groups:
  - generated game functions, the busiest by the PGO training profile (tools/pgo_activity.py's reading of
    pgo-inplace/) up to --coverage of their activity;
  - the natives' copies' out-of-line callees (banjo::hot, banjo::hand);
  - the renderer and the graphics layer whole (names with a renut, plume or dk prefix): their hot functions are private
    (anonymous namespaces), which the .gcda files cannot name, and they are what the render thread runs.
The names are the ELF's own, LTO suffixes (.lto_priv.0, .part.0, .constprop.0, .isra.0) included; a file-private
function is also written as BOLT names it (NAME/1 to NAME/4), or BOLT leaves it out without a word.
   python tools/switch/bolt/hot_list.py renut.bolt-input.elf OUT.txt [--coverage 0.9999] [--pgo pgo-inplace] [--nm FILE]
--nm FILE: the output of nm -S --defined-only, made where the ELF is, instead of running devkitA64's nm here."""
import collections
import os
import re
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..'))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import pgo_activity as pa  # noqa: E402

args = sys.argv[1:]
coverage = float(args[args.index('--coverage') + 1]) if '--coverage' in args else 0.9999
pgo = args[args.index('--pgo') + 1] if '--pgo' in args else os.path.join(ROOT, 'pgo-inplace')
elf, out = args[0], args[1]
NM = os.path.join(os.environ.get('DEVKITPRO_WIN', 'C:/devkitPro'), 'devkitA64', 'bin', 'aarch64-none-elf-nm')

local = set()  # file-private names: BOLT calls them NAME/1, NAME/2 ...
syms = []  # (name, size) of the ELF's functions (--nm FILE: nm -S --defined-only's output, made where the ELF is)
nm_text = (open(args[args.index('--nm') + 1], encoding='utf-8', errors='replace').read() if '--nm' in args else
           subprocess.run([NM, '-S', '--defined-only', elf], capture_output=True, text=True).stdout)
for line in nm_text.splitlines():
    p = line.split(None, 3)
    if len(p) == 4 and p[2] in 'tTwW':
        syms.append((p[3].strip(), int(p[1], 16)))
        if p[2] == 't':
            local.add(p[3].strip())

# the ELF's generated functions by profile id; their activity from the .gcda files
by_id = {}
for name, _ in syms:
    base = name.split('.', 1)[0]
    if re.fullmatch(r'(?:__imp__)?sub_[0-9A-F]{8}', base):
        by_id[pa.profile_id(base)] = base
activity = collections.Counter()
for f in sorted(os.listdir(pgo)):
    if f.endswith('.gcda'):
        for rec in pa.read_gcda(os.path.join(pgo, f)):
            if rec[0] in by_id:
                activity[by_id[rec[0]]] += sum(rec[1])
ranked = sorted(activity.items(), key=lambda kv: -kv[1])
total = sum(activity.values())
hot, seen = set(), 0
for name, n in ranked:
    if n <= 0 or seen >= coverage * total:
        break
    hot.add(name)
    seen += n

RENDER = re.compile(r'^(?:_ZN[KVr]?K?(?:5renut|5plume|5renut3gpu)|_ZN[KVr]?K?12_GLOBAL__N_1|plume_|_ZN[KVr]?K?2dk|dk[A-Z])')
game, render, copies = [], [], []
for name, size in syms:
    base = name.split('.', 1)[0]
    if base in hot:
        game.append((name, size))
    elif RENDER.match(name) or '5renut' in name or '5plume' in name:
        render.append((name, size))
    elif name.startswith('_ZN5banjo3hot') or name.startswith('_ZN5banjo4hand'):  # the copies' out-of-line callees
        copies.append((name, size))
names = set(n for n, _ in game + render + copies)
for name in list(names):
    if name in local:
        names.update('%s/%d' % (name, k) for k in range(1, 5))
with open(out, 'w', newline='\n') as f:
    for name in sorted(names):
        f.write(name + '\n')
print('%d copies\' callees (%.2f MB); %d names written with BOLT\'s forms' % (len(copies), sum(s for _, s in copies) / 1e6, len(names)))
print('%s: %d game functions (%.2f MB, %.4f of the activity of %d that ran), %d renderer/graphics functions (%.2f MB); '
      '%d names in %s' % (os.path.basename(os.path.dirname(elf)), len(game), sum(s for _, s in game) / 1e6,
                          seen / max(1, total), len([1 for v in activity.values() if v > 0]), len(render),
                          sum(s for _, s in render) / 1e6, len(set(n for n, _ in game + render + copies)), out))
