#!/usr/bin/env python3
"""pgr4-nx (2026-12-04; pgr3-nx's tools/gw_renut_hooks.py, 2026-12-01): Renut's Direct3D hooks a second time, at
Geometry Wars: Waves' (gw.xex's) functions.

gw.xex links the same Direct3D (D3D9 2.0.6132) as default.xex: tools/xdk_sigmatch.py's `struct` table of this port's
bound hooks (out/xdk_2.0.6132_pgr4_sigs.json, made from app/generated) finds 305 of the 356 in gw.xex once each; by
hand: SetGammaRamp / SetPWLGamma (an identical pair, link order), D3DLineTexture_LockRect (its PGR4 neighbours'),
and 4 of the 31 out-of-line SetTexture copies (gw links 4). The 17 others are not linked there (no unhooked function
of gw's Direct3D range that the game calls matches one: out/gw_ident.py). The map with each pair's evidence is
app/gw/gw_hookmap.json. Both executables' generated functions are in the program under their own names (sub_82... of
two ranges that do not meet), so each hook line gets a twin for gw's address; only the running executable's functions
are ever called. gw.xex's own D3DDevice_SetBlendState (sub_82060B10; PGR4 links none) is bound to
Pgr4SetBlendState_hook (native::SetBlendState), pgr3-nx's.

What the hooks read from the game's image differs per executable: the state tables, the caps and format tables, the
full viewport, XPhysicalAlloc's no-large-pages flag, the HiZ owner, the VdGlobalDevice import slot, the build qword, and the two XDK functions the hooks call
(GetCurrentThreadId, XMemFree). Each becomes a choice on pgr4::title::IsGeometryWars() (src/pgr4_title.h); every gw
address was found by the same instruction of a hook's twin building it (out/gw_data_map.py), and its bytes checked
against PGR4's (the tables word for word, their code pointers aside).

Idempotent (lines already given their twin say "pgr4-nx gw").

  python -P tools/gw_renut_hooks.py
"""
import json
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
D3D = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'd3d')
HOOKS = [os.path.join(D3D, 'hooks', f) for f in ('device.cpp', 'draw.cpp', 'resource.cpp', 'shader.cpp', 'state.cpp')]
GWMAP = json.load(open(os.path.join(ROOT, 'app', 'gw', 'gw_hookmap.json')))['map']

# PGR4 address -> gw address of the data and the imported XDK functions (out/gw_data_map.py, 2026-12-04).
DATA = {
    'kRenderStateTable': ('0x82A640D0', '0x82155B70'),
    'kSamplerStateTable': ('0x82A64590', '0x82156030'),
    'kFormatTable': ('0x821F1DA8', '0x82003770'),
    'kDeviceCapsVa': ('0x821F22C8', '0x82003CD8'),
    'kVdGlobalDeviceImportSlot': ('0x82000898', '0x82000528'),
    'kGlobalQwordVa': ('0x82A646D8', '0x82156178'),
    'kFullViewport': ('0x821F1D38', '0x82003620'),
    'kGameNoLargePagesVa': ('0x82C8A81C', '0x8216F2A0'),  # XPhysicalAlloc's flag (gw sub_8205A108)
    'kHiZOwnerVa': ('0x82C8B0C4', '0x8216F2C0'),  # CreateSurface / D3DResource_Destroy
}
IMPORTS = {  # PGR4 sub -> gw sub (struct signatures; the same words)
    '826A4880': '82115D20',  # GetCurrentThreadId
    '826A8B00': '82115D00',  # XMemFree
}
# Functions gw.xex links and default.xex does not: (file, hook line), each after the last hook line of its file.
GW_ONLY = [
    ('state.cpp', 'BANJO_RENUT_HOOK(sub_82060B10, Pgr4SetBlendState_hook);  // D3DDevice_SetBlendState  '
                  "// pgr4-nx gw: gw.xex only (6132's, the blend control word at +0x2938 / +0x2938 + 4 * (index + 7))"),
    # Halo 3's struct signature (sub_825C1A60, the five-argument form), once. Unhooked, the XDK's Bind patched the
    # shader object's fetch slots: a word 9 at +0x28 over the record's host pointer (Renut's records keep host fields
    # there), and Geometry Wars' first Begin*Vertices draw read through it.
    ('shader.cpp', 'BANJO_RENUT_HOOK(sub_8206D4E8, D3DVertexShader_Bind_flags_hook);  // D3DVertexShader_Bind  '
                   '// pgr4-nx gw: gw.xex only (the Halo 3 table, XDK 2.0.6132)'),
]


