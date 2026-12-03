#include "FNVSteamVDF.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

// ---- Binary KeyValues (PackageInfo) --------------------------------------------------------

typedef struct {
    const uint8_t *p;
    const uint8_t *end;
    bool err;
} BinReader;

static uint8_t br_u8(BinReader *r) {
    if (r->err || r->p >= r->end) { r->err = true; return 0; }
    return *r->p++;
}

static uint32_t br_u32(BinReader *r) {
    if (r->err || (size_t)(r->end - r->p) < 4) { r->err = true; return 0; }
    uint32_t v = (uint32_t)r->p[0] | ((uint32_t)r->p[1] << 8) |
                 ((uint32_t)r->p[2] << 16) | ((uint32_t)r->p[3] << 24);
    r->p += 4;
    return v;
}

static uint64_t br_u64(BinReader *r) {
    if (r->err || (size_t)(r->end - r->p) < 8) { r->err = true; return 0; }
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v |= ((uint64_t)r->p[i]) << (8 * i);
    r->p += 8;
    return v;
}

static const char *br_cstr(BinReader *r) {
    if (r->err || r->p >= r->end) { r->err = true; return ""; }
    const uint8_t *s = r->p;
    while (r->p < r->end && *r->p != 0) r->p++;
    if (r->p >= r->end) { r->err = true; return ""; }
    r->p++; // consume NUL
    return (const char *)s;
}

static void br_skip_wstr(BinReader *r) {
    while (!r->err && (size_t)(r->end - r->p) >= 2) {
        uint16_t ch = (uint16_t)r->p[0] | ((uint16_t)r->p[1] << 8);
        r->p += 2;
        if (ch == 0) return;
    }
    r->err = true;
}

static void parse_bin_node(BinReader *r, bool in_appids, int depth,
                           uint32_t *out_appids, size_t max_appids, size_t *count) {
    if (depth > 32 || r->err) { r->err = true; return; }
    while (!r->err && r->p < r->end) {
        uint8_t type = br_u8(r);
        if (type == 0x08 || type == 0x0B) return; // end of current map
        const char *key = br_cstr(r);
        if (r->err) return;
        switch (type) {
        case 0x00: { // nested sub-object
            bool child_appids = in_appids || (strcasecmp(key, "appids") == 0);
            parse_bin_node(r, child_appids, depth + 1, out_appids, max_appids, count);
            break;
        }
        case 0x01: { // string
            const char *val = br_cstr(r);
            if (!r->err && in_appids && *val) {
                char *endp = NULL;
                unsigned long app = strtoul(val, &endp, 10);
                if (endp != val && *endp == 0 && app > 0 && app <= UINT32_MAX && *count < max_appids)
                    out_appids[(*count)++] = (uint32_t)app;
            }
            break;
        }
        case 0x02: { // int32
            uint32_t v = br_u32(r);
            if (!r->err && in_appids && v > 0 && *count < max_appids)
                out_appids[(*count)++] = v;
            break;
        }
        case 0x03: // float32
        case 0x04: // pointer
        case 0x06: // color
            (void)br_u32(r);
            break;
        case 0x05: // wide string
            br_skip_wstr(r);
            break;
        case 0x07: // uint64
        case 0x0A: { // int64
            uint64_t v = br_u64(r);
            if (!r->err && in_appids && v > 0 && v <= UINT32_MAX && *count < max_appids)
                out_appids[(*count)++] = (uint32_t)v;
            break;
        }
        default:
            r->err = true;
            return;
        }
    }
}

size_t fnv_vdf_bin_extract_appids(const uint8_t *buf, size_t len, uint32_t *out_appids, size_t max_appids) {
    if (!buf || len <= 4 || !out_appids || max_appids == 0) return 0;
    // PICS PackageInfo buffers carry a 4-byte prefix before the binary KeyValues stream.
    BinReader r = { buf + 4, buf + len, false };
    size_t count = 0;
    parse_bin_node(&r, false, 0, out_appids, max_appids, &count);
    return count;
}

// ---- Text KeyValues (AppInfo) --------------------------------------------------------------

typedef struct {
    const char *p;
    const char *end;
    bool err;
} TextReader;

