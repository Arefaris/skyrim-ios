#include "skse_plugins.h"
#include "skse_papyrus.h"
#include "skse_papyrus_internal.h"
#include "mod_vfs.h"
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

typedef struct {
    char *key;
    char *val;
} FissEntry;

typedef struct {
    int active;
    char filename[512];
    char modname[256];
    char err[256];
    FissEntry *entries;
    size_t count;
    size_t cap;
} FissTable;

static pthread_mutex_t g_fiss_lock = PTHREAD_MUTEX_INITIALIZER;
static FissTable g_fiss_save;
static FissTable g_fiss_load;

static char *fiss_strdup(const char *s) {
    if (!s) s = "";
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1u);
    if (p) memcpy(p, s, n + 1u);
    return p;
}

static void fiss_table_clear(FissTable *t) {
    for (size_t i = 0; i < t->count; i++) {
        free(t->entries[i].key);
        free(t->entries[i].val);
    }
    free(t->entries);
    memset(t, 0, sizeof(*t));
}

static void fiss_table_set(FissTable *t, const char *key, const char *val) {
    if (!key || !key[0]) return;
    if (!val) val = "";
    for (size_t i = 0; i < t->count; i++) {
        if (strcasecmp(t->entries[i].key, key) == 0) {
            char *nv = fiss_strdup(val);
            if (!nv) return;
            free(t->entries[i].val);
            t->entries[i].val = nv;
            return;
        }
    }
    if (t->count == t->cap) {
        size_t ncap = t->cap ? t->cap * 2u : 16u;
        FissEntry *ne = (FissEntry *)realloc(t->entries, ncap * sizeof(FissEntry));
        if (!ne) return;
        t->entries = ne;
        t->cap = ncap;
    }
    char *nk = fiss_strdup(key);
    char *nv = fiss_strdup(val);
    if (!nk || !nv) {
        free(nk);
        free(nv);
        return;
    }
    t->entries[t->count].key = nk;
    t->entries[t->count].val = nv;
    t->count++;
}

static const char *fiss_table_get(const FissTable *t, const char *key) {
    if (!key || !key[0]) return NULL;
    for (size_t i = 0; i < t->count; i++) {
        if (strcasecmp(t->entries[i].key, key) == 0) {
            return t->entries[i].val;
        }
    }
    return NULL;
}

static const char *fiss_game_root(void) {
    const char *root = getenv("SKYRIM_ROOT");
    if (!root || !root[0]) root = getenv("FNV_ROOT");
    if (!root || !root[0]) root = ".";
    return root;
}

static int fiss_mkdir_p(const char *path) {
    if (!path || !path[0]) return -1;
    char tmp[PATH_MAX];
    size_t len = strlen(path);
    if (len >= sizeof(tmp)) return -1;
    memcpy(tmp, path, len + 1u);
    for (size_t i = 1; i < len; i++) {
        if (tmp[i] == '/') {
            tmp[i] = '\0';
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
            tmp[i] = '/';
        }
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
    return 0;
}

static int fiss_mkdir_parent(const char *file_path) {
    char tmp[PATH_MAX];
    size_t len = strlen(file_path);
    if (len >= sizeof(tmp)) return -1;
    memcpy(tmp, file_path, len + 1u);
    char *slash = strrchr(tmp, '/');
    if (!slash) return 0;
    *slash = '\0';
    return fiss_mkdir_p(tmp);
}

static int fiss_sanitize_relpath(const char *raw, char *out, size_t cap) {
    if (!raw || !out || cap == 0) return -1;
    char norm[512];
    size_t len = strlen(raw);
    if (len == 0 || len >= sizeof(norm)) return -1;
    for (size_t i = 0; i <= len; i++) {
        norm[i] = (raw[i] == '\\') ? '/' : raw[i];
    }
    const char *p = norm;
    while (*p == '/') p++;
    while (p[0] == '.' && p[1] == '/') {
        p += 2;
        while (*p == '/') p++;
    }
    if (!p[0]) return -1;

    // Reject path traversal ("..") and control characters
    size_t oi = 0;
    const char *seg = p;
    for (const char *q = p; ; q++) {
        if (*q == '/' || *q == '\0') {
            size_t slen = (size_t)(q - seg);
            if ((slen == 2 && seg[0] == '.' && seg[1] == '.') ||
                (slen == 1 && seg[0] == '.')) {
                return -1;
            }
            if (slen > 0) {
                if (oi > 0) {
                    if (oi + 1u >= cap) return -1;
                    out[oi++] = '/';
                }
                if (oi + slen >= cap) return -1;
                memcpy(out + oi, seg, slen);
                oi += slen;
            }
            if (*q == '\0') break;
            seg = q + 1;
        } else if ((unsigned char)*q < 0x20u || *q == ':') {
            return -1;
        }
    }
    if (oi == 0) return -1;
    out[oi] = '\0';
    return 0;
}

static int fiss_build_user_path(const char *rel, char *out, size_t cap) {
    int n = snprintf(out, cap, "%s/UserDocuments/My Games/Skyrim/SKSE/Plugins/FISS/%s",
                     fiss_game_root(), rel);
    return (n > 0 && (size_t)n < cap) ? 0 : -1;
}

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} FissStrBuf;

