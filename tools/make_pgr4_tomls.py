#!/usr/bin/env python3
"""pgr4-nx (2026-12-04; pgr3-nx's tools/make_pgr3_tomls.py, katamari-nx's make_katamari_tomls.py): writes the package's
tomls from the base's shipped renut.toml (tools/pgr4/base_renut.toml: pgr3-nx's copy, katamari-nx's dist renut.toml as
the base carried it at 7455b9c9), with Project Gotham Racing 4's settings:

  renut.toml       the shipped settings (the built-in ones of app/pgr4_switch_defaults.toml are applied first by the
                   NRO; this file adds the logs, profiler and diagnostics), Renut on deko3d, 720 lines handheld and
                   1080 docked, no MSAA (the base's), every exact enhancement as the base ships it, the items measured
                   SLOWER ON THE CONSOLE off;
  renut_play.toml  renut.toml with the diagnostics off and no log (for playing);
  renut_ab.toml    renut.toml with an in-run A/B list, 30 s halves, target 1 (a Vulkan-only key: does nothing on the
                   Switch) as the control;
  configs/*.toml   the verify and PGO settings and the picture-changing options, each one key away from renut.toml.

The NRO reads one toml: pgr4.toml beside it (KATAMARI_BUILTIN_CONFIG on, the default); tools/package_switch.ps1 names
the package's copy.

  python tools/make_pgr4_tomls.py [--base tools/pgr4/base_renut.toml] [--out dist/switch/pgr4-nx]
"""
import argparse
import os
import re
import tomllib

HEADER = """# pgr4-nx (Project Gotham Racing 4 on the Switch, Renut's renderer on deko3d): {what}
# Made by tools/make_pgr4_tomls.py from the base's shipped renut.toml. Copy it over pgr4.toml next to the NRO, the only
# toml it reads. Credits: reNut's renderer (masterspike52, reuse permitted), the ultimate base and the ports whose fixes
# it carries, renut-nx, sa2-nx, NetherSX2_nx (four-core layout), battd_nx (the GPU arena), bejeweled3-nx and the zuma
# ports (hot functions), pgr3-nx and halo3-nx (this engine and this XDK).
"""

# Keys set for PGR4 (the rest as the base ships them). pgr4-nx (2026-12-04): no console run yet, so only what is the
# Xbox 360's own or what PGR3's console runs found on this engine; PGR3's per-game console A/B results (its small
# captures, whole repeat) are not carried.
SHIPPED = {
    'banjo_renderer': '"renut"',
    'renut_gpu_backend': '"deko3d"',
    'banjo_renut_render_height_handheld': '720',
    # Docked: 720 lines, the Xbox 360's own (the base renders 1080), shown on the 1080 display; the user's choice for
    # PGR3's release. configs/renut_1080_docked.toml has the base's 1080.
    'banjo_renut_render_height_docked': '720',
    'banjo_renut_display_height_docked': '1080',
    'banjo_renut_dynamic_resolution': 'false',
    'msaa_level': '1',
    'disable_msaa': 'false',
    'frame_cap': '"Game"',
    'target_refreshRate': '-1',
    'masseffect_renderer_native': 'false',
    'gpu_plugin': '""',
    # No forwarder of this port yet: three cores. A forwarder the user makes sets its own program id here.
    'banjo_forwarder_program_id': '""',
    'banjo_shader_misses': '"sdmc:/switch/pgr4-nx/shader_misses"',
    # pgr3-nx's console findings on this engine's track streaming (PGR4 streams its tracks the same way, from
    # Game\Areas\NAME.stream2): the stream cache and the read-range cache.
    'banjo_renut_stream_cache_mb': '384',
    'masseffect_io_ranges_mb': '512',
    'masseffect_io_ranges_min_kb': '128',
    # pgr4-nx (2026-12-04, the porting prompt's step 7 k; docs/pgr4-near-exact.md): the race's handle lookups found the
    # global lock taken 1-3 times every 10 s (2,550 lookups a second); the PC check run with it on was clean.
    'kernel_handle_lookup_striped': 'true',
}
COMMENTS = {
    'banjo_renut_stream_cache_mb': ('append', (
        '# pgr4-nx: 384 MB, pgr3-nx\'s (its console\'s London race: the cache full at 115 of 128 MB, 212 copies refused in\n'
        '# 10 s, each converted and uploaded again every frame; the heap had 1.4 GB unused).\n')),
    'masseffect_io_ranges_mb': ('replace', (
        '# pgr4-nx: pgr3-nx\'s (its console\'s driving runs: the race streams its track from NAME.stream2 on the Main\n'
        '# XThread, rereading 80-99 % of it; the range cache at 64 MB thrashed): 512 MB and a 128 KB floor. PGR4 streams\n'
        '# its tracks from Game\\Areas\\NAME.stream2 the same way.\n')),
    'frame_cap': ('append', (
        '# pgr4-nx: "Game", the game\'s own pace (PGR4 at 30 as on the 360); "Off" for up to 60.\n')),
}
AFTER = {
    'masseffect_io_ranges_mb': 'banjo_renut_stream_cache_mb',
    'masseffect_io_ranges_min_kb': 'masseffect_io_ranges_mb',
}
PLAY = {'banjo_renut_diag_resolve_trace': 'false', 'banjo_renut_diag_gpu_shaders': 'false',
        'banjo_renut_diag_terrain': 'false', 'log_level': '"off"', 'banjo_show_profiler': 'false',
        'banjo_show_fps': 'false', 'switch_profile_stacks': 'false', 'banjo_cpu_profiler': 'false',
        'renut_gpu_profile': '0.0', 'switch_perf_count_calls': 'false',
        # No log file (log_level "off" also keeps deko3d.log and rex_profile.log shut), no variant list; rex_crash.log
        # stays (pgr3-nx's release rule, the user's).
        'log_file_writer': 'false', 'banjo_deko3d_variant_log': 'false'}
