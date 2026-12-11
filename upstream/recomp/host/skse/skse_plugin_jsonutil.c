#include "skse_plugins.h"
#include "skse_papyrus.h"
#include "skse_papyrus_internal.h"
#include "skse_cosave.h"
#include "skse_json.h"
#include "mod_vfs.h"
#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

typedef struct {
    char      *rel_name;   // normalized relative path without leading slash, ending in .json
    char      *write_path; // UserDocuments/My Games/Skyrim/SKSE/Plugins/StorageUtilData/<rel_name>
    SKSEJson  *root;
    int        dirty;
    int        is_good;
    char       err[256];
} JUDoc;

static pthread_mutex_t g_ju_lock = PTHREAD_MUTEX_INITIALIZER;
static JUDoc *g_ju_docs;
static size_t g_ju_count;
static size_t g_ju_cap;

static char *ju_strdup(const char *s) {
    if (!s) s = "";
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1u);
    if (p) memcpy(p, s, n + 1u);
    return p;
}

static int ju_normalize_rel(const char *in, char *out, size_t out_sz) {
    char tmp[512];
    if (skse_sanitize_rel_path(in, tmp, sizeof(tmp)) != 0) return -1;
    size_t n = strlen(tmp);
    int has_json = (n >= 5u && strcasecmp(tmp + n - 5u, ".json") == 0);
    if (snprintf(out, out_sz, "%s%s", tmp, has_json ? "" : ".json") >= (int)out_sz) return -1;
    return 0;
}

static void ju_make_write_path(const char *rel_json, char *out, size_t out_sz) {
    char docs[768];
    skse_host_user_docs_dir(docs, sizeof(docs));
    snprintf(out, out_sz, "%s/My Games/Skyrim/SKSE/Plugins/StorageUtilData/%s", docs, rel_json);
}

static int ju_resolve_read_path(const char *rel_json, char *out, size_t out_sz) {
    ju_make_write_path(rel_json, out, out_sz);
    struct stat st;
    if (stat(out, &st) == 0 && S_ISREG(st.st_mode)) return 1;

    char vfs_rel[768];
    snprintf(vfs_rel, sizeof(vfs_rel), "skse/plugins/storageutildata/%s", rel_json);
    if (mod_vfs_is_active() && mod_vfs_resolve(vfs_rel, out, out_sz, NULL)) {
        if (stat(out, &st) == 0 && S_ISREG(st.st_mode)) return 1;
    }

    snprintf(out, out_sz, "%s/Data/SKSE/Plugins/StorageUtilData/%s", skse_host_game_root(), rel_json);
    if (stat(out, &st) == 0 && S_ISREG(st.st_mode)) return 1;
    return 0;
}

static void ju_doc_free_fields(JUDoc *d) {
    free(d->rel_name);
    free(d->write_path);
    skse_json_free(d->root);
}

void skse_plugin_jsonutil_reset(void) {
    pthread_mutex_lock(&g_ju_lock);
    for (size_t i = 0u; i < g_ju_count; i++) ju_doc_free_fields(&g_ju_docs[i]);
    free(g_ju_docs);
    g_ju_docs = NULL;
    g_ju_count = 0u;
    g_ju_cap = 0u;
    pthread_mutex_unlock(&g_ju_lock);
}

static JUDoc *ju_find_doc_locked(const char *rel_json, size_t *out_idx) {
    for (size_t i = 0u; i < g_ju_count; i++) {
        if (strcasecmp(g_ju_docs[i].rel_name, rel_json) == 0) {
            if (out_idx) *out_idx = i;
            return &g_ju_docs[i];
        }
    }
    return NULL;
}

static JUDoc *ju_get_or_load_locked(const char *raw_name, int force_reload) {
    char rel[512];
    if (ju_normalize_rel(raw_name, rel, sizeof(rel)) != 0) return NULL;
    JUDoc *d = ju_find_doc_locked(rel, NULL);
    if (d && !force_reload) return d;

    char write_p[1400], read_p[1400];
    ju_make_write_path(rel, write_p, sizeof(write_p));
    int has_file = ju_resolve_read_path(rel, read_p, sizeof(read_p));

    char err[256] = "";
    SKSEJson *parsed = has_file ? skse_json_load_file(read_p, err, sizeof(err)) : NULL;
    int good = 1;
    if (has_file) {
        if (!parsed) {
            good = 0;
            parsed = skse_json_object();
        } else if (skse_json_type(parsed) != SKSE_JSON_OBJECT) {
            skse_json_free(parsed);
            parsed = skse_json_object();
            snprintf(err, sizeof(err), "root JSON value is not an object");
            good = 0;
        }
    } else {
        parsed = skse_json_object();
    }

    if (!d) {
        if (g_ju_count == g_ju_cap) {
            size_t ncap = g_ju_cap ? g_ju_cap * 2u : 8u;
            JUDoc *nd = (JUDoc *)realloc(g_ju_docs, ncap * sizeof(*nd));
            if (!nd) { skse_json_free(parsed); return NULL; }
            g_ju_docs = nd;
            g_ju_cap = ncap;
        }
        d = &g_ju_docs[g_ju_count++];
        memset(d, 0, sizeof(*d));
        d->rel_name = ju_strdup(rel);
        d->write_path = ju_strdup(write_p);
    } else {
        skse_json_free(d->root);
    }
    d->root = parsed;
    d->dirty = 0;
    d->is_good = good;
    snprintf(d->err, sizeof(d->err), "%s", err);
    return d;
}

static SKSEJson *ju_section_obj(JUDoc *d, const char *sec, int create) {
    if (!d || !d->root || skse_json_type(d->root) != SKSE_JSON_OBJECT) return NULL;
    SKSEJson *s = skse_json_obj_get(d->root, sec, 0);
    if (s && skse_json_type(s) == SKSE_JSON_OBJECT) return s;
    if (!create) return NULL;
    s = skse_json_object();
    if (!s || skse_json_obj_set(d->root, sec, s, 0) != 0) {
        skse_json_free(s);
        return NULL;
    }
    return s;
}

static SKSEJson *ju_section_arr(JUDoc *d, const char *sec, const char *key, int create) {
    SKSEJson *sobj = ju_section_obj(d, sec, create);
    if (!sobj || !key || !key[0]) return NULL;
    SKSEJson *a = skse_json_obj_get(sobj, key, 1);
    if (a && skse_json_type(a) == SKSE_JSON_ARRAY) return a;
    if (!create) return NULL;
    a = skse_json_array();
    if (!a || skse_json_obj_set(sobj, key, a, 1) != 0) {
        skse_json_free(a);
        return NULL;
    }
    return a;
}

// ---- Document Lifecycle -------------------------------------------------------------------------

static void fn_JU_Load(PapyrusCtx *ctx) {
    const char *fn = skse_ctx_str(ctx, 0);
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 1);
    int ok = (d != NULL && d->is_good);
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_bool(ctx, ok);
}

static void fn_JU_Save(PapyrusCtx *ctx) {
    const char *fn = skse_ctx_str(ctx, 0);
    int minify = skse_ctx_bool(ctx, 1, 0);
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    int ok = 0;
    if (d && d->root && d->write_path) {
        if (skse_json_save_file(d->write_path, d->root, !minify) == 0) {
            d->dirty = 0;
            ok = 1;
        }
    }
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_bool(ctx, ok);
}

static void fn_JU_Unload(PapyrusCtx *ctx) {
    const char *fn = skse_ctx_str(ctx, 0);
    int save_chg = skse_ctx_bool(ctx, 1, 1);
    int minify = skse_ctx_bool(ctx, 2, 0);
    char rel[512];
    if (ju_normalize_rel(fn, rel, sizeof(rel)) != 0) { skse_ctx_ret_bool(ctx, 0); return; }
    pthread_mutex_lock(&g_ju_lock);
    size_t idx = 0u;
    JUDoc *d = ju_find_doc_locked(rel, &idx);
    int ok = 0;
    if (d) {
        ok = 1;
        if (save_chg && d->dirty && d->root && d->write_path) {
            ok = (skse_json_save_file(d->write_path, d->root, !minify) == 0);
        }
        ju_doc_free_fields(d);
        g_ju_docs[idx] = g_ju_docs[--g_ju_count];
    }
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_bool(ctx, ok);
}

static void fn_JU_IsPendingSave(PapyrusCtx *ctx) {
    char rel[512];
    if (ju_normalize_rel(skse_ctx_str(ctx, 0), rel, sizeof(rel)) != 0) { skse_ctx_ret_bool(ctx, 0); return; }
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_find_doc_locked(rel, NULL);
    int pending = (d && d->dirty);
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_bool(ctx, pending);
}

static void fn_JU_IsGood(PapyrusCtx *ctx) {
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(skse_ctx_str(ctx, 0), 0);
    int good = (d != NULL && d->is_good);
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_bool(ctx, good);
}

static void fn_JU_GetErrors(PapyrusCtx *ctx) {
    char buf[256] = "";
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(skse_ctx_str(ctx, 0), 0);
    if (d) snprintf(buf, sizeof(buf), "%s", d->err);
    else snprintf(buf, sizeof(buf), "invalid filename");
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_str(ctx, buf);
}

static void fn_JU_JsonExists(PapyrusCtx *ctx) {
    char rel[512], rp[1400];
    int exists = 0;
    if (ju_normalize_rel(skse_ctx_str(ctx, 0), rel, sizeof(rel)) == 0) {
        exists = ju_resolve_read_path(rel, rp, sizeof(rp));
    }
    skse_ctx_ret_bool(ctx, exists);
}

