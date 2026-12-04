#!/usr/bin/env python3
"""pgr4-nx (2026-12-04; pgr3-nx's tool, 2026-12-01): Geometry Wars: Waves (gw.xex), the second executable on Project Gotham Racing 4's
disc, generated as a module of its own beside default.xex's, for the same NRO and PC build.

  1. The code generator on app/gw/gw_manifest.toml (project "gw", out directory app/generated_gw; gw.xexp beside
     gw.xex is applied as default.xexp is). The image dump goes to out/gw_image.bin.
  2. The names both generated trees define are made gw's own: gw's code range (0x82020000-0x820DE30C) does not meet
     default.xex's (0x82150000-), so the sub_XXXXXXXX functions never collide, but the save / restore helpers
     (__savegprlr_N, __restfpr_N, __savevmx_N, ... : 236) and xstart do, and so do the generated globals
     PPCImageConfig and PPCFuncMappings. Each gets a gw_ prefix (Gw for the globals) in every file of the tree; the
     helpers are only called by gw's own code, and the app reaches gw's tables only as GwPPCImageConfig (src/gw_title.cpp).
  3. No post-codegen pass runs on gw's tree: they are optimisations (the generator's output is complete), and they are
     written for default.xex's tree (app/generated, renut_*).

  python tools/gw_codegen.py
"""
import glob
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GW = os.path.join(ROOT, 'app', 'generated_gw')
MAIN = os.path.join(ROOT, 'app', 'generated')


def defined(folder, project):
    names = set()
    for f in glob.glob(os.path.join(folder, project + '_recomp.*.cpp')):
        names |= set(re.findall(r'^DEFINE_REX_FUNC\((\w+)\)', open(f, encoding='utf-8', errors='replace').read(), re.M))
    return names


def main():
    exe = os.path.join(ROOT, 'sdk', 'out', 'win-amd64', 'rexglue.exe')
    env = dict(os.environ, REXGLUE_DUMP_IMAGE=os.path.join(ROOT, 'out', 'gw_image.bin'))
    for stamp in ('codegen.stamp', 'codegen.build.stamp'):
        p = os.path.join(GW, stamp)
        if os.path.exists(p):
            os.remove(p)
    r = subprocess.run([exe, 'codegen', 'gw_manifest.toml'], cwd=os.path.join(ROOT, 'app', 'gw'), env=env,
                       capture_output=True)
    out = (r.stdout + r.stderr).decode('utf-8', 'replace').replace('\0', '')
    for line in out.splitlines():
        if re.search(r'summary|error|unresolved|fail', line, re.I):
            print(line.strip())
    if r.returncode:
        sys.exit('gw_codegen: the code generator failed')
    gw_names = defined(GW, 'gw')
    # Every name that is not a guest address of gw's own range: the helpers and xstart (whether or not default.xex's
    # tree defines it today), so a later generation of either tree cannot bring a collision back.
    rename = sorted(n for n in gw_names if not re.fullmatch(r'sub_[0-9A-F]{8}', n))
    clash = defined(MAIN, 'renut') & {n for n in gw_names if re.fullmatch(r'sub_[0-9A-F]{8}', n)}
    if clash:
        sys.exit('gw_codegen: guest functions of both executables share names: %s' % ', '.join(sorted(clash)[:8]))
    pat = re.compile(r'(?<![\w])(' + '|'.join(map(re.escape, rename)) + r')(?![\w])') if rename else None
    glob_pat = re.compile(r'(?<![\w])(PPCImageConfig|PPCFuncMappings)(?![\w])')
    files = [f for f in os.listdir(GW) if f.endswith(('.cpp', '.h'))]
    changed = 0
    for name in files:
        path = os.path.join(GW, name)
        s = open(path, encoding='utf-8').read()
        t = pat.sub(lambda m: 'gw_' + m.group(1), s) if pat else s
        t = glob_pat.sub(lambda m: 'Gw' + m.group(1), t)
        if t != s:
            open(path, 'w', encoding='utf-8', newline='\n').write(t)
            changed += 1
    print('gw_codegen: %d functions, %d names given the gw_ prefix, PPCImageConfig / PPCFuncMappings as Gw*, '
          '%d files changed' % (len(gw_names), len(rename), changed))


if __name__ == '__main__':
    main()