# The in-run A/B: the fast draw (25), pipelines by content (28), whole-buffer copies (22), the setters' touch compare
# (26), merged draws (33), mesh objects (42), the machine copies (70); 1 (a Vulkan-only key) is the do-nothing control.
AB = {'banjo_renut_ab_targets': '"25,28,22,26,33,42,70,1"', 'banjo_renut_ab_s': '30',
      'banjo_renut_dynamic_resolution': 'false'}
VERIFY = {k: 'true' for k in (
    'banjo_renut_fast_draw_verify', 'banjo_renut_resource_objects_verify', 'banjo_renut_fetch_cache_verify',
    'banjo_renut_whole_buffers_verify', 'banjo_renut_persistent_shared_verify', 'banjo_renut_chain_reuse_verify',
    'banjo_renut_snapshot_deltas_verify', 'banjo_renut_store_cards_verify', 'banjo_renut_record_extents_verify')}
VERIFY.update({'banjo_hot_guard_calls': '4000', 'banjo_hot_guard_period': '64'})
PGO = {'log_level': '"off"', 'switch_profile_stacks': 'false', 'banjo_cpu_profiler': 'false',
       'banjo_show_profiler': 'false', 'banjo_show_fps': 'false', 'banjo_stall_watch_seconds': '0',
       'renut_gpu_profile': '0.0', 'banjo_renut_diag_resolve_trace': 'false', 'banjo_renut_diag_gpu_shaders': 'false',
       'banjo_renut_diag_terrain': 'false', 'banjo_hot_guard_calls': '0', 'banjo_hot_guard_period': '0'}