static void fn_JU_JsonInFolder(PapyrusCtx *ctx) {
    const char *folder = skse_ctx_str(ctx, 0);
    char rel[512];
    if (!folder || !folder[0]) {
        rel[0] = '\0';
    } else if (skse_sanitize_rel_path(folder, rel, sizeof(rel)) != 0) {
        skse_ctx_ret_str_arr(ctx, NULL, 0u);
        return;
    }

    char docs[768], dir_path[1400];
    skse_host_user_docs_dir(docs, sizeof(docs));
    if (rel[0]) {
        snprintf(dir_path, sizeof(dir_path), "%s/My Games/Skyrim/SKSE/Plugins/StorageUtilData/%s", docs, rel);
    } else {
        snprintf(dir_path, sizeof(dir_path), "%s/My Games/Skyrim/SKSE/Plugins/StorageUtilData", docs);
    }

    size_t cap = 32u, n = 0u;
    char **out = (char **)malloc(cap * sizeof(char *));
    DIR *dp = out ? opendir(dir_path) : NULL;
    if (dp) {
        struct dirent *de;
        while ((de = readdir(dp)) != NULL) {
            if (de->d_name[0] == '.') continue;
            size_t dl = strlen(de->d_name);
            if (dl < 5u || strcasecmp(de->d_name + dl - 5u, ".json") != 0) continue;
            if (n == cap) {
                cap *= 2u;
                char **np = (char **)realloc(out, cap * sizeof(char *));
                if (!np) break;
                out = np;
            }
            out[n++] = ju_strdup(de->d_name);
        }
        closedir(dp);
    }

    // Also include VFS entries under skse/plugins/storageutildata/<rel>
    if (mod_vfs_is_active()) {
        char vfs_dir[768];
        if (rel[0]) snprintf(vfs_dir, sizeof(vfs_dir), "skse/plugins/storageutildata/%s", rel);
        else snprintf(vfs_dir, sizeof(vfs_dir), "skse/plugins/storageutildata");
        size_t vc = 0u;
        const ModVFSDirEntry *ve = mod_vfs_dir_entries(vfs_dir, &vc);
        for (size_t i = 0u; i < vc && out; i++) {
            size_t dl = strlen(ve[i].name);
            if (dl < 5u || strcasecmp(ve[i].name + dl - 5u, ".json") != 0) continue;
            int dup = 0;
            for (size_t j = 0u; j < n && !dup; j++) dup = (strcasecmp(out[j], ve[i].name) == 0);
            if (dup) continue;
            if (n == cap) {
                cap *= 2u;
                char **np = (char **)realloc(out, cap * sizeof(char *));
                if (!np) break;
                out = np;
            }
            out[n++] = ju_strdup(ve[i].name);
        }
    }

    skse_ctx_ret_str_arr(ctx, (const char *const *)out, (uint32_t)n);
    for (size_t i = 0u; i < n; i++) free(out[i]);
    free(out);
}

static void fn_JU_ClearAll(PapyrusCtx *ctx) {
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(skse_ctx_str(ctx, 0), 0);
    if (d && d->root) {
        skse_json_obj_clear(d->root);
        d->dirty = 1;
    }
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_bool(ctx, d != NULL);
}

static void fn_JU_ResetAll(PapyrusCtx *ctx) {
    (void)ctx;
    skse_plugin_jsonutil_reset();
}

// ---- Flat Scalar Values -------------------------------------------------------------------------

static SKSEJson *ju_encode_form_json(uint32_t form_ptr) {
    SKSEFormRef r = skse_formref_from_ptr(form_ptr);
    char buf[320];
    skse_formref_encode_pu(&r, buf, sizeof(buf));
    return skse_json_str(buf);
}

static uint32_t ju_decode_form_json(CPU *c, const SKSEJson *v) {
    if (!v || skse_json_type(v) != SKSE_JSON_STRING) return 0u;
    SKSEFormRef r;
    if (!skse_formref_decode_pu(skse_json_as_str(v, ""), &r)) return 0u;
    return skse_formref_resolve_ptr(c, &r);
}

static void fn_JU_SetIntValue(PapyrusCtx *ctx) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    int32_t val = skse_ctx_int(ctx, 2, 0);
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *sec = d ? ju_section_obj(d, "int", 1) : NULL;
    if (sec && k[0]) { skse_json_obj_set(sec, k, skse_json_int(val), 1); d->dirty = 1; }
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_int(ctx, val);
}
static void fn_JU_SetFloatValue(PapyrusCtx *ctx) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    float val = skse_ctx_float(ctx, 2, 0.0f);
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *sec = d ? ju_section_obj(d, "float", 1) : NULL;
    if (sec && k[0]) { skse_json_obj_set(sec, k, skse_json_float((double)val), 1); d->dirty = 1; }
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_float(ctx, val);
}
static void fn_JU_SetStringValue(PapyrusCtx *ctx) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1), *v = skse_ctx_str(ctx, 2);
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *sec = d ? ju_section_obj(d, "string", 1) : NULL;
    if (sec && k[0]) { skse_json_obj_set(sec, k, skse_json_str(v), 1); d->dirty = 1; }
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_str(ctx, v);
}
static void fn_JU_SetFormValue(PapyrusCtx *ctx) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    uint32_t f = skse_ctx_form(ctx, 2);
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *sec = d ? ju_section_obj(d, "form", 1) : NULL;
    if (sec && k[0]) { skse_json_obj_set(sec, k, ju_encode_form_json(f), 1); d->dirty = 1; }
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_form(ctx, f);
}

static void fn_JU_GetIntValue(PapyrusCtx *ctx) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    int32_t def = skse_ctx_int(ctx, 2, 0);
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *sec = d ? ju_section_obj(d, "int", 0) : NULL;
    SKSEJson *v = sec ? skse_json_obj_get(sec, k, 1) : NULL;
    int32_t res = v ? (int32_t)skse_json_as_int(v, def) : def;
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_int(ctx, res);
}
static void fn_JU_GetFloatValue(PapyrusCtx *ctx) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    float def = skse_ctx_float(ctx, 2, 0.0f);
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *sec = d ? ju_section_obj(d, "float", 0) : NULL;
    SKSEJson *v = sec ? skse_json_obj_get(sec, k, 1) : NULL;
    float res = v ? (float)skse_json_as_float(v, (double)def) : def;
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_float(ctx, res);
}
static void fn_JU_GetStringValue(PapyrusCtx *ctx) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1), *def = skse_ctx_str(ctx, 2);
    char *copy = NULL;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *sec = d ? ju_section_obj(d, "string", 0) : NULL;
    SKSEJson *v = sec ? skse_json_obj_get(sec, k, 1) : NULL;
    copy = ju_strdup(v ? skse_json_as_str(v, def) : def);
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_str(ctx, copy ? copy : "");
    free(copy);
}
static void fn_JU_GetFormValue(PapyrusCtx *ctx) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    uint32_t def = skse_ctx_form(ctx, 2);
    char buf[320] = "";
    int found = 0;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *sec = d ? ju_section_obj(d, "form", 0) : NULL;
    SKSEJson *v = sec ? skse_json_obj_get(sec, k, 1) : NULL;
    if (v && skse_json_type(v) == SKSE_JSON_STRING) {
        snprintf(buf, sizeof(buf), "%s", skse_json_as_str(v, ""));
        found = 1;
    }
    pthread_mutex_unlock(&g_ju_lock);
    if (found) {
        SKSEFormRef r;
        uint32_t res = skse_formref_decode_pu(buf, &r) ? skse_formref_resolve_ptr(ctx->c, &r) : 0u;
        skse_ctx_ret_form(ctx, res);
    } else {
        skse_ctx_ret_form(ctx, def);
    }
}

static void ju_unset_sec(PapyrusCtx *ctx, const char *sec_name) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    int rm = 0;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *sec = d ? ju_section_obj(d, sec_name, 0) : NULL;
    if (sec && skse_json_obj_remove(sec, k, 1) == 0) { d->dirty = 1; rm = 1; }
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_bool(ctx, rm);
}
static void ju_has_sec(PapyrusCtx *ctx, const char *sec_name) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *sec = d ? ju_section_obj(d, sec_name, 0) : NULL;
    int has = (sec && skse_json_obj_get(sec, k, 1) != NULL);
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_bool(ctx, has);
}

static void fn_JU_UnsetIntValue(PapyrusCtx *c)    { ju_unset_sec(c, "int"); }
static void fn_JU_UnsetFloatValue(PapyrusCtx *c)  { ju_unset_sec(c, "float"); }
static void fn_JU_UnsetStringValue(PapyrusCtx *c) { ju_unset_sec(c, "string"); }
static void fn_JU_UnsetFormValue(PapyrusCtx *c)   { ju_unset_sec(c, "form"); }
static void fn_JU_HasIntValue(PapyrusCtx *c)      { ju_has_sec(c, "int"); }
static void fn_JU_HasFloatValue(PapyrusCtx *c)    { ju_has_sec(c, "float"); }
static void fn_JU_HasStringValue(PapyrusCtx *c)   { ju_has_sec(c, "string"); }
static void fn_JU_HasFormValue(PapyrusCtx *c)     { ju_has_sec(c, "form"); }

