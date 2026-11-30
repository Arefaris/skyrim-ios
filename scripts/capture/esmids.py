#!/usr/bin/env python3
"""List the form IDs of a record type out of the player's own Skyrim.esm.

    python3 scripts/capture/esmids.py SPEL                  # every spell, editor ID and form ID
    python3 scripts/capture/esmids.py SPEL Flames Fireball   # just these, by editor ID
    python3 scripts/capture/esmids.py --esm path/to/Skyrim.esm SHOU

Why this exists rather than a remembered table: a scenario built on a form ID that is wrong, or
right for a different edition, does not fail -- the console prints nothing a script can see and
the run looks like a scenario in which that spell simply had no effect. Reading the IDs out of
the file that the device is actually running is the only way to be sure, and it is cheap.

The format is Bethesda's: a 24-byte record header, then subrecords of 4-byte type and 2-byte
length. Records whose flags carry 0x00040000 are zlib-compressed, with the decompressed size in
the first four bytes of the data -- which is the same compression, through the same zlib, that
the archives use and that the frame reports keep pointing at.
"""
import os
import struct
import sys
import zlib

DEFAULT = os.path.expanduser(
    "~/Applications/Skyrim.app/Contents/Resources/GameData/Data/Skyrim.esm")

COMPRESSED = 0x00040000


def records(blob, want):
    """Walk the file, yielding (formid, editor_id) for every record of type `want`."""
    at, end = 0, len(blob)
    while at + 24 <= end:
        kind = blob[at:at + 4]
        size, flags, formid = struct.unpack_from("<III", blob, at + 4)
        if kind == b"GRUP":
            # A group's size counts its own header, and its contents follow it directly, so
            # stepping 24 bytes in walks into the group rather than over it.
            at += 24
            continue
        body_at = at + 24
        at = body_at + size
        if kind != want:
            continue
        data = blob[body_at:body_at + size]
        if flags & COMPRESSED:
            try:
                data = zlib.decompress(data[4:])
            except zlib.error:
                continue
        edid = subrecord(data, b"EDID")
        if edid is not None:
            yield formid, edid.rstrip(b"\0").decode("cp1252", "replace")


def subrecord(data, want):
    at, end = 0, len(data)
    big = None
    while at + 6 <= end:
        kind = data[at:at + 4]
        (size,) = struct.unpack_from("<H", data, at + 4)
        if kind == b"XXXX":
            (big,) = struct.unpack_from("<I", data, at + 6)
            at += 6 + size
            continue
        if big is not None:
            size, big = big, None
        if kind == want:
            return data[at + 6:at + 6 + size]
        at += 6 + size
    return None


def main(argv):
    esm = DEFAULT
    if argv and argv[0] == "--esm":
        esm, argv = argv[1], argv[2:]
    if not argv:
        print(__doc__)
        return 2
    want = argv[0].encode()[:4].ljust(4, b" ") if len(argv[0]) < 4 else argv[0].encode()[:4]
    names = argv[1:]
    if not os.path.exists(esm):
        print(f"no such file: {esm}", file=sys.stderr)
        return 1
    blob = open(esm, "rb").read()
    found = {}
    for formid, edid in records(blob, want):
        found[edid] = formid
    if names:
        missing = []
        for n in names:
            # Exact first, then a unique case-insensitive match, so a typo is an error rather
            # than a silently different record.
            if n in found:
                print(f"{found[n]:08x}  {n}")
                continue
            hits = [k for k in found if k.lower() == n.lower()]
            if len(hits) == 1:
                print(f"{found[hits[0]]:08x}  {hits[0]}")
            else:
                missing.append(n)
        if missing:
            print("NOT FOUND: " + ", ".join(missing), file=sys.stderr)
            return 1
    else:
        for edid in sorted(found):
            print(f"{found[edid]:08x}  {edid}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
