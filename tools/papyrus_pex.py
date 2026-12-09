"""Minimal big-endian (Skyrim) Papyrus .pex parser.

Reads the compiled script format shipped in Data/Scripts and in the game BSAs and
reports every function it declares: class, state, name, return type, parameter
types, and the global/native flags. Used by skse_audit.py to check that the native
bindings in upstream/recomp/host/skse register exactly the signatures the scripts
declare - a mismatch makes the Papyrus linker drop the whole script.

    python3 tools/papyrus_pex.py <file.pex> [...] > signatures.json
"""
import struct, sys, json, os

OP_ARGS = {
    0x00:0, 0x01:3, 0x02:3, 0x03:3, 0x04:3, 0x05:3, 0x06:3, 0x07:3, 0x08:3, 0x09:3,
    0x0A:2, 0x0B:2, 0x0C:2, 0x0D:2, 0x0E:2, 0x0F:3, 0x10:3, 0x11:3, 0x12:3, 0x13:3,
    0x14:1, 0x15:2, 0x16:2,
    0x17:3, 0x18:2, 0x19:3,           # varargs opcodes
    0x1A:1, 0x1B:3, 0x1C:3, 0x1D:3, 0x1E:2, 0x1F:2, 0x20:3, 0x21:3, 0x22:4, 0x23:4,
}
VARARG_OPS = {0x17, 0x18, 0x19}


class R:
    def __init__(self, b):
        self.b = b
        self.p = 0

    def u8(self):
        v = self.b[self.p]; self.p += 1; return v

    def u16(self):
        v = struct.unpack_from('>H', self.b, self.p)[0]; self.p += 2; return v

    def i32(self):
        v = struct.unpack_from('>i', self.b, self.p)[0]; self.p += 4; return v

    def u32(self):
        v = struct.unpack_from('>I', self.b, self.p)[0]; self.p += 4; return v

    def u64(self):
        v = struct.unpack_from('>Q', self.b, self.p)[0]; self.p += 8; return v

    def f32(self):
        v = struct.unpack_from('>f', self.b, self.p)[0]; self.p += 4; return v

    def wstr(self):
        n = self.u16()
        s = self.b[self.p:self.p + n].decode('utf-8', 'replace'); self.p += n
        return s


def read_vardata(r):
    t = r.u8()
    if t == 0:   return None
    if t == 1:   return r.u16()
    if t == 2:   return r.u16()
    if t == 3:   return r.i32()
    if t == 4:   return r.f32()
    if t == 5:   return r.u8()
    raise ValueError('bad VariableData type %d at %d' % (t, r.p))


def skip_instructions(r, n):
    for _ in range(n):
        op = r.u8()
        if op not in OP_ARGS:
            raise ValueError('bad opcode 0x%02x at %d' % (op, r.p))
        fixed = OP_ARGS[op]
        for _ in range(fixed):
            read_vardata(r)
        if op in VARARG_OPS:
            cnt = read_vardata(r)
            cnt = cnt if isinstance(cnt, int) else 0
            for _ in range(cnt):
                read_vardata(r)


def read_function(r, strings, name_idx, cls, state):
    ret = strings[r.u16()]
    r.u16()                       # docString
    r.u32()                       # userFlags
    flags = r.u8()
    nparams = r.u16()
    params = []
    for _ in range(nparams):
        pn = strings[r.u16()]; pt = strings[r.u16()]
        params.append((pn, pt))
    nlocals = r.u16()
    for _ in range(nlocals):
        r.u16(); r.u16()
    ninstr = r.u16()
    skip_instructions(r, ninstr)
    return {
        'cls': cls, 'state': state, 'name': strings[name_idx] if isinstance(name_idx, int) else name_idx,
        'ret': ret, 'params': params,
        'static': bool(flags & 0x01), 'native': bool(flags & 0x02),
        'flags': flags,
    }


def parse(path):
    with open(path, 'rb') as f:
        b = f.read()
    r = R(b)
    magic = r.u32()
    if magic != 0xFA57C0DE:
        raise ValueError('not a pex: %s' % path)
    major = r.u8(); minor = r.u8(); game = r.u16()
    r.u64()                       # compilation time
    src = r.wstr(); r.wstr(); r.wstr()
    nstr = r.u16()
    strings = [r.wstr() for _ in range(nstr)]
    has_dbg = r.u8()
    if has_dbg:
        r.u64()
        nfn = r.u16()
        for _ in range(nfn):
            r.u16(); r.u16(); r.u16(); r.u8()
            ni = r.u16()
            r.p += ni * 2
        if game != 1 and minor >= 2:
            npg = r.u16()
            for _ in range(npg):
                r.u16(); r.u16(); r.u32(); r.u16()
                nn = r.u16(); r.p += nn * 2
            nss = r.u16()
            for _ in range(nss):
                r.u16(); r.u16()
                nn = r.u16(); r.p += nn * 2
    nuf = r.u16()
    for _ in range(nuf):
        r.u16(); r.u8()
    nobj = r.u16()
    out = []
    objs = []
    for _ in range(nobj):
        oname = strings[r.u16()]
        size = r.u32()
        end = r.p + size - 4
        parent = strings[r.u16()]
        r.u16(); r.u32(); r.u16()           # doc, userflags, autostate
        nvar = r.u16()
        for _ in range(nvar):
            r.u16(); r.u16(); r.u32(); read_vardata(r)
        nprop = r.u16()
        for _ in range(nprop):
            pname = strings[r.u16()]; r.u16(); r.u16(); r.u32()
            pf = r.u8()
            if pf & 4:
                r.u16()
            else:
                if pf & 1: read_function(r, strings, pname, oname, '')
                if pf & 2: read_function(r, strings, pname, oname, '')
        nstate = r.u16()
        for _ in range(nstate):
            sname = strings[r.u16()]
            nf = r.u16()
            for _ in range(nf):
                fni = r.u16()
                out.append(read_function(r, strings, fni, oname, sname))
        objs.append((oname, parent))
        if r.p != end:
            sys.stderr.write('WARN %s object %s: pos %d != end %d\n' % (path, oname, r.p, end))
            r.p = end
    if r.p != len(b):
        sys.stderr.write('WARN %s: trailing %d bytes\n' % (path, len(b) - r.p))
    return {'src': src, 'version': '%d.%d' % (major, minor), 'game': game,
            'objects': objs, 'functions': out}


if __name__ == '__main__':
    res = {}
    for p in sys.argv[1:]:
        try:
            res[os.path.basename(p).lower()] = parse(p)
        except Exception as e:
            sys.stderr.write('FAIL %s: %s\n' % (p, e))
    json.dump(res, sys.stdout, indent=1)
