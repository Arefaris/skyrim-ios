"""Builds and runs tests/skse_test.c against upstream/recomp/host/skse/*.c and
tests tools/skse_hooks.py injection rules."""
import sys
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
sys.path.insert(0, str(ROOT / 'tools'))

from native_test_toolchain import COMPILER, PLATFORM_FLAGS, LIBRARIES
import skse_hooks


def test_hook_injector():
    # 1. Valid synthetic TU fragments for all 5 required hooks
    sample = (
        b'#include "rt.h"\n'
        b'void fn_a(CPU *c) {\n'
        b'L_8f99e7:\n'
        b'    SAVE_REGS;g_8f0630(c);LOAD_REGS;\n'
        b'}\n'
        b'void fn_b(CPU *c) {\n'
        b'L_a60f16:\n'
        b'    SAVE_REGS;g_926020(c);LOAD_REGS;\n'
        b'L_a61341:\n'
        b'    SAVE_REGS;g_a64f50(c);LOAD_REGS;\n'
        b'}\n'
        b'void fn_c(CPU *c) {\n'
        b'    RT_ENTER(0x431b00u);LOAD_ENTRY;\n'
        b'}\n'
        b'void fn_d(CPU *c) {\n'
        b'    RT_ENTER(0xc398a0u);LOAD_ENTRY;\n'
        b'}\n'
    )
    noop_out, noop_matched = skse_hooks.instrument(sample, enabled=False)
    assert noop_out == sample and noop_matched == set(), 'enabled=False must be a no-op'

    out, matched = skse_hooks.instrument(sample, enabled=True)
    assert matched == skse_hooks.REQUIRED_HOOKS, f'missing hooks: {matched}'
    assert b'g_8f0630(c);skse_hook_register_papyrus(c);LOAD_REGS;' in out
    assert b'SAVE_REGS;skse_hook_scaleform_load_movie(c);g_926020(c);' in out
    assert b'g_a64f50(c);skse_hook_scaleform_translator(c);LOAD_REGS;' in out
    assert b'RT_ENTER(0x431b00u);skse_hook_ui_message(c);LOAD_ENTRY;' in out
    assert b'RT_ENTER(0xc398a0u);skse_hook_papyrus_error(c);LOAD_ENTRY;' in out
    assert b'void skse_hook_register_papyrus(CPU *);' in out
    assert b'void skse_hook_scaleform_load_movie(CPU *);' in out
    assert b'void skse_hook_scaleform_translator(CPU *);' in out
    assert b'void skse_hook_papyrus_error(CPU *);' in out
    assert b'void skse_hook_ui_message(CPU *);' in out

    # 2. Malformed anchor must fail fast rather than silently skipping
    bad_sample = b'#include "rt.h"\nL_8f99e7:\n    broken();\n'
    try:
        skse_hooks.instrument(bad_sample, enabled=True)
        raise AssertionError('expected ValueError on malformed hook site')
    except ValueError:
        pass
    print('skse_hooks.py unit checks passed!')


def test_c_runtime():
    host_dir = ROOT / 'upstream/recomp/host'
    skse_dir = host_dir / 'skse'
    skse_sources = sorted(
        f for f in skse_dir.glob('*.c')
        if f.name not in ('skse_plugin_nioverride.c', 'skse_plugin_chargen.c')
    )
    sources = [ROOT / 'tests/skse_test.c'] + skse_sources + [ROOT / 'upstream/recomp/rt_dispatch.c']
    with tempfile.TemporaryDirectory() as td:
        exe = Path(td) / 'skse_test'
        cmd = [
            *COMPILER, *PLATFORM_FLAGS,
            '-O1', '-Wall', '-Wextra', '-Werror',
            '-I', str(ROOT / 'upstream/recomp'),
            '-I', str(host_dir),
            '-I', str(skse_dir),
            *[str(s) for s in sources],
            '-lm', '-pthread',
            '-o', str(exe),
        ]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            sys.stderr.write(res.stdout + res.stderr)
            sys.exit(f'compile failed with code {res.returncode}')
        run_res = subprocess.run([str(exe)], capture_output=True, text=True)
        if run_res.stdout:
            print(run_res.stdout, end='')
        if run_res.stderr:
            sys.stderr.write(run_res.stderr)
        if run_res.returncode != 0:
            sys.exit(f'skse_test binary failed with code {run_res.returncode}')


if __name__ == '__main__':
    test_hook_injector()
    test_c_runtime()