static int sb_append_n(FissStrBuf *sb, const char *s, size_t n) {
    if (sb->len + n + 1u > sb->cap) {
        size_t ncap = sb->cap ? sb->cap * 2u : 512u;
        while (ncap < sb->len + n + 1u) ncap *= 2u;
        char *nd = (char *)realloc(sb->data, ncap);
        if (!nd) return -1;
        sb->data = nd;
        sb->cap = ncap;
    }
    memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
    return 0;
}

static int sb_append(FissStrBuf *sb, const char *s) {
    return sb_append_n(sb, s ? s : "", s ? strlen(s) : 0u);
}

static int sb_append_xml_escaped(FissStrBuf *sb, const char *s) {
    if (!s) return 0;
    for (const char *p = s; *p; p++) {
        switch (*p) {
        case '&': if (sb_append(sb, "&amp;") != 0) return -1; break;
        case '<': if (sb_append(sb, "&lt;") != 0) return -1; break;
        case '>': if (sb_append(sb, "&gt;") != 0) return -1; break;
        case '"': if (sb_append(sb, "&quot;") != 0) return -1; break;
        case '\'': if (sb_append(sb, "&apos;") != 0) return -1; break;
        default:
            if (sb_append_n(sb, p, 1u) != 0) return -1;
            break;
        }
    }
    return 0;
}

static int fiss_valid_tag_char(char ch, int first) {
    unsigned char u = (unsigned char)ch;
    if (isalpha(u) || u == '_') return 1;
    if (!first && (isdigit(u) || u == '-' || u == '.')) return 1;
    return 0;
}

static int sb_append_tag_name(FissStrBuf *sb, const char *key) {
    if (!key || !key[0]) return sb_append(sb, "_");
    for (size_t i = 0; key[i]; i++) {
        char ch = fiss_valid_tag_char(key[i], i == 0) ? key[i] : '_';
        if (sb_append_n(sb, &ch, 1u) != 0) return -1;
    }
    return 0;
}

static char *fiss_serialize_xml(const FissTable *t) {
    FissStrBuf sb = { NULL, 0, 0 };
    if (sb_append(&sb, "<fiss><Header><Version>1.2</Version><ModName>") != 0 ||
        sb_append_xml_escaped(&sb, t->modname) != 0 ||
        sb_append(&sb, "</ModName></Header><Data>") != 0) {
        free(sb.data);
        return NULL;
    }
    for (size_t i = 0; i < t->count; i++) {
        if (sb_append(&sb, "<") != 0 ||
            sb_append_tag_name(&sb, t->entries[i].key) != 0 ||
            sb_append(&sb, ">") != 0 ||
            sb_append_xml_escaped(&sb, t->entries[i].val) != 0 ||
            sb_append(&sb, "</") != 0 ||
            sb_append_tag_name(&sb, t->entries[i].key) != 0 ||
            sb_append(&sb, ">") != 0) {
            free(sb.data);
            return NULL;
        }
    }
    if (sb_append(&sb, "</Data></fiss>\n") != 0) {
        free(sb.data);
        return NULL;
    }
    return sb.data;
}