static void fn_JU_PluckIntValue(PapyrusCtx *ctx) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    int32_t res = skse_ctx_int(ctx, 2, 0);
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *sec = d ? ju_section_obj(d, "int", 0) : NULL;
    SKSEJson *v = sec ? skse_json_obj_get(sec, k, 1) : NULL;
    if (v) { res = (int32_t)skse_json_as_int(v, res); skse_json_obj_remove(sec, k, 1); d->dirty = 1; }
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_int(ctx, res);
}
static void fn_JU_PluckFloatValue(PapyrusCtx *ctx) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    float res = skse_ctx_float(ctx, 2, 0.0f);
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *sec = d ? ju_section_obj(d, "float", 0) : NULL;
    SKSEJson *v = sec ? skse_json_obj_get(sec, k, 1) : NULL;
    if (v) { res = (float)skse_json_as_float(v, (double)res); skse_json_obj_remove(sec, k, 1); d->dirty = 1; }
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_float(ctx, res);
}
static void fn_JU_PluckStringValue(PapyrusCtx *ctx) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    char *copy = NULL;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *sec = d ? ju_section_obj(d, "string", 0) : NULL;
    SKSEJson *v = sec ? skse_json_obj_get(sec, k, 1) : NULL;
    if (v) { copy = ju_strdup(skse_json_as_str(v, "")); skse_json_obj_remove(sec, k, 1); d->dirty = 1; }
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_str(ctx, copy ? copy : skse_ctx_str(ctx, 2));
    free(copy);
}
static void fn_JU_PluckFormValue(PapyrusCtx *ctx) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    uint32_t def = skse_ctx_form(ctx, 2);
    char buf[320] = "";
    int found = 0;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *sec = d ? ju_section_obj(d, "form", 0) : NULL;
    SKSEJson *v = sec ? skse_json_obj_get(sec, k, 1) : NULL;
    if (v && skse_json_type(v) == SKSE_JSON_STRING) {
        snprintf(buf, sizeof(buf), "%s", skse_json_as_str(v, ""));
        skse_json_obj_remove(sec, k, 1);
        d->dirty = 1;
        found = 1;
    }
    pthread_mutex_unlock(&g_ju_lock);
    if (found) {
        SKSEFormRef r;
        skse_ctx_ret_form(ctx, skse_formref_decode_pu(buf, &r) ? skse_formref_resolve_ptr(ctx->c, &r) : 0u);
    } else {
        skse_ctx_ret_form(ctx, def);
    }
}

static void fn_JU_AdjustIntValue(PapyrusCtx *ctx) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    int32_t amt = skse_ctx_int(ctx, 2, 0);
    int32_t res = amt;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *sec = d ? ju_section_obj(d, "int", 1) : NULL;
    if (sec && k[0]) {
        SKSEJson *v = skse_json_obj_get(sec, k, 1);
        res = (v ? (int32_t)skse_json_as_int(v, 0) : 0) + amt;
        skse_json_obj_set(sec, k, skse_json_int(res), 1);
        d->dirty = 1;
    }
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_int(ctx, res);
}
static void fn_JU_AdjustFloatValue(PapyrusCtx *ctx) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    float amt = skse_ctx_float(ctx, 2, 0.0f);
    float res = amt;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *sec = d ? ju_section_obj(d, "float", 1) : NULL;
    if (sec && k[0]) {
        SKSEJson *v = skse_json_obj_get(sec, k, 1);
        res = (v ? (float)skse_json_as_float(v, 0.0) : 0.0f) + amt;
        skse_json_obj_set(sec, k, skse_json_float((double)res), 1);
        d->dirty = 1;
    }
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_float(ctx, res);
}

// ---- Flat List Operations -----------------------------------------------------------------------

typedef enum { JU_L_INT = 0, JU_L_FLT = 1, JU_L_STR = 2, JU_L_FORM = 3 } JUListType;
static const char *const kJUListSec[4] = { "intList", "floatList", "stringList", "formList" };

static SKSEJson *ju_make_list_json(PapyrusCtx *ctx, JUListType t, int idx) {
    if (t == JU_L_INT)  return skse_json_int(skse_ctx_int(ctx, idx, 0));
    if (t == JU_L_FLT)  return skse_json_float((double)skse_ctx_float(ctx, idx, 0.0f));
    if (t == JU_L_STR)  return skse_json_str(skse_ctx_str(ctx, idx));
    return ju_encode_form_json(skse_ctx_form(ctx, idx));
}

static int ju_elem_eq(PapyrusCtx *ctx, JUListType t, const SKSEJson *a, const SKSEJson *b) {
    (void)ctx;
    if (t == JU_L_INT)  return skse_json_as_int(a, 0) == skse_json_as_int(b, 0);
    if (t == JU_L_FLT)  return fabs(skse_json_as_float(a, 0.0) - skse_json_as_float(b, 0.0)) < 1e-6;
    if (t == JU_L_STR)  return strcasecmp(skse_json_as_str(a, ""), skse_json_as_str(b, "")) == 0;
    SKSEFormRef ra, rb;
    int oka = skse_formref_decode_pu(skse_json_as_str(a, ""), &ra);
    int okb = skse_formref_decode_pu(skse_json_as_str(b, ""), &rb);
    if (!oka && !okb) return 1;
    if (!oka || !okb) return 0;
    return skse_formref_equal(&ra, &rb);
}

static void ju_ret_elem(PapyrusCtx *ctx, JUListType t, const SKSEJson *el, int def_arg_idx) {
    if (!el) {
        if (t == JU_L_INT)      skse_ctx_ret_int(ctx, def_arg_idx >= 0 ? skse_ctx_int(ctx, def_arg_idx, 0) : 0);
        else if (t == JU_L_FLT) skse_ctx_ret_float(ctx, def_arg_idx >= 0 ? skse_ctx_float(ctx, def_arg_idx, 0.0f) : 0.0f);
        else if (t == JU_L_STR) skse_ctx_ret_str(ctx, def_arg_idx >= 0 ? skse_ctx_str(ctx, def_arg_idx) : "");
        else                    skse_ctx_ret_form(ctx, def_arg_idx >= 0 ? skse_ctx_form(ctx, def_arg_idx) : 0u);
        return;
    }
    if (t == JU_L_INT)      skse_ctx_ret_int(ctx, (int32_t)skse_json_as_int(el, 0));
    else if (t == JU_L_FLT) skse_ctx_ret_float(ctx, (float)skse_json_as_float(el, 0.0));
    else if (t == JU_L_STR) skse_ctx_ret_str(ctx, skse_json_as_str(el, ""));
    else                    skse_ctx_ret_form(ctx, ju_decode_form_json(ctx->c, el));
}

static void fn_JU_ListAdd(PapyrusCtx *ctx, JUListType t) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    int allow_dupe = skse_ctx_bool(ctx, 3, 1);
    SKSEJson *val = ju_make_list_json(ctx, t, 2);
    int res = -1;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *arr = d ? ju_section_arr(d, kJUListSec[t], k, 1) : NULL;
    if (arr && val) {
        int dup = 0;
        if (!allow_dupe) {
            for (size_t i = 0u; i < skse_json_arr_len(arr); i++) {
                if (ju_elem_eq(ctx, t, skse_json_arr_get(arr, i), val)) { dup = 1; break; }
            }
        }
        if (!dup) {
            res = (int)skse_json_arr_len(arr);
            skse_json_arr_push(arr, val);
            val = NULL;
            d->dirty = 1;
        }
    }
    pthread_mutex_unlock(&g_ju_lock);
    skse_json_free(val);
    skse_ctx_ret_int(ctx, res);
}

static void fn_JU_ListGet(PapyrusCtx *ctx, JUListType t) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    int32_t idx = skse_ctx_int(ctx, 2, 0);
    SKSEJson *copy = NULL;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *arr = d ? ju_section_arr(d, kJUListSec[t], k, 0) : NULL;
    if (arr && idx >= 0 && (size_t)idx < skse_json_arr_len(arr)) {
        copy = skse_json_clone(skse_json_arr_get(arr, (size_t)idx));
    }
    pthread_mutex_unlock(&g_ju_lock);
    ju_ret_elem(ctx, t, copy, -1);
    skse_json_free(copy);
}

static void fn_JU_ListSet(PapyrusCtx *ctx, JUListType t) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    int32_t idx = skse_ctx_int(ctx, 2, 0);
    SKSEJson *nv = ju_make_list_json(ctx, t, 3);
    SKSEJson *prev = NULL;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *arr = d ? ju_section_arr(d, kJUListSec[t], k, 0) : NULL;
    if (arr && nv && idx >= 0 && (size_t)idx < skse_json_arr_len(arr)) {
        prev = skse_json_clone(skse_json_arr_get(arr, (size_t)idx));
        skse_json_arr_set(arr, (size_t)idx, nv);
        nv = NULL;
        d->dirty = 1;
    }
    pthread_mutex_unlock(&g_ju_lock);
    skse_json_free(nv);
    ju_ret_elem(ctx, t, prev, -1);
    skse_json_free(prev);
}

static void fn_JU_ListPluck(PapyrusCtx *ctx, JUListType t) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    int32_t idx = skse_ctx_int(ctx, 2, 0);
    SKSEJson *prev = NULL;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *arr = d ? ju_section_arr(d, kJUListSec[t], k, 0) : NULL;
    if (arr && idx >= 0 && (size_t)idx < skse_json_arr_len(arr)) {
        prev = skse_json_clone(skse_json_arr_get(arr, (size_t)idx));
        skse_json_arr_remove(arr, (size_t)idx);
        d->dirty = 1;
    }
    pthread_mutex_unlock(&g_ju_lock);
    ju_ret_elem(ctx, t, prev, 3);
    skse_json_free(prev);
}

static void fn_JU_ListShiftPop(PapyrusCtx *ctx, JUListType t, int is_pop) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    SKSEJson *prev = NULL;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *arr = d ? ju_section_arr(d, kJUListSec[t], k, 0) : NULL;
    size_t n = skse_json_arr_len(arr);
    if (arr && n > 0u) {
        size_t pos = is_pop ? (n - 1u) : 0u;
        prev = skse_json_clone(skse_json_arr_get(arr, pos));
        skse_json_arr_remove(arr, pos);
        d->dirty = 1;
    }
    pthread_mutex_unlock(&g_ju_lock);
    ju_ret_elem(ctx, t, prev, -1);
    skse_json_free(prev);
}

static void fn_JU_IntListAdjust(PapyrusCtx *ctx) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    int32_t idx = skse_ctx_int(ctx, 2, 0), amt = skse_ctx_int(ctx, 3, 0);
    int32_t res = 0;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *arr = d ? ju_section_arr(d, "intList", k, 0) : NULL;
    if (arr && idx >= 0 && (size_t)idx < skse_json_arr_len(arr)) {
        res = (int32_t)skse_json_as_int(skse_json_arr_get(arr, (size_t)idx), 0) + amt;
        skse_json_arr_set(arr, (size_t)idx, skse_json_int(res));
        d->dirty = 1;
    }
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_int(ctx, res);
}

