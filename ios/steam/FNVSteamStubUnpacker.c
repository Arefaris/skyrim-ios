#include "FNVSteamStubUnpacker.h"
#include <CommonCrypto/CommonCryptor.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_err(char *buf, size_t cap, const char *msg) {
    if (buf && cap > 0) snprintf(buf, cap, "%s", msg ? msg : "Unknown error");
}

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int32_t rds32(const uint8_t *p) {
    return (int32_t)rd32(p);
}

static void wr16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint32_t align_up(uint32_t val, uint32_t align) {
    if (align == 0) return val;
    return ((val + align - 1u) / align) * align;
}

#pragma pack(push, 1)
typedef struct {
    uint8_t Name[8];
    uint32_t VirtualSize;
    uint32_t VirtualAddress;
    uint32_t SizeOfRawData;
    uint32_t PointerToRawData;
    uint32_t PointerToRelocations;
    uint32_t PointerToLinenumbers;
    uint16_t NumberOfRelocations;
    uint16_t NumberOfLinenumbers;
    uint32_t Characteristics;
} PESectionHeader;

typedef struct {
    uint32_t XorKey;
    uint32_t GetModuleHandleA;
    uint32_t GetModuleHandleW;
    uint32_t GetProcAddress;
    uint32_t LoadLibraryA;
    uint32_t LoadLibraryW;
    uint32_t BindSectionVirtualAddress;
    uint32_t BindStartFunctionSize;
    uint32_t PayloadKeyMatch;
    uint32_t PayloadDataVirtualAddress;
    uint32_t PayloadDataSize;
    uint32_t SteamAppID;
    uint32_t Unknown0001;
    uint8_t SteamAppIDString[8];
    uint32_t SteamDRMPDllVirtualAddress;
    uint32_t SteamDRMPDllSize;
    uint32_t XTeaKeys;
} SteamStubVar21Header;

typedef struct {
    uint32_t XorKey;
    uint32_t GetModuleHandleA;
    uint32_t GetModuleHandleW;
    uint32_t GetProcAddress;
    uint32_t LoadLibraryA;
    uint32_t BindSectionVirtualAddress;
    uint32_t BindStartFunctionSize;
    uint32_t PayloadKeyMatch;
    uint32_t PayloadDataVirtualAddress;
    uint32_t PayloadDataSize;
    uint32_t SteamAppID;
    uint32_t Unknown0000;
    uint8_t SteamAppIDString[8];
    uint32_t SteamDRMPDllVirtualAddress;
    uint32_t SteamDRMPDllSize;
    uint32_t XTeaKeys;
} SteamStubVar21HeaderD0;
#pragma pack(pop)

static bool read_whole_file(const char *path, uint8_t **out_data, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    long sz = ftell(f);
    if (sz <= 0 || sz > 256 * 1024 * 1024) { fclose(f); return false; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return false; }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(f); return false; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) { free(buf); return false; }
    *out_data = buf;
    *out_len = (size_t)sz;
    return true;
}

static bool parse_pe32(const uint8_t *data, size_t len,
                       uint32_t *out_lfanew, uint16_t *out_num_sections,
                       uint16_t *out_opt_size, uint32_t *out_sec_table_off) {
    if (len < 0x40 + 24 + 96) return false;
    if (rd16(data) != 0x5A4Du) return false; // 'MZ'
    uint32_t lfanew = rd32(data + 0x3Cu);
    if ((size_t)lfanew > len - 24 - 96) return false;
    if (rd32(data + lfanew) != 0x00004550u) return false; // 'PE\0\0'
    uint16_t machine = rd16(data + lfanew + 4);
    if (machine == 0x8664u) return false; // PE32 only
    uint16_t num_sec = rd16(data + lfanew + 6);
    uint16_t opt_sz = rd16(data + lfanew + 20);
    if (num_sec == 0 || num_sec > 64) return false;
    uint32_t sec_off = lfanew + 24u + opt_sz;
    if ((size_t)sec_off + (size_t)num_sec * 40u > len) return false;
    *out_lfanew = lfanew;
    *out_num_sections = num_sec;
    *out_opt_size = opt_sz;
    *out_sec_table_off = sec_off;
    return true;
}