static char *fiss_unescape_xml_range(const char *s, size_t n) {
    char *out = (char *)malloc(n + 1u);
    if (!out) return NULL;
    size_t oi = 0;
    for (size_t i = 0; i < n; ) {
        if (s[i] == '&') {
            if (i + 5u <= n && memcmp(s + i, "&amp;", 5u) == 0) { out[oi++] = '&'; i += 5u; continue; }
            if (i + 4u <= n && memcmp(s + i, "&lt;", 4u) == 0) { out[oi++] = '<'; i += 4u; continue; }
            if (i + 4u <= n && memcmp(s + i, "&gt;", 4u) == 0) { out[oi++] = '>'; i += 4u; continue; }
            if (i + 6u <= n && memcmp(s + i, "&quot;", 6u) == 0) { out[oi++] = '"'; i += 6u; continue; }
            if (i + 6u <= n && memcmp(s + i, "&apos;", 6u) == 0) { out[oi++] = '\''; i += 6u; continue; }
            if (i + 4u <= n && s[i + 1u] == '#') {
                size_t j = i + 2u;
                unsigned long cp = 0;
                int base = 10;
                if (j < n && (s[j] == 'x' || s[j] == 'X')) {
                    base = 16;
                    j++;
                }
                size_t digits = 0;
                while (j < n && s[j] != ';') {
                    unsigned char c = (unsigned char)s[j];
                    int d = -1;
                    if (c >= '0' && c <= '9') d = c - '0';
                    else if (base == 16 && c >= 'a' && c <= 'f') d = 10 + (c - 'a');
                    else if (base == 16 && c >= 'A' && c <= 'F') d = 10 + (c - 'A');
                    if (d < 0) break;
                    cp = cp * (unsigned long)base + (unsigned long)d;
                    digits++;
                    j++;
                }
                if (digits > 0 && j < n && s[j] == ';' && cp > 0 && cp < 0x80u) {
                    out[oi++] = (char)cp;
                    i = j + 1u;
                    continue;
                }
            }
        }
        out[oi++] = s[i++];
    }
    out[oi] = '\0';
    return out;
}

static int fiss_parse_xml(FissTable *t, const char *xml) {
    if (!xml) return -1;
    const char *data_open = strstr(xml, "<Data>");
    const char *data_close = data_open ? strstr(data_open, "</Data>") : NULL;
    if (!data_open || !data_close || data_close < data_open + 6u) {
        return -1;
    }

    const char *p = data_open + 6u;
    while (p < data_close) {
        const char *lt = (const char *)memchr(p, '<', (size_t)(data_close - p));
        if (!lt) break;
        const char *gt = (const char *)memchr(lt + 1u, '>', (size_t)(data_close - (lt + 1u)));
        if (!gt) return -1;

        size_t tag_len = (size_t)(gt - (lt + 1u));
        if (tag_len == 0 || lt[1] == '/' || lt[1] == '?' || lt[1] == '!') {
            p = gt + 1u;
            continue;
        }
        int self_closing = (lt[tag_len] == '/');
        if (self_closing) tag_len--;

        char key[256];
        if (tag_len == 0 || tag_len >= sizeof(key)) {
            p = gt + 1u;
            continue;
        }
        // Strip any attributes if present
        size_t name_len = 0;
        while (name_len < tag_len && !isspace((unsigned char)lt[1u + name_len])) {
            key[name_len] = lt[1u + name_len];
            name_len++;
        }
        key[name_len] = '\0';

        if (self_closing) {
            fiss_table_set(t, key, "");
            p = gt + 1u;
            continue;
        }

        char close_tag[264];
        snprintf(close_tag, sizeof(close_tag), "</%s>", key);
        const char *val_start = gt + 1u;
        const char *close_ptr = strstr(val_start, close_tag);
        if (!close_ptr || close_ptr > data_close) return -1;

        char *val = fiss_unescape_xml_range(val_start, (size_t)(close_ptr - val_start));
        fiss_table_set(t, key, val ? val : "");
        free(val);
        p = close_ptr + strlen(close_tag);
    }
    return 0;
}