static void fn_JU_FloatListAdjust(PapyrusCtx *ctx) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    int32_t idx = skse_ctx_int(ctx, 2, 0);
    float amt = skse_ctx_float(ctx, 3, 0.0f), res = 0.0f;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *arr = d ? ju_section_arr(d, "floatList", k, 0) : NULL;
    if (arr && idx >= 0 && (size_t)idx < skse_json_arr_len(arr)) {
        res = (float)skse_json_as_float(skse_json_arr_get(arr, (size_t)idx), 0.0) + amt;
        skse_json_arr_set(arr, (size_t)idx, skse_json_float((double)res));
        d->dirty = 1;
    }
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_float(ctx, res);
}

static void fn_JU_ListRemove(PapyrusCtx *ctx, JUListType t) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    SKSEJson *val = ju_make_list_json(ctx, t, 2);
    int all = skse_ctx_bool(ctx, 3, 1);
    int32_t rm = 0;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *arr = d ? ju_section_arr(d, kJUListSec[t], k, 0) : NULL;
    if (arr && val) {
        size_t i = 0u;
        while (i < skse_json_arr_len(arr)) {
            if (ju_elem_eq(ctx, t, skse_json_arr_get(arr, i), val)) {
                skse_json_arr_remove(arr, i);
                d->dirty = 1;
                rm++;
                if (!all) break;
            } else i++;
        }
    }
    pthread_mutex_unlock(&g_ju_lock);
    skse_json_free(val);
    skse_ctx_ret_int(ctx, rm);
}

static void fn_JU_ListInsert(PapyrusCtx *ctx, JUListType t) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    int32_t idx = skse_ctx_int(ctx, 2, 0);
    SKSEJson *val = ju_make_list_json(ctx, t, 3);
    int ok = 0;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *arr = d ? ju_section_arr(d, kJUListSec[t], k, 1) : NULL;
    if (arr && val && idx >= 0 && (size_t)idx <= skse_json_arr_len(arr)) {
        if (skse_json_arr_insert(arr, (size_t)idx, val) == 0) {
            val = NULL;
            d->dirty = 1;
            ok = 1;
        }
    }
    pthread_mutex_unlock(&g_ju_lock);
    skse_json_free(val);
    skse_ctx_ret_bool(ctx, ok);
}

static void fn_JU_ListRemoveAt(PapyrusCtx *ctx, JUListType t) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    int32_t idx = skse_ctx_int(ctx, 2, 0);
    int ok = 0;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *arr = d ? ju_section_arr(d, kJUListSec[t], k, 0) : NULL;
    if (arr && idx >= 0 && skse_json_arr_remove(arr, (size_t)idx) == 0) { d->dirty = 1; ok = 1; }
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_bool(ctx, ok);
}

static void fn_JU_ListClear(PapyrusCtx *ctx, JUListType t) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    int32_t old = 0;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *sec = d ? ju_section_obj(d, kJUListSec[t], 0) : NULL;
    SKSEJson *arr = sec ? skse_json_obj_get(sec, k, 1) : NULL;
    if (arr && skse_json_type(arr) == SKSE_JSON_ARRAY) {
        old = (int32_t)skse_json_arr_len(arr);
        skse_json_obj_remove(sec, k, 1);
        d->dirty = 1;
    }
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_int(ctx, old);
}

static void fn_JU_ListCount(PapyrusCtx *ctx, JUListType t) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *arr = d ? ju_section_arr(d, kJUListSec[t], k, 0) : NULL;
    int32_t cnt = arr ? (int32_t)skse_json_arr_len(arr) : 0;
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_int(ctx, cnt);
}

static void fn_JU_ListCountValue(PapyrusCtx *ctx, JUListType t) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    SKSEJson *val = ju_make_list_json(ctx, t, 2);
    int excl = skse_ctx_bool(ctx, 3, 0);
    int32_t cnt = 0;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *arr = d ? ju_section_arr(d, kJUListSec[t], k, 0) : NULL;
    if (arr && val) {
        for (size_t i = 0u; i < skse_json_arr_len(arr); i++) {
            int eq = ju_elem_eq(ctx, t, skse_json_arr_get(arr, i), val);
            if ((excl && !eq) || (!excl && eq)) cnt++;
        }
    }
    pthread_mutex_unlock(&g_ju_lock);
    skse_json_free(val);
    skse_ctx_ret_int(ctx, cnt);
}

static void fn_JU_ListFind(PapyrusCtx *ctx, JUListType t) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    SKSEJson *val = ju_make_list_json(ctx, t, 2);
    int32_t pos = -1;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *arr = d ? ju_section_arr(d, kJUListSec[t], k, 0) : NULL;
    if (arr && val) {
        for (size_t i = 0u; i < skse_json_arr_len(arr); i++) {
            if (ju_elem_eq(ctx, t, skse_json_arr_get(arr, i), val)) { pos = (int32_t)i; break; }
        }
    }
    pthread_mutex_unlock(&g_ju_lock);
    skse_json_free(val);
    skse_ctx_ret_int(ctx, pos);
}

static void fn_JU_ListHas(PapyrusCtx *ctx, JUListType t) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    SKSEJson *val = ju_make_list_json(ctx, t, 2);
    int has = 0;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *arr = d ? ju_section_arr(d, kJUListSec[t], k, 0) : NULL;
    if (arr && val) {
        for (size_t i = 0u; i < skse_json_arr_len(arr); i++) {
            if (ju_elem_eq(ctx, t, skse_json_arr_get(arr, i), val)) { has = 1; break; }
        }
    }
    pthread_mutex_unlock(&g_ju_lock);
    skse_json_free(val);
    skse_ctx_ret_bool(ctx, has);
}

static int ju_cmp_int(const void *a, const void *b) {
    int64_t x = skse_json_as_int(*(const SKSEJson *const *)a, 0);
    int64_t y = skse_json_as_int(*(const SKSEJson *const *)b, 0);
    return (x > y) - (x < y);
}
static int ju_cmp_flt(const void *a, const void *b) {
    double x = skse_json_as_float(*(const SKSEJson *const *)a, 0.0);
    double y = skse_json_as_float(*(const SKSEJson *const *)b, 0.0);
    return (x > y) - (x < y);
}
static int ju_cmp_str(const void *a, const void *b) {
    const char *x = skse_json_as_str(*(const SKSEJson *const *)a, "");
    const char *y = skse_json_as_str(*(const SKSEJson *const *)b, "");
    return strcasecmp(x, y);
}

static void fn_JU_ListSort(PapyrusCtx *ctx, JUListType t) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *arr = d ? ju_section_arr(d, kJUListSec[t], k, 0) : NULL;
    size_t n = skse_json_arr_len(arr);
    if (arr && n > 1u) {
        SKSEJson **items = (SKSEJson **)malloc(n * sizeof(SKSEJson *));
        if (items) {
            for (size_t i = 0u; i < n; i++) items[i] = skse_json_clone(skse_json_arr_get(arr, i));
            int (*cmp)(const void *, const void *) =
                (t == JU_L_INT) ? ju_cmp_int : (t == JU_L_FLT ? ju_cmp_flt : ju_cmp_str);
            qsort(items, n, sizeof(SKSEJson *), cmp);
            skse_json_arr_clear(arr);
            for (size_t i = 0u; i < n; i++) {
                if (items[i]) skse_json_arr_push(arr, items[i]);
            }
            free(items);
            d->dirty = 1;
        }
    }
    pthread_mutex_unlock(&g_ju_lock);
}

static void fn_JU_ListCopyOrSlice(PapyrusCtx *ctx, JUListType t, int is_slice) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    uint32_t arr_len = 0u;
    uint32_t dst_arr = skse_ctx_arr(ctx, 2, &arr_len);
    int32_t start = is_slice ? skse_ctx_int(ctx, 3, 0) : 0;
    if (!dst_arr || arr_len == 0u || start < 0) {
        if (!is_slice) skse_ctx_ret_bool(ctx, 0);
        return;
    }
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *arr = d ? ju_section_arr(d, kJUListSec[t], k, 0) : NULL;
    SKSEJson *snap = arr ? skse_json_clone(arr) : NULL;
    pthread_mutex_unlock(&g_ju_lock);
    if (!snap || (size_t)start >= skse_json_arr_len(snap)) {
        skse_json_free(snap);
        if (!is_slice) skse_ctx_ret_bool(ctx, snap != NULL);
        return;
    }
    size_t avail = skse_json_arr_len(snap) - (size_t)start;
    size_t copy_n = avail < arr_len ? avail : arr_len;
    for (size_t i = 0u; i < copy_n; i++) {
        SKSEJson *el = skse_json_arr_get(snap, (size_t)start + i);
        if (t == JU_L_INT)      skse_arr_set_int(ctx, dst_arr, (uint32_t)i, (int32_t)skse_json_as_int(el, 0));
        else if (t == JU_L_FLT) skse_arr_set_float(ctx, dst_arr, (uint32_t)i, (float)skse_json_as_float(el, 0.0));
        else if (t == JU_L_STR) skse_arr_set_str(ctx, dst_arr, (uint32_t)i, skse_json_as_str(el, ""));
        else                    skse_arr_set_form(ctx, dst_arr, (uint32_t)i, ju_decode_form_json(ctx->c, el));
    }
    skse_json_free(snap);
    if (!is_slice) skse_ctx_ret_bool(ctx, 1);
}