static int find_owner_section(const PESectionHeader *secs, uint16_t count, uint32_t rva) {
    for (uint16_t i = 0; i < count; i++) {
        uint32_t vsize = secs[i].VirtualSize ? secs[i].VirtualSize : secs[i].SizeOfRawData;
        if (rva >= secs[i].VirtualAddress && rva < secs[i].VirtualAddress + vsize)
            return (int)i;
    }
    return -1;
}

static bool rva_to_file_offset(const PESectionHeader *secs, uint16_t count, uint32_t rva, uint32_t *out_off) {
    int idx = find_owner_section(secs, count, rva);
    if (idx < 0) return false;
    *out_off = rva - secs[idx].VirtualAddress + secs[idx].PointerToRawData;
    return true;
}

static bool section_name_eq(const PESectionHeader *s, const char *name) {
    char buf[9];
    memcpy(buf, s->Name, 8);
    buf[8] = 0;
    return strcmp(buf, name) == 0;
}

bool fnv_steamstub_has_bind_section(const char *path) {
    if (!path || !*path) return false;
    uint8_t *data = NULL;
    size_t len = 0;
    if (!read_whole_file(path, &data, &len)) return false;
    uint32_t lfanew = 0, sec_off = 0;
    uint16_t num_sec = 0, opt_sz = 0;
    bool found = false;
    if (parse_pe32(data, len, &lfanew, &num_sec, &opt_sz, &sec_off)) {
        for (uint16_t i = 0; i < num_sec; i++) {
            PESectionHeader sh;
            memcpy(&sh, data + sec_off + (size_t)i * 40u, 40u);
            if (section_name_eq(&sh, ".bind")) { found = true; break; }
        }
    }
    free(data);
    return found;
}

// Wildcard byte search (`-1` in pattern means `??`).
static ptrdiff_t find_pattern(const uint8_t *buf, size_t len, const int *pat, size_t pat_len) {
    if (!buf || len < pat_len || pat_len == 0) return -1;
    for (size_t i = 0; i <= len - pat_len; i++) {
        bool ok = true;
        for (size_t j = 0; j < pat_len; j++) {
            if (pat[j] >= 0 && buf[i + j] != (uint8_t)pat[j]) {
                ok = false;
                break;
            }
        }
        if (ok) return (ptrdiff_t)i;
    }
    return -1;
}

// Decodes SteamStub header/payload XOR chain.
static uint32_t steam_xor(uint8_t *data, uint32_t size, uint32_t key) {
    uint32_t offset = 0;
    if (key == 0 && size >= 4) {
        key = rd32(data);
        offset = 4;
    }
    for (uint32_t i = offset; i + 4 <= size; i += 4) {
        uint32_t raw = rd32(data + i);
        wr32(data + i, raw ^ key);
        key = raw;
    }
    return key;
}

// XTEA 32-round CBC-chained decrypt used for embedded SteamDRMP.dll.
static void steam_drmp_decrypt_pass2(uint32_t res[2], const uint32_t keys[4], uint32_t v1, uint32_t v2) {
    const uint32_t delta = 0x9E3779B9u;
    uint32_t sum = delta * 32u;
    for (int i = 0; i < 32; i++) {
        v2 -= (((v1 << 4) ^ (v1 >> 5)) + v1) ^ (sum + keys[(sum >> 11) & 3u]);
        sum -= delta;
        v1 -= (((v2 << 4) ^ (v2 >> 5)) + v2) ^ (sum + keys[sum & 3u]);
    }
    res[0] = v1;
    res[1] = v2;
}

static void steam_drmp_decrypt_pass1(uint8_t *data, uint32_t size, const uint32_t keys[4]) {
    uint32_t v3 = 0x55555555u;
    uint32_t v4 = 0x55555555u;
    for (uint32_t i = 0; i + 8 <= size; i += 8) {
        uint32_t d0 = rd32(data + i);
        uint32_t d1 = rd32(data + i + 4);
        uint32_t res[2] = {0, 0};
        steam_drmp_decrypt_pass2(res, keys, d0, d1);
        wr32(data + i, res[0] ^ v3);
        wr32(data + i + 4, res[1] ^ v4);
        v3 = d0;
        v4 = d1;
    }
}

