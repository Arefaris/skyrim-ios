"""Build a synthetic zlib-compressed Skyrim BSA v104 fixture and run astc_transcode_test.m on real Apple Metal."""
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib


def pack565(r, g, b):
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def make_dds_dxt1_8x8():
    # 8x8 DXT1, 1 mip = 4 blocks * 8 = 32 bytes
    blocks = bytearray()
    for _ in range(4):
        blocks += struct.pack('<HHI', pack565(240, 120, 32), pack565(16, 40, 220), 0xE4E4E4E4)
    hdr = bytearray(128)
    hdr[0:4] = b'DDS '
    struct.pack_into('<IIIIII', hdr, 4, 124, 0x1007, 8, 8, 32, 0)
    struct.pack_into('<I', hdr, 28, 1)  # mipMapCount
    struct.pack_into('<II', hdr, 76, 32, 0x4)  # pf size, DDPF_FOURCC
    hdr[84:88] = b'DXT1'
    struct.pack_into('<I', hdr, 108, 0x1000)
    return bytes(hdr) + bytes(blocks), bytes(blocks)


def make_dds_ati2_4x4():
    # 4x4 ATI2, 1 mip = 16 bytes
    blk = struct.pack('<BB6sBB6s', 220, 40, b'\x01\x23\x45\x67\x89\xAB', 200, 30, b'\xBA\x98\x76\x54\x32\x10')
    hdr = bytearray(128)
    hdr[0:4] = b'DDS '
    struct.pack_into('<IIIIII', hdr, 4, 124, 0x1007, 4, 4, 16, 0)
    struct.pack_into('<I', hdr, 28, 1)
    struct.pack_into('<II', hdr, 76, 32, 0x4)
    hdr[84:88] = b'ATI2'
    struct.pack_into('<I', hdr, 108, 0x1000)
    return bytes(hdr) + blk


def build_bsa_v104(files):
    # files: list of (folder_str, filename_str, payload_bytes)
    flags = 0x1 | 0x2 | 0x4 | 0x100  # folder names, file names, default compressed, embedded filename
    folder_name = files[0][0].encode('ascii') + b'\x00'
    names_blob = b''.join(fn.encode('ascii') + b'\x00' for _, fn, _ in files)

    header_size = 36
    folder_rec_size = 16
    file_rec_block_size = 1 + len(folder_name) + len(files) * 16
    names_offset = header_size + folder_rec_size + file_rec_block_size
    data_offset = names_offset + len(names_blob)

    out = bytearray(data_offset)
    struct.pack_into('<4sIIIIIIII', out, 0, b'BSA\0', 104, 36, flags, 1, len(files),
                     1 + len(folder_name), len(names_blob), 0x7)
    struct.pack_into('<QII', out, header_size, 0x12345678, len(files), names_offset - len(names_blob))

    pos = header_size + folder_rec_size
    out[pos] = len(folder_name)
    out[pos + 1:pos + 1 + len(folder_name)] = folder_name
    pos += 1 + len(folder_name)

    cur_data_off = data_offset
    for idx, (_, fn, payload) in enumerate(files):
        full_name = (files[0][0] + '\\' + fn).encode('ascii')
        comp = zlib.compress(payload)
        emb = bytes([len(full_name)]) + full_name + struct.pack('<I', len(payload)) + comp
        struct.pack_into('<QII', out, pos + idx * 16, idx + 1, len(emb), cur_data_off)
        out += emb
        cur_data_off += len(emb)

    out[names_offset:names_offset + len(names_blob)] = names_blob
    return bytes(out)


def main():
    root = Path(__file__).resolve().parents[1]
    host = root / 'upstream/recomp/host'
    with tempfile.TemporaryDirectory(prefix='fnv-astc-test-') as temp:
        work = Path(temp)
        sky = work / 'Skyrim'
        data_dir = sky / 'Data'
        data_dir.mkdir(parents=True)

        dxt1_dds, dxt1_raw = make_dds_dxt1_8x8()
        ati2_dds = make_dds_ati2_4x4()
        (sky / 'probe_dxt1.bin').write_bytes(dxt1_raw)
        bsa_bytes = build_bsa_v104([
            ('textures\\test', 'brick.dds', dxt1_dds),
            ('textures\\test', 'brick_n.dds', ati2_dds),
            ('textures\\test', 'readme.txt', b'ignored text'),
        ])
        (data_dir / 'Skyrim - Textures.bsa').write_bytes(bsa_bytes)

        binary = work / 'astc-transcode-test'
        common = ['xcrun', 'clang', '-O1', '-DFNV_PROBE', '-I', str(root / 'macos'),
                  '-I', str(host), '-I', str(root / 'upstream/recomp')]
        sources = [root / 'tests/astc_transcode_test.m', root / 'macos/FNVDisplay.c',
                   *[host / (name + '.c') for name in ['d3d9', 'gheap', 'com', 'sm2msl', 'bc_to_astc', 'astc_cache']]]
        objects = []
        for idx, src in enumerate(sources):
            obj = work / f'{idx}.o'
            lang = ['-fobjc-arc'] if src.suffix == '.m' else []
            subprocess.run([*common, *lang, '-c', str(src), '-o', str(obj)], check=True)
            objects.append(str(obj))
        frameworks = ['Foundation', 'Metal', 'MetalFX', 'QuartzCore', 'CoreGraphics', 'AVFoundation',
                      'CoreVideo', 'CoreMedia', 'ImageIO', 'UniformTypeIdentifiers']
        subprocess.run(['xcrun', 'clang', *objects, '-lz',
                        *[a for f in frameworks for a in ('-framework', f)], '-o', str(binary)], check=True)
        res = subprocess.run([str(binary), str(sky)], cwd=work, timeout=120)
        if res.returncode == 77:
            print('SKIP: host has no Metal device; ASTC GPU test skipped.', flush=True)
        else:
            res.check_returncode()
            print('PASS: all BC1-BC5 ASTC 4x4 GPU, BSA cache, and D3D9 ASTC tests passed.', flush=True)


if __name__ == '__main__':
    main()