CONFIGS = {
    'renut_verify.toml': (VERIFY, 'every Renut verify mode on (emulator / test runs: slow; the log\'s verify lines '
                                  'must count 0 differences)'),
    'renut_pgo.toml': (PGO, 'the shipped settings with only the crash logs (a PGO build\'s toml)'),
    'renut_1080_docked.toml': ({'banjo_renut_render_height_docked': '1080'},
                               '1080 lines docked (the base\'s; slower)'),
    'renut_dynamic.toml': ({'banjo_renut_dynamic_resolution': 'true'},
                           'dynamic resolution, 540-720 handheld / 720-1080 docked (not pixel-identical)'),
    'renut_msaa4_docked.toml': ({'msaa_level_docked': '4', 'msaa_level_handheld': '1'},
                                '4x MSAA docked, none handheld, SMAA both (PGR3\'s release choice; changes the picture: '
                                'the user\'s decision)'),
    # PGR4 fades its models through alpha to coverage (2,203 of the race draw log's 9,409 draws): at MSAA 1x Renut makes
    # that an alpha test at 0.5, where PGR3's fading LODs vanished at half their fade and came back (the user saw them
    # flash); blur-nx's fix, the GPU's coverage dither, was PGR3's at the user's word.
    'renut_a2c_dither.toml': ({'banjo_renut_alpha_to_mask_test': 'false', 'banjo_deko3d_a2c_dither': 'true'},
                              'alpha to coverage as the GPU\'s dither (blur-nx\'s LOD fade fix, PGR3\'s at the user\'s '
                              'word; changes the picture)'),
}
# Lines of the base file that are another game's (Katamari's natives, N&B's natives' keys): left out.
DROP = re.compile(r'^(katamari_\w+|banjo_cpu_native_sub_[0-9A-F]{8})\s*=.*$', re.M)


def apply(text, keys):
    """Sets each key: in place where the base has it at the top level, else before the first [section] (the
    [input_p*] tables stay last: a key after a table header belongs to that table). A key in COMMENTS gets its comment
    (replacing the comment lines right above it, if any)."""
    first_section = re.search(r'^\[', text, re.M)
    top_end = first_section.start() if first_section else len(text)

    def key_line(key, end):
        return re.compile(r'^([ \t]*)' + re.escape(key) + r'[ \t]*=.*$', re.M).search(text, 0, end)

    for k, v in keys.items():
        m = key_line(k, top_end)
        mode, comment = COMMENTS.get(k, ('replace', None))
        if m:
            start = m.start()
            if comment is not None and mode == 'replace':  # the comment block right above the key, replaced
                while start > 0:
                    prev = text.rfind('\n', 0, start - 1) + 1
                    if text[prev:start].startswith('#'):
                        start = prev
                    else:
                        break
            text = text[:start] + (comment or '') + f'{m.group(1)}{k} = {v}' + text[m.end():]
        elif k in AFTER and key_line(AFTER[k], top_end):
            a = key_line(AFTER[k], top_end)
            text = text[:a.end()] + f'\n{comment or ""}{k} = {v}' + text[a.end():]
        else:
            text = text[:top_end].rstrip('\n') + f'\n{comment or ""}{k} = {v}\n\n' + text[top_end:]
        first_section = re.search(r'^\[', text, re.M)
        top_end = first_section.start() if first_section else len(text)
    return text


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser()
    ap.add_argument('--base', default=os.path.join(here, 'pgr4', 'base_renut.toml'))
    ap.add_argument('--out', default=os.path.join(os.path.dirname(here), 'dist', 'switch', 'pgr4-nx'))
    a = ap.parse_args()
    base = open(a.base, encoding='utf-8').read().replace('sdmc:/switch/katamari-nx/', 'sdmc:/switch/pgr4-nx/')
    base = re.sub(r'\A(#[^\n]*\n)+', '', base)  # the base file's own header
    base = DROP.sub('', base)
    shipped = apply(base, SHIPPED)
    os.makedirs(os.path.join(a.out, 'configs'), exist_ok=True)
    outs = {
        'renut.toml': (shipped, 'the shipped settings with logs, profiler and diagnostics on'),
        'renut_play.toml': (apply(shipped, PLAY), 'renut.toml with the diagnostics and the log off, for playing'),
        'renut_ab.toml': (apply(shipped, AB), 'renut.toml with an in-run A/B list, 30 s halves, target 1 as the '
                                              'control (a Vulkan-only key: nothing on the Switch)'),
    }
    for name, (cfg, what) in CONFIGS.items():
        outs[os.path.join('configs', name)] = (apply(shipped, cfg), what)
    for name, (text, what) in outs.items():
        body = HEADER.format(what=what) + text
        tomllib.loads(body)  # a key set twice makes the NRO ignore the whole file
        with open(os.path.join(a.out, name), 'w', encoding='utf-8', newline='\n') as f:
            f.write(body)
        print(name)


if __name__ == '__main__':
    main()
