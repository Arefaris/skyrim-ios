#!/usr/bin/env python3
"""Minimal big-endian (Skyrim LE) Papyrus .pex v3.2 bytecode assembler.

Emits valid compiled .pex scripts directly from Python without requiring
PapyrusCompiler.exe/CreationKit on macOS, and round-trip validates every file
with tools/papyrus_pex.py.
"""
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if os.path.join(ROOT, 'tools') not in sys.path:
    sys.path.insert(0, os.path.join(ROOT, 'tools'))
import papyrus_pex


class Ident:
    __slots__ = ('name',)

    def __init__(self, name):
        self.name = name


class Label:
    __slots__ = ('name',)

    def __init__(self, name):
        self.name = name


def var_ref(v):
    if isinstance(v, Ident):
        return ('id', v.name)
    if v is None:
        return ('none', None)
    if isinstance(v, bool):
        return ('bool', v)
    if isinstance(v, int):
        return ('int', v)
    if isinstance(v, float):
        return ('flt', v)
    if isinstance(v, str):
        return ('str', v)
    if isinstance(v, tuple) and len(v) == 2:
        return v
    raise TypeError(f'Unsupported Papyrus operand: {v!r}')


OP_CODES = {
    'nop': 0x00,
    'iadd': 0x01, 'fadd': 0x02,
    'isub': 0x03, 'fsub': 0x04,
    'imul': 0x05, 'fmul': 0x06,
    'idiv': 0x07, 'fdiv': 0x08,
    'imod': 0x09,
    'not': 0x0A, 'ineg': 0x0B, 'fneg': 0x0C,
    'assign': 0x0D, 'cast': 0x0E,
    'cmp_eq': 0x0F, 'cmp_lt': 0x10, 'cmp_le': 0x11, 'cmp_gt': 0x12, 'cmp_ge': 0x13,
    'jmp': 0x14, 'jmpt': 0x15, 'jmpf': 0x16,
    'callmethod': 0x17, 'callparent': 0x18, 'callstatic': 0x19,
    'return': 0x1A, 'strcat': 0x1B,
    'propget': 0x1C, 'propset': 0x1D,
    'array_create': 0x1E, 'array_length': 0x1F, 'array_get': 0x20, 'array_set': 0x21,
}


class PexFn:
    def __init__(self, name, ret='None', params=None, is_static=False, flags=None):
        self.name = name
        self.ret_type = ret
        self.params = list(params or [])
        self.flags = flags if flags is not None else (0x01 if is_static else 0x00)
        self.locals = []
        self._local_names = {p for p, _ in self.params}
        self._temp_idx = 0
        self.instrs = []       # list of (op_name, fixed_operands, varargs_or_None)
        self.labels = {}       # label_name -> instr index
        self._lbl_idx = 0

    def local(self, name, typ):
        if name not in self._local_names:
            self._local_names.add(name)
            self.locals.append((name, typ))
        return Ident(name)

    def temp(self, typ):
        name = f'::temp{self._temp_idx}'
        self._temp_idx += 1
        return self.local(name, typ)

    def _none_var(self):
        return Ident('::NoneVar')

    def new_label(self, prefix='L'):
        nm = f'{prefix}_{self._lbl_idx}'
        self._lbl_idx += 1
        return nm

    def label(self, name):
        self.labels[name] = len(self.instrs)
        return name

    def emit(self, op, *args, varargs=None):
        self.instrs.append((op, [var_ref(a) for a in args],
                            [var_ref(a) for a in varargs] if varargs is not None else None))

    def call_static(self, cls, fn, *args, ret=None):
        dst = self.temp(ret) if (ret and ret.lower() != 'none') else self._none_var()
        if dst.name == '::NoneVar':
            self.local('::NoneVar', 'None')
        self.emit('callstatic', Ident(cls), Ident(fn), dst, varargs=list(args))
        return dst

    def call_method(self, obj, fn, *args, ret=None):
        dst = self.temp(ret) if (ret and ret.lower() != 'none') else self._none_var()
        if dst.name == '::NoneVar':
            self.local('::NoneVar', 'None')
        self.emit('callmethod', Ident(fn), obj, dst, varargs=list(args))
        return dst

    def call_parent(self, fn, *args, ret=None):
        dst = self.temp(ret) if (ret and ret.lower() != 'none') else self._none_var()
        if dst.name == '::NoneVar':
            self.local('::NoneVar', 'None')
        self.emit('callparent', Ident(fn), dst, varargs=list(args))
        return dst

    def prop_get(self, obj, prop, typ):
        dst = self.temp(typ)
        self.emit('propget', Ident(prop), obj, dst)
        return dst

    def prop_set(self, obj, prop, val):
        self.emit('propset', Ident(prop), obj, val)

    def assign(self, dst, val):
        self.emit('assign', dst, val)
        return dst

    def cast(self, val, typ):
        dst = self.temp(typ)
        self.emit('cast', dst, val)
        return dst

    def binop(self, op, a, b, typ):
        dst = self.temp(typ)
        self.emit(op, dst, a, b)
        return dst

    def iadd(self, a, b): return self.binop('iadd', a, b, 'Int')
    def isub(self, a, b): return self.binop('isub', a, b, 'Int')
    def imul(self, a, b): return self.binop('imul', a, b, 'Int')
    def fadd(self, a, b): return self.binop('fadd', a, b, 'Float')
    def fsub(self, a, b): return self.binop('fsub', a, b, 'Float')
    def fmul(self, a, b): return self.binop('fmul', a, b, 'Float')
    def fdiv(self, a, b): return self.binop('fdiv', a, b, 'Float')
    def strcat(self, a, b): return self.binop('strcat', a, b, 'String')
    def cmp_eq(self, a, b): return self.binop('cmp_eq', a, b, 'Bool')
    def cmp_lt(self, a, b): return self.binop('cmp_lt', a, b, 'Bool')
    def cmp_le(self, a, b): return self.binop('cmp_le', a, b, 'Bool')
    def cmp_gt(self, a, b): return self.binop('cmp_gt', a, b, 'Bool')
    def cmp_ge(self, a, b): return self.binop('cmp_ge', a, b, 'Bool')

    def not_(self, a):
        dst = self.temp('Bool')
        self.emit('not', dst, a)
        return dst

    def arr_create(self, elem_type, size):
        dst = self.temp(f'{elem_type}[]')
        self.emit('array_create', dst, size)
        return dst

    def arr_len(self, arr):
        dst = self.temp('Int')
        self.emit('array_length', dst, arr)
        return dst

    def arr_get(self, arr, idx, elem_type):
        dst = self.temp(elem_type)
        self.emit('array_get', dst, arr, idx)
        return dst

    def arr_set(self, arr, idx, val):
        self.emit('array_set', arr, idx, val)

    def jmp(self, lbl):
        self.instrs.append(('jmp', [Label(lbl)], None))

    def jmpt(self, cond, lbl):
        self.instrs.append(('jmpt', [var_ref(cond), Label(lbl)], None))

    def jmpf(self, cond, lbl):
        self.instrs.append(('jmpf', [var_ref(cond), Label(lbl)], None))

    def ret(self, val=None):
        self.emit('return', val)


