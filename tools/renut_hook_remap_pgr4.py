#!/usr/bin/env python3
"""pgr4-nx (2026-12-04): moves Renut's hook table from Beautiful Katamari's addresses (the base, XDK 2.0.5632) to
Project Gotham Racing 4's (XDK 2.0.6132, title update 2). docs/pgr4-notes.md, "Renut at PGR4's addresses", has the
evidence. The map (out/hook_map_pgr4.json, made by the steps below; out/ is not committed, so the placements are also
in HAND / the comments this writes):
  - tools/xdk_sigmatch.py's `struct` tables of the base (Katamari, 5632) and Poker Smash (6534) found in this game:
    leads on another XDK; where both tables give one address, that address;
  - the render and sampler state tables ({getter, setter, default}: 101 rows at Katamari 0x82AD8E48 / PGR4
    0x82A640D0, 20 at 0x82AD9308 / 0x82A64590, every default equal row for row): 222 state hooks, 204 of them agreeing
    with a lead, none disagreeing;
  - tools/d3d_align.py (the two Direct3D blocks aligned by order and shape): Swap, Present, Resolve, SetRenderTarget,
    SetDepthStencilSurface, SetStreamSource, SetIndices, the gamma setters ... at 0.90-1.00;
  - the rest (HAND below): a single table's lead inside its link-order window (the PGR4 addresses of its placed
    neighbours in Katamari's order) and the best tools/renut_sigmatch.py score there, or the best score over the
    Direct3D block where the order moved; BeginTiling / EndTiling confirmed by the full viewport they load
    (0x821F1D38, Katamari's 0x820FAEB4 bytes).
A hook with no counterpart becomes UNHOOKED (compiled, not registered). Katamari's out-of-line copy of SetTexture
(D3DDevice_SetTexture_Inline) has 31 identical copies in PGR4's game code: each gets the hook. Idempotent: lines already
moved say pgr4-nx.

  python -P tools/renut_hook_remap_pgr4.py [--dry-run]
"""
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
D3D = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'd3d')
FILES = [os.path.join(D3D, 'hooks', f) for f in ('device.cpp', 'draw.cpp', 'resource.cpp', 'shader.cpp', 'state.cpp')] + \
        [os.path.join(D3D, 'd3d_native_state.cpp')]