// Minimal 32-bit x86 instruction decoder for Step 1 of SteamStub v2.1:
// locates:
//   mov [mem], imm32  (1st -> header VA, 2nd -> xorKey)
//   mov reg, imm32    (-> headerSize / 4)
static bool scan_ep_stub_params(const uint8_t *code, size_t max_len, uint32_t image_base,
                                uint32_t *out_hdr_rva, uint32_t *out_hdr_size, uint32_t *out_xor_key) {
    uint32_t hdr_rva = 0, hdr_size = 0, xor_key = 0;
    size_t pos = 0;
    while (pos < max_len && !(hdr_rva && hdr_size && xor_key)) {
        size_t start = pos;
        bool opsize_16 = false;
        // Consume prefixes
        while (pos < max_len) {
            uint8_t p = code[pos];
            if (p == 0x66) { opsize_16 = true; pos++; }
            else if (p == 0x67 || p == 0xF0 || p == 0xF2 || p == 0xF3 ||
                     p == 0x26 || p == 0x2E || p == 0x36 || p == 0x3E ||
                     p == 0x64 || p == 0x65) { pos++; }
            else break;
        }
        if (pos >= max_len) break;
        uint8_t op = code[pos++];

        if (op == 0xC7) {
            if (pos >= max_len) break;
            uint8_t modrm = code[pos++];
            uint8_t mod = (modrm >> 6) & 3u;
            uint8_t rm = modrm & 7u;
            uint8_t reg = (modrm >> 3) & 7u;
            if (mod != 3 && rm == 4) {
                if (pos >= max_len) break;
                uint8_t sib = code[pos++];
                if (mod == 0 && (sib & 7u) == 5) {
                    if (pos + 4 > max_len) break;
                    pos += 4;
                }
            } else if (mod == 0 && rm == 5) {
                if (pos + 4 > max_len) break;
                pos += 4;
            }
            if (mod == 1) { if (pos + 1 > max_len) break; pos += 1; }
            else if (mod == 2) { if (pos + 4 > max_len) break; pos += 4; }
            size_t imm_sz = opsize_16 ? 2 : 4;
            if (pos + imm_sz > max_len) break;
            if (!opsize_16 && reg == 0) {
                uint32_t imm = rd32(code + pos);
                if (mod != 3) {
                    if (!hdr_rva) hdr_rva = imm - image_base;
                    else if (!xor_key) xor_key = imm;
                } else {
                    hdr_size = imm * 4u;
                }
            }
            pos += imm_sz;
            continue;
        }

        if (op >= 0xB8 && op <= 0xBF) {
            size_t imm_sz = opsize_16 ? 2 : 4;
            if (pos + imm_sz > max_len) break;
            if (!opsize_16) hdr_size = rd32(code + pos) * 4u;
            pos += imm_sz;
            continue;
        }

        // Common prologue/stub instructions before the movs
        if ((op >= 0x50 && op <= 0x5F) || op == 0x90 || op == 0xC3 || op == 0xCC ||
            op == 0xA4 || op == 0xA5 || op == 0xAA || op == 0xAB ||
            op == 0xFC || op == 0xFD) {
            continue;
        }
        if (op == 0x8B || op == 0x89 || op == 0x8D || op == 0x81 || op == 0x83 ||
            op == 0x33 || op == 0x31 || op == 0x2B || op == 0x03 || op == 0x01 ||
            op == 0x85 || op == 0x3B || op == 0x39) {
            if (pos >= max_len) break;
            uint8_t modrm = code[pos++];
            uint8_t mod = (modrm >> 6) & 3u;
            uint8_t rm = modrm & 7u;
            if (mod != 3 && rm == 4) {
                if (pos >= max_len) break;
                uint8_t sib = code[pos++];
                if (mod == 0 && (sib & 7u) == 5) { if (pos + 4 > max_len) break; pos += 4; }
            } else if (mod == 0 && rm == 5) {
                if (pos + 4 > max_len) break;
                pos += 4;
            }
            if (mod == 1) { if (pos + 1 > max_len) break; pos += 1; }
            else if (mod == 2) { if (pos + 4 > max_len) break; pos += 4; }
            if (op == 0x81) {
                size_t imm_sz = opsize_16 ? 2 : 4;
                if (pos + imm_sz > max_len) break;
                pos += imm_sz;
            } else if (op == 0x83) {
                if (pos + 1 > max_len) break;
                pos += 1;
            }
            continue;
        }
        if (op == 0x6A || op == 0xEB) { if (pos + 1 > max_len) break; pos += 1; continue; }
        if (op == 0x68 || op == 0xE8 || op == 0xE9) { if (pos + 4 > max_len) break; pos += 4; continue; }
        (void)start;
        break;
    }
    if (!hdr_rva || !hdr_size || !xor_key) return false;
    *out_hdr_rva = hdr_rva;
    *out_hdr_size = hdr_size;
    *out_xor_key = xor_key;
    return true;
}

