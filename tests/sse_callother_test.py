"""The translator lowers SQRTPS, PSLLW and PACKSSDW instead of leaving a trap stub.

Ghidra models these three as CALLOTHER, which emit.py has to lower by hand; until now it did not,
so the six Skyrim functions that contain one were emitted as `rt_trap(TRAP_UNSUPPORTED)`. That is
survivable on the Mac, where fallback.c interprets them, and a frozen game on iOS, where
build_ios.py leaves the interpreter out because the system grants no JIT memory -- the thread that
reaches one dies and whatever waits on it waits for ever.

Hands emit.py one synthetic function per operation, in the exact CALLOTHER shape Ghidra's dump
gives for them (the destination register and then the source, which is why a lowering that reads
the wrong operand is caught), then compiles the generated C against sse_callother_test.c and runs
it. Also asserts the end of the story: nothing is skipped and stubs.c is empty of traps.
"""
import json
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
from native_test_toolchain import COMPILER, LIBRARIES, PLATFORM_FLAGS  # noqa: E402

USEROPS = ['sqrtps', 'psllw', 'packssdw']
XMM0, XMM1 = ['register', 4608, 16], ['register', 4672, 16]
ESP, EIP = ['register', 16, 4], ['register', 644, 4]


def fn(entry, mnemonic, op, operands):
    """One instruction and a RET, as DumpPcode writes them: CALLOTHER(userop, dest, src)."""
    ret_at = entry + 4
    return {'entry': entry, 'name': f'FUN_{entry:08x}', 'callees': [], 'leaf': True, 'insns': [
        {'a': entry, 'len': 4, 'm': mnemonic, 'ops': [
            ['CALLOTHER', XMM0, [['const', USEROPS.index(op), 4], XMM0, *operands]]]},
        {'a': ret_at, 'len': 1, 'm': 'RET', 'ops': [
            ['LOAD', EIP, [['const', 417, 8], ESP]],
            ['INT_ADD', ESP, [ESP, ['const', 4, 4]]],
            ['RETURN', None, [EIP]]]}]}


FUNCTIONS = [
    fn(0x401000, 'SQRTPS XMM0,XMM1', 'sqrtps', [XMM1]),
    fn(0x401100, 'PSLLW XMM0,0x1', 'psllw', [['const', 1, 8]]),
    fn(0x401200, 'PSLLW XMM0,0xf', 'psllw', [['const', 15, 8]]),
    fn(0x401300, 'PSLLW XMM0,0x10', 'psllw', [['const', 16, 8]]),
    fn(0x401400, 'PACKSSDW XMM0,XMM1', 'packssdw', [XMM1]),
]

with tempfile.TemporaryDirectory(prefix='fnv-sse-test-') as temp:
    temp = Path(temp)
    jsonl, gen = temp / 'fns.jsonl', temp / 'generated'
    jsonl.write_text(''.join(json.dumps(f) + '\n' for f in FUNCTIONS))
    # emit.py takes the CALLOTHER index -> name table from beside its input, as Ghidra writes it.
    (temp / 'fns.jsonl.userops.json').write_text(json.dumps(USEROPS))

    out = subprocess.run([sys.executable, str(ROOT / 'tools/translate/emit.py'), str(jsonl), str(gen)],
                         capture_output=True, text=True)
    print(out.stderr.strip())
    assert out.returncode == 0, out.stderr

    report = json.loads((gen / 'emit_report.json').read_text())
    assert report['emitted'] == len(FUNCTIONS), report
    assert report['skipped'] == 0, f'these are the ops that used to be skipped: {report}'

    # A trap stub here would mean the operation is still unsupported, whatever the report says.
    stubs = (gen / 'stubs.c').read_text()
    assert 'TRAP_UNSUPPORTED' not in stubs, stubs

    sources = sorted(gen.glob('tu_*.c'))
    text = ''.join(p.read_text() for p in sources)
    for macro in ('SQRTPS(', 'PSLLW(', 'PACKSSDW('):
        assert macro in text, f'{macro} missing from the translated C:\n{text}'

    binary = temp / 'sse-callother'
    subprocess.run([*COMPILER, '-std=gnu11', '-O2', *PLATFORM_FLAGS,
                    '-I', str(ROOT / 'upstream/recomp'),
                    str(ROOT / 'tests/sse_callother_test.c'), *(str(p) for p in sources),
                    str(gen / 'stubs.c'), '-o', str(binary), *LIBRARIES], check=True)
    run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
    print(run.stdout + run.stderr)
    assert run.returncode == 0, 'the lowered operations must match the instructions they stand for'