KAT = {n: e['address'] for n, e in json.load(open(os.path.join(ROOT, 'tools', 'xdk_2.0.5632_renut_sigs.json'))).items()}
mp = json.load(open(os.path.join(ROOT, 'out', 'hook_map_pgr4.json')))
NEW, HOW = dict(mp['final']), dict(mp['notes'])
HAND = {
    # a single signature table's lead inside its link-order window, and the best field-signature score there
    'D3DCubeTexture_GetCubeMapSurface': ('826C8870', 'Poker Smash table, in order, signature 0.94 (next 0.79)'),
    'D3DDevice_ClearF': ('826D18E0', 'Katamari table, in order, signature 0.96 (next 0.28)'),
    'D3DDevice_CreatePixelShader': ('826CA710', 'Poker Smash table, in order, signature 0.84 (next 0.53)'),
    'D3DDevice_CreateSurface': ('826C8B18', 'Katamari table, in order, signature 0.77 (next 0.32)'),
    'D3DDevice_CreateVertexBuffer': ('826CF740', 'Poker Smash table, in order, signature 0.85 (next 0.13)'),
    'D3DDevice_CreateVertexShader': ('826CA860', 'Poker Smash table, in order, signature 0.82 (next 0.53)'),
    'D3DDevice_InsertCallback': ('826CEBC0', 'Poker Smash table, in order, signature 0.88 (next 0.49)'),
    'D3DDevice_SetVertexDeclaration': ('826CA348', 'Katamari table, in order, signature 1.00 (next 0.05)'),
    'D3DLineTexture_LockRect': ('826C8858', 'both tables (two hits, one in order), signature 1.00 (next 0.15)'),
    'D3DTexture_GetSurfaceLevel': ('826C87A0', 'Poker Smash table, in order, signature 0.94 (next 0.80)'),
    'D3DVolumeTexture_GetVolumeLevel': ('826C8940', 'Poker Smash table, in order, signature 0.94 (next 0.80)'),
    'D3D_CDevice_BlockOnFence': ('826CE0E8', 'Katamari table, in order, signature 0.94 (next 0.39)'),
    'D3D_CDevice_KickOff': ('826CE8C0', 'Katamari table, in order, signature 0.82 (next 0.34)'),
    'D3D_CleanupGprAllocationSetup': ('826C9648', 'Poker Smash table, in order, signature 1.00 (next 0.06)'),
    'D3D_GetSubresourceLayout': ('826C7890', 'Poker Smash table, in order, signature 0.99 (next 0.11)'),
    'D3D_LockResource': ('826CF2B0', 'Poker Smash table, in order, signature 0.95 (next 0.26)'),
    'D3D_SetTextureHeader': ('826C7F50', 'Poker Smash table, in order, signature 0.99 (next 0.24)'),
    'D3D_UnlockResource': ('826CF4E8', 'Poker Smash table, in order, signature 0.89 (next 0.25)'),
    # no lead: the best field-signature score in the link-order window
    'D3DDevice_BlockUntilIdle': ('826CEB48', 'in order, signature 1.00 (next 0.35)'),
    'D3DDevice_SetPixelShader': ('826C9E30', 'in order, signature 0.92 (next 0.19)'),
    'D3DDevice_SetRingBufferParameters': ('826CEC18', 'in order, signature 0.80 (next 0.22)'),
    'D3DDevice_SetShaderGPRAllocation': ('826CA598', 'in order, signature 0.84 (next 0.30)'),
    'D3DDevice_SetTexture': ('826C8D60', 'in order, signature 0.86 (next 0.16)'),
    'D3DDevice_SetVertexShader': ('826CA130', 'in order, signature 0.93 (next 0.19)'),
    'D3D_CBlocker_Check': ('826CCED8', 'in order, signature 0.95 (next 0.11)'),
    'D3D_CDevice_KickOffSegment': ('826CE738', 'in order, signature 0.77 (next 0.30)'),
    'D3D_GetLevelLayout': ('826C72C8', 'in order, signature 0.97 (next 0.16)'),
    'D3D_RingBufferDeviceAllocate': ('826CD890', 'in order, signature 0.82 (next 0.25)'),
    # the order moved: the best field-signature score over the Direct3D block (826B8000-826E0000)
    'D3DDevice_AcquireThreadOwnership': ('826CD088', 'Katamari table, signature 1.00 (next 0.72)'),
    'D3DDevice_ReleaseThreadOwnership': ('826CD0C8', 'Katamari table, signature 1.00 (next 0.39)'),
    'D3DDevice_UnsetAll': ('826CD160', 'signature 0.97 (next 0.32)'),
    'D3DDevice_SetScreenExtentQueryMode': ('826D3538', 'Poker Smash table, signature 1.00 (next 0.75)'),
    'D3D_SetSurfaceClip': ('826C33C0', 'Katamari table, signature 1.00 (next 0.42)'),
    'D3DDevice_EndTiling': ('826D20D0', 'Katamari table, signature 0.94 (next 0.39); loads the full viewport 0x821F1D38'),
    'D3DDevice_BeginTiling': ('826D1C38', 'signature 0.71 (next 0.38); loads the full viewport 0x821F1D38'),
    'D3DDevice_SetPredication': ('826D1AC8', 'signature 1.00 (next 0.87)'),
    'D3DDevice_BeginVertices': ('826CFA60', 'signature 0.86 (next 0.62)'),
    'D3DDevice_DrawVertices': ('826CFF58', 'Katamari table, signature 0.84 (next 0.72)'),
    'D3DDevice_DrawIndexedVertices': ('826D0340', 'Katamari table, signature 0.85 (next 0.72)'),
    'D3DDevice_DrawVerticesUP': ('826CFF10', 'signature 0.76 (next 0.51)'),
    'D3D_InitializeApiState': ('826DA5B0', 'signature 0.91 (next 0.36)'),
    'D3D_InitializePresentationParameters': ('826DA818', 'signature 0.82 (next 0.29)'),
    'Direct3D_CreateDevice': ('826CD270', 'signature 0.66 (next 0.36)'),
    'D3D_CDevice_Uninitialize': ('826DAF48', 'signature 0.67 (next 0.27)'),
}
for n, (a, how) in HAND.items():
    NEW[n] = a
    HOW[n] = how
# Not linked in this game (no function in the Direct3D block scores above 0.62): left unhooked.
NOT_LINKED = {'D3DDevice_DrawIndexedTessellatedVertices', 'D3D_XenonGpu_Initialize'}
INLINE_COPIES = [
    '828417E0', '82860B20', '8284D658', '8246E290', '8284F428', '82461D60', '8283D930', '82859E30', '824881C8',
    '8283D120', '8233E9D0', '8283B580', '82419100', '82376EF8', '824C0558', '82469038', '8285AEB8', '8248A420',
    '82858948', '822B3110', '8237C1C0', '82422CB8', '82326CE0', '8285C940', '82872270', '8285D8F0', '82845550',
    '82869188', '82878318', '8285DE10', '82871570',
]
K2P, K2HOW = {}, {}
for n, a in NEW.items():
    if n in NOT_LINKED or n == 'D3DDevice_SetTexture_Inline':
        continue
    K2P[KAT[n]] = a
    K2HOW[KAT[n]] = f'{n}: {HOW[n]}'