bool fnv_steamstub_unpack_file(const char *src_path, const char *dst_path,
                               char *err_buf, size_t err_cap) {
    if (!src_path || !dst_path) {
        set_err(err_buf, err_cap, "Invalid file path");
        return false;
    }

    uint8_t *file_data = NULL;
    size_t file_len = 0;
    if (!read_whole_file(src_path, &file_data, &file_len)) {
        set_err(err_buf, err_cap, "Could not read executable");
        return false;
    }

    bool ok = false;
    uint8_t *hdr_buf = NULL;
    uint8_t *payload = NULL;
    uint8_t *drmp = NULL;
    uint8_t *code_dec = NULL;
    uint8_t *sec_bufs[64];
    size_t sec_lens[64];
    memset(sec_bufs, 0, sizeof(sec_bufs));
    memset(sec_lens, 0, sizeof(sec_lens));

    uint32_t lfanew = 0, sec_table_off = 0;
    uint16_t num_sec = 0, opt_sz = 0;
    if (!parse_pe32(file_data, file_len, &lfanew, &num_sec, &opt_sz, &sec_table_off)) {
        set_err(err_buf, err_cap, "Not a valid 32-bit PE executable");
        goto cleanup;
    }

    uint8_t *opt = file_data + lfanew + 24;
    uint32_t ep_rva = rd32(opt + 16);
    uint32_t image_base = rd32(opt + 28);
    uint32_t sec_align = rd32(opt + 32);
    uint32_t file_align = rd32(opt + 36);

    PESectionHeader secs[64];
    int bind_idx = -1;
    for (uint16_t i = 0; i < num_sec; i++) {
        memcpy(&secs[i], file_data + sec_table_off + (size_t)i * 40u, 40u);
        if (section_name_eq(&secs[i], ".bind")) bind_idx = (int)i;
        uint32_t alloc_sz = align_up(secs[i].SizeOfRawData, file_align);
        sec_lens[i] = alloc_sz;
        if (alloc_sz > 0) {
            sec_bufs[i] = (uint8_t *)calloc(1, alloc_sz);
            if (!sec_bufs[i]) { set_err(err_buf, err_cap, "Out of memory"); goto cleanup; }
            if (secs[i].PointerToRawData + secs[i].SizeOfRawData <= file_len) {
                memcpy(sec_bufs[i], file_data + secs[i].PointerToRawData, secs[i].SizeOfRawData);
            } else {
                set_err(err_buf, err_cap, "Truncated PE section");
                goto cleanup;
            }
        }
    }
    if (bind_idx < 0) {
        set_err(err_buf, err_cap, "Executable does not have a .bind section");
        goto cleanup;
    }

    // Extract overlay data if present past the last section
    uint32_t last_end = secs[num_sec - 1].PointerToRawData + secs[num_sec - 1].SizeOfRawData;
    const uint8_t *overlay = NULL;
    size_t overlay_len = 0;
    if ((size_t)last_end < file_len) {
        overlay = file_data + last_end;
        overlay_len = file_len - last_end;
    }

    // Verify Variant 2.1 signature pattern in .bind
    static const int kBindSig[] = {
        0x53, 0x51, 0x52, 0x56, 0x57, 0x55, 0x8B, 0xEC, 0x81, 0xEC, 0x00, 0x10, 0x00, 0x00, 0xC7
    };
    if (find_pattern(sec_bufs[bind_idx], sec_lens[bind_idx], kBindSig, sizeof(kBindSig) / sizeof(int)) < 0) {
        set_err(err_buf, err_cap, "Unsupported SteamStub variant (expected Variant 2.1)");
        goto cleanup;
    }

    // Step 1: Verify 0xC0DEC0DE before entry point & scan stub params
    uint32_t ep_off = 0;
    if (!rva_to_file_offset(secs, num_sec, ep_rva, &ep_off) || ep_off < 4 || ep_off >= file_len) {
        set_err(err_buf, err_cap, "Invalid entry point offset");
        goto cleanup;
    }
    if (rd32(file_data + ep_off - 4) != 0xC0DEC0DEu) {
        set_err(err_buf, err_cap, "Missing SteamStub 0xC0DEC0DE signature");
        goto cleanup;
    }

    uint32_t hdr_rva = 0, hdr_size = 0, xor_key = 0;
    size_t ep_avail = file_len - ep_off;
    if (ep_avail > 4096) ep_avail = 4096;
    if (!scan_ep_stub_params(file_data + ep_off, ep_avail, image_base, &hdr_rva, &hdr_size, &xor_key)) {
        set_err(err_buf, err_cap, "Could not decode SteamStub entry stub parameters");
        goto cleanup;
    }

    uint32_t hdr_off = 0;
    if (!rva_to_file_offset(secs, num_sec, hdr_rva, &hdr_off) ||
        hdr_size < sizeof(SteamStubVar21HeaderD0) ||
        (size_t)hdr_off + hdr_size > file_len) {
        set_err(err_buf, err_cap, "Invalid SteamStub header location or size");
        goto cleanup;
    }

    hdr_buf = (uint8_t *)malloc(hdr_size);
    if (!hdr_buf) { set_err(err_buf, err_cap, "Out of memory"); goto cleanup; }
    memcpy(hdr_buf, file_data + hdr_off, hdr_size);
    xor_key = steam_xor(hdr_buf, hdr_size, xor_key);

    uint32_t payload_va = 0, payload_sz = 0, drmp_va_off = 0, drmp_sz_off = 0, xtea_off = 0;
    if ((hdr_size / 4u) == 208u) {
        SteamStubVar21HeaderD0 h;
        memcpy(&h, hdr_buf, sizeof(h));
        payload_va = h.PayloadDataVirtualAddress;
        payload_sz = h.PayloadDataSize;
        drmp_va_off = h.SteamDRMPDllVirtualAddress;
        drmp_sz_off = h.SteamDRMPDllSize;
        xtea_off = h.XTeaKeys;
    } else {
        SteamStubVar21Header h;
        memcpy(&h, hdr_buf, sizeof(h));
        payload_va = h.PayloadDataVirtualAddress;
        payload_sz = h.PayloadDataSize;
        drmp_va_off = h.SteamDRMPDllVirtualAddress;
        drmp_sz_off = h.SteamDRMPDllSize;
        xtea_off = h.XTeaKeys;
    }

    // Step 2: Read & XOR-decode PayloadData
    uint32_t payload_off = 0;
    if (payload_va < image_base ||
        !rva_to_file_offset(secs, num_sec, payload_va - image_base, &payload_off) ||
        payload_sz == 0 || payload_sz > 16u * 1024u * 1024u ||
        (size_t)payload_off + payload_sz > file_len) {
        set_err(err_buf, err_cap, "Invalid SteamStub payload location");
        goto cleanup;
    }
    payload = (uint8_t *)malloc(payload_sz);
    if (!payload) { set_err(err_buf, err_cap, "Out of memory"); goto cleanup; }
    memcpy(payload, file_data + payload_off, payload_sz);
    (void)steam_xor(payload, payload_sz, xor_key);

    // Step 3: Read & XTEA-decrypt SteamDRMP.dll
    // In Variant 2.1, StubHeader.SteamDRMPDllVirtualAddress and SteamDRMPDllSize are byte offsets into PayloadData.
    if (payload_sz < 4u ||
        drmp_va_off > payload_sz - 4u ||
        drmp_sz_off > payload_sz - 4u ||
        payload_sz < 16u ||
        xtea_off > payload_sz - 16u) {
        set_err(err_buf, err_cap, "Invalid SteamDRMP.dll payload offsets");
        goto cleanup;
    }
    uint32_t drmp_va = rd32(payload + drmp_va_off);
    uint32_t drmp_sz = rd32(payload + drmp_sz_off);
    uint32_t drmp_off = 0;
    if (drmp_va < image_base ||
        !rva_to_file_offset(secs, num_sec, drmp_va - image_base, &drmp_off) ||
        drmp_sz < 64 || drmp_sz > 16u * 1024u * 1024u ||
        (size_t)drmp_off + drmp_sz > file_len) {
        set_err(err_buf, err_cap, "Invalid SteamDRMP.dll metadata");
        goto cleanup;
    }
    uint32_t xtea_keys[4] = {0, 0, 0, 0};
    for (int k = 0; k < 4; k++) xtea_keys[k] = rd32(payload + xtea_off + (size_t)k * 4u);

    drmp = (uint8_t *)malloc(drmp_sz);
    if (!drmp) { set_err(err_buf, err_cap, "Out of memory"); goto cleanup; }
    memcpy(drmp, file_data + drmp_off, drmp_sz);
    steam_drmp_decrypt_pass1(drmp, drmp_sz, xtea_keys);

    // Step 4: Scan SteamDRMP.dll for the 8 PayloadData field offsets
    static const int kDrmpPat1[] = {
        0x8B, -1, -1, -1, -1, -1, 0x89, -1, -1, -1, -1, -1,
        0x8B, -1, -1, -1, -1, -1, 0x89, -1, -1, -1, -1, -1,
        0x8B, -1, -1, -1, -1, -1, 0x89, -1, -1, -1, -1, -1,
        0x8B, -1, -1, -1, -1, -1, 0x89, -1, -1, -1, -1, -1,
        0x8B, -1, -1, -1, -1, -1, 0x89, -1, -1, -1, -1, -1,
        0x8D, -1, -1, -1, -1, -1, 0x05
    };
    static const int kDrmpPat2[] = {
        0x8B, -1, -1, -1, -1, -1, 0x89, -1, -1, -1, -1, -1,
        0x8B, -1, -1, -1, -1, -1, 0x89, -1, -1, -1, -1, -1,
        0x8B, -1, -1, -1, -1, -1, 0x89, -1, -1, -1, -1, -1,
        0x8B, -1, -1, -1, -1, -1, 0x89, -1, -1, -1, -1, -1,
        0x8B
    };
    static const int kDrmpPatFallback[] = {
        0x8B, -1, -1, -1, -1, -1, 0x89, -1, -1, -1, -1, -1,
        0x8B, -1, -1, -1, -1, -1, 0xA3, -1, -1, -1, -1,
        0x8B, -1, -1, -1, -1, -1, 0xA3, -1, -1, -1, -1,
        0x8B, -1, -1, -1, -1, -1, 0xA3, -1, -1, -1, -1,
        0x8B
    };

    bool fallback = false;
    ptrdiff_t pat_pos = find_pattern(drmp, drmp_sz, kDrmpPat1, sizeof(kDrmpPat1) / sizeof(int));
    if (pat_pos < 0) pat_pos = find_pattern(drmp, drmp_sz, kDrmpPat2, sizeof(kDrmpPat2) / sizeof(int));
    if (pat_pos < 0) {
        pat_pos = find_pattern(drmp, drmp_sz, kDrmpPatFallback, sizeof(kDrmpPatFallback) / sizeof(int));
        fallback = true;
    }
    if (pat_pos < 0 || (size_t)pat_pos + 128 > drmp_sz) {
        set_err(err_buf, err_cap, "Could not locate payload offsets in SteamDRMP.dll");
        goto cleanup;
    }

    const int pos_normal[7]   = { 2, 14, 26, 38, 50, 62, 67 };
    const int pos_fallback[7] = { 2, 14, 25, 36, 47, 61, 72 };
    const int *pos_tbl = fallback ? pos_fallback : pos_normal;
    int32_t drmp_offsets[8];
    for (int i = 0; i < 7; i++) drmp_offsets[i] = rds32(drmp + pat_pos + pos_tbl[i]);
    drmp_offsets[7] = drmp_offsets[6] + 16;

    for (int i = 0; i < 8; i++) {
        if (drmp_offsets[i] < 0 || (uint32_t)drmp_offsets[i] + 4u > payload_sz) {
            set_err(err_buf, err_cap, "Invalid SteamDRMP offset in payload");
            goto cleanup;
        }
    }

    // Step 5: Remove `.bind` section and decrypt code section
    free(sec_bufs[bind_idx]);
    for (uint16_t i = (uint16_t)bind_idx; i + 1 < num_sec; i++) {
        secs[i] = secs[i + 1];
        sec_bufs[i] = sec_bufs[i + 1];
        sec_lens[i] = sec_lens[i + 1];
    }
    num_sec--;
    sec_bufs[num_sec] = NULL;
    sec_lens[num_sec] = 0;

    uint32_t code_va = rd32(payload + drmp_offsets[3]);
    int code_idx = (code_va >= image_base) ? find_owner_section(secs, num_sec, code_va - image_base) : -1;
    if (code_idx < 0 || secs[code_idx].PointerToRawData == 0 || secs[code_idx].SizeOfRawData == 0) {
        set_err(err_buf, err_cap, "Could not locate encrypted code section");
        goto cleanup;
    }

    uint32_t flags = rd32(payload + drmp_offsets[0]);
    if ((flags & 4u) == 0) {
        if ((uint32_t)drmp_offsets[5] + 32u > payload_sz ||
            (uint32_t)drmp_offsets[6] + 16u > payload_sz ||
            (uint32_t)drmp_offsets[7] + 16u > payload_sz) {
            set_err(err_buf, err_cap, "Truncated AES parameters in payload");
            goto cleanup;
        }
        const uint8_t *aes_key = payload + drmp_offsets[5];
        const uint8_t *enc_iv  = payload + drmp_offsets[6];
        const uint8_t *stolen  = payload + drmp_offsets[7];
        uint32_t code_enc_sz   = rd32(payload + drmp_offsets[4]);
        if (code_enc_sz == 0 || code_enc_sz > sec_lens[code_idx]) {
            set_err(err_buf, err_cap, "Invalid encrypted code section size");
            goto cleanup;
        }

        uint8_t real_iv[16];
        size_t iv_out = 0;
        CCCryptorStatus st = CCCrypt(kCCDecrypt, kCCAlgorithmAES, kCCOptionECBMode,
                                     aes_key, kCCKeySizeAES256, NULL,
                                     enc_iv, 16, real_iv, sizeof(real_iv), &iv_out);
        if (st != kCCSuccess || iv_out != 16) {
            set_err(err_buf, err_cap, "AES IV reconstruction failed");
            goto cleanup;
        }

        size_t raw_len = 16u + (size_t)code_enc_sz;
        size_t enc_buf_len = (raw_len + 15u) & ~(size_t)15u;
        uint8_t *enc_buf = (uint8_t *)calloc(1u, enc_buf_len);
        code_dec = (uint8_t *)malloc(enc_buf_len);
        if (!enc_buf || !code_dec) {
            free(enc_buf);
            set_err(err_buf, err_cap, "Out of memory");
            goto cleanup;
        }
        memcpy(enc_buf, stolen, 16u);
        memcpy(enc_buf + 16u, sec_bufs[code_idx], code_enc_sz);

        size_t dec_out = 0;
        st = CCCrypt(kCCDecrypt, kCCAlgorithmAES, 0, // CBC, PaddingMode.None
                     aes_key, kCCKeySizeAES256, real_iv,
                     enc_buf, enc_buf_len, code_dec, enc_buf_len, &dec_out);
        free(enc_buf);
        if (st != kCCSuccess || dec_out < code_enc_sz) {
            set_err(err_buf, err_cap, "Code section AES decryption failed");
            goto cleanup;
        }
        memcpy(sec_bufs[code_idx], code_dec, code_enc_sz);
    }

    // Step 6: Realign sections, update NT headers, and write atomically
    for (uint16_t i = 0; i < num_sec; i++) {
        secs[i].VirtualAddress = align_up(secs[i].VirtualAddress, sec_align);
        secs[i].PointerToRawData = align_up(secs[i].PointerToRawData, file_align);
        secs[i].SizeOfRawData = align_up(secs[i].SizeOfRawData, file_align);
    }

    uint32_t oep_va = rd32(payload + drmp_offsets[2]);
    if (oep_va < image_base) {
        set_err(err_buf, err_cap, "Invalid OEP virtual address in payload");
        goto cleanup;
    }
    uint32_t nt_sz = 4u + 20u + opt_sz;
    uint8_t *nt_buf = (uint8_t *)malloc(nt_sz);
    if (!nt_buf) { set_err(err_buf, err_cap, "Out of memory"); goto cleanup; }
    memcpy(nt_buf, file_data + lfanew, nt_sz);
    wr16(nt_buf + 4 + 2, num_sec); // FileHeader.NumberOfSections
    wr32(nt_buf + 24 + 16, oep_va - image_base); // OptionalHeader.AddressOfEntryPoint
    uint32_t new_size_of_image = align_up(secs[num_sec - 1].VirtualAddress + secs[num_sec - 1].VirtualSize, sec_align);
    wr32(nt_buf + 24 + 56, new_size_of_image); // OptionalHeader.SizeOfImage
    wr32(nt_buf + 24 + 64, 0u); // OptionalHeader.CheckSum

    char tmp_path[4096];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", dst_path);
    FILE *out = fopen(tmp_path, "wb");
    if (!out) {
        free(nt_buf);
        set_err(err_buf, err_cap, "Could not create unpacked executable");
        goto cleanup;
    }

    bool write_ok = true;
    // DOS header + DOS stub up to lfanew (clear Valve VLV\0 DOS stub if present)
    if (lfanew > 0x40u && memcmp(file_data + 0x40u, "VLV\0", 4) == 0) {
        if (fwrite(file_data, 1, 0x40u, out) != 0x40u) {
            write_ok = false;
        } else {
            size_t stub_zeros = (size_t)lfanew - 0x40u;
            uint8_t *zeros = (uint8_t *)calloc(1u, stub_zeros);
            if (!zeros) {
                write_ok = false;
            } else {
                if (fwrite(zeros, 1, stub_zeros, out) != stub_zeros) write_ok = false;
                free(zeros);
            }
        }
    } else if (fwrite(file_data, 1, lfanew, out) != lfanew) {
        write_ok = false;
    }
    if (write_ok && fwrite(nt_buf, 1, nt_sz, out) != nt_sz) write_ok = false;
    free(nt_buf);

    for (uint16_t i = 0; i < num_sec && write_ok; i++) {
        if (fwrite(&secs[i], 1, 40u, out) != 40u) { write_ok = false; break; }
        long cur = ftell(out);
        if (cur < 0) { write_ok = false; break; }
        if (fseek(out, (long)secs[i].PointerToRawData, SEEK_SET) != 0) { write_ok = false; break; }
        if (sec_lens[i] > 0 && fwrite(sec_bufs[i], 1, sec_lens[i], out) != sec_lens[i]) {
            write_ok = false; break;
        }
        if (fseek(out, cur, SEEK_SET) != 0) { write_ok = false; break; }
    }
    if (write_ok && overlay && overlay_len > 0) {
        if (fseek(out, 0, SEEK_END) != 0 || fwrite(overlay, 1, overlay_len, out) != overlay_len)
            write_ok = false;
    }
    if (fclose(out) != 0) write_ok = false;

    if (!write_ok) {
        remove(tmp_path);
        set_err(err_buf, err_cap, "Failed writing unpacked executable");
        goto cleanup;
    }
    if (rename(tmp_path, dst_path) != 0) {
        remove(tmp_path);
        set_err(err_buf, err_cap, "Could not move unpacked executable into place");
        goto cleanup;
    }
    ok = true;

cleanup:
    for (uint16_t i = 0; i < 64; i++) free(sec_bufs[i]);
    free(code_dec);
    free(drmp);
    free(payload);
    free(hdr_buf);
    free(file_data);
    return ok;
}