static void fn_JU_ListResize(PapyrusCtx *ctx, JUListType t) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    int32_t to_len = skse_ctx_int(ctx, 2, 0);
    if (to_len < 0) to_len = 0;
    if (to_len > 4096) to_len = 4096;
    SKSEJson *filler = ju_make_list_json(ctx, t, 3);
    int32_t res = 0;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *arr = d ? ju_section_arr(d, kJUListSec[t], k, 1) : NULL;
    if (arr && filler) {
        size_t target = (size_t)to_len;
        while (skse_json_arr_len(arr) > target) skse_json_arr_remove(arr, skse_json_arr_len(arr) - 1u);
        while (skse_json_arr_len(arr) < target) skse_json_arr_push(arr, skse_json_clone(filler));
        d->dirty = 1;
        res = (int32_t)skse_json_arr_len(arr);
    }
    pthread_mutex_unlock(&g_ju_lock);
    skse_json_free(filler);
    skse_ctx_ret_int(ctx, res);
}

static void ret_json_arr_as_papyrus(PapyrusCtx *ctx, JUListType t, const SKSEJson *arr) {
    size_t n = skse_json_arr_len(arr);
    if (n > 4096u) n = 4096u;
    if (t == JU_L_INT) {
        int32_t *v = n ? (int32_t *)malloc(n * sizeof(int32_t)) : NULL;
        for (size_t i = 0u; i < n && v; i++) v[i] = (int32_t)skse_json_as_int(skse_json_arr_get(arr, i), 0);
        skse_ctx_ret_int_arr(ctx, v, (uint32_t)n);
        free(v);
    } else if (t == JU_L_FLT) {
        float *v = n ? (float *)malloc(n * sizeof(float)) : NULL;
        for (size_t i = 0u; i < n && v; i++) v[i] = (float)skse_json_as_float(skse_json_arr_get(arr, i), 0.0);
        skse_ctx_ret_flt_arr(ctx, v, (uint32_t)n);
        free(v);
    } else if (t == JU_L_STR) {
        const char **v = n ? (const char **)malloc(n * sizeof(const char *)) : NULL;
        for (size_t i = 0u; i < n && v; i++) v[i] = skse_json_as_str(skse_json_arr_get(arr, i), "");
        skse_ctx_ret_str_arr(ctx, v, (uint32_t)n);
        free((void *)v);
    } else {
        uint32_t *v = n ? (uint32_t *)malloc(n * sizeof(uint32_t)) : NULL;
        for (size_t i = 0u; i < n && v; i++) v[i] = ju_decode_form_json(ctx->c, skse_json_arr_get(arr, i));
        skse_ctx_ret_form_arr(ctx, 0u, v, (uint32_t)n);
        free(v);
    }
}

static void fn_JU_ListToArray(PapyrusCtx *ctx, JUListType t) {
    const char *fn = skse_ctx_str(ctx, 0), *k = skse_ctx_str(ctx, 1);
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    SKSEJson *arr = d ? ju_section_arr(d, kJUListSec[t], k, 0) : NULL;
    SKSEJson *snap = arr ? skse_json_clone(arr) : NULL;
    pthread_mutex_unlock(&g_ju_lock);
    ret_json_arr_as_papyrus(ctx, t, snap);
    skse_json_free(snap);
}

#define DEFINE_JU_LIST_WRAPPERS(Prefix, T) \
    static void fn_JU_##Prefix##ListAdd(PapyrusCtx *c)        { fn_JU_ListAdd(c, T); } \
    static void fn_JU_##Prefix##ListGet(PapyrusCtx *c)        { fn_JU_ListGet(c, T); } \
    static void fn_JU_##Prefix##ListSet(PapyrusCtx *c)        { fn_JU_ListSet(c, T); } \
    static void fn_JU_##Prefix##ListPluck(PapyrusCtx *c)      { fn_JU_ListPluck(c, T); } \
    static void fn_JU_##Prefix##ListShift(PapyrusCtx *c)      { fn_JU_ListShiftPop(c, T, 0); } \
    static void fn_JU_##Prefix##ListPop(PapyrusCtx *c)        { fn_JU_ListShiftPop(c, T, 1); } \
    static void fn_JU_##Prefix##ListRemove(PapyrusCtx *c)     { fn_JU_ListRemove(c, T); } \
    static void fn_JU_##Prefix##ListInsert(PapyrusCtx *c)     { fn_JU_ListInsert(c, T); } \
    static void fn_JU_##Prefix##ListRemoveAt(PapyrusCtx *c)   { fn_JU_ListRemoveAt(c, T); } \
    static void fn_JU_##Prefix##ListClear(PapyrusCtx *c)      { fn_JU_ListClear(c, T); } \
    static void fn_JU_##Prefix##ListCount(PapyrusCtx *c)      { fn_JU_ListCount(c, T); } \
    static void fn_JU_##Prefix##ListCountValue(PapyrusCtx *c) { fn_JU_ListCountValue(c, T); } \
    static void fn_JU_##Prefix##ListFind(PapyrusCtx *c)       { fn_JU_ListFind(c, T); } \
    static void fn_JU_##Prefix##ListHas(PapyrusCtx *c)        { fn_JU_ListHas(c, T); } \
    static void fn_JU_##Prefix##ListSort(PapyrusCtx *c)       { fn_JU_ListSort(c, T); } \
    static void fn_JU_##Prefix##ListSlice(PapyrusCtx *c)      { fn_JU_ListCopyOrSlice(c, T, 1); } \
    static void fn_JU_##Prefix##ListResize(PapyrusCtx *c)     { fn_JU_ListResize(c, T); } \
    static void fn_JU_##Prefix##ListCopy(PapyrusCtx *c)       { fn_JU_ListCopyOrSlice(c, T, 0); } \
    static void fn_JU_##Prefix##ListToArray(PapyrusCtx *c)    { fn_JU_ListToArray(c, T); }

DEFINE_JU_LIST_WRAPPERS(Int,    JU_L_INT)
DEFINE_JU_LIST_WRAPPERS(Float,  JU_L_FLT)
DEFINE_JU_LIST_WRAPPERS(String, JU_L_STR)
DEFINE_JU_LIST_WRAPPERS(Form,   JU_L_FORM)

// ---- Dot-Path Engine (.a.b[0].c) ----------------------------------------------------------------

typedef struct {
    int   is_idx;
    char  key[128];
    int   idx;
} JUPathSeg;

static int ju_parse_path(const char *path, JUPathSeg *segs, int max_segs) {
    if (!path) return 0;
    const char *p = path;
    while (*p == '.') p++;
    int n = 0;
    while (*p && n < max_segs) {
        if (*p == '[') {
            p++;
            char *endp = NULL;
            long idx = strtol(p, &endp, 10);
            if (!endp || *endp != ']') return -1;
            segs[n].is_idx = 1;
            segs[n].key[0] = '\0';
            segs[n].idx = (int)idx;
            n++;
            p = endp + 1;
            while (*p == '.') p++;
        } else {
            const char *start = p;
            while (*p && *p != '.' && *p != '[') p++;
            size_t len = (size_t)(p - start);
            if (len == 0u || len >= sizeof(segs[n].key)) return -1;
            segs[n].is_idx = 0;
            memcpy(segs[n].key, start, len);
            segs[n].key[len] = '\0';
            segs[n].idx = 0;
            n++;
            while (*p == '.') p++;
        }
    }
    return n;
}

static SKSEJson *ju_resolve_path(SKSEJson *root, const char *path) {
    if (!root) return NULL;
    if (!path || !path[0] || (path[0] == '.' && path[1] == '\0')) return root;
    JUPathSeg segs[32];
    int n = ju_parse_path(path, segs, 32);
    if (n < 0) return NULL;
    SKSEJson *cur = root;
    for (int i = 0; i < n && cur; i++) {
        if (segs[i].is_idx) {
            if (skse_json_type(cur) != SKSE_JSON_ARRAY) return NULL;
            int len = (int)skse_json_arr_len(cur);
            int idx = segs[i].idx < 0 ? (len + segs[i].idx) : segs[i].idx;
            cur = (idx >= 0 && idx < len) ? skse_json_arr_get(cur, (size_t)idx) : NULL;
        } else {
            if (skse_json_type(cur) != SKSE_JSON_OBJECT) return NULL;
            cur = skse_json_obj_get(cur, segs[i].key, 1);
        }
    }
    return cur;
}

static int ju_set_path(JUDoc *d, const char *path, SKSEJson *val) {
    if (!d || !d->root || !val) { skse_json_free(val); return 0; }
    JUPathSeg segs[32];
    int n = ju_parse_path(path, segs, 32);
    if (n <= 0 || segs[n - 1].is_idx) { skse_json_free(val); return 0; }

    SKSEJson *cur = d->root;
    for (int i = 0; i < n - 1; i++) {
        if (segs[i].is_idx) {
            if (skse_json_type(cur) != SKSE_JSON_ARRAY) { skse_json_free(val); return 0; }
            size_t len = skse_json_arr_len(cur);
            int idx = segs[i].idx < 0 ? ((int)len + segs[i].idx) : segs[i].idx;
            if (idx < 0 || (size_t)idx >= len) { skse_json_free(val); return 0; }
            cur = skse_json_arr_get(cur, (size_t)idx);
        } else {
            if (skse_json_type(cur) != SKSE_JSON_OBJECT) { skse_json_free(val); return 0; }
            SKSEJson *next = skse_json_obj_get(cur, segs[i].key, 1);
            if (!next || (skse_json_type(next) != SKSE_JSON_OBJECT && !segs[i + 1].is_idx)) {
                next = skse_json_object();
                if (!next || skse_json_obj_set(cur, segs[i].key, next, 1) != 0) {
                    skse_json_free(next);
                    skse_json_free(val);
                    return 0;
                }
            }
            cur = next;
        }
    }
    if (skse_json_type(cur) != SKSE_JSON_OBJECT) { skse_json_free(val); return 0; }
    if (skse_json_obj_set(cur, segs[n - 1].key, val, 1) != 0) { skse_json_free(val); return 0; }
    d->dirty = 1;
    return 1;
}

