#!/usr/bin/env python3
"""pgr4-nx (2026-12-10): plans and writes tools/switch/pgr4_switch.ld, the render thread's hot functions pinned in
the A57's L1 instruction cache (PGR4_PIN_HOT_CODE in app/CMakeLists.txt; docs/render-thread-emulation-plan.md, "The hot
code pinned").

The cache: 48 KB, three ways of 16 KB, 64-byte lines (256 sets). Each BIG function starts at ALIGN(16 KB) + its
phase; the PACK functions follow in call order, each at a 64-byte line, from ALIGN(16 KB) + the pack's phase. The
phases come from a console run's render-thread samples (the profiler's rex_profile.log, the reports where the render
thread was busy): a function's sampled lines, placed at a phase, land in set (phase / 64 + line) % 256; the cost is the
samples of the lines past the three heaviest in each set (the lines that keep missing). A random-restart local search
picks the phases. The samples must come from the build named by --elf (same code; its placement does not matter).

  python tools/switch/pin_plan.py --elf out/elf/renut_eNNN.elf --profile RUN/rex_profile.log [--profile ...]
      (or an --elf for each --profile: builds of the same code, their samples pooled)
      [--seed 1] [--write]      (--write: tools/switch/pgr4_switch.ld from libnx's switch.ld and the plan)
"""
import argparse
import collections
import os
import random
import re
import subprocess
import sys

DEVKITPRO = os.environ.get('DEVKITPRO', 'C:/devkitPro')
if not os.path.isdir(DEVKITPRO + '/libnx'):  # (an MSYS-style /opt/devkitpro from a Git Bash or MSYS2 shell)
    DEVKITPRO = 'C:/devkitPro'
BIN = DEVKITPRO + '/devkitA64/bin/aarch64-none-elf-'
HERE = os.path.dirname(os.path.abspath(__file__))
SETS, WAYS, LINE, WAY = 256, 3, 64, 16384

# The big ones each at a phase of their own (mangled-name prefixes: the length-prefixed names keep them exact).
BIG = [
    ('FastDrawLocked', '_ZN5renut3gpu12_GLOBAL__N_1L14FastDrawLockedEPKhRKNS0_8DrawCallEPKNS0_15ReplayConstantsE'),
    ('WholeGeometryTry', '_ZN5renut3gpu12_GLOBAL__N_1L16WholeGeometryTry'),
    ('FillTextures', '_ZN5renut3gpu12_GLOBAL__N_1L12FillTextures'),
    ('DeviceForDraw', '_ZN5renut3gpu12_GLOBAL__N_1L13DeviceForDraw'),
    ('PushFloatConstantsGroups', '_ZN5renut3gpu12_GLOBAL__N_1L24PushFloatConstantsGroups'),
    ('DrawStateLockedInner', '_ZN5renut3gpu20DrawStateLockedInner'),
]
# The rest of the render thread's per-draw path, in call order; memcpy, memset and memcmp are newlib's (libg.a).
PACK = [
    '_ZN5renut3gpu13render_thread12_GLOBAL__N_1L12RunRingDrawsEPv',
    '_ZN5renut3gpu12_GLOBAL__N_1L14RunCaptureItemEPv',
    '_ZN5renut3gpu15DrawStateLockedEPKh',
    '_ZN5renut3gpu12_GLOBAL__N_1L19PushSharedConstants',
    '_ZN5renut3gpu12_GLOBAL__N_1L18PushFloatConstantsEPN5plume',
    '_ZN5renut3gpu12_GLOBAL__N_111CapturePool4Give',
    '_ZN5renut3gpu12_GLOBAL__N_1L14PagesCleanImpl',
    '_ZN5renut3gpu12_GLOBAL__N_1L9PartClean',
    '_ZN5renut3gpu12_GLOBAL__N_1L10CardsProve',
    '_ZN5renut3gpu12_GLOBAL__N_1L16BindWholeStreams',
    '_ZN5renut3gpu12_GLOBAL__N_1L11BindStreams',
    '_ZN5renut3gpu12_GLOBAL__N_1L15PrepareGeometry',
    '_ZN5renut3gpu12_GLOBAL__N_1L21UploadVertexFetchDataE',
    '_ZN5renut3gpu12_GLOBAL__N_1L25UploadVertexFetchDataMemo',
    '_ZN5renut3gpu12_GLOBAL__N_1L11CheckedHash',
    '_ZN5renut3gpu20RefreshBindingLocked',
    '_ZN5renut3gpu12_GLOBAL__N_1L19RenderStateIdLocked',
    '_ZN5renut3gpu12_GLOBAL__N_1L17SpecInputsCompare',
    '_ZN5renut3gpu12_GLOBAL__N_1L14SpecInputsSame',
    '_ZN5renut3gpu12_GLOBAL__N_1L19SsasrTexelStepWords',
    '_ZN5renut3gpu12_GLOBAL__N_1L10RangeEntry',
    '_ZN5renut3gpu12_GLOBAL__N_1L9SwapWords',
    '_ZN5renut3gpu12_GLOBAL__N_1L15GetStreamSource',
    '_ZN5renut3gpu12_GLOBAL__N_1L16StreamSourceMemo',
    '_ZN5renut3gpu12_GLOBAL__N_1L12SetSlotWords',
    '_ZN5renut3gpu12_GLOBAL__N_1L11BindTargets',
    '_ZN5renut3gpu12_GLOBAL__N_1L20FetchContainedOffset',
    '_ZN5renut3gpu12_GLOBAL__N_1L16KeepTextureBytes',
    '_ZN5renut3gpu12_GLOBAL__N_1L15ComputeViewport',
    '_ZN5renut3gpu16FindShaderLocked',
    '_ZN5renut3gpu12_GLOBAL__N_1L20DescribeBoundFetches',
    '_ZN5renut3gpu7records6Lookup',
    '_ZN5renut3gpu12_GLOBAL__N_1L16CopyElementWords',
    '_ZN5renut3gpu12_GLOBAL__N_1L13FetchCopyHeld',
    '_ZN5renut3gpu23DrawsWithoutPixelShader',
    '_ZN5renut3gpu17BindTextureLocked',
    '_ZN5banjo9renut_gpu6record12_GLOBAL__N_18Recorder16setVertexBuffers',
    '_ZN5banjo9renut_gpu6record12_GLOBAL__N_18Recorder7Publish',
    '_ZN5renut3gpu13render_thread12_GLOBAL__N_1L3RunEv',
    'memcpy', 'memset', 'memcmp',
]
LIBC = {'memcpy': 'libc_a-memcpy.o', 'memset': 'libc_a-memset.o', 'memcmp': 'libc_a-memcmp.o'}

