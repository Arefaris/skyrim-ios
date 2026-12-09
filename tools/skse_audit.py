#!/usr/bin/env python3
"""Audit the SKSE native Papyrus bindings against the shipped SKSE 1.7.3 scripts.

Every function the SKSE scripts declare `native` needs a host binding whose class,
name, global flag, arity, return type and parameter types match exactly; otherwise
the Papyrus linker refuses to bind it and logs
`... does not match existing signature on linked type X. Function will not be bound.`
A binding for a function no script declares produces the matching
`... could find no matching function on linked type X` error. Both drop real
functionality, so this script is the gate for changes under host/skse.

    python3 tools/skse_audit.py --pex-dir <dir with the 60 SKSE .pex files> \
        [--vanilla-pex-dir <dir with the same names from the game BSAs>]

With --vanilla-pex-dir it also reports which bindings duplicate a vanilla native
(harmless, but redundant) and how much of the SKSE-only surface is covered.
Exit status is non-zero when any mismatch is found.
"""
import argparse
import json
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, 'upstream/recomp/host/skse')
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import papyrus_pex

# Papyrus class name -> FormType.psc constant name, where they differ.
ALIAS = {
    'objectreference': 'reference', 'actor': 'character', 'actorbase': 'npc',
    'magiceffect': 'effectsetting', 'formlist': 'list', 'armoraddon': 'arma',
    'globalvariable': 'global', 'scroll': 'scrollitem',
    'leveledactor': 'leveledcharacter', 'treeobject': 'tree',
}
PRIM = {
    'SKSE_VM_NONE': 'none', 'SKSE_VM_INT': 'int', 'SKSE_VM_FLOAT': 'float',
    'SKSE_VM_BOOL': 'bool', 'SKSE_VM_STRING': 'string', 'SKSE_VM_INT_ARR': 'int[]',
    'SKSE_VM_FLOAT_ARR': 'float[]', 'SKSE_VM_BOOL_ARR': 'bool[]',
    'SKSE_VM_STRING_ARR': 'string[]',
}
SCALARS = ('none', 'int', 'float', 'bool', 'string',
           'int[]', 'float[]', 'bool[]', 'string[]')


def form_types(pex_dir):
    """FormType constant name -> value, read from the shipped FormType.pex."""
    path = os.path.join(pex_dir, 'formtype.pex')
    if not os.path.isfile(path):
        sys.exit('formtype.pex not found in %s' % pex_dir)
    with open(path, 'rb') as f:
        b = f.read()
    r = papyrus_pex.R(b)
    r.u32(); r.u8(); minor = r.u8(); game = r.u16(); r.u64()
    r.wstr(); r.wstr(); r.wstr()
    strings = [r.wstr() for _ in range(r.u16())]
    if r.u8():
        r.u64()
        for _ in range(r.u16()):
            r.u16(); r.u16(); r.u16(); r.u8()
            nlines = r.u16()
            r.p += nlines * 2
    for _ in range(r.u16()):
        r.u16(); r.u8()
    r.u16()                                   # object count (formtype.pex has one)
    r.u16(); r.u32(); r.u16(); r.u16(); r.u32(); r.u16()
    for _ in range(r.u16()):
        r.u16(); r.u16(); r.u32(); papyrus_pex.read_vardata(r)

    def read_handler():
        r.u16(); r.u16(); r.u32(); r.u8()
        for _ in range(r.u16()): r.u16(); r.u16()
        for _ in range(r.u16()): r.u16(); r.u16()
        val = None
        for _ in range(r.u16()):
            op = r.u8()
            args = [papyrus_pex.read_vardata(r) for _ in range(papyrus_pex.OP_ARGS[op])]
            if op in papyrus_pex.VARARG_OPS:
                cnt = papyrus_pex.read_vardata(r)
                for _ in range(cnt if isinstance(cnt, int) else 0):
                    papyrus_pex.read_vardata(r)
            if op == 0x1A:
                val = args[0]
        return val

    out = {}
    for _ in range(r.u16()):
        name = strings[r.u16()]; r.u16(); r.u16(); r.u32()
        flags = r.u8()
        if flags & 4:
            r.u16()
            continue
        val = read_handler() if flags & 1 else None
        if flags & 2:
            read_handler()
        if isinstance(val, int) and name.startswith('k'):
            out[name[1:].lower()] = val
    return out


