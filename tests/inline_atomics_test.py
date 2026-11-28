"""The translator emits a native atomic for the interlocked imports, with the right semantics.

Builds a PE whose import directory holds the five interlocked imports (the same directory layout
the host reads in bind_imports), hands it and a synthetic P-code function per import to emit.py,
then compiles and runs the generated C. The checks are the ones a wrong patch would fail:
the value written, the value returned (new for increment/decrement, old for the other three),
the stdcall stack cleanup, the comparand/exchange argument order, and that no host call happens
on the fast path while an unaligned address still takes one.
"""
import json
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
from native_test_toolchain import COMPILER, LIBRARIES, PLATFORM_FLAGS  # noqa: E402

IMPORTS = ['InterlockedIncrement', 'InterlockedDecrement', 'InterlockedExchange',
           'InterlockedExchangeAdd', 'InterlockedCompareExchange']
BASE, IAT_RVA = 0x400000, 0x2300


def fake_pe(path):
    """A PE32 with one section and one import descriptor: KERNEL32.dll, the five imports."""
    sec_rva, sec_off = 0x2000, 0x200
    rdata = bytearray(0x1000)
    def put(rva, data):
        rdata[rva - sec_rva:rva - sec_rva + len(data)] = data
    name_rvas = [0x2400 + 0x40 * i for i in range(len(IMPORTS))]
    for rva, name in zip(name_rvas, IMPORTS):
        put(rva, struct.pack('<H', 0) + name.encode() + b'\0')
    put(0x2200, b'KERNEL32.dll\0')
    put(0x2100, b''.join(struct.pack('<I', r) for r in name_rvas) + b'\0\0\0\0')       # lookup table
    put(IAT_RVA, b''.join(struct.pack('<I', r) for r in name_rvas) + b'\0\0\0\0')      # IAT
    put(0x2000, struct.pack('<IIIII', 0x2100, 0, 0, 0x2200, IAT_RVA) + bytes(20))      # descriptors

    pe_off = 0x80
    head = bytearray(sec_off)
    head[0:2] = b'MZ'
    head[0x3c:0x40] = struct.pack('<I', pe_off)
    opt = bytearray(224)
    opt[0:2] = struct.pack('<H', 0x10b)                 # PE32
    opt[28:32] = struct.pack('<I', BASE)
    opt[96 + 8:96 + 16] = struct.pack('<II', 0x2000, 40)   # data directory 1: imports
    coff = struct.pack('<4sHHIIIHH', b'PE\0\0', 0x14c, 1, 0, 0, 0, len(opt), 0x102)
    section = struct.pack('<8sIIIIIIHHI', b'.rdata', 0x1000, sec_rva, len(rdata), sec_off, 0, 0, 0, 0, 0)
    head[pe_off:pe_off + len(coff)] = coff
    head[pe_off + len(coff):pe_off + len(coff) + len(opt)] = opt
    at = pe_off + len(coff) + len(opt)
    head[at:at + len(section)] = section
    path.write_bytes(bytes(head) + bytes(rdata))


def call_fn(entry, slot, nargs):
    """One function: `CALL dword ptr [slot]` then RET, in Ghidra's P-code as DumpPcode writes it."""
    call_at, ret_at = entry, entry + 6
    esp, eip, tmp = ['register', 16, 4], ['register', 644, 4], ['unique', 0x100, 4]
    return {'entry': entry, 'name': f'FUN_{entry:08x}', 'callees': [], 'leaf': False, 'insns': [
        {'a': call_at, 'len': 6, 'm': f'CALL dword ptr [0x{slot:08x}]', 'ops': [
            ['COPY', tmp, [['ram', slot, 4]]],
            ['INT_SUB', esp, [esp, ['const', 4, 4]]],
            ['STORE', None, [['const', 417, 8], esp, ['const', ret_at, 4]]],
            ['CALLIND', None, [tmp]]]},
        {'a': ret_at, 'len': 1, 'm': 'RET', 'ops': [
            ['LOAD', eip, [['const', 417, 8], esp]],
            ['INT_ADD', esp, [esp, ['const', 4, 4]]],
            ['RETURN', None, [eip]]]}]}


with tempfile.TemporaryDirectory(prefix='fnv-il-test-') as temp:
    temp = Path(temp)
    exe, jsonl, gen = temp / 'fake.exe', temp / 'fns.jsonl', temp / 'generated'
    fake_pe(exe)
    with open(jsonl, 'w') as f:
        for i in range(len(IMPORTS)):
            f.write(json.dumps(call_fn(0x401000 + 0x100 * i, BASE + IAT_RVA + 4 * i, 1)) + '\n')
    out = subprocess.run([sys.executable, str(ROOT / 'tools/translate/emit.py'), str(jsonl), str(gen),
                          '--exe', str(exe)], capture_output=True, text=True)
    print(out.stderr.strip())
    assert out.returncode == 0, out.stderr

    report = json.loads((gen / 'emit_report.json').read_text())
    assert report['emitted'] == 5, report
    assert report['inlined_atomics'] == 5, report
    assert sorted(report['inlined_atomic_slots'].values()) == sorted(IMPORTS), report

    sources = sorted(gen.glob('tu_*.c'))
    text = ''.join(p.read_text() for p in sources)
    assert 'rt_il(RT_IL_CMPXCHG' in text, text
    # the slot is read only where the atomic cannot be used
    assert text.count('LDM(0x402300u,4)') == 1, text

    # the host's own reading of the import table must agree with the translator's, per slot
    table = (gen / 'table.c').read_text()
    assert 'const int rt_il_site_count = 5;' in table, table
    for i, name in enumerate(IMPORTS):
        assert f'{{0x{BASE + IAT_RVA + 4 * i:x}u,RT_IL_' in table and f'"{name}"' in table, table

    binary = temp / 'inline_atomics'
    subprocess.run([*COMPILER, '-std=gnu11', '-O2', *PLATFORM_FLAGS,
                    '-I', str(ROOT / 'upstream/recomp'),
                    str(ROOT / 'tests/inline_atomics_test.c'), *(str(p) for p in sources),
                    str(gen / 'stubs.c'), '-o', str(binary), *LIBRARIES], check=True)
    run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
    print(run.stdout + run.stderr)
    assert run.returncode == 0, 'generated atomics must behave like the import they replaced'