static char *fiss_read_entire_file(const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    if (fseek(fp, 0, SEEK_END) != 0) { fclose(fp); return NULL; }
    long sz = ftell(fp);
    if (sz < 0 || sz > 16L * 1024L * 1024L) { fclose(fp); return NULL; }
    rewind(fp);
    char *buf = (char *)malloc((size_t)sz + 1u);
    if (!buf) { fclose(fp); return NULL; }
    size_t got = (sz > 0) ? fread(buf, 1u, (size_t)sz, fp) : 0u;
    fclose(fp);
    if (got != (size_t)sz) { free(buf); return NULL; }
    buf[got] = '\0';
    return buf;
}

static int fiss_write_text_atomic(const char *path, const char *text) {
    if (fiss_mkdir_parent(path) != 0) return -1;
    char tmp_path[PATH_MAX];
    int n = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
    if (n <= 0 || (size_t)n >= sizeof(tmp_path)) return -1;

    FILE *fp = fopen(tmp_path, "wb");
    if (!fp) return -1;
    size_t len = strlen(text ? text : "");
    size_t wrote = len ? fwrite(text, 1u, len, fp) : 0u;
    int close_err = fclose(fp);
    if (wrote != len || close_err != 0) {
        remove(tmp_path);
        return -1;
    }
    if (rename(tmp_path, path) != 0) {
        remove(tmp_path);
        return -1;
    }
    return 0;
}

void skse_plugin_fiss_reset(void) {
    pthread_mutex_lock(&g_fiss_lock);
    fiss_table_clear(&g_fiss_save);
    fiss_table_clear(&g_fiss_load);
    pthread_mutex_unlock(&g_fiss_lock);
}

// ---- FISSInterface native methods ----

static void fn_FISS_BeginSave(PapyrusCtx *ctx) {
    const char *raw_file = skse_ctx_str(ctx, 0);
    const char *modname = skse_ctx_str(ctx, 1);

    pthread_mutex_lock(&g_fiss_lock);
    fiss_table_clear(&g_fiss_save);
    g_fiss_save.active = 1;
    if (fiss_sanitize_relpath(raw_file, g_fiss_save.filename, sizeof(g_fiss_save.filename)) != 0) {
        snprintf(g_fiss_save.err, sizeof(g_fiss_save.err), "FISS: invalid filename");
    }
    if (modname && modname[0]) {
        snprintf(g_fiss_save.modname, sizeof(g_fiss_save.modname), "%s", modname);
    }
    pthread_mutex_unlock(&g_fiss_lock);
}

static void fn_FISS_EndSave(PapyrusCtx *ctx) {
    char err_out[256] = "";
    pthread_mutex_lock(&g_fiss_lock);
    if (!g_fiss_save.active) {
        snprintf(err_out, sizeof(err_out), "FISS: beginSave was not called");
    } else if (g_fiss_save.err[0]) {
        snprintf(err_out, sizeof(err_out), "%s", g_fiss_save.err);
    } else {
        char path[PATH_MAX];
        if (fiss_build_user_path(g_fiss_save.filename, path, sizeof(path)) != 0) {
            snprintf(err_out, sizeof(err_out), "FISS: save path too long");
        } else {
            char *xml = fiss_serialize_xml(&g_fiss_save);
            if (!xml) {
                snprintf(err_out, sizeof(err_out), "FISS: XML serialization failed");
            } else {
                if (fiss_write_text_atomic(path, xml) != 0) {
                    snprintf(err_out, sizeof(err_out), "FISS: unable to write file (%s)", strerror(errno));
                }
                free(xml);
            }
        }
    }
    g_fiss_save.active = 0;
    pthread_mutex_unlock(&g_fiss_lock);
    skse_ctx_ret_str(ctx, err_out);
}