static void fn_JU_GetPathIntValue(PapyrusCtx *ctx) {
    int32_t def = skse_ctx_int(ctx, 2, 0);
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(skse_ctx_str(ctx, 0), 0);
    SKSEJson *v = d ? ju_resolve_path(d->root, skse_ctx_str(ctx, 1)) : NULL;
    int32_t res = v ? (int32_t)skse_json_as_int(v, def) : def;
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_int(ctx, res);
}
static void fn_JU_GetPathFloatValue(PapyrusCtx *ctx) {
    float def = skse_ctx_float(ctx, 2, 0.0f);
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(skse_ctx_str(ctx, 0), 0);
    SKSEJson *v = d ? ju_resolve_path(d->root, skse_ctx_str(ctx, 1)) : NULL;
    float res = v ? (float)skse_json_as_float(v, (double)def) : def;
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_float(ctx, res);
}
static void fn_JU_GetPathStringValue(PapyrusCtx *ctx) {
    const char *def = skse_ctx_str(ctx, 2);
    char *copy = NULL;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(skse_ctx_str(ctx, 0), 0);
    SKSEJson *v = d ? ju_resolve_path(d->root, skse_ctx_str(ctx, 1)) : NULL;
    copy = ju_strdup(v ? skse_json_as_str(v, def) : def);
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_str(ctx, copy ? copy : "");
    free(copy);
}
static void fn_JU_GetPathFormValue(PapyrusCtx *ctx) {
    uint32_t def = skse_ctx_form(ctx, 2);
    char buf[320] = "";
    int found = 0;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(skse_ctx_str(ctx, 0), 0);
    SKSEJson *v = d ? ju_resolve_path(d->root, skse_ctx_str(ctx, 1)) : NULL;
    if (v && skse_json_type(v) == SKSE_JSON_STRING) {
        snprintf(buf, sizeof(buf), "%s", skse_json_as_str(v, ""));
        found = 1;
    }
    pthread_mutex_unlock(&g_ju_lock);
    if (found) {
        SKSEFormRef r;
        skse_ctx_ret_form(ctx, skse_formref_decode_pu(buf, &r) ? skse_formref_resolve_ptr(ctx->c, &r) : 0u);
    } else {
        skse_ctx_ret_form(ctx, def);
    }
}

static void fn_JU_SetPathIntValue(PapyrusCtx *ctx) {
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(skse_ctx_str(ctx, 0), 0);
    ju_set_path(d, skse_ctx_str(ctx, 1), skse_json_int(skse_ctx_int(ctx, 2, 0)));
    pthread_mutex_unlock(&g_ju_lock);
}
static void fn_JU_SetPathFloatValue(PapyrusCtx *ctx) {
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(skse_ctx_str(ctx, 0), 0);
    ju_set_path(d, skse_ctx_str(ctx, 1), skse_json_float((double)skse_ctx_float(ctx, 2, 0.0f)));
    pthread_mutex_unlock(&g_ju_lock);
}
static void fn_JU_SetPathStringValue(PapyrusCtx *ctx) {
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(skse_ctx_str(ctx, 0), 0);
    ju_set_path(d, skse_ctx_str(ctx, 1), skse_json_str(skse_ctx_str(ctx, 2)));
    pthread_mutex_unlock(&g_ju_lock);
}
static void fn_JU_SetPathFormValue(PapyrusCtx *ctx) {
    uint32_t f = skse_ctx_form(ctx, 2);
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(skse_ctx_str(ctx, 0), 0);
    ju_set_path(d, skse_ctx_str(ctx, 1), ju_encode_form_json(f));
    pthread_mutex_unlock(&g_ju_lock);
}

static void ju_set_path_array(PapyrusCtx *ctx, JUListType t) {
    const char *fn = skse_ctx_str(ctx, 0), *path = skse_ctx_str(ctx, 1);
    uint32_t len = 0u;
    uint32_t parr = skse_ctx_arr(ctx, 2, &len);
    int append = skse_ctx_bool(ctx, 3, 0);

    SKSEJson *items = skse_json_array();
    if (!items) return;
    for (uint32_t i = 0u; i < len; i++) {
        if (t == JU_L_INT)      skse_json_arr_push(items, skse_json_int(skse_arr_int(parr, i, 0)));
        else if (t == JU_L_FLT) skse_json_arr_push(items, skse_json_float((double)skse_arr_float(parr, i, 0.0f)));
        else if (t == JU_L_STR) skse_json_arr_push(items, skse_json_str(skse_arr_str(parr, i)));
        else                    skse_json_arr_push(items, ju_encode_form_json(skse_arr_form(ctx, parr, i)));
    }

    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    if (d) {
        if (append) {
            SKSEJson *existing = ju_resolve_path(d->root, path);
            if (existing && skse_json_type(existing) == SKSE_JSON_ARRAY) {
                for (size_t i = 0u; i < skse_json_arr_len(items); i++) {
                    skse_json_arr_push(existing, skse_json_clone(skse_json_arr_get(items, i)));
                }
                d->dirty = 1;
                skse_json_free(items);
                items = NULL;
            }
        }
        if (items) {
            ju_set_path(d, path, items);
            items = NULL;
        }
    }
    pthread_mutex_unlock(&g_ju_lock);
    skse_json_free(items);
}

static void fn_JU_SetPathIntArray(PapyrusCtx *c)    { ju_set_path_array(c, JU_L_INT); }
static void fn_JU_SetPathFloatArray(PapyrusCtx *c)  { ju_set_path_array(c, JU_L_FLT); }
static void fn_JU_SetPathStringArray(PapyrusCtx *c) { ju_set_path_array(c, JU_L_STR); }
static void fn_JU_SetPathFormArray(PapyrusCtx *c)   { ju_set_path_array(c, JU_L_FORM); }

static void ju_path_elements(PapyrusCtx *ctx, JUListType t) {
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(skse_ctx_str(ctx, 0), 0);
    SKSEJson *v = d ? ju_resolve_path(d->root, skse_ctx_str(ctx, 1)) : NULL;
    SKSEJson *snap = (v && skse_json_type(v) == SKSE_JSON_ARRAY) ? skse_json_clone(v) : NULL;
    pthread_mutex_unlock(&g_ju_lock);
    ret_json_arr_as_papyrus(ctx, t, snap);
    skse_json_free(snap);
}

static void fn_JU_PathIntElements(PapyrusCtx *c)    { ju_path_elements(c, JU_L_INT); }
static void fn_JU_PathFloatElements(PapyrusCtx *c)  { ju_path_elements(c, JU_L_FLT); }
static void fn_JU_PathStringElements(PapyrusCtx *c) { ju_path_elements(c, JU_L_STR); }
static void fn_JU_PathFormElements(PapyrusCtx *c)   { ju_path_elements(c, JU_L_FORM); }

static void fn_JU_PathCount(PapyrusCtx *ctx) {
    int32_t cnt = 0;
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(skse_ctx_str(ctx, 0), 0);
    SKSEJson *v = d ? ju_resolve_path(d->root, skse_ctx_str(ctx, 1)) : NULL;
    if (v) {
        if (skse_json_type(v) == SKSE_JSON_ARRAY) cnt = (int32_t)skse_json_arr_len(v);
        else if (skse_json_type(v) == SKSE_JSON_OBJECT) cnt = (int32_t)skse_json_obj_len(v);
    }
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_int(ctx, cnt);
}

static void fn_JU_PathMembers(PapyrusCtx *ctx) {
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(skse_ctx_str(ctx, 0), 0);
    SKSEJson *v = d ? ju_resolve_path(d->root, skse_ctx_str(ctx, 1)) : NULL;
    size_t n = (v && skse_json_type(v) == SKSE_JSON_OBJECT) ? skse_json_obj_len(v) : 0u;
    if (n > 4096u) n = 4096u;
    char **keys = n ? (char **)malloc(n * sizeof(char *)) : NULL;
    for (size_t i = 0u; i < n && keys; i++) keys[i] = ju_strdup(skse_json_obj_key_at(v, i));
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_str_arr(ctx, (const char *const *)keys, (uint32_t)n);
    for (size_t i = 0u; i < n && keys; i++) free(keys[i]);
    free(keys);
}

static void fn_JU_CanResolvePath(PapyrusCtx *ctx) {
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(skse_ctx_str(ctx, 0), 0);
    SKSEJson *v = d ? ju_resolve_path(d->root, skse_ctx_str(ctx, 1)) : NULL;
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_bool(ctx, v != NULL);
}

static void fn_JU_IsPathType(PapyrusCtx *ctx, int want) {
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(skse_ctx_str(ctx, 0), 0);
    SKSEJson *v = d ? ju_resolve_path(d->root, skse_ctx_str(ctx, 1)) : NULL;
    int ok = 0;
    if (v) {
        SKSEJsonType t = skse_json_type(v);
        if (want == 1) ok = (t == SKSE_JSON_STRING);
        else if (want == 2) ok = (t == SKSE_JSON_INT || t == SKSE_JSON_FLOAT);
        else if (want == 3) ok = (t == SKSE_JSON_ARRAY);
        else if (want == 4) ok = (t == SKSE_JSON_OBJECT);
        else if (want == 5) {
            SKSEFormRef r;
            ok = (t == SKSE_JSON_STRING && skse_formref_decode_pu(skse_json_as_str(v, ""), &r));
        }
    }
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_bool(ctx, ok);
}

static void fn_JU_IsPathString(PapyrusCtx *c) { fn_JU_IsPathType(c, 1); }
static void fn_JU_IsPathNumber(PapyrusCtx *c) { fn_JU_IsPathType(c, 2); }
static void fn_JU_IsPathArray(PapyrusCtx *c)  { fn_JU_IsPathType(c, 3); }
static void fn_JU_IsPathObject(PapyrusCtx *c) { fn_JU_IsPathType(c, 4); }
static void fn_JU_IsPathForm(PapyrusCtx *c)   { fn_JU_IsPathType(c, 5); }