THREAD = re.compile(r'^-- thread \d+ "renut render": CPU ([\d.]+)%')
PC = re.compile(r'^\s+[\d.]+%\s+pc image\+0x([0-9a-f]+) x(\d+)')


def render_samples(paths, busy):
    """The render thread's pc samples from the profiler's reports where it was busier than 'busy' % (the race)."""
    pcs = collections.Counter()
    for path in paths:
        take = False
        for line in open(path, encoding='utf-8', errors='replace'):
            m = THREAD.match(line)
            if m:
                take = float(m.group(1)) >= busy
                continue
            if line.startswith('-- thread') or line.startswith('===='):
                take = False
                continue
            if take:
                m = PC.match(line)
                if m:
                    pcs[int(m.group(1), 16)] += int(m.group(2))
    return pcs


def functions(elf):
    out = subprocess.run([BIN + 'nm', '-S', elf], capture_output=True, text=True, check=True).stdout
    syms = []
    for l in out.split('\n'):
        f = l.split()
        if len(f) == 4 and f[2] in 'tT':
            syms.append((int(f[0], 16), int(f[1], 16), f[3]))
    return syms


def find(syms, pat):
    if pat in LIBC:
        c = [s for s in syms if s[2] == pat]
    else:
        c = [s for s in syms if s[2].startswith(pat) and '_ZGV' not in s[2]]
    c.sort(key=lambda s: -s[1])
    return c[0] if c else None