static void fn_FISS_SaveBool(PapyrusCtx *ctx) {
    const char *name = skse_ctx_str(ctx, 0);
    int val = skse_ctx_bool(ctx, 1, 0);
    pthread_mutex_lock(&g_fiss_lock);
    if (g_fiss_save.active) fiss_table_set(&g_fiss_save, name, val ? "1" : "0");
    pthread_mutex_unlock(&g_fiss_lock);
}

static void fn_FISS_SaveString(PapyrusCtx *ctx) {
    const char *name = skse_ctx_str(ctx, 0);
    const char *val = skse_ctx_str(ctx, 1);
    pthread_mutex_lock(&g_fiss_lock);
    if (g_fiss_save.active) fiss_table_set(&g_fiss_save, name, val);
    pthread_mutex_unlock(&g_fiss_lock);
}

static void fn_FISS_SaveInt(PapyrusCtx *ctx) {
    const char *name = skse_ctx_str(ctx, 0);
    int32_t val = skse_ctx_int(ctx, 1, 0);
    char buf[32];
    snprintf(buf, sizeof(buf), "%d", val);
    pthread_mutex_lock(&g_fiss_lock);
    if (g_fiss_save.active) fiss_table_set(&g_fiss_save, name, buf);
    pthread_mutex_unlock(&g_fiss_lock);
}

static void fn_FISS_SaveFloat(PapyrusCtx *ctx) {
    const char *name = skse_ctx_str(ctx, 0);
    float val = skse_ctx_float(ctx, 1, 0.0f);
    char buf[64];
    snprintf(buf, sizeof(buf), "%.9g", (double)val);
    pthread_mutex_lock(&g_fiss_lock);
    if (g_fiss_save.active) fiss_table_set(&g_fiss_save, name, buf);
    pthread_mutex_unlock(&g_fiss_lock);
}

static void fn_FISS_BeginLoad(PapyrusCtx *ctx) {
    const char *raw_file = skse_ctx_str(ctx, 0);

    pthread_mutex_lock(&g_fiss_lock);
    fiss_table_clear(&g_fiss_load);
    g_fiss_load.active = 1;
    if (fiss_sanitize_relpath(raw_file, g_fiss_load.filename, sizeof(g_fiss_load.filename)) != 0) {
        snprintf(g_fiss_load.err, sizeof(g_fiss_load.err), "FISS: invalid filename");
        pthread_mutex_unlock(&g_fiss_lock);
        return;
    }

    char path[PATH_MAX];
    char *xml = NULL;
    if (fiss_build_user_path(g_fiss_load.filename, path, sizeof(path)) == 0) {
        xml = fiss_read_entire_file(path);
    }
    if (!xml) {
        char vfs_rel[600];
        char vfs_path[PATH_MAX];
        snprintf(vfs_rel, sizeof(vfs_rel), "SKSE/Plugins/FISS/%s", g_fiss_load.filename);
        if (mod_vfs_resolve(vfs_rel, vfs_path, sizeof(vfs_path), NULL)) {
            xml = fiss_read_entire_file(vfs_path);
        }
    }
    if (!xml) {
        snprintf(g_fiss_load.err, sizeof(g_fiss_load.err), "FISS: file not found");
        pthread_mutex_unlock(&g_fiss_lock);
        return;
    }
    if (fiss_parse_xml(&g_fiss_load, xml) != 0) {
        fiss_table_clear(&g_fiss_load);
        g_fiss_load.active = 1;
        snprintf(g_fiss_load.err, sizeof(g_fiss_load.err), "FISS: invalid XML preset");
    }
    free(xml);
    pthread_mutex_unlock(&g_fiss_lock);
}

static void fn_FISS_EndLoad(PapyrusCtx *ctx) {
    char err_out[256] = "";
    pthread_mutex_lock(&g_fiss_lock);
    if (!g_fiss_load.active) {
        snprintf(err_out, sizeof(err_out), "FISS: beginLoad was not called");
    } else if (g_fiss_load.err[0]) {
        snprintf(err_out, sizeof(err_out), "%s", g_fiss_load.err);
    }
    g_fiss_load.active = 0;
    pthread_mutex_unlock(&g_fiss_lock);
    skse_ctx_ret_str(ctx, err_out);
}