def native_signatures(pex_dir):
    sigs = {}
    for name in sorted(os.listdir(pex_dir)):
        if not name.lower().endswith('.pex'):
            continue
        try:
            parsed = papyrus_pex.parse(os.path.join(pex_dir, name))
        except Exception as exc:                       # noqa: BLE001
            sys.stderr.write('parse failed %s: %s\n' % (name, exc))
            continue
        for f in parsed['functions']:
            if f['state'] == '' and f['native']:
                sigs[(f['cls'].lower(), f['name'].lower())] = f
    return sigs


def dump_registrations(path):
    """Run the SKSE unit test with the dump hook and return [(cls, name, static, argc)]."""
    env = dict(os.environ, SKSE_DUMP_REGISTRATIONS=path)
    res = subprocess.run([sys.executable, os.path.join(ROOT, 'tests/skse_test.py')],
                         capture_output=True, text=True, env=env, cwd=ROOT)
    if res.returncode != 0 or not os.path.isfile(path):
        sys.stderr.write(res.stdout + res.stderr)
        sys.exit('tests/skse_test.py failed, cannot audit')
    rows = []
    with open(path) as f:
        for line in f:
            cls, name, static, argc = line.rstrip('\n').split('\t')
            rows.append((cls, name, int(static), int(argc)))
    return rows


def type_token(papyrus_type, ft):
    tl = papyrus_type.lower()
    if tl in SCALARS:
        return tl
    arr = tl.endswith('[]')
    base = tl[:-2] if arr else tl
    if base == 'form':
        return 'form[]' if arr else 'form'
    if base in ('alias', 'referencealias'):
        return 'cls:%s%s' % (base, '[]' if arr else '')
    val = ft.get(ALIAS.get(base, base))
    if val is None:
        return 'UNKNOWN:%s' % papyrus_type
    return 'ft:%d%s' % (val, '[]' if arr else '')


def marker_token(marker):
    marker = marker.strip()
    if marker in PRIM:
        return PRIM[marker]
    if marker == 'SKSE_TYPE_FORM_MARKER':
        return 'form'
    if marker == 'SKSE_TYPE_FORM_ARR_MARKER':
        return 'form[]'
    m = re.match(r'SKSE_TYPE_TYPED_(ARR_)?MARKER\(\s*(0x[0-9A-Fa-f]+|\d+)\s*\)', marker)
    if m:
        return 'ft:%d%s' % (int(m.group(2), 0), '[]' if m.group(1) else '')
    m = re.match(r'SKSE_TYPE_CLASS_(ARR_)?MARKER\(\s*SKSE_CLS_(\w+)\s*\)', marker)
    if m:
        return 'cls:%s%s' % (m.group(2).lower(), '[]' if m.group(1) else '')
    return 'RAW:%s' % marker


CALL = re.compile(
    r'reg_p?fn\s*\(\s*c\s*,\s*reg\s*,\s*(?:"(?P<cls>[A-Za-z0-9_]+)"|(?P<clsvar>cls))\s*,'
    r'\s*"(?P<name>[A-Za-z0-9_]+)"\s*,\s*(?P<static>\d)\s*,\s*(?P<ret>[^,]+?)\s*,'
    r'\s*(?P<argc>\d+)\s*,\s*(?P<args>NULL|a_\w+)\s*,', re.S)
HELPERS = ('register_event_methods_for_class', 'register_magic_item_cls',
           'register_leveled_cls')