static void fn_JU_ClearPath(PapyrusCtx *ctx) {
    const char *fn = skse_ctx_str(ctx, 0), *path = skse_ctx_str(ctx, 1);
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    if (d && d->root) {
        JUPathSeg segs[32];
        int n = ju_parse_path(path, segs, 32);
        if (n > 0) {
            SKSEJson *parent = d->root;
            for (int i = 0; i < n - 1 && parent; i++) {
                if (segs[i].is_idx) parent = skse_json_arr_get(parent, (size_t)segs[i].idx);
                else parent = skse_json_obj_get(parent, segs[i].key, 1);
            }
            if (parent) {
                if (segs[n - 1].is_idx) {
                    if (skse_json_arr_remove(parent, (size_t)segs[n - 1].idx) == 0) d->dirty = 1;
                } else {
                    if (skse_json_obj_remove(parent, segs[n - 1].key, 1) == 0) d->dirty = 1;
                }
            }
        }
    }
    pthread_mutex_unlock(&g_ju_lock);
}

static void fn_JU_SetRawPathValue(PapyrusCtx *ctx) {
    const char *fn = skse_ctx_str(ctx, 0), *path = skse_ctx_str(ctx, 1), *raw = skse_ctx_str(ctx, 2);
    SKSEJson *parsed = skse_json_parse(raw, NULL, 0u);
    if (!parsed) { skse_ctx_ret_bool(ctx, 0); return; }
    pthread_mutex_lock(&g_ju_lock);
    JUDoc *d = ju_get_or_load_locked(fn, 0);
    int ok = ju_set_path(d, path, parsed);
    pthread_mutex_unlock(&g_ju_lock);
    skse_ctx_ret_bool(ctx, ok);
}

// ---- Registration -------------------------------------------------------------------------------

typedef struct {
    uint32_t val_type, arr_type;
    SKSEPapyrusFn add, get, set, pluck, shift, pop, rm, ins, rmat, clr, cnt, cntval, find, has, sort, slice, resize, copy, toarr;
} JUListReg;