static void fn_FISS_LoadBool(PapyrusCtx *ctx) {
    const char *name = skse_ctx_str(ctx, 0);
    int res = 0;
    pthread_mutex_lock(&g_fiss_lock);
    const char *v = fiss_table_get(&g_fiss_load, name);
    if (v && (strcmp(v, "1") == 0 || strcasecmp(v, "true") == 0)) res = 1;
    pthread_mutex_unlock(&g_fiss_lock);
    skse_ctx_ret_bool(ctx, res);
}

static void fn_FISS_LoadString(PapyrusCtx *ctx) {
    const char *name = skse_ctx_str(ctx, 0);
    char *copy = NULL;
    pthread_mutex_lock(&g_fiss_lock);
    const char *v = fiss_table_get(&g_fiss_load, name);
    copy = fiss_strdup(v ? v : "");
    pthread_mutex_unlock(&g_fiss_lock);
    skse_ctx_ret_str(ctx, copy ? copy : "");
    free(copy);
}

static void fn_FISS_LoadInt(PapyrusCtx *ctx) {
    const char *name = skse_ctx_str(ctx, 0);
    int32_t res = 0;
    pthread_mutex_lock(&g_fiss_lock);
    const char *v = fiss_table_get(&g_fiss_load, name);
    if (v && v[0]) res = (int32_t)strtol(v, NULL, 10);
    pthread_mutex_unlock(&g_fiss_lock);
    skse_ctx_ret_int(ctx, res);
}

static void fn_FISS_LoadFloat(PapyrusCtx *ctx) {
    const char *name = skse_ctx_str(ctx, 0);
    float res = 0.0f;
    pthread_mutex_lock(&g_fiss_lock);
    const char *v = fiss_table_get(&g_fiss_load, name);
    if (v && v[0]) res = strtof(v, NULL);
    pthread_mutex_unlock(&g_fiss_lock);
    skse_ctx_ret_float(ctx, res);
}

static void fn_FISS_XmlToString(PapyrusCtx *ctx) {
    pthread_mutex_lock(&g_fiss_lock);
    const FissTable *src = g_fiss_save.active ? &g_fiss_save :
                           (g_fiss_load.count ? &g_fiss_load : &g_fiss_save);
    char *xml = fiss_serialize_xml(src);
    pthread_mutex_unlock(&g_fiss_lock);
    skse_ctx_ret_str(ctx, xml ? xml : "");
    free(xml);
}

static void fn_FISS_GetVersion(PapyrusCtx *ctx) {
    skse_ctx_ret_str(ctx, "1.21");
}

static void fn_FISS_SaveTextToFile(PapyrusCtx *ctx) {
    const char *raw_file = skse_ctx_str(ctx, 0);
    const char *text = skse_ctx_str(ctx, 1);
    char rel[512];
    char path[PATH_MAX];
    if (fiss_sanitize_relpath(raw_file, rel, sizeof(rel)) != 0 ||
        fiss_build_user_path(rel, path, sizeof(path)) != 0) {
        skse_ctx_ret_str(ctx, "FISS: invalid filename");
        return;
    }
    if (fiss_write_text_atomic(path, text) != 0) {
        skse_ctx_ret_str(ctx, "FISS: unable to write file");
        return;
    }
    skse_ctx_ret_str(ctx, "");
}

static void fn_FISS_LoadTextFromFile(PapyrusCtx *ctx) {
    const char *raw_file = skse_ctx_str(ctx, 0);
    char rel[512];
    char path[PATH_MAX];
    if (fiss_sanitize_relpath(raw_file, rel, sizeof(rel)) != 0 ||
        fiss_build_user_path(rel, path, sizeof(path)) != 0) {
        skse_ctx_ret_str(ctx, "");
        return;
    }
    char *txt = fiss_read_entire_file(path);
    if (!txt) {
        char vfs_rel[600];
        char vfs_path[PATH_MAX];
        snprintf(vfs_rel, sizeof(vfs_rel), "SKSE/Plugins/FISS/%s", rel);
        if (mod_vfs_resolve(vfs_rel, vfs_path, sizeof(vfs_path), NULL)) {
            txt = fiss_read_entire_file(vfs_path);
        }
    }
    skse_ctx_ret_str(ctx, txt ? txt : "");
    free(txt);
}

