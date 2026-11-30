#!/usr/bin/env python3
"""Print a console command's real parameter list, read out of TESV.exe's own command table.

    python3 scripts/capture/cmdinfo.py Cast EquipSpell AddShout PlaceAtMe

A console command that does not exist, or that is given the wrong number of arguments, fails
the way everything in this console fails: silently. The game prints a complaint to a window no
script can read, carries on, and the run looks like a scenario in which that step simply had no
effect. The command table is in the executable, so the arity can be checked instead of assumed.

The table is Bethesda's `CommandInfo`, unchanged since Oblivion:

    0x00 const char* longName        0x10 UInt16 needsParent
    0x04 const char* shortName       0x12 UInt16 numParams
    0x08 UInt32      opcode          0x14 ParamInfo* params
    0x0c const char* helpText        0x18 void* execute   ...  0x28 bytes in all

and each `ParamInfo` is `{const char* typeName; UInt32 typeID; UInt32 isOptional;}`.

Finding an entry is done by looking for a pointer to the command's name string and then checking
that what surrounds it is shaped like a table entry -- a readable short name and help text, and
a believable parameter count. The executable contains the same four bytes in other places (they
occur inside instruction encodings), so the shape test is what separates the table from the
noise rather than taking the first match.
"""
import os
import struct
import sys

DEFAULT = os.path.expanduser(
    "~/Applications/Skyrim.app/Contents/Resources/GameData/TESV.exe")


class PE:
    def __init__(self, path):
        self.blob = open(path, "rb").read()
        pe = struct.unpack_from("<I", self.blob, 0x3C)[0]
        nsec = struct.unpack_from("<H", self.blob, pe + 6)[0]
        optsz = struct.unpack_from("<H", self.blob, pe + 20)[0]
        self.base = struct.unpack_from("<I", self.blob, pe + 24 + 28)[0]
        self.secs = []
        for i in range(nsec):
            o = pe + 24 + optsz + 40 * i
            vsz, rva, rsz, roff = struct.unpack_from("<IIII", self.blob, o + 8)
            self.secs.append((rva, vsz, roff, rsz))

    def va2off(self, va):
        for rva, vsz, roff, rsz in self.secs:
            if self.base + rva <= va < self.base + rva + vsz:
                d = va - (self.base + rva)
                return roff + d if d < rsz else None
        return None

    def off2va(self, off):
        for rva, vsz, roff, rsz in self.secs:
            if roff <= off < roff + rsz:
                return self.base + rva + (off - roff)
        return None

    def cstr(self, va, limit=128):
        o = self.va2off(va)
        if o is None:
            return None
        end = self.blob.find(b"\0", o, o + limit)
        if end < 0:
            return None
        s = self.blob[o:end]
        # A name is printable ASCII; anything else means this is not a string pointer.
        if any(c < 0x20 or c > 0x7E for c in s):
            return None
        return s.decode("ascii")


def find_entries(pe, name):
    """Every table entry whose long name is exactly `name`."""
    target = name.encode()
    out = []
    # The name strings sit together in .rdata; find the exact one, then find pointers to it.
    start = 0
    name_vas = []
    while True:
        at = pe.blob.find(b"\0" + target + b"\0", start)
        if at < 0:
            break
        start = at + 1
        va = pe.off2va(at + 1)
        if va:
            name_vas.append(va)
    for va in name_vas:
        needle = struct.pack("<I", va)
        at = 0
        while True:
            at = pe.blob.find(needle, at)
            if at < 0:
                break
            hit, at = at, at + 1
            try:
                short = struct.unpack_from("<I", pe.blob, hit + 4)[0]
                help_ = struct.unpack_from("<I", pe.blob, hit + 0xC)[0]
                nparams = struct.unpack_from("<H", pe.blob, hit + 0x12)[0]
                params = struct.unpack_from("<I", pe.blob, hit + 0x14)[0]
            except struct.error:
                continue
            # Shape test: a short name and a help text that are real strings (either may be
            # empty), and a parameter count a console command could plausibly have.
            if nparams > 8:
                continue
            if pe.cstr(short) is None or pe.cstr(help_) is None:
                continue
            if nparams and pe.va2off(params) is None:
                continue
            out.append((hit, pe.cstr(short), pe.cstr(help_), nparams, params))
    return out


def main(argv):
    exe = DEFAULT
    if argv and argv[0] == "--exe":
        exe, argv = argv[1], argv[2:]
    if not argv:
        print(__doc__)
        return 2
    pe = PE(exe)
    bad = 0
    for name in argv:
        hits = find_entries(pe, name)
        if not hits:
            print(f"{name}: NOT A CONSOLE COMMAND")
            bad = 1
            continue
        for off, short, help_, nparams, params in hits:
            print(f"{name}  (short {short!r}, {nparams} parameter(s))"
                  + (f"\n  help: {help_}" if help_ else ""))
            po = pe.va2off(params)
            for i in range(nparams):
                tn, tid, opt = struct.unpack_from("<III", pe.blob, po + 12 * i)
                print(f"    {i}: {pe.cstr(tn):<24} typeID={tid:#x}"
                      + ("  optional" if opt else ""))
    return bad


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