static void tr_skip_ws(TextReader *r) {
    while (r->p < r->end) {
        char c = *r->p;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            r->p++;
        } else if (c == '/' && r->p + 1 < r->end && r->p[1] == '/') {
            r->p += 2;
            while (r->p < r->end && *r->p != '\n') r->p++;
        } else {
            break;
        }
    }
}

typedef enum {
    TOK_EOF = 0,
    TOK_LBRACE,
    TOK_RBRACE,
    TOK_STR,
} TokKind;

static TokKind tr_next(TextReader *r, char *buf, size_t cap) {
    tr_skip_ws(r);
    if (r->p >= r->end) return TOK_EOF;
    char c = *r->p;
    if (c == '{') { r->p++; return TOK_LBRACE; }
    if (c == '}') { r->p++; return TOK_RBRACE; }
    size_t n = 0;
    if (c == '"') {
        r->p++;
        while (r->p < r->end && *r->p != '"') {
            char ch = *r->p++;
            if (ch == '\\' && r->p < r->end) {
                char esc = *r->p++;
                if (esc == 'n') ch = '\n';
                else if (esc == 't') ch = '\t';
                else ch = esc;
            }
            if (n + 1 < cap) buf[n++] = ch;
        }
        if (r->p < r->end && *r->p == '"') r->p++;
        else r->err = true;
    } else {
        while (r->p < r->end) {
            char ch = *r->p;
            if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '{' || ch == '}' || ch == '"') break;
            if (n + 1 < cap) buf[n++] = ch;
            r->p++;
        }
    }
    if (cap) buf[n] = 0;
    return TOK_STR;
}

static bool parse_u64_strict(const char *s, uint64_t *out) {
    if (!s || !*s) return false;
    char *endp = NULL;
    unsigned long long v = strtoull(s, &endp, 10);
    if (endp == s || *endp != 0) return false;
    *out = (uint64_t)v;
    return true;
}

static void skip_brace_block(TextReader *r, int depth) {
    if (depth > 32) { r->err = true; return; }
    char tok[256];
    int level = 1;
    while (!r->err && level > 0) {
        TokKind k = tr_next(r, tok, sizeof(tok));
        if (k == TOK_EOF) { r->err = true; return; }
        if (k == TOK_LBRACE) level++;
        else if (k == TOK_RBRACE) level--;
    }
}

static void parse_manifest_public(TextReader *r, FNVSteamDepotInfo *d) {
    char key[128], val[256];
    while (!r->err) {
        TokKind k = tr_next(r, key, sizeof(key));
        if (k == TOK_RBRACE || k == TOK_EOF) return;
        if (k != TOK_STR) { r->err = true; return; }
        TokKind vk = tr_next(r, val, sizeof(val));
        if (vk == TOK_LBRACE) { skip_brace_block(r, 1); continue; }
        if (vk != TOK_STR) { r->err = true; return; }
        uint64_t n = 0;
        if (strcasecmp(key, "gid") == 0 && parse_u64_strict(val, &n)) d->manifest_id = n;
        else if (strcasecmp(key, "size") == 0 && parse_u64_strict(val, &n)) d->size_bytes = n;
        else if (strcasecmp(key, "download") == 0 && parse_u64_strict(val, &n)) d->download_bytes = n;
    }
}

static void parse_depot_manifests(TextReader *r, FNVSteamDepotInfo *d) {
    char key[128], val[256];
    while (!r->err) {
        TokKind k = tr_next(r, key, sizeof(key));
        if (k == TOK_RBRACE || k == TOK_EOF) return;
        if (k != TOK_STR) { r->err = true; return; }
        TokKind vk = tr_next(r, val, sizeof(val));
        if (vk == TOK_LBRACE) {
            if (strcasecmp(key, "public") == 0) parse_manifest_public(r, d);
            else skip_brace_block(r, 1);
        } else if (vk == TOK_STR) {
            uint64_t n = 0;
            if (strcasecmp(key, "public") == 0 && parse_u64_strict(val, &n)) d->manifest_id = n;
        }
    }
}