void skse_register_plugin_fiss(CPU *c, uint32_t reg) {
    static const uint32_t a_s[1]  = { SKSE_VM_STRING };
    static const uint32_t a_ss[2] = { SKSE_VM_STRING, SKSE_VM_STRING };
    static const uint32_t a_sb[2] = { SKSE_VM_STRING, SKSE_VM_BOOL };
    static const uint32_t a_si[2] = { SKSE_VM_STRING, SKSE_VM_INT };
    static const uint32_t a_sf[2] = { SKSE_VM_STRING, SKSE_VM_FLOAT };

    // Non-static methods on FISSInterface (extends Quest)
    skse_reg_papyrus_fn(c, reg, "FISSInterface", "beginSave",   0, SKSE_VM_NONE,   2, a_ss, fn_FISS_BeginSave);
    skse_reg_papyrus_fn(c, reg, "FISSInterface", "endSave",     0, SKSE_VM_STRING, 0, NULL, fn_FISS_EndSave);
    skse_reg_papyrus_fn(c, reg, "FISSInterface", "saveBool",    0, SKSE_VM_NONE,   2, a_sb, fn_FISS_SaveBool);
    skse_reg_papyrus_fn(c, reg, "FISSInterface", "saveString",  0, SKSE_VM_NONE,   2, a_ss, fn_FISS_SaveString);
    skse_reg_papyrus_fn(c, reg, "FISSInterface", "saveInt",     0, SKSE_VM_NONE,   2, a_si, fn_FISS_SaveInt);
    skse_reg_papyrus_fn(c, reg, "FISSInterface", "saveFloat",   0, SKSE_VM_NONE,   2, a_sf, fn_FISS_SaveFloat);
    skse_reg_papyrus_fn(c, reg, "FISSInterface", "beginLoad",   0, SKSE_VM_NONE,   1, a_s,  fn_FISS_BeginLoad);
    skse_reg_papyrus_fn(c, reg, "FISSInterface", "endLoad",     0, SKSE_VM_STRING, 0, NULL, fn_FISS_EndLoad);
    skse_reg_papyrus_fn(c, reg, "FISSInterface", "loadBool",    0, SKSE_VM_BOOL,   1, a_s,  fn_FISS_LoadBool);
    skse_reg_papyrus_fn(c, reg, "FISSInterface", "loadString",  0, SKSE_VM_STRING, 1, a_s,  fn_FISS_LoadString);
    skse_reg_papyrus_fn(c, reg, "FISSInterface", "loadInt",     0, SKSE_VM_INT,    1, a_s,  fn_FISS_LoadInt);
    skse_reg_papyrus_fn(c, reg, "FISSInterface", "loadFloat",   0, SKSE_VM_FLOAT,  1, a_s,  fn_FISS_LoadFloat);
    skse_reg_papyrus_fn(c, reg, "FISSInterface", "xmlToString", 0, SKSE_VM_STRING, 0, NULL, fn_FISS_XmlToString);
    skse_reg_papyrus_fn(c, reg, "FISSInterface", "getVersion",  0, SKSE_VM_STRING, 0, NULL, fn_FISS_GetVersion);

    // Optional raw text compatibility natives
    skse_reg_papyrus_fn(c, reg, "FISSInterface", "fiss_saveTextToFile",  1, SKSE_VM_STRING, 2, a_ss, fn_FISS_SaveTextToFile);
    skse_reg_papyrus_fn(c, reg, "FISSInterface", "fiss_loadTextFromFile",1, SKSE_VM_STRING, 1, a_s,  fn_FISS_LoadTextFromFile);
}