void skse_register_plugin_jsonutil(CPU *c, uint32_t reg) {
    static const uint32_t a_s[]    = { SKSE_VM_STRING };
    static const uint32_t a_sb[]   = { SKSE_VM_STRING, SKSE_VM_BOOL };
    static const uint32_t a_sbb[]  = { SKSE_VM_STRING, SKSE_VM_BOOL, SKSE_VM_BOOL };
    static const uint32_t a_ss[]   = { SKSE_VM_STRING, SKSE_VM_STRING };
    static const uint32_t a_ssi[]  = { SKSE_VM_STRING, SKSE_VM_STRING, SKSE_VM_INT };
    static const uint32_t a_ssf[]  = { SKSE_VM_STRING, SKSE_VM_STRING, SKSE_VM_FLOAT };
    static const uint32_t a_sss[]  = { SKSE_VM_STRING, SKSE_VM_STRING, SKSE_VM_STRING };
    static const uint32_t a_ssF[]  = { SKSE_VM_STRING, SKSE_VM_STRING, SKSE_TYPE_FORM_MARKER };
    static const uint32_t a_ssii[] = { SKSE_VM_STRING, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT };
    static const uint32_t a_ssif[] = { SKSE_VM_STRING, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_FLOAT };
    static const uint32_t a_ssiaB[]= { SKSE_VM_STRING, SKSE_VM_STRING, SKSE_VM_INT_ARR, SKSE_VM_BOOL };
    static const uint32_t a_ssfaB[]= { SKSE_VM_STRING, SKSE_VM_STRING, SKSE_VM_FLOAT_ARR, SKSE_VM_BOOL };
    static const uint32_t a_sssaB[]= { SKSE_VM_STRING, SKSE_VM_STRING, SKSE_VM_STRING_ARR, SKSE_VM_BOOL };
    static const uint32_t a_ssFaB[]= { SKSE_VM_STRING, SKSE_VM_STRING, SKSE_TYPE_FORM_ARR_MARKER, SKSE_VM_BOOL };

    // Lifecycle
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "Load",          1, SKSE_VM_BOOL,       1, a_s,   fn_JU_Load);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "Save",          1, SKSE_VM_BOOL,       2, a_sb,  fn_JU_Save);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "Unload",        1, SKSE_VM_BOOL,       3, a_sbb, fn_JU_Unload);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "IsPendingSave", 1, SKSE_VM_BOOL,       1, a_s,   fn_JU_IsPendingSave);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "IsGood",        1, SKSE_VM_BOOL,       1, a_s,   fn_JU_IsGood);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "GetErrors",     1, SKSE_VM_STRING,     1, a_s,   fn_JU_GetErrors);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "JsonExists",    1, SKSE_VM_BOOL,       1, a_s,   fn_JU_JsonExists);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "JsonInFolder",  1, SKSE_VM_STRING_ARR, 1, a_s,   fn_JU_JsonInFolder);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "ClearAll",      1, SKSE_VM_BOOL,       1, a_s,   fn_JU_ClearAll);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "ResetAll",      1, SKSE_VM_NONE,       0, NULL,  fn_JU_ResetAll);

    // Flat scalars
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "SetIntValue",      1, SKSE_VM_INT,           3, a_ssi, fn_JU_SetIntValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "SetFloatValue",    1, SKSE_VM_FLOAT,         3, a_ssf, fn_JU_SetFloatValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "SetStringValue",   1, SKSE_VM_STRING,        3, a_sss, fn_JU_SetStringValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "SetFormValue",     1, SKSE_TYPE_FORM_MARKER, 3, a_ssF, fn_JU_SetFormValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "GetIntValue",      1, SKSE_VM_INT,           3, a_ssi, fn_JU_GetIntValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "GetFloatValue",    1, SKSE_VM_FLOAT,         3, a_ssf, fn_JU_GetFloatValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "GetStringValue",   1, SKSE_VM_STRING,        3, a_sss, fn_JU_GetStringValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "GetFormValue",     1, SKSE_TYPE_FORM_MARKER, 3, a_ssF, fn_JU_GetFormValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "UnsetIntValue",    1, SKSE_VM_BOOL,          2, a_ss,  fn_JU_UnsetIntValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "UnsetFloatValue",  1, SKSE_VM_BOOL,          2, a_ss,  fn_JU_UnsetFloatValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "UnsetStringValue", 1, SKSE_VM_BOOL,          2, a_ss,  fn_JU_UnsetStringValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "UnsetFormValue",   1, SKSE_VM_BOOL,          2, a_ss,  fn_JU_UnsetFormValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "HasIntValue",      1, SKSE_VM_BOOL,          2, a_ss,  fn_JU_HasIntValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "HasFloatValue",    1, SKSE_VM_BOOL,          2, a_ss,  fn_JU_HasFloatValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "HasStringValue",   1, SKSE_VM_BOOL,          2, a_ss,  fn_JU_HasStringValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "HasFormValue",     1, SKSE_VM_BOOL,          2, a_ss,  fn_JU_HasFormValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "PluckIntValue",    1, SKSE_VM_INT,           3, a_ssi, fn_JU_PluckIntValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "PluckFloatValue",  1, SKSE_VM_FLOAT,         3, a_ssf, fn_JU_PluckFloatValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "PluckStringValue", 1, SKSE_VM_STRING,        3, a_sss, fn_JU_PluckStringValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "PluckFormValue",   1, SKSE_TYPE_FORM_MARKER, 3, a_ssF, fn_JU_PluckFormValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "AdjustIntValue",   1, SKSE_VM_INT,           3, a_ssi, fn_JU_AdjustIntValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "AdjustFloatValue", 1, SKSE_VM_FLOAT,         3, a_ssf, fn_JU_AdjustFloatValue);

    skse_reg_papyrus_fn(c, reg, "JsonUtil", "IntListAdjust",   1, SKSE_VM_INT,   4, a_ssii, fn_JU_IntListAdjust);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "FloatListAdjust", 1, SKSE_VM_FLOAT, 4, a_ssif, fn_JU_FloatListAdjust);

    const JUListReg lregs[4] = {
        { SKSE_VM_INT,           SKSE_VM_INT_ARR,           fn_JU_IntListAdd,    fn_JU_IntListGet,    fn_JU_IntListSet,    fn_JU_IntListPluck,    fn_JU_IntListShift,    fn_JU_IntListPop,    fn_JU_IntListRemove,    fn_JU_IntListInsert,    fn_JU_IntListRemoveAt,    fn_JU_IntListClear,    fn_JU_IntListCount,    fn_JU_IntListCountValue,    fn_JU_IntListFind,    fn_JU_IntListHas,    fn_JU_IntListSort,    fn_JU_IntListSlice,    fn_JU_IntListResize,    fn_JU_IntListCopy,    fn_JU_IntListToArray },
        { SKSE_VM_FLOAT,         SKSE_VM_FLOAT_ARR,         fn_JU_FloatListAdd,  fn_JU_FloatListGet,  fn_JU_FloatListSet,  fn_JU_FloatListPluck,  fn_JU_FloatListShift,  fn_JU_FloatListPop,  fn_JU_FloatListRemove,  fn_JU_FloatListInsert,  fn_JU_FloatListRemoveAt,  fn_JU_FloatListClear,  fn_JU_FloatListCount,  fn_JU_FloatListCountValue,  fn_JU_FloatListFind,  fn_JU_FloatListHas,  fn_JU_FloatListSort,  fn_JU_FloatListSlice,  fn_JU_FloatListResize,  fn_JU_FloatListCopy,  fn_JU_FloatListToArray },
        { SKSE_VM_STRING,        SKSE_VM_STRING_ARR,        fn_JU_StringListAdd, fn_JU_StringListGet, fn_JU_StringListSet, fn_JU_StringListPluck, fn_JU_StringListShift, fn_JU_StringListPop, fn_JU_StringListRemove, fn_JU_StringListInsert, fn_JU_StringListRemoveAt, fn_JU_StringListClear, fn_JU_StringListCount, fn_JU_StringListCountValue, fn_JU_StringListFind, fn_JU_StringListHas, fn_JU_StringListSort, fn_JU_StringListSlice, fn_JU_StringListResize, fn_JU_StringListCopy, fn_JU_StringListToArray },
        { SKSE_TYPE_FORM_MARKER, SKSE_TYPE_FORM_ARR_MARKER, fn_JU_FormListAdd,   fn_JU_FormListGet,   fn_JU_FormListSet,   fn_JU_FormListPluck,   fn_JU_FormListShift,   fn_JU_FormListPop,   fn_JU_FormListRemove,   fn_JU_FormListInsert,   fn_JU_FormListRemoveAt,   fn_JU_FormListClear,   fn_JU_FormListCount,   fn_JU_FormListCountValue,   fn_JU_FormListFind,   fn_JU_FormListHas,   fn_JU_FormListSort,   fn_JU_FormListSlice,   fn_JU_FormListResize,   fn_JU_FormListCopy,   fn_JU_FormListToArray },
    };
    static const char *const kNames[4][19] = {
        { "IntListAdd","IntListGet","IntListSet","IntListPluck","IntListShift","IntListPop","IntListRemove","IntListInsert","IntListRemoveAt","IntListClear","IntListCount","IntListCountValue","IntListFind","IntListHas","IntListSort","IntListSlice","IntListResize","IntListCopy","IntListToArray" },
        { "FloatListAdd","FloatListGet","FloatListSet","FloatListPluck","FloatListShift","FloatListPop","FloatListRemove","FloatListInsert","FloatListRemoveAt","FloatListClear","FloatListCount","FloatListCountValue","FloatListFind","FloatListHas","FloatListSort","FloatListSlice","FloatListResize","FloatListCopy","FloatListToArray" },
        { "StringListAdd","StringListGet","StringListSet","StringListPluck","StringListShift","StringListPop","StringListRemove","StringListInsert","StringListRemoveAt","StringListClear","StringListCount","StringListCountValue","StringListFind","StringListHas","StringListSort","StringListSlice","StringListResize","StringListCopy","StringListToArray" },
        { "FormListAdd","FormListGet","FormListSet","FormListPluck","FormListShift","FormListPop","FormListRemove","FormListInsert","FormListRemoveAt","FormListClear","FormListCount","FormListCountValue","FormListFind","FormListHas","FormListSort","FormListSlice","FormListResize","FormListCopy","FormListToArray" },
    };
    for (int t = 0; t < 4; t++) {
        uint32_t vt = lregs[t].val_type, at = lregs[t].arr_type;
        uint32_t a_add[4]  = { SKSE_VM_STRING, SKSE_VM_STRING, vt, SKSE_VM_BOOL };
        uint32_t a_get[3]  = { SKSE_VM_STRING, SKSE_VM_STRING, SKSE_VM_INT };
        uint32_t a_set[4]  = { SKSE_VM_STRING, SKSE_VM_STRING, SKSE_VM_INT, vt };
        uint32_t a_plk[4]  = { SKSE_VM_STRING, SKSE_VM_STRING, SKSE_VM_INT, vt };
        uint32_t a_find[3] = { SKSE_VM_STRING, SKSE_VM_STRING, vt };
        uint32_t a_slc[4]  = { SKSE_VM_STRING, SKSE_VM_STRING, at, SKSE_VM_INT };
        uint32_t a_res[4]  = { SKSE_VM_STRING, SKSE_VM_STRING, SKSE_VM_INT, vt };
        uint32_t a_cpy[3]  = { SKSE_VM_STRING, SKSE_VM_STRING, at };

        skse_reg_papyrus_fn(c, reg, "JsonUtil", kNames[t][0],  1, SKSE_VM_INT,  4, a_add,  lregs[t].add);
        skse_reg_papyrus_fn(c, reg, "JsonUtil", kNames[t][1],  1, vt,           3, a_get,  lregs[t].get);
        skse_reg_papyrus_fn(c, reg, "JsonUtil", kNames[t][2],  1, vt,           4, a_set,  lregs[t].set);
        skse_reg_papyrus_fn(c, reg, "JsonUtil", kNames[t][3],  1, vt,           4, a_plk,  lregs[t].pluck);
        skse_reg_papyrus_fn(c, reg, "JsonUtil", kNames[t][4],  1, vt,           2, a_ss,   lregs[t].shift);
        skse_reg_papyrus_fn(c, reg, "JsonUtil", kNames[t][5],  1, vt,           2, a_ss,   lregs[t].pop);
        skse_reg_papyrus_fn(c, reg, "JsonUtil", kNames[t][6],  1, SKSE_VM_INT,  4, a_add,  lregs[t].rm);
        skse_reg_papyrus_fn(c, reg, "JsonUtil", kNames[t][7],  1, SKSE_VM_BOOL, 4, a_set,  lregs[t].ins);
        skse_reg_papyrus_fn(c, reg, "JsonUtil", kNames[t][8],  1, SKSE_VM_BOOL, 3, a_get,  lregs[t].rmat);
        skse_reg_papyrus_fn(c, reg, "JsonUtil", kNames[t][9],  1, SKSE_VM_INT,  2, a_ss,   lregs[t].clr);
        skse_reg_papyrus_fn(c, reg, "JsonUtil", kNames[t][10], 1, SKSE_VM_INT,  2, a_ss,   lregs[t].cnt);
        skse_reg_papyrus_fn(c, reg, "JsonUtil", kNames[t][11], 1, SKSE_VM_INT,  4, a_add,  lregs[t].cntval);
        skse_reg_papyrus_fn(c, reg, "JsonUtil", kNames[t][12], 1, SKSE_VM_INT,  3, a_find, lregs[t].find);
        skse_reg_papyrus_fn(c, reg, "JsonUtil", kNames[t][13], 1, SKSE_VM_BOOL, 3, a_find, lregs[t].has);
        skse_reg_papyrus_fn(c, reg, "JsonUtil", kNames[t][14], 1, SKSE_VM_NONE, 2, a_ss,   lregs[t].sort);
        skse_reg_papyrus_fn(c, reg, "JsonUtil", kNames[t][15], 1, SKSE_VM_NONE, 4, a_slc,  lregs[t].slice);
        skse_reg_papyrus_fn(c, reg, "JsonUtil", kNames[t][16], 1, SKSE_VM_INT,  4, a_res,  lregs[t].resize);
        skse_reg_papyrus_fn(c, reg, "JsonUtil", kNames[t][17], 1, SKSE_VM_BOOL, 3, a_cpy,  lregs[t].copy);
        skse_reg_papyrus_fn(c, reg, "JsonUtil", kNames[t][18], 1, at,           2, a_ss,   lregs[t].toarr);
    }

    // Dot-paths
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "GetPathIntValue",    1, SKSE_VM_INT,               3, a_ssi,   fn_JU_GetPathIntValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "GetPathFloatValue",  1, SKSE_VM_FLOAT,             3, a_ssf,   fn_JU_GetPathFloatValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "GetPathStringValue", 1, SKSE_VM_STRING,            3, a_sss,   fn_JU_GetPathStringValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "GetPathFormValue",   1, SKSE_TYPE_FORM_MARKER,     3, a_ssF,   fn_JU_GetPathFormValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "SetPathIntValue",    1, SKSE_VM_NONE,              3, a_ssi,   fn_JU_SetPathIntValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "SetPathFloatValue",  1, SKSE_VM_NONE,              3, a_ssf,   fn_JU_SetPathFloatValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "SetPathStringValue", 1, SKSE_VM_NONE,              3, a_sss,   fn_JU_SetPathStringValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "SetPathFormValue",   1, SKSE_VM_NONE,              3, a_ssF,   fn_JU_SetPathFormValue);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "SetPathIntArray",    1, SKSE_VM_NONE,              4, a_ssiaB, fn_JU_SetPathIntArray);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "SetPathFloatArray",  1, SKSE_VM_NONE,              4, a_ssfaB, fn_JU_SetPathFloatArray);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "SetPathStringArray", 1, SKSE_VM_NONE,              4, a_sssaB, fn_JU_SetPathStringArray);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "SetPathFormArray",   1, SKSE_VM_NONE,              4, a_ssFaB, fn_JU_SetPathFormArray);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "PathIntElements",    1, SKSE_VM_INT_ARR,           3, a_ssi,   fn_JU_PathIntElements);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "PathFloatElements",  1, SKSE_VM_FLOAT_ARR,         3, a_ssf,   fn_JU_PathFloatElements);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "PathStringElements", 1, SKSE_VM_STRING_ARR,        3, a_sss,   fn_JU_PathStringElements);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "PathFormElements",   1, SKSE_TYPE_FORM_ARR_MARKER, 3, a_ssF,   fn_JU_PathFormElements);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "PathCount",          1, SKSE_VM_INT,               2, a_ss,    fn_JU_PathCount);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "PathMembers",        1, SKSE_VM_STRING_ARR,        2, a_ss,    fn_JU_PathMembers);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "CanResolvePath",     1, SKSE_VM_BOOL,              2, a_ss,    fn_JU_CanResolvePath);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "IsPathString",       1, SKSE_VM_BOOL,              2, a_ss,    fn_JU_IsPathString);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "IsPathNumber",       1, SKSE_VM_BOOL,              2, a_ss,    fn_JU_IsPathNumber);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "IsPathArray",        1, SKSE_VM_BOOL,              2, a_ss,    fn_JU_IsPathArray);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "IsPathObject",       1, SKSE_VM_BOOL,              2, a_ss,    fn_JU_IsPathObject);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "IsPathForm",         1, SKSE_VM_BOOL,              2, a_ss,    fn_JU_IsPathForm);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "ClearPath",          1, SKSE_VM_NONE,              2, a_ss,    fn_JU_ClearPath);
    skse_reg_papyrus_fn(c, reg, "JsonUtil", "SetRawPathValue",    1, SKSE_VM_BOOL,              3, a_sss,   fn_JU_SetRawPathValue);
}