class PexScript:
    def __init__(self, name, parent='Quest', source_name=None):
        self.name = name
        self.parent = parent
        self.source_name = source_name or f'{name}.psc'
        self.vars = []      # (name, type, user_flags, default_val)
        self.props = []     # (prop_name, type, auto_var_name)
        self.states = {'': []}

    def add_var(self, name, typ, default=None):
        self.vars.append((name, typ, 0, default))
        return Ident(name)

    def add_auto_prop(self, name, typ, default=None):
        vname = f'::{name}_var'
        self.add_var(vname, typ, default=default)
        self.props.append((name, typ, vname))
        return vname

    def add_fn(self, name, ret='None', params=None, is_static=False, state=''):
        fn = PexFn(name, ret=ret, params=params, is_static=is_static)
        self.states.setdefault(state, []).append(fn)
        return fn

    def build_bytes(self):
        strings = []
        str_idx = {}

        def S(text):
            if text not in str_idx:
                str_idx[text] = len(strings)
                strings.append(text)
            return str_idx[text]

        def w_u8(buf, v): buf.append(v & 0xFF)
        def w_u16(buf, v): buf.extend(struct.pack('>H', v))
        def w_u32(buf, v): buf.extend(struct.pack('>I', v))
        def w_i32(buf, v): buf.extend(struct.pack('>i', v))
        def w_f32(buf, v): buf.extend(struct.pack('>f', v))

        def w_vd(buf, vd):
            if vd is None:
                w_u8(buf, 0)
                return
            kind, val = vd
            if kind == 'none':
                w_u8(buf, 0)
            elif kind == 'id':
                w_u8(buf, 1); w_u16(buf, S(val))
            elif kind == 'str':
                w_u8(buf, 2); w_u16(buf, S(val))
            elif kind == 'int':
                w_u8(buf, 3); w_i32(buf, val)
            elif kind == 'flt':
                w_u8(buf, 4); w_f32(buf, val)
            elif kind == 'bool':
                w_u8(buf, 5); w_u8(buf, 1 if val else 0)
            else:
                raise ValueError(f'Unknown VariableData kind: {kind!r}')

        def w_fn_body(buf, fn, include_name=True):
            if include_name:
                w_u16(buf, S(fn.name))
            w_u16(buf, S(fn.ret_type))
            w_u16(buf, S(''))        # docString
            w_u32(buf, 0)            # userFlags
            w_u8(buf, fn.flags)
            w_u16(buf, len(fn.params))
            for pn, pt in fn.params:
                w_u16(buf, S(pn)); w_u16(buf, S(pt))
            w_u16(buf, len(fn.locals))
            for ln, lt in fn.locals:
                w_u16(buf, S(ln)); w_u16(buf, S(lt))
            w_u16(buf, len(fn.instrs))
            for idx, (op, fixed, varargs) in enumerate(fn.instrs):
                w_u8(buf, OP_CODES[op])
                for item in fixed:
                    if isinstance(item, Label):
                        if item.name not in fn.labels:
                            raise KeyError(f'{self.name}.{fn.name}: undefined label {item.name!r}')
                        rel = fn.labels[item.name] - idx
                        w_vd(buf, ('int', rel))
                    else:
                        w_vd(buf, item)
                if varargs is not None:
                    w_vd(buf, ('int', len(varargs)))
                    for va in varargs:
                        w_vd(buf, va)

        # Ensure standard strings appear cleanly
        S(self.name)
        S('')
        S(self.parent)

        obj_buf = bytearray()
        w_u16(obj_buf, S(self.parent))
        w_u16(obj_buf, S(''))        # docString
        w_u32(obj_buf, 0)            # userFlags
        w_u16(obj_buf, S(''))        # autoStateName

        w_u16(obj_buf, len(self.vars))
        for vn, vt, vuf, vd in self.vars:
            w_u16(obj_buf, S(vn))
            w_u16(obj_buf, S(vt))
            w_u32(obj_buf, vuf)
            w_vd(obj_buf, var_ref(vd) if vd is not None else None)

        w_u16(obj_buf, len(self.props))
        for pn, pt, avn in self.props:
            w_u16(obj_buf, S(pn))
            w_u16(obj_buf, S(pt))
            w_u16(obj_buf, S(''))    # docString
            w_u32(obj_buf, 0)        # userFlags
            w_u8(obj_buf, 7)         # read(1) | write(2) | auto(4)
            w_u16(obj_buf, S(avn))

        w_u16(obj_buf, len(self.states))
        for sn, fns in self.states.items():
            w_u16(obj_buf, S(sn))
            w_u16(obj_buf, len(fns))
            for fn in fns:
                w_fn_body(obj_buf, fn, include_name=True)

        # Assemble final big-endian PEX binary
        out = bytearray()
        w_u32(out, 0xFA57C0DE)
        w_u8(out, 3)                 # major
        w_u8(out, 2)                 # minor
        w_u16(out, 1)                # game = Skyrim
        out.extend(b'\x00' * 8)      # compilation time
        for s in (self.source_name, 'sky-ios', 'mac'):
            sb = s.encode('utf-8')
            w_u16(out, len(sb)); out.extend(sb)
        w_u16(out, len(strings))
        for s in strings:
            sb = s.encode('utf-8')
            w_u16(out, len(sb)); out.extend(sb)
        w_u8(out, 0)                 # hasDebugInfo = 0
        # userFlags table (same canonical Skyrim bits)
        uf_entries = [('conditional', 1), ('hidden', 0)]
        # Wait: ensure userFlag names exist? All userFlags=0 in emitted objects so empty table or 0 entries is valid
        w_u16(out, 0)
        w_u16(out, 1)                # objectCount = 1
        w_u16(out, S(self.name))
        w_u32(out, len(obj_buf) + 4) # size includes the 4-byte size field itself
        out.extend(obj_buf)
        return bytes(out)

    def write(self, path):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        raw = self.build_bytes()
        with open(path, 'wb') as f:
            f.write(raw)
        # Round-trip sanity check with tools/papyrus_pex.py
        parsed = papyrus_pex.parse(path)
        assert parsed['objects'][0][0] == self.name
        return parsed


def _self_test():
    import tempfile
    s = PexScript('SKSETestAsmSelf', parent='Quest')
    s.add_auto_prop('Count', 'Int', default=0)
    fn = s.add_fn('OnInit')
    arr = fn.arr_create('Int', 3)
    fn.arr_set(arr, 0, 10)
    fn.arr_set(arr, 1, 20)
    v = fn.arr_get(arr, 1, 'Int')
    eq = fn.cmp_eq(v, 20)
    lbl_ok = fn.new_label('ok')
    fn.jmpt(eq, lbl_ok)
    fn.call_static('Debug', 'Trace', 'FAIL', 0)
    fn.label(lbl_ok)
    fn.prop_set(Ident('self'), 'Count', v)
    fn.ret()
    with tempfile.TemporaryDirectory() as td:
        p = os.path.join(td, 'SKSETestAsmSelf.pex')
        parsed = s.write(p)
        assert len(parsed['functions']) == 1
        assert parsed['functions'][0]['name'] == 'OnInit'
    print('pex_asm.py self-test: PASSED')


if __name__ == '__main__':
    _self_test()
