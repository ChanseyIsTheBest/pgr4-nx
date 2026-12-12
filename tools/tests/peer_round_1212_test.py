#!/usr/bin/env python3
"""Ports 740, 742-748 and 750-752 (N_PLUS-NX, blacklight_reswitch 1.2.1, Project G.E.C.K.; 2026-12-12): the tools' parts by running
them, the rest by the rules their sources must keep. Port 739 has localize_tailcall_r1_test.py, port 741
frame_cap_grid_test.cpp.
  python tools/tests/peer_round_1212_test.py
"""
import json
import os
import re
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import deko3d_host_shader as dhs  # noqa: E402
import pointer_fixpoint as pf  # noqa: E402
import post_codegen as pc  # noqa: E402

bad = []


def check(cond, what):
    if not cond:
        bad.append(what)


def read(*p):
    return open(os.path.join(ROOT, *p), encoding='utf-8', errors='replace').read()


# 740: each of the upscale's shaders is made when it is missing, whichever pass made the vertex shader first.
ui = read('app', 'src', 'renut_engine', 'gpu', 'render', 'ui_scale.cpp')
check('if (!p.vs || !p.ps[0]) {' in ui and not re.search(r'if \(!p\.vs\) \{\s*p\.vs = ', ui), '740: the old guard')

# 742: the limiter holds LSFG's 25 x2 / 20 x2 only while a generator runs, and lets go on every way out.
lsfg = read('app', 'src', 'renut_engine', 'gpu', 'backend', 'lsfg_present.cpp')
keys = read('app', 'src', 'katamari_keys.cpp')
planned = lsfg[lsfg.index('uint32_t Planned('):lsfg.index('bool Active()')]
check(planned.count('g_renut_lsfg_hold_fps.store(0') == planned.count('return 0;') == 3, '742: a way out keeps the hold')
check('const bool held = hold_ns > 0 && st.gen != nullptr;' in lsfg, '742: held without a generator')
check('held > 0 && (fps <= 0 || fps > held)' in keys, '742: a lower cap must stay')

# 743: a provisional answer ages out, a new generation ends it, the verify mode never keeps one.
draw = read('app', 'src', 'renut_engine', 'gpu', 'render', 'draw.cpp')
at = draw.index('const auto answers = [&](const FastPipeline &e)')
rule = draw[at:at + 900]
check('e.provisional && ab_off != 63 && !verify && ProvisionalTicks() - e.made_ticks < ProvisionalKeepTicks()' in rule,
      '743: the keep rule')
check('e.generation == g_fast_pipeline_generation' in rule, '743: the generation')

# 744: no report, no counts for it; the heap walk off by default.
tune = read('app', 'src', 'renut_engine', 'gpu', 'banjo_renut_tuning.cpp')
check('if (report_seconds <= 0.0 || since < report_seconds)' in tune and '.range(0, 600)' in tune, '744: 0 = no report')
check('bool on = REXCVAR_GET(prototype_report_seconds) > 0;' in draw, '744: the counts')
check('REXCVAR_DEFINE_INT32(banjo_renut_heap_walk_every, 0,' in
      read('app', 'src', 'renut_engine', 'gpu', 'backend', 'memory_report.cpp'), '744: the heap walk')

# 747: the tools.
got = dhs.clip_inputs('a = gl_ClipDistance[0][1]; b = gl_in[i].gl_ClipDistance[0]; c = gl_ClipDistance[0]; '
                      'd = x.gl_ClipDistance[1][0];')
check(got == 'a = gl_in[0].gl_ClipDistance[1]; b = gl_in[i].gl_ClipDistance[0]; c = gl_ClipDistance[0]; '
             'd = x.gl_ClipDistance[1][0];', '747: clip_inputs: ' + got)
with tempfile.TemporaryDirectory() as d:
    app = os.path.join(d, 'app')
    os.makedirs(os.path.join(app, 'config'))
    os.makedirs(os.path.join(d, 'scratch'))
    open(os.path.join(app, 'config', 'renut_funcs.toml'), 'w').write('[functions]\n"0x82000100" = { }\n')
    open(os.path.join(app, 'overrides.toml'), 'w').write('[functions]\n"0x82000200" = { end = 0x82000240 }\n')
    saved = pf.APP, pf.OVERRIDES, pf.subprocess.run
    pf.APP, pf.OVERRIDES = app, os.path.join(app, 'overrides.toml')
    pf.subprocess.run = lambda *a, **k: None  # (the generator itself is not run)
    try:
        pf.scratch_codegen('rexglue', os.path.join(d, 'scratch'), {0x82000100, 0x82000200, 0x82000300})
    finally:
        pf.APP, pf.OVERRIDES, pf.subprocess.run = saved
    toml = open(os.path.join(d, 'scratch', 'overrides.toml')).read()
    names = re.findall(r'^"0x([0-9A-F]{8})"', toml, re.M)
    check(sorted(names) == ['82000100', '82000200', '82000300'], '747: pointer_fixpoint writes %s' % names)
    saved = pc.APP
    pc.APP = app
    try:
        open(os.path.join(app, 'config', 'hot_edges.txt'), 'w').write('')
        check(pc.per_game_list('hot_edges.txt', 'x') == os.path.join(app, 'config', 'hot_edges.txt'), '747: a list')
        check(pc.per_game_list('r1_local_choice.json', 'x') is None, '747: a missing list')
    finally:
        pc.APP = saved

# 748: no null read after NtCreateFile's folder handle. (pgr4-nx, 2026-12-12: the XDK 2.0.6274 table and the XDK 2.0.7978
# snapshot of 748, ports 745, 746, 751 and 752 are not here: another XDK's, a build option, options that are off.)
check('if (!root_file || root_file->type() != XObject::Type::File) {' in
      read('sdk', 'src', 'kernel', 'xboxkrnl', 'xboxkrnl_io.cpp'), '748: the folder handle')

# 750: the queue's compute jobs, and LSFG only with swap images that are not compressed.
dk = read('app', 'thirdparty', 'plume', 'plume_deko3d.cpp')
opt = read('app', 'src', 'renut_engine', 'gpu', 'banjo_renut_deko3d.cpp')
check('qm.maxConcurrentComputeJobs = std::clamp<uint32_t>(g_deko3dOptions.maxComputeJobs, 128u, 4096u);' in dk and
      'REXCVAR_DEFINE_INT32(renut_lsfg_compute_jobs, 512,' in opt and 'options.maxComputeJobs = ' in opt, '750: the jobs')
check('if (plume::Deko3DGetOptions().swapchainCompression) {' in planned, '750: compressed swap images')
check('mode_now == 1 ? 30 : mode_now == 2 ? 25 : mode_now == 3 ? 20 : 0' in lsfg, '750: 30 x2 held by the limiter')

print('peer_round_1212_test:', 'PASS' if not bad else 'FAIL: ' + '; '.join(bad))
sys.exit(1 if bad else 0)
