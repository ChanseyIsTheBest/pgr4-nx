#!/usr/bin/env python3
"""pgr4-nx (2026-12-04; pgr3-nx's tool, 2026-12-01): the pointer sweep (tools/pointer_fixpoint.py) and the gap sweep (tools/gap_sweep.py) on
Geometry Wars' tree (gw.xex: app/generated_gw, app/gw/gw_config.toml, app/gw/gw_overrides.toml, out/gw_image.bin).

The two tools are written for the main tree (app/generated, app/overrides.toml, default.xex, tools/codegen.ps1); this
runs them unchanged with those names pointed at gw's: their module globals set, their scratch code generation on
gw.xex, and their "real" code generation after each pass replaced by tools/gw_codegen.py.

  python tools/gw_sweeps.py
"""
import os
import re
import subprocess
import sys

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
import pointer_fixpoint as pf  # noqa: E402

ROOT = pf.ROOT
GW = os.path.join(ROOT, 'app', 'gw')
pf.GEN = os.path.join(ROOT, 'app', 'generated_gw')
pf.OVERRIDES = os.path.join(GW, 'gw_overrides.toml')
pf.MANIFEST = os.path.join(GW, 'gw_manifest.toml')


def scratch_codegen(rexglue, d, candidates):
    entries = []
    for path in (os.path.join(GW, 'gw_config.toml'), pf.OVERRIDES):
        if os.path.exists(path):
            text = open(path).read()
            m = re.search(r'^\[functions\]\s*$', text, re.M)
            if m:
                entries.append(text[m.end():])
    body = ''.join(f'"0x{a:08X}" = {{ }}\n' for a in sorted(candidates))
    open(os.path.join(d, 'overrides.toml'), 'w').write('[functions]\n' + body + '\n'.join(entries))
    game = os.path.realpath(os.path.join(ROOT, 'app', 'assets')).replace('\\', '/')
    man = ('[project]\nsdk_version = "0.10.0"\nname = "gw"\n\n[entrypoint]\n'
           f'file_path = "{game}/gw.xex"\nout_directory_path = "gen"\nincludes = ["overrides.toml"]\n')
    open(os.path.join(d, 'gw_manifest.toml'), 'w').write(man)
    log = os.path.join(d, 'codegen.log')
    with open(log, 'w') as f:
        subprocess.run([rexglue, '--force', 'codegen', 'gw_manifest.toml'], cwd=d, stdout=f, stderr=subprocess.STDOUT)
    return os.path.join(d, 'gen'), log


pf.scratch_codegen = scratch_codegen
_run = subprocess.run


def run(cmd, *args, **kwargs):
    if isinstance(cmd, list) and any('codegen.ps1' in str(x) for x in cmd):
        return _run([sys.executable, os.path.join(TOOLS, 'gw_codegen.py')], capture_output=True, text=True)
    return _run(cmd, *args, **kwargs)


subprocess.run = run


def main():
    image = os.path.join(ROOT, 'out', 'gw_image.bin')
    sys.argv = ['pointer_fixpoint.py', '--image', image, '--scratch', os.path.join(ROOT, 'out', 'gw_ptrscan')]
    pf.main()
    import gap_sweep  # noqa: E402  (imports the patched pointer_fixpoint)
    sys.argv = ['gap_sweep.py', '--image', image, '--scratch', os.path.join(ROOT, 'out', 'gw_gapsweep')]
    gap_sweep.main()


if __name__ == '__main__':
    main()