def load(path):
    raw = open(path, 'rb').read()
    return raw.decode('utf-8').replace('\r\n', '\n'), b'\r\n' in raw


def save(path, s, crlf):
    if crlf:
        s = s.replace('\n', '\r\n')
    open(path, 'wb').write(s.encode('utf-8'))


def ensure_include(s):
    if '#include "pgr4_title.h"' in s:
        return s
    m = re.search(r'^#include [^\n]*\n', s, re.M)
    return s[:m.start()] + '#include "pgr4_title.h"  // pgr4-nx gw: the running executable\n' + s[m.start():]


def main():
    files = HOOKS + [os.path.join(D3D, 'd3d_native_state.cpp')]
    twins = imports = data = 0
    for path in files:
        s, crlf = load(path)
        o = s
        # The data: `constexpr u32 kName = 0xP...;` -> both values and a choice.
        for name, (p, g) in DATA.items():
            pat = re.compile(r'^(constexpr u32 )' + name + r'( = )' + p + r'(?=[;,])', re.M)
            if pat.search(s) and name + 'Pgr4' not in s:
                s = pat.sub(r'\g<1>' + name + 'Pgr4' + r'\g<2>' + p, s, count=1)
                # the declaration line may carry a second constant (kRr6RenderStates): keep it as it was
                line_end = s.index('\n', s.index(name + 'Pgr4'))
                s = s[:line_end + 1] + (
                    f'constexpr u32 {name}Gw = {g};  // pgr4-nx gw: gw.xex\'s (tools/gw_renut_hooks.py)\n'
                    f'#define {name} (::pgr4::title::IsGeometryWars() ? {name}Gw : {name}Pgr4)\n') + s[line_end + 1:]
                data += 1
        # The imported XDK functions: both, and the original name chooses.
        def imp(m):
            nonlocal imports
            sub, callable_, sig = m.group(1), m.group(2), m.group(3)
            # pgr4-nx: a line already split (its name ends in Pgr4) is left alone, so a second run changes nothing.
            if sub not in IMPORTS or callable_.endswith('Pgr4'):
                return m.group(0)
            imports += 1
            gw = IMPORTS[sub]
            args = re.match(r'(\w+)\((.*)\)', sig)
            ret, params = args.group(1), [x.strip() for x in args.group(2).split(',') if x.strip()]
            plist = ', '.join(f'{t} a{i}' for i, t in enumerate(params))
            alist = ', '.join(f'a{i}' for i in range(len(params)))
            body = (f'REX_IMPORT(__imp__sub_{sub}, {callable_}Pgr4, {sig});{m.group(4)}\n'
                    f'REX_IMPORT(__imp__sub_{gw}, {callable_}Gw, {sig});  // pgr4-nx gw: gw.xex\'s\n'
                    f'static inline {ret} {callable_}({plist}) {{\n'
                    f'  return ::pgr4::title::IsGeometryWars() ? {callable_}Gw({alist}) : {callable_}Pgr4({alist});\n'
                    f'}}')
            return body
        s = re.sub(r'^REX_IMPORT\(__imp__sub_([0-9A-F]{8}), (\w+), (\w+\([^)]*\))\);([^\n]*)$', imp, s, flags=re.M)
        # The hook lines' twins.
        out = []
        done = set(re.findall(r"twin of sub_([0-9A-F]{8})", s))
        for line in s.split('\n'):
            out.append(line)
            m = re.match(r'^(\s*)BANJO_RENUT_HOOK(_SHARED)?\(sub_([0-9A-F]{8}), ([^;]+)\);', line)
            if m and 'pgr4-nx gw' not in line and m.group(3) not in done:
                g = GWMAP.get(m.group(3))
                if g:
                    out.append(f'{m.group(1)}BANJO_RENUT_HOOK{m.group(2) or ""}(sub_{g}, {m.group(4)});  '
                               f'// pgr4-nx gw: gw.xex\'s twin of sub_{m.group(3)}')
                    twins += 1
        s = '\n'.join(out)
        # gw.xex's own functions: after the last hook line of their file.
        for name, hook_line in GW_ONLY:
            if os.path.basename(path) == name and hook_line not in s:
                lines = s.split('\n')
                last = max(i for i, line in enumerate(lines) if line.startswith('BANJO_RENUT_HOOK'))
                lines.insert(last + 1, hook_line)
                s = '\n'.join(lines)
                twins += 1
        if s != o:
            s = ensure_include(s)
            save(path, s, crlf)
    print(f'gw_renut_hooks: {twins} hook twins, {imports} imports, {data} data addresses')


if __name__ == '__main__':
    main()