def registration_types(ft):
    """(cls, name) -> (return token, [arg tokens]) for every reg_fn/reg_pfn call."""
    sources = {}
    for name in sorted(os.listdir(SRC)):
        if name.endswith('.c'):
            with open(os.path.join(SRC, name)) as f:
                sources[name] = f.read()
    joined = '\n'.join(sources.values())
    helper_classes = {
        h: re.findall(r'%s\(c,\s*reg,\s*"(\w+)"' % h, joined) for h in HELPERS
    }
    out = {}
    for fname, text in sources.items():
        arrays = {m.group(1): [x.strip() for x in m.group(2).split(',') if x.strip()]
                  for m in re.finditer(r'uint32_t\s+(a_\w+)\[\]\s*=\s*\{([^}]*)\}', text)}
        bodies = []
        for h in HELPERS:
            m = re.search(r'static void %s\([^)]*\)\s*\{(.*?)\n\}' % h, text, re.S)
            if m:
                bodies.append((h, m.start(1), m.end(1)))
        for m in CALL.finditer(text):
            if m.group('cls'):
                classes = [m.group('cls')]
            else:
                inside = [h for h, a, b in bodies if a <= m.start() <= b]
                if not inside:
                    sys.stderr.write('%s: cannot resolve class for %s\n' % (fname, m.group('name')))
                    continue
                classes = helper_classes[inside[0]]
            argc = int(m.group('argc'))
            args = ([marker_token(x) for x in arrays.get(m.group('args'), [])][:argc]
                    if m.group('args') != 'NULL' else [])
            for cls in classes:
                out[(cls.lower(), m.group('name').lower())] = (marker_token(m.group('ret')), args)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--pex-dir', required=True,
                    help='directory holding the 60 SKSE 1.7.3 .pex scripts')
    ap.add_argument('--vanilla-pex-dir',
                    help='directory holding the same script names from the game BSAs')
    args = ap.parse_args()

    ft = form_types(args.pex_dir)
    sigs = native_signatures(args.pex_dir)
    reg_types = registration_types(ft)
    with tempfile.TemporaryDirectory() as td:
        rows = dump_registrations(os.path.join(td, 'registrations.tsv'))

    vanilla = native_signatures(args.vanilla_pex_dir) if args.vanilla_pex_dir else {}
    skse_only = {k for k in sigs if k not in vanilla} if vanilla else set(sigs)

    registered = set()
    problems = []
    duplicates = []
    for cls, name, static, argc in rows:
        key = (cls.lower(), name.lower())
        if key in registered:
            duplicates.append('%s.%s registered twice' % (cls, name))
        registered.add(key)
        spec = sigs.get(key)
        if not spec:
            problems.append('%s.%s is registered but no SKSE script declares it native'
                            % (cls, name))
            continue
        if static != (1 if spec['static'] else 0):
            problems.append('%s.%s global flag: registered %d, script says %d'
                            % (cls, name, static, 1 if spec['static'] else 0))
        if argc != len(spec['params']):
            problems.append('%s.%s arity: registered %d, script declares %d'
                            % (cls, name, argc, len(spec['params'])))
        types = reg_types.get(key)
        if types is None:
            problems.append('%s.%s registered but no reg_fn call found in the sources'
                            % (cls, name))
            continue
        want_ret = type_token(spec['ret'], ft)
        if types[0] != want_ret:
            problems.append('%s.%s return type: registered %s, script declares %s (%s)'
                            % (cls, name, types[0], want_ret, spec['ret']))
        want_args = [type_token(p[1], ft) for p in spec['params']]
        if types[1] != want_args:
            problems.append('%s.%s parameter types: registered %s, script declares %s'
                            % (cls, name, types[1], want_args))

    missing = sorted(skse_only - registered)
    print('SKSE scripts scanned      : %d' % len(os.listdir(args.pex_dir)))
    print('native functions declared : %d' % len(sigs))
    if vanilla:
        print('  of which SKSE-only      : %d' % len(skse_only))
    print('host bindings registered  : %d' % len(rows))
    print('unbound SKSE-only natives : %d' % len(missing))
    for key in missing:
        print('   MISSING %s.%s' % key)
    if vanilla:
        dup_vanilla = sorted(k for k in registered if k in vanilla)
        print('bindings that shadow a vanilla native: %d' % len(dup_vanilla))
        for key in dup_vanilla:
            print('   shadows vanilla %s.%s' % key)
    print('signature problems        : %d' % (len(problems) + len(duplicates)))
    for line in duplicates + problems:
        print('   %s' % line)
    return 1 if (problems or duplicates or missing) else 0


if __name__ == '__main__':
    sys.exit(main())
