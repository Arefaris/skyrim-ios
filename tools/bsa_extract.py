"""Minimal Skyrim BSA (v104) reader: list or extract archive members.

Used to pull the vanilla compiled Papyrus scripts out of the game archives so
tools/skse_audit.py can tell which natives the game already provides from the ones
SKSE adds:

    python3 tools/bsa_extract.py ls "<Data>/Skyrim - Misc.bsa"
    python3 tools/bsa_extract.py extract <outdir> scripts/ "<Data>"/*.bsa
"""
import struct, sys, os, zlib

class BSA:
    def __init__(self, path):
        self.path = path
        self.f = open(path, 'rb')
        hdr = self.f.read(36)
        magic, ver, foff, self.flags, nfold, nfile, tfoldlen, tfilelen, self.fileflags = \
            struct.unpack('<4sIIIIIIII', hdr)
        if magic != b'BSA\x00':
            raise ValueError('not a bsa')
        self.ver = ver
        self.folders = []
        self.f.seek(foff)
        recs = []
        for _ in range(nfold):
            h, cnt, off = struct.unpack('<QII', self.f.read(16))
            recs.append((cnt, off))
        names = []
        for cnt, off in recs:
            fname = ''
            if self.flags & 0x1:
                n = self.f.read(1)[0]
                fname = self.f.read(n).rstrip(b'\x00').decode('cp1252')
            files = []
            for _ in range(cnt):
                h, size, doff = struct.unpack('<QII', self.f.read(16))
                files.append([size, doff, None])
            names.append((fname, files))
        if self.flags & 0x2:
            blob = self.f.read(tfilelen)
            parts = blob.split(b'\x00')
            i = 0
            for fname, files in names:
                for fe in files:
                    fe[2] = parts[i].decode('cp1252'); i += 1
        self.folders = names

    def list(self):
        for fname, files in self.folders:
            for size, doff, n in files:
                yield (fname + '\\' + (n or ''), size, doff)

    def read(self, size, doff):
        self.f.seek(doff)
        compressed = bool(self.flags & 0x4)
        if size & 0x40000000:
            compressed = not compressed
            size &= 0x3FFFFFFF
        start = doff
        if self.flags & 0x100:   # embedded file names
            n = self.f.read(1)[0]
            self.f.read(n)
            size -= (n + 1)
        if compressed:
            orig = struct.unpack('<I', self.f.read(4))[0]
            data = self.f.read(size - 4)
            return zlib.decompress(data)
        return self.f.read(size)


if __name__ == '__main__':
    mode = sys.argv[1]
    if mode == 'ls':
        for p in sys.argv[2:]:
            try:
                b = BSA(p)
            except Exception as e:
                sys.stderr.write('skip %s: %s\n' % (p, e)); continue
            for name, size, off in b.list():
                print('%s\t%s' % (os.path.basename(p), name))
    elif mode == 'extract':
        outdir = sys.argv[2]
        pat = sys.argv[3].lower()
        os.makedirs(outdir, exist_ok=True)
        for p in sys.argv[4:]:
            try:
                b = BSA(p)
            except Exception as e:
                sys.stderr.write('skip %s: %s\n' % (p, e)); continue
            tag = os.path.splitext(os.path.basename(p))[0].replace(' ', '_')
            for name, size, off in b.list():
                if pat not in name.replace('\\', '/').lower():
                    continue
                base = name.replace('\\', '/').split('/')[-1]
                d = os.path.join(outdir, tag)
                os.makedirs(d, exist_ok=True)
                try:
                    data = b.read(size, off)
                except Exception as e:
                    sys.stderr.write('fail %s %s: %s\n' % (p, name, e)); continue
                with open(os.path.join(d, base), 'wb') as g:
                    g.write(data)
            print('done', p)