IMPORTS = {'824C1C10': ('826A4880', 'GetCurrentThreadId: `lwz r11,256(r13); lwz r3,332(r11); blr`, the only one'),
           '824CAB98': ('826A8B00', 'XMemFree, struct signature')}
DATA = {
    '0x82AD8E48': ('0x82A640D0', 'the render state table: 101 rows, every default as Katamari\'s'),
    '0x82AD9308': ('0x82A64590', 'the sampler state table: 20 rows, every default as Katamari\'s'),
    '0x820FA9D0': ('0x821F1DA8', 'the format table: Katamari\'s 128 bytes, the only copy'),
    '0x820FC1F8': ('0x821F22C8', 'the D3DCAPS9: Katamari\'s 304 bytes, the only copy'),
    '0x820FAEB4': ('0x821F1D38', 'the full viewport {0, 0, 0xFFFF, 0xFFFF, 0, 1}, the only copy; BeginTiling / EndTiling load it'),
    '0x82AD93F8': ('0x82A646D8', 'D3D\'s build qword, 0x0002000017F44004 (2.0.6132)'),
    '0x82000750': ('0x82000898', 'the VdGlobalDevice import slot: D3D_LockResource\'s `lis r31,0x8200; lwz r10,2200(r31)` '
                                 '(Katamari\'s `lwz r10,1872(r31)`)'),
}
hook_re = re.compile(r'^(\s*)BANJO_RENUT_HOOK(_RAW)?(_SHARED)?\(sub_([0-9A-F]{8})')
dry = '--dry-run' in sys.argv
moved = unhooked = imports = data = inline = 0
for path in FILES:
    raw = open(path, 'rb').read()
    crlf = b'\r\n' in raw
    lines = raw.decode('utf-8').replace('\r\n', '\n').split('\n')
    out = []
    for l in lines:
        if 'pgr4-nx' in l:
            out.append(l)
            continue
        m = hook_re.match(l)
        if m:
            k = m.group(4)
            if k == KAT['D3DDevice_SetTexture_Inline']:
                for a in INLINE_COPIES:
                    out.append(l.replace('sub_' + k, 'sub_' + a, 1) + f'  // pgr4-nx: Katamari sub_{k}\'s out-of-line '
                               f'SetTexture, one of PGR4\'s 31 identical copies (struct signature)')
                inline += 1
                continue
            if k in K2P:
                out.append(l.replace('sub_' + k, 'sub_' + K2P[k], 1) + f'  // pgr4-nx: Katamari sub_{k} ({K2HOW[k]})')
                moved += 1
            else:
                kind = 'BANJO_RENUT_HOOK' + (m.group(2) or '') + (m.group(3) or '')
                ukind = 'BANJO_RENUT_UNHOOKED_HOOK' + (m.group(2) or '') + (m.group(3) or '')
                out.append(l.replace(kind + '(sub_' + k, ukind + '(unlinked_' + k, 1) +
                           f'  // pgr4-nx: not linked in this game (Katamari sub_{k})')
                unhooked += 1
            continue
        done = False
        for k in re.findall(r'REX_IMPORT\(__imp__sub_([0-9A-F]{8})', l):
            if k in IMPORTS:
                p, how = IMPORTS[k]
                out.append(l.replace('__imp__sub_' + k, '__imp__sub_' + p) + f'  // pgr4-nx: Katamari sub_{k} ({how})')
                imports += 1
                done = True
        if done:
            continue
        code = re.sub(r'//.*', '', l)
        for k, (p, how) in DATA.items():
            if re.search(r'constexpr u32 \w+ = ' + k + r'\b', code):
                l = l.replace(k, p, 1).split('//')[0].rstrip() + f';  // pgr4-nx: Katamari {k} ({how})'
                l = l.replace(';;', ';')
                data += 1
                break
        out.append(l)
    s = '\n'.join(out)
    if crlf:
        s = s.replace('\n', '\r\n')
    if not dry:
        open(path, 'wb').write(s.encode('utf-8'))
print(f'{moved} hooks moved, {inline} inline hook made {len(INLINE_COPIES)}, {unhooked} unhooked, {imports} imports '
      f'moved, {data} data constants moved')