static void parse_depot_config(TextReader *r, FNVSteamDepotInfo *d) {
    char key[128], val[256];
    while (!r->err) {
        TokKind k = tr_next(r, key, sizeof(key));
        if (k == TOK_RBRACE || k == TOK_EOF) return;
        if (k != TOK_STR) { r->err = true; return; }
        TokKind vk = tr_next(r, val, sizeof(val));
        if (vk == TOK_LBRACE) { skip_brace_block(r, 1); continue; }
        if (vk != TOK_STR) { r->err = true; return; }
        if (strcasecmp(key, "oslist") == 0) snprintf(d->oslist, sizeof(d->oslist), "%s", val);
        else if (strcasecmp(key, "language") == 0) snprintf(d->language, sizeof(d->language), "%s", val);
        else if (strcasecmp(key, "dlcappid") == 0) {
            uint64_t n = 0;
            if (parse_u64_strict(val, &n) && n <= UINT32_MAX) d->dlc_app_id = (uint32_t)n;
        }
    }
}

static void parse_single_depot(TextReader *r, uint32_t depot_id, FNVSteamDepotInfo *out) {
    memset(out, 0, sizeof(*out));
    out->depot_id = depot_id;
    char key[128], val[256];
    while (!r->err) {
        TokKind k = tr_next(r, key, sizeof(key));
        if (k == TOK_RBRACE || k == TOK_EOF) return;
        if (k != TOK_STR) { r->err = true; return; }
        TokKind vk = tr_next(r, val, sizeof(val));
        if (vk == TOK_LBRACE) {
            if (strcasecmp(key, "manifests") == 0) parse_depot_manifests(r, out);
            else if (strcasecmp(key, "config") == 0) parse_depot_config(r, out);
            else skip_brace_block(r, 1);
        } else if (vk == TOK_STR) {
            uint64_t n = 0;
            if (strcasecmp(key, "dlcappid") == 0 && parse_u64_strict(val, &n) && n <= UINT32_MAX)
                out->dlc_app_id = (uint32_t)n;
            else if (strcasecmp(key, "depotfromapp") == 0 && parse_u64_strict(val, &n) && n <= UINT32_MAX)
                out->depot_from_app = (uint32_t)n;
            else if (strcasecmp(key, "sharedinstall") == 0 && parse_u64_strict(val, &n))
                out->shared_install = (n != 0);
        }
    }
}

static void parse_depots_map(TextReader *r, FNVSteamDepotInfo *out_depots, size_t max_depots, size_t *count) {
    char key[128], val[256];
    while (!r->err) {
        TokKind k = tr_next(r, key, sizeof(key));
        if (k == TOK_RBRACE || k == TOK_EOF) return;
        if (k != TOK_STR) { r->err = true; return; }
        TokKind vk = tr_next(r, val, sizeof(val));
        if (vk == TOK_LBRACE) {
            uint64_t did = 0;
            if (parse_u64_strict(key, &did) && did > 0 && did <= UINT32_MAX) {
                FNVSteamDepotInfo info;
                parse_single_depot(r, (uint32_t)did, &info);
                if (*count < max_depots) out_depots[(*count)++] = info;
            } else {
                skip_brace_block(r, 1);
            }
        }
    }
}

static void scan_for_depots(TextReader *r, int depth, FNVSteamDepotInfo *out_depots, size_t max_depots, size_t *count) {
    if (depth > 8 || r->err) return;
    char key[128], val[256];
    while (!r->err) {
        TokKind k = tr_next(r, key, sizeof(key));
        if (k == TOK_EOF || k == TOK_RBRACE) return;
        if (k != TOK_STR) { r->err = true; return; }
        TokKind vk = tr_next(r, val, sizeof(val));
        if (vk == TOK_LBRACE) {
            if (strcasecmp(key, "depots") == 0) {
                parse_depots_map(r, out_depots, max_depots, count);
            } else if (depth == 0) {
                scan_for_depots(r, depth + 1, out_depots, max_depots, count);
            } else {
                skip_brace_block(r, 1);
            }
        }
    }
}

size_t fnv_vdf_text_parse_depots(const char *text, size_t len, FNVSteamDepotInfo *out_depots, size_t max_depots) {
    if (!text || len == 0 || !out_depots || max_depots == 0) return 0;
    TextReader r = { text, text + len, false };
    size_t count = 0;
    scan_for_depots(&r, 0, out_depots, max_depots, &count);
    return count;
}