def lines_of(pcs, sym):
    # The lines from the function's own start: pinned, every function starts at a line (a build that was not pinned
    # started them at 16 bytes, so its samples are placed as they will be).
    start, size, _ = sym
    c = collections.Counter()
    for a, n in pcs.items():
        if start <= a < start + size:
            c[(a - start) // LINE] += n
    return c, (size + LINE - 1) // LINE


def cost(units, phases):
    sets = collections.defaultdict(list)
    for (_, c, _), ph in zip(units, phases):
        for k, v in c.items():
            sets[(ph // LINE + k) % SETS].append(v)
    t = 0
    for v in sets.values():
        if len(v) > WAYS:
            v.sort(reverse=True)
            t += sum(v[WAYS:])
    return t


def pattern(prefix):
    # Its own section in a plain build (and clones'), PGO's hot part, LTO's local copies: never PGO's cold part.
    return '*(.text.%s* .text.hot.%s*)' % (prefix, prefix)


def write_ld(phases, path):
    lines = [
        '\t\t/* pgr4-nx (2026-12-10, PGR4_PIN_HOT_CODE): the render thread\'s hot functions at fixed places in the',
        '\t\t   A57\'s L1 instruction cache (48 KB, three 16 KB ways, 64-byte lines), so that what the linker puts',
        '\t\t   elsewhere never moves them (docs/render-thread-emulation-plan.md, "The hot code pinned"). Each big',
        '\t\t   function starts at ALIGN(16 KB) + its phase; the rest are packed in call order, a 64-byte line each,',
        '\t\t   from ALIGN(16 KB) + the pack\'s phase. The phases: tools/switch/pin_plan.py. */',
    ]
    for (label, prefix), ph in zip(BIG, phases):
        lines.append('\t\t. = ALIGN(0x4000) + 0x%04x;  /* %s */' % (ph, label))
        lines.append('\t\t' + pattern(prefix))
    lines.append('\t\t. = ALIGN(0x4000) + 0x%04x;  /* the pack */' % phases[-1])
    for m in PACK:
        lines.append('\t\t. = ALIGN(64);')
        lines.append('\t\t*libg.a:%s(.text .text.*)' % LIBC[m] if m in LIBC else '\t\t' + pattern(m))
    lines.append('\t\t. = ALIGN(64);')
    src = open(DEVKITPRO + '/libnx/switch.ld').read()
    anchor = '\t\tKEEP (*(.crt0))\n'
    if src.count(anchor) != 1:
        sys.exit('libnx switch.ld: no single crt0 line to place the block after')
    header = ('/* pgr4-nx (2026-12-10): libnx\'s switch.ld (devkitPro libnx) with the render thread\'s hot functions pinned\n'
              '   after crt0 (PGR4_PIN_HOT_CODE in app/CMakeLists.txt points the build\'s specs here). Written by\n'
              '   tools/switch/pin_plan.py --write; everything else is switch.ld as it was. */\n')
    open(path, 'w', newline='\n').write(header + src.replace(anchor, anchor + '\n'.join(lines) + '\n'))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--elf', action='append', required=True,
                    help='the build each --profile ran (one for all, or one each, in order): the same code')
    ap.add_argument('--profile', action='append', required=True)
    ap.add_argument('--busy', type=float, default=50.0, help='reports with the render thread busier than this %%')
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--restarts', type=int, default=40)
    ap.add_argument('--write', action='store_true')
    ap.add_argument('--phases', help='score these phases (comma-separated, the big ones in order, then the pack) '
                                     'instead of searching; with --write, write them')
    a = ap.parse_args()
    elfs = a.elf if len(a.elf) == len(a.profile) else [a.elf[0]] * len(a.profile)
    if len(a.elf) not in (1, len(a.profile)):
        sys.exit('--elf: one, or one for each --profile')
    big = [collections.Counter() for _ in BIG]
    big_n = [0] * len(BIG)
    pack, at, total = collections.Counter(), 0, 0
    syms_cache = {}
    for elf, prof in zip(elfs, a.profile):
        pcs = render_samples([prof], a.busy)
        total += sum(pcs.values())
        syms = syms_cache.setdefault(elf, functions(elf))
        for i, (label, prefix) in enumerate(BIG):
            s = find(syms, prefix)
            if not s:
                sys.exit('not in %s: %s' % (elf, label))
            c, n = lines_of(pcs, s)
            big[i].update(c)
            big_n[i] = n
        at = 0
        for prefix in PACK:
            s = find(syms, prefix)
            if not s:
                continue
            c, n = lines_of(pcs, s)
            for k, v in c.items():
                pack[at + k] += v
            at += n
    if not total:
        sys.exit('no render-thread samples (wrong --profile, or --busy too high)')
    units = [(label, big[i], big_n[i]) for i, (label, _) in enumerate(BIG)]
    units.append(('the pack', pack, at))
    placed = sum(sum(u[1].values()) for u in units)
    print('%d render-thread samples, %.1f %% in the placed code' % (total, 100.0 * placed / total))
    for label, c, n in units:
        print('  %-26s %7d bytes, %4d sampled lines, %5.1f %% of the samples' % (
            label, n * LINE, len(c), 100.0 * sum(c.values()) / total))
    if a.phases:
        given = [int(x, 0) for x in a.phases.split(',')]
        if len(given) != len(units) or any(p % LINE for p in given):
            sys.exit('--phases: %d phases, each a multiple of %d' % (len(units), LINE))
        print('cost of the phases given: %d' % cost(units, given))
        if a.write:
            write_ld(given, os.path.join(HERE, 'pgr4_switch.ld'))
            print('wrote', os.path.join(HERE, 'pgr4_switch.ld'))
        return
    rnd = random.Random(a.seed)
    best, best_ph = None, None
    for _ in range(a.restarts):
        ph = [rnd.randrange(SETS) * LINE for _ in units]
        c = cost(units, ph)
        improved = True
        while improved:
            improved = False
            for i in range(len(units)):
                for cand in rnd.sample(range(SETS), 64):
                    old, ph[i] = ph[i], cand * LINE
                    c2 = cost(units, ph)
                    if c2 < c:
                        c, improved = c2, True
                    else:
                        ph[i] = old
        if best is None or c < best:
            best, best_ph = c, list(ph)
    print('cost (samples in lines past three a set): %d' % best)
    for (label, _, _), ph in zip(units, best_ph):
        print('  %-26s phase 0x%04x' % (label, ph))
    if a.write:
        path = os.path.join(HERE, 'pgr4_switch.ld')
        write_ld(best_ph, path)
        print('wrote', path)


if __name__ == '__main__':
    main()
