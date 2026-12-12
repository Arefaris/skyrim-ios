#include "skse_plugins.h"
#include "skse_papyrus.h"
#include "skse_papyrus_internal.h"
#include "skse_guest.h"
#include <ctype.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define PU_VERSION 33
#define PU_MAX_TMP_STR 128

// ---- Math & String Helpers ----------------------------------------------------------------------

static void fn_PU_GetVersion(PapyrusCtx *ctx)       { skse_ctx_ret_int(ctx, PU_VERSION); }
static void fn_PU_GetScriptVersion(PapyrusCtx *ctx) { skse_ctx_ret_int(ctx, PU_VERSION); }

static void fn_PU_ClampInt(PapyrusCtx *ctx) {
    int32_t v = skse_ctx_int(ctx, 0, 0);
    int32_t lo = skse_ctx_int(ctx, 1, 0);
    int32_t hi = skse_ctx_int(ctx, 2, 0);
    if (lo > hi) { int32_t t = lo; lo = hi; hi = t; }
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    skse_ctx_ret_int(ctx, v);
}

static void fn_PU_ClampFloat(PapyrusCtx *ctx) {
    float v = skse_ctx_float(ctx, 0, 0.0f);
    float lo = skse_ctx_float(ctx, 1, 0.0f);
    float hi = skse_ctx_float(ctx, 2, 0.0f);
    if (lo > hi) { float t = lo; lo = hi; hi = t; }
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    skse_ctx_ret_float(ctx, v);
}

static void fn_PU_WrapInt(PapyrusCtx *ctx) {
    int32_t v = skse_ctx_int(ctx, 0, 0);
    int32_t end = skse_ctx_int(ctx, 1, 0);
    int32_t start = skse_ctx_int(ctx, 2, 0);
    if (end < start) { int32_t t = start; start = end; end = t; }
    if (end == start) { skse_ctx_ret_int(ctx, start); return; }
    // PapyrusUtil wraps inside inclusive [start, end]
    int64_t span = (int64_t)end - (int64_t)start + 1;
    int64_t rel = ((int64_t)v - (int64_t)start) % span;
    if (rel < 0) rel += span;
    skse_ctx_ret_int(ctx, (int32_t)((int64_t)start + rel));
}

static void fn_PU_WrapFloat(PapyrusCtx *ctx) {
    float v = skse_ctx_float(ctx, 0, 0.0f);
    float end = skse_ctx_float(ctx, 1, 0.0f);
    float start = skse_ctx_float(ctx, 2, 0.0f);
    if (end < start) { float t = start; start = end; end = t; }
    float span = end - start;
    if (span <= 0.0f) { skse_ctx_ret_float(ctx, start); return; }
    float rel = fmodf(v - start, span);
    if (rel < 0.0f) rel += span;
    skse_ctx_ret_float(ctx, start + rel);
}

static void fn_PU_SignInt(PapyrusCtx *ctx) {
    int s = skse_ctx_bool(ctx, 0, 1);
    int32_t v = skse_ctx_int(ctx, 1, 0);
    int32_t mag = v < 0 ? -v : v;
    skse_ctx_ret_int(ctx, s ? -mag : mag);
}

static void fn_PU_SignFloat(PapyrusCtx *ctx) {
    int s = skse_ctx_bool(ctx, 0, 1);
    float v = skse_ctx_float(ctx, 1, 0.0f);
    float mag = fabsf(v);
    skse_ctx_ret_float(ctx, s ? -mag : mag);
}

static void fn_PU_AddValues(PapyrusCtx *ctx) {
    uint32_t len = 0u;
    uint32_t arr = skse_ctx_arr(ctx, 1, &len);
    if (!arr) arr = skse_ctx_arr(ctx, 0, &len);
    float sum = 0.0f;
    for (uint32_t i = 0u; i < len; i++) sum += skse_arr_float(arr, i, 0.0f);
    skse_ctx_ret_float(ctx, sum);
}

static void fn_PU_AddIntValues(PapyrusCtx *ctx) {
    uint32_t len = 0u;
    uint32_t arr = skse_ctx_arr(ctx, 1, &len);
    if (!arr) arr = skse_ctx_arr(ctx, 0, &len);
    int64_t sum = 0;
    for (uint32_t i = 0u; i < len; i++) sum += skse_arr_int(arr, i, 0);
    skse_ctx_ret_int(ctx, (int32_t)sum);
}

static char *pu_trim_copy(const char *s, size_t n) {
    size_t lo = 0u, hi = n;
    while (lo < hi && isspace((unsigned char)s[lo])) lo++;
    while (hi > lo && isspace((unsigned char)s[hi - 1u])) hi--;
    char *out = (char *)malloc(hi - lo + 1u);
    if (!out) return NULL;
    memcpy(out, s + lo, hi - lo);
    out[hi - lo] = '\0';
    return out;
}

static void fn_PU_StringSplit(PapyrusCtx *ctx) {
    const char *src = skse_ctx_str(ctx, 0);
    const char *delim = skse_ctx_str(ctx, 1);
    if (!src || !src[0]) { skse_ctx_ret_str_arr(ctx, NULL, 0u); return; }
    if (!delim || !delim[0]) delim = ",";
    size_t dlen = strlen(delim);

    size_t cap = 16u, n = 0u;
    char **parts = (char **)malloc(cap * sizeof(char *));
    if (!parts) { skse_ctx_ret_str_arr(ctx, NULL, 0u); return; }

    const char *p = src;
    for (;;) {
        const char *hit = strstr(p, delim);
        size_t seglen = hit ? (size_t)(hit - p) : strlen(p);
        if (n == cap) {
            cap *= 2u;
            char **np = (char **)realloc(parts, cap * sizeof(char *));
            if (!np) break;
            parts = np;
        }
        parts[n++] = pu_trim_copy(p, seglen);
        if (!hit) break;
        p = hit + dlen;
    }
    skse_ctx_ret_str_arr(ctx, (const char *const *)parts, (uint32_t)n);
    for (size_t i = 0u; i < n; i++) free(parts[i]);
    free(parts);
}

static void fn_PU_StringJoin(PapyrusCtx *ctx) {
    uint32_t len = 0u;
    uint32_t arr = skse_ctx_arr(ctx, 0, &len);
    const char *delim = skse_ctx_str(ctx, 1);
    if (!delim) delim = ",";
    if (!arr || len == 0u) { skse_ctx_ret_str(ctx, ""); return; }
    size_t dlen = strlen(delim);
    size_t cap = 256u, used = 0u;
    char *buf = (char *)malloc(cap);
    if (!buf) { skse_ctx_ret_str(ctx, ""); return; }
    buf[0] = '\0';
    for (uint32_t i = 0u; i < len; i++) {
        const char *el = skse_arr_str(arr, i);
        size_t elen = strlen(el);
        size_t need = used + (i > 0u ? dlen : 0u) + elen + 1u;
        if (need > cap) {
            while (cap < need) cap *= 2u;
            char *nb = (char *)realloc(buf, cap);
            if (!nb) break;
            buf = nb;
        }
        if (i > 0u && dlen > 0u) { memcpy(buf + used, delim, dlen); used += dlen; }
        if (elen > 0u) { memcpy(buf + used, el, elen); used += elen; }
        buf[used] = '\0';
    }
    skse_ctx_ret_str(ctx, buf);
    free(buf);
}

// ---- Generic Typed Array Helpers ----------------------------------------------------------------

typedef enum {
    PU_T_INT = 0,
    PU_T_FLOAT,
    PU_T_STRING,
    PU_T_BOOL,
    PU_T_FORM,
    PU_T_ALIAS,
    PU_T_ACTOR,
    PU_T_OBJREF,
} PUTypeKind;

typedef struct {
    int32_t     i;
    float       f;
    uint8_t     b;
    uint32_t    form;
    const char *s;
} PUVal;

static PUVal pu_arg_val(PapyrusCtx *ctx, int idx, PUTypeKind kind) {
    PUVal v;
    memset(&v, 0, sizeof(v));
    switch (kind) {
    case PU_T_INT:    v.i = skse_ctx_int(ctx, idx, 0); break;
    case PU_T_FLOAT:  v.f = skse_ctx_float(ctx, idx, 0.0f); break;
    case PU_T_STRING: v.s = skse_ctx_str(ctx, idx); break;
    case PU_T_BOOL:   v.b = skse_ctx_bool(ctx, idx, 0) ? 1u : 0u; break;
    case PU_T_ALIAS:  v.form = skse_ctx_alias(ctx, idx); break;
    case PU_T_FORM:
    case PU_T_ACTOR:
    case PU_T_OBJREF: v.form = skse_ctx_form(ctx, idx); break;
    }
    return v;
}

static PUVal pu_arr_val(PapyrusCtx *ctx, uint32_t arr, uint32_t idx, PUTypeKind kind) {
    PUVal v;
    memset(&v, 0, sizeof(v));
    switch (kind) {
    case PU_T_INT:    v.i = skse_arr_int(arr, idx, 0); break;
    case PU_T_FLOAT:  v.f = skse_arr_float(arr, idx, 0.0f); break;
    case PU_T_STRING: v.s = skse_arr_str(arr, idx); break;
    case PU_T_BOOL:   v.b = skse_arr_bool(arr, idx, 0) ? 1u : 0u; break;
    case PU_T_ALIAS:  v.form = skse_arr_alias(ctx, arr, idx); break;
    case PU_T_FORM:
    case PU_T_ACTOR:
    case PU_T_OBJREF: v.form = skse_arr_form(ctx, arr, idx); break;
    }
    return v;
}

static int pu_val_eq(PUTypeKind kind, PUVal a, PUVal b) {
    switch (kind) {
    case PU_T_INT:    return a.i == b.i;
    case PU_T_FLOAT:  return fabsf(a.f - b.f) < 1e-6f;
    case PU_T_STRING: return strcasecmp(a.s ? a.s : "", b.s ? b.s : "") == 0;
    case PU_T_BOOL:   return (a.b != 0) == (b.b != 0);
    default:          return a.form == b.form;
    }
}

static void pu_ret_vals(PapyrusCtx *ctx, PUTypeKind kind, const PUVal *vals, uint32_t n) {
    switch (kind) {
    case PU_T_INT: {
        int32_t *tmp = n ? (int32_t *)malloc(n * sizeof(int32_t)) : NULL;
        for (uint32_t i = 0u; i < n && tmp; i++) tmp[i] = vals[i].i;
        skse_ctx_ret_int_arr(ctx, tmp, n);
        free(tmp);
        break;
    }
    case PU_T_FLOAT: {
        float *tmp = n ? (float *)malloc(n * sizeof(float)) : NULL;
        for (uint32_t i = 0u; i < n && tmp; i++) tmp[i] = vals[i].f;
        skse_ctx_ret_flt_arr(ctx, tmp, n);
        free(tmp);
        break;
    }
    case PU_T_BOOL: {
        uint8_t *tmp = n ? (uint8_t *)malloc(n) : NULL;
        for (uint32_t i = 0u; i < n && tmp; i++) tmp[i] = vals[i].b ? 1u : 0u;
        skse_ctx_ret_bool_arr(ctx, tmp, n);
        free(tmp);
        break;
    }
    case PU_T_STRING: {
        const char **tmp = n ? (const char **)malloc(n * sizeof(const char *)) : NULL;
        for (uint32_t i = 0u; i < n && tmp; i++) tmp[i] = vals[i].s ? vals[i].s : "";
        skse_ctx_ret_str_arr(ctx, tmp, n);
        free((void *)tmp);
        break;
    }
    case PU_T_FORM:
    case PU_T_ACTOR:
    case PU_T_OBJREF: {
        uint32_t ft = (kind == PU_T_ACTOR) ? 0x3Eu : (kind == PU_T_OBJREF ? 0x3Du : 0u);
        uint32_t *tmp = n ? (uint32_t *)malloc(n * sizeof(uint32_t)) : NULL;
        for (uint32_t i = 0u; i < n && tmp; i++) tmp[i] = vals[i].form;
        skse_ctx_ret_form_arr(ctx, ft, tmp, n);
        free(tmp);
        break;
    }
    case PU_T_ALIAS: {
        uint32_t *tmp = n ? (uint32_t *)malloc(n * sizeof(uint32_t)) : NULL;
        for (uint32_t i = 0u; i < n && tmp; i++) tmp[i] = vals[i].form;
        skse_ctx_ret_alias_arr(ctx, SKSE_CLS_ALIAS, tmp, n);
        free(tmp);
        break;
    }
    }
}

static void pu_do_create(PapyrusCtx *ctx, PUTypeKind kind) {
    int32_t sz = skse_ctx_int(ctx, 0, 0);
    if (sz < 0) sz = 0;
    if (sz > 4096) sz = 4096;
    PUVal filler = pu_arg_val(ctx, 1, kind);
    PUVal *out = sz ? (PUVal *)malloc((size_t)sz * sizeof(PUVal)) : NULL;
    for (int32_t i = 0; i < sz && out; i++) out[i] = filler;
    pu_ret_vals(ctx, kind, out, (uint32_t)sz);
    free(out);
}

static void pu_do_resize(PapyrusCtx *ctx, PUTypeKind kind) {
    uint32_t len = 0u;
    uint32_t arr = skse_ctx_arr(ctx, 0, &len);
    int32_t to_sz = skse_ctx_int(ctx, 1, 0);
    if (to_sz < 0) to_sz = 0;
    if (to_sz > 4096) to_sz = 4096;
    PUVal filler = pu_arg_val(ctx, 2, kind);
    PUVal *out = to_sz ? (PUVal *)malloc((size_t)to_sz * sizeof(PUVal)) : NULL;
    for (int32_t i = 0; i < to_sz && out; i++) {
        out[i] = ((uint32_t)i < len && arr) ? pu_arr_val(ctx, arr, (uint32_t)i, kind) : filler;
    }
    pu_ret_vals(ctx, kind, out, (uint32_t)to_sz);
    free(out);
}

static void pu_do_push(PapyrusCtx *ctx, PUTypeKind kind) {
    uint32_t len = 0u;
    uint32_t arr = skse_ctx_arr(ctx, 0, &len);
    if (len > 4095u) len = 4095u;
    PUVal push = pu_arg_val(ctx, 1, kind);
    PUVal *out = (PUVal *)malloc((size_t)(len + 1u) * sizeof(PUVal));
    if (out) {
        for (uint32_t i = 0u; i < len; i++) out[i] = pu_arr_val(ctx, arr, i, kind);
        out[len] = push;
    }
    pu_ret_vals(ctx, kind, out, out ? len + 1u : 0u);
    free(out);
}

static void pu_do_remove(PapyrusCtx *ctx, PUTypeKind kind) {
    uint32_t len = 0u;
    uint32_t arr = skse_ctx_arr(ctx, 0, &len);
    PUVal target = pu_arg_val(ctx, 1, kind);
    PUVal *out = len ? (PUVal *)malloc((size_t)len * sizeof(PUVal)) : NULL;
    uint32_t n = 0u;
    for (uint32_t i = 0u; i < len && out; i++) {
        PUVal v = pu_arr_val(ctx, arr, i, kind);
        if (!pu_val_eq(kind, v, target)) out[n++] = v;
    }
    pu_ret_vals(ctx, kind, out, n);
    free(out);
}

static void pu_do_removedupe(PapyrusCtx *ctx, PUTypeKind kind) {
    uint32_t len = 0u;
    uint32_t arr = skse_ctx_arr(ctx, 0, &len);
    PUVal *out = len ? (PUVal *)malloc((size_t)len * sizeof(PUVal)) : NULL;
    uint32_t n = 0u;
    for (uint32_t i = 0u; i < len && out; i++) {
        PUVal v = pu_arr_val(ctx, arr, i, kind);
        int seen = 0;
        for (uint32_t j = 0u; j < n && !seen; j++) seen = pu_val_eq(kind, out[j], v);
        if (!seen) out[n++] = v;
    }
    pu_ret_vals(ctx, kind, out, n);
    free(out);
}

static void pu_do_merge(PapyrusCtx *ctx, PUTypeKind kind) {
    uint32_t len1 = 0u, len2 = 0u;
    uint32_t a1 = skse_ctx_arr(ctx, 0, &len1);
    uint32_t a2 = skse_ctx_arr(ctx, 1, &len2);
    int rm_dupe = skse_ctx_bool(ctx, 2, 0);
    if (len1 > 4096u) len1 = 4096u;
    if (len2 > 4096u - len1) len2 = 4096u - len1;
    uint32_t tot = len1 + len2;
    PUVal *out = tot ? (PUVal *)malloc((size_t)tot * sizeof(PUVal)) : NULL;
    uint32_t n = 0u;
    for (uint32_t i = 0u; i < len1 && out; i++) {
        PUVal v = pu_arr_val(ctx, a1, i, kind);
        if (rm_dupe) {
            int seen = 0;
            for (uint32_t j = 0u; j < n && !seen; j++) seen = pu_val_eq(kind, out[j], v);
            if (seen) continue;
        }
        out[n++] = v;
    }
    for (uint32_t i = 0u; i < len2 && out; i++) {
        PUVal v = pu_arr_val(ctx, a2, i, kind);
        if (rm_dupe) {
            int seen = 0;
            for (uint32_t j = 0u; j < n && !seen; j++) seen = pu_val_eq(kind, out[j], v);
            if (seen) continue;
        }
        out[n++] = v;
    }
    pu_ret_vals(ctx, kind, out, n);
    free(out);
}

static void pu_do_slice(PapyrusCtx *ctx, PUTypeKind kind) {
    uint32_t len = 0u;
    uint32_t arr = skse_ctx_arr(ctx, 0, &len);
    int32_t start = skse_ctx_int(ctx, 1, 0);
    int32_t end = skse_ctx_int(ctx, 2, -1);
    if (!arr || len == 0u) { pu_ret_vals(ctx, kind, NULL, 0u); return; }
    if (start < 0) start = 0;
    if (end < 0 || (uint32_t)end >= len) end = (int32_t)(len - 1u);
    if (start > end) { pu_ret_vals(ctx, kind, NULL, 0u); return; }
    uint32_t cnt = (uint32_t)(end - start + 1);
    PUVal *out = (PUVal *)malloc((size_t)cnt * sizeof(PUVal));
    if (out) {
        for (uint32_t i = 0u; i < cnt; i++) out[i] = pu_arr_val(ctx, arr, (uint32_t)start + i, kind);
    }
    pu_ret_vals(ctx, kind, out, out ? cnt : 0u);
    free(out);
}

static void pu_do_count(PapyrusCtx *ctx, PUTypeKind kind) {
    uint32_t len = 0u;
    uint32_t arr = skse_ctx_arr(ctx, 0, &len);
    PUVal eq = pu_arg_val(ctx, 1, kind);
    int32_t cnt = 0;
    for (uint32_t i = 0u; i < len; i++) {
        if (pu_val_eq(kind, pu_arr_val(ctx, arr, i, kind), eq)) cnt++;
    }
    skse_ctx_ret_int(ctx, cnt);
}

static void pu_do_matching(PapyrusCtx *ctx, PUTypeKind kind) {
    uint32_t len1 = 0u, len2 = 0u;
    uint32_t a1 = skse_ctx_arr(ctx, 0, &len1);
    uint32_t a2 = skse_ctx_arr(ctx, 1, &len2);
    PUVal *out = len1 ? (PUVal *)malloc((size_t)len1 * sizeof(PUVal)) : NULL;
    uint32_t n = 0u;
    for (uint32_t i = 0u; i < len1 && out; i++) {
        PUVal v = pu_arr_val(ctx, a1, i, kind);
        int in2 = 0;
        for (uint32_t j = 0u; j < len2 && !in2; j++) in2 = pu_val_eq(kind, v, pu_arr_val(ctx, a2, j, kind));
        if (!in2) continue;
        int seen = 0;
        for (uint32_t j = 0u; j < n && !seen; j++) seen = pu_val_eq(kind, out[j], v);
        if (!seen) out[n++] = v;
    }
    pu_ret_vals(ctx, kind, out, n);
    free(out);
}

static void pu_do_diff(PapyrusCtx *ctx, PUTypeKind kind) {
    uint32_t len1 = 0u, len2 = 0u;
    uint32_t a1 = skse_ctx_arr(ctx, 0, &len1);
    uint32_t a2 = skse_ctx_arr(ctx, 1, &len2);
    int both = skse_ctx_bool(ctx, 2, 0);
    int dupes = skse_ctx_bool(ctx, 3, 0);
    uint32_t maxn = len1 + (both ? len2 : 0u);
    PUVal *out = maxn ? (PUVal *)malloc((size_t)maxn * sizeof(PUVal)) : NULL;
    uint32_t n = 0u;
    for (uint32_t i = 0u; i < len1 && out; i++) {
        PUVal v = pu_arr_val(ctx, a1, i, kind);
        int in2 = 0;
        for (uint32_t j = 0u; j < len2 && !in2; j++) in2 = pu_val_eq(kind, v, pu_arr_val(ctx, a2, j, kind));
        if (in2) continue;
        if (!dupes) {
            int seen = 0;
            for (uint32_t j = 0u; j < n && !seen; j++) seen = pu_val_eq(kind, out[j], v);
            if (seen) continue;
        }
        out[n++] = v;
    }
    if (both) {
        for (uint32_t i = 0u; i < len2 && out; i++) {
            PUVal v = pu_arr_val(ctx, a2, i, kind);
            int in1 = 0;
            for (uint32_t j = 0u; j < len1 && !in1; j++) in1 = pu_val_eq(kind, v, pu_arr_val(ctx, a1, j, kind));
            if (in1) continue;
            if (!dupes) {
                int seen = 0;
                for (uint32_t j = 0u; j < n && !seen; j++) seen = pu_val_eq(kind, out[j], v);
                if (seen) continue;
            }
            out[n++] = v;
        }
    }
    pu_ret_vals(ctx, kind, out, n);
    free(out);
}

#define DEFINE_PU_TYPED_OPS(Suffix, Kind) \
    static void fn_PU_Arr_##Suffix(PapyrusCtx *c)      { pu_do_create(c, Kind); } \
    static void fn_PU_Resize_##Suffix(PapyrusCtx *c)   { pu_do_resize(c, Kind); } \
    static void fn_PU_Push_##Suffix(PapyrusCtx *c)     { pu_do_push(c, Kind); } \
    static void fn_PU_Remove_##Suffix(PapyrusCtx *c)   { pu_do_remove(c, Kind); } \
    static void fn_PU_RmDupe_##Suffix(PapyrusCtx *c)   { pu_do_removedupe(c, Kind); } \
    static void fn_PU_Merge_##Suffix(PapyrusCtx *c)    { pu_do_merge(c, Kind); } \
    static void fn_PU_Slice_##Suffix(PapyrusCtx *c)    { pu_do_slice(c, Kind); } \
    static void fn_PU_Count_##Suffix(PapyrusCtx *c)    { pu_do_count(c, Kind); } \
    static void fn_PU_Match_##Suffix(PapyrusCtx *c)    { pu_do_matching(c, Kind); } \
    static void fn_PU_Diff_##Suffix(PapyrusCtx *c)     { pu_do_diff(c, Kind); }

DEFINE_PU_TYPED_OPS(Int,    PU_T_INT)
DEFINE_PU_TYPED_OPS(Float,  PU_T_FLOAT)
DEFINE_PU_TYPED_OPS(String, PU_T_STRING)
DEFINE_PU_TYPED_OPS(Bool,   PU_T_BOOL)
DEFINE_PU_TYPED_OPS(Form,   PU_T_FORM)
DEFINE_PU_TYPED_OPS(Alias,  PU_T_ALIAS)
DEFINE_PU_TYPED_OPS(Actor,  PU_T_ACTOR)
DEFINE_PU_TYPED_OPS(ObjRef, PU_T_OBJREF)

static void fn_PU_ClearEmpty(PapyrusCtx *ctx) {
    uint32_t len = 0u;
    uint32_t arr = skse_ctx_arr(ctx, 0, &len);
    const char **out = len ? (const char **)malloc((size_t)len * sizeof(const char *)) : NULL;
    uint32_t n = 0u;
    for (uint32_t i = 0u; i < len && out; i++) {
        const char *s = skse_arr_str(arr, i);
        if (s && s[0]) out[n++] = s;
    }
    skse_ctx_ret_str_arr(ctx, out, n);
    free((void *)out);
}

static void fn_PU_ClearNone(PapyrusCtx *ctx) {
    uint32_t len = 0u;
    uint32_t arr = skse_ctx_arr(ctx, 0, &len);
    uint32_t *out = len ? (uint32_t *)malloc((size_t)len * sizeof(uint32_t)) : NULL;
    uint32_t n = 0u;
    for (uint32_t i = 0u; i < len && out; i++) {
        uint32_t f = skse_arr_form(ctx, arr, i);
        if (f) out[n++] = f;
    }
    skse_ctx_ret_form_arr(ctx, 0u, out, n);
    free(out);
}

// ---- In-Place Sorting ---------------------------------------------------------------------------

static int cmp_i_asc(const void *a, const void *b)  { int32_t x = *(const int32_t *)a, y = *(const int32_t *)b; return (x > y) - (x < y); }
static int cmp_i_desc(const void *a, const void *b) { return cmp_i_asc(b, a); }
static int cmp_f_asc(const void *a, const void *b)  { float x = *(const float *)a, y = *(const float *)b; return (x > y) - (x < y); }
static int cmp_f_desc(const void *a, const void *b) { return cmp_f_asc(b, a); }
static int cmp_s_asc(const void *a, const void *b)  { return strcasecmp(*(const char *const *)a, *(const char *const *)b); }
static int cmp_s_desc(const void *a, const void *b) { return strcasecmp(*(const char *const *)b, *(const char *const *)a); }

static void fn_PU_SortIntArray(PapyrusCtx *ctx) {
    uint32_t len = 0u;
    uint32_t arr = skse_ctx_arr(ctx, 0, &len);
    int desc = skse_ctx_bool(ctx, 1, 0);
    if (!arr || len < 2u) return;
    int32_t *tmp = (int32_t *)malloc(len * sizeof(int32_t));
    if (!tmp) return;
    for (uint32_t i = 0u; i < len; i++) tmp[i] = skse_arr_int(arr, i, 0);
    qsort(tmp, len, sizeof(int32_t), desc ? cmp_i_desc : cmp_i_asc);
    for (uint32_t i = 0u; i < len; i++) skse_arr_set_int(ctx, arr, i, tmp[i]);
    free(tmp);
}

static void fn_PU_SortFloatArray(PapyrusCtx *ctx) {
    uint32_t len = 0u;
    uint32_t arr = skse_ctx_arr(ctx, 0, &len);
    int desc = skse_ctx_bool(ctx, 1, 0);
    if (!arr || len < 2u) return;
    float *tmp = (float *)malloc(len * sizeof(float));
    if (!tmp) return;
    for (uint32_t i = 0u; i < len; i++) tmp[i] = skse_arr_float(arr, i, 0.0f);
    qsort(tmp, len, sizeof(float), desc ? cmp_f_desc : cmp_f_asc);
    for (uint32_t i = 0u; i < len; i++) skse_arr_set_float(ctx, arr, i, tmp[i]);
    free(tmp);
}

static void fn_PU_SortStringArray(PapyrusCtx *ctx) {
    uint32_t len = 0u;
    uint32_t arr = skse_ctx_arr(ctx, 0, &len);
    int desc = skse_ctx_bool(ctx, 1, 0);
    if (!arr || len < 2u) return;
    char **tmp = (char **)calloc(len, sizeof(char *));
    if (!tmp) return;
    for (uint32_t i = 0u; i < len; i++) {
        const char *s = skse_arr_str(arr, i);
        size_t n = strlen(s);
        tmp[i] = (char *)malloc(n + 1u);
        if (tmp[i]) memcpy(tmp[i], s, n + 1u);
    }
    qsort(tmp, len, sizeof(char *), desc ? cmp_s_desc : cmp_s_asc);
    for (uint32_t i = 0u; i < len; i++) {
        skse_arr_set_str(ctx, arr, i, tmp[i] ? tmp[i] : "");
        free(tmp[i]);
    }
    free(tmp);
}

// ---- ActorUtil Package Override Storage ---------------------------------------------------------

typedef struct {
    uint32_t actor_id;
    uint32_t package_id;
    int32_t  priority;
    int32_t  flags;
} AUPackageOverride;

static pthread_mutex_t g_au_lock = PTHREAD_MUTEX_INITIALIZER;
static AUPackageOverride *g_au_overrides;
static size_t g_au_count;
static size_t g_au_cap;

void skse_plugin_actorutil_reset(void) {
    pthread_mutex_lock(&g_au_lock);
    free(g_au_overrides);
    g_au_overrides = NULL;
    g_au_count = 0u;
    g_au_cap = 0u;
    pthread_mutex_unlock(&g_au_lock);
}

static void fn_AU_AddPackageOverride(PapyrusCtx *ctx) {
    uint32_t actor = skse_ctx_form(ctx, 0);
    uint32_t pkg   = skse_ctx_form(ctx, 1);
    int32_t  prio  = skse_ctx_int(ctx, 2, 30);
    int32_t  flags = skse_ctx_int(ctx, 3, 0);
    uint32_t aid = skse_form_id_of(actor);
    uint32_t pid = skse_form_id_of(pkg);
    if (!aid || !pid) return;

    pthread_mutex_lock(&g_au_lock);
    for (size_t i = 0u; i < g_au_count; i++) {
        if (g_au_overrides[i].actor_id == aid && g_au_overrides[i].package_id == pid) {
            g_au_overrides[i].priority = prio;
            g_au_overrides[i].flags = flags;
            pthread_mutex_unlock(&g_au_lock);
            return;
        }
    }
    if (g_au_count == g_au_cap) {
        size_t ncap = g_au_cap ? g_au_cap * 2u : 16u;
        AUPackageOverride *np = (AUPackageOverride *)realloc(g_au_overrides, ncap * sizeof(*np));
        if (!np) { pthread_mutex_unlock(&g_au_lock); return; }
        g_au_overrides = np;
        g_au_cap = ncap;
    }
    g_au_overrides[g_au_count++] = (AUPackageOverride){ aid, pid, prio, flags };
    pthread_mutex_unlock(&g_au_lock);
}

static void fn_AU_RemovePackageOverride(PapyrusCtx *ctx) {
    uint32_t aid = skse_form_id_of(skse_ctx_form(ctx, 0));
    uint32_t pid = skse_form_id_of(skse_ctx_form(ctx, 1));
    int removed = 0;
    pthread_mutex_lock(&g_au_lock);
    for (size_t i = 0u; i < g_au_count; i++) {
        if (g_au_overrides[i].actor_id == aid && g_au_overrides[i].package_id == pid) {
            g_au_overrides[i] = g_au_overrides[--g_au_count];
            removed = 1;
            break;
        }
    }
    pthread_mutex_unlock(&g_au_lock);
    skse_ctx_ret_bool(ctx, removed);
}

static void fn_AU_CountPackageOverride(PapyrusCtx *ctx) {
    uint32_t aid = skse_form_id_of(skse_ctx_form(ctx, 0));
    int32_t cnt = 0;
    pthread_mutex_lock(&g_au_lock);
    for (size_t i = 0u; i < g_au_count; i++) {
        if (g_au_overrides[i].actor_id == aid) cnt++;
    }
    pthread_mutex_unlock(&g_au_lock);
    skse_ctx_ret_int(ctx, cnt);
}

static void fn_AU_ClearPackageOverride(PapyrusCtx *ctx) {
    uint32_t aid = skse_form_id_of(skse_ctx_form(ctx, 0));
    int32_t removed = 0;
    pthread_mutex_lock(&g_au_lock);
    size_t i = 0u;
    while (i < g_au_count) {
        if (g_au_overrides[i].actor_id == aid) {
            g_au_overrides[i] = g_au_overrides[--g_au_count];
            removed++;
        } else {
            i++;
        }
    }
    pthread_mutex_unlock(&g_au_lock);
    skse_ctx_ret_int(ctx, removed);
}

static void fn_AU_RemoveAllPackageOverride(PapyrusCtx *ctx) {
    uint32_t pid = skse_form_id_of(skse_ctx_form(ctx, 0));
    int32_t removed = 0;
    pthread_mutex_lock(&g_au_lock);
    size_t i = 0u;
    while (i < g_au_count) {
        if (g_au_overrides[i].package_id == pid) {
            g_au_overrides[i] = g_au_overrides[--g_au_count];
            removed++;
        } else {
            i++;
        }
    }
    pthread_mutex_unlock(&g_au_lock);
    skse_ctx_ret_int(ctx, removed);
}

static void fn_AU_GetPackageOverride(PapyrusCtx *ctx) {
    uint32_t aid = skse_form_id_of(skse_ctx_form(ctx, 0));
    uint32_t best_pid = 0u;
    int32_t  best_prio = -2147483647 - 1;
    pthread_mutex_lock(&g_au_lock);
    for (size_t i = 0u; i < g_au_count; i++) {
        if (g_au_overrides[i].actor_id == aid && g_au_overrides[i].priority >= best_prio) {
            best_prio = g_au_overrides[i].priority;
            best_pid = g_au_overrides[i].package_id;
        }
    }
    pthread_mutex_unlock(&g_au_lock);
    skse_ctx_ret_form(ctx, best_pid ? skse_lookup_form_by_id(ctx->c, best_pid) : 0u);
}

// ---- Registration -------------------------------------------------------------------------------

typedef struct {
    const char *suffix;
    uint32_t    elem_type;
    uint32_t    arr_type;
    SKSEPapyrusFn fn_arr, fn_resize, fn_push, fn_rm, fn_rmdupe, fn_merge, fn_slice, fn_cnt, fn_match, fn_diff;
} PUTypeReg;

void skse_register_plugin_papyrusutil(CPU *c, uint32_t reg) {
    static const uint32_t a_s[]    = { SKSE_VM_STRING };
    static const uint32_t a_ss[]   = { SKSE_VM_STRING, SKSE_VM_STRING };
    static const uint32_t a_sas[]  = { SKSE_VM_STRING_ARR, SKSE_VM_STRING };
    static const uint32_t a_sa[]   = { SKSE_VM_STRING_ARR };
    static const uint32_t a_fa[]   = { SKSE_TYPE_FORM_ARR_MARKER };
    static const uint32_t a_iii[]  = { SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_INT };
    static const uint32_t a_fff[]  = { SKSE_VM_FLOAT, SKSE_VM_FLOAT, SKSE_VM_FLOAT };
    static const uint32_t a_bi[]   = { SKSE_VM_BOOL, SKSE_VM_INT };
    static const uint32_t a_bf[]   = { SKSE_VM_BOOL, SKSE_VM_FLOAT };
    static const uint32_t a_iab[]  = { SKSE_VM_INT_ARR, SKSE_VM_BOOL };
    static const uint32_t a_fab[]  = { SKSE_VM_FLOAT_ARR, SKSE_VM_BOOL };
    static const uint32_t a_sab[]  = { SKSE_VM_STRING_ARR, SKSE_VM_BOOL };
    static const uint32_t a_ias[]  = { SKSE_VM_INT_ARR };
    static const uint32_t a_fas[]  = { SKSE_VM_FLOAT_ARR };

    skse_reg_papyrus_fn(c, reg, "PapyrusUtil", "GetVersion",       1, SKSE_VM_INT,        0, NULL,  fn_PU_GetVersion);
    skse_reg_papyrus_fn(c, reg, "PapyrusUtil", "GetScriptVersion", 1, SKSE_VM_INT,        0, NULL,  fn_PU_GetScriptVersion);
    skse_reg_papyrus_fn(c, reg, "PapyrusUtil", "ClampInt",         1, SKSE_VM_INT,        3, a_iii, fn_PU_ClampInt);
    skse_reg_papyrus_fn(c, reg, "PapyrusUtil", "ClampFloat",       1, SKSE_VM_FLOAT,      3, a_fff, fn_PU_ClampFloat);
    skse_reg_papyrus_fn(c, reg, "PapyrusUtil", "WrapInt",          1, SKSE_VM_INT,        3, a_iii, fn_PU_WrapInt);
    skse_reg_papyrus_fn(c, reg, "PapyrusUtil", "WrapFloat",        1, SKSE_VM_FLOAT,      3, a_fff, fn_PU_WrapFloat);
    skse_reg_papyrus_fn(c, reg, "PapyrusUtil", "SignInt",          1, SKSE_VM_INT,        2, a_bi,  fn_PU_SignInt);
    skse_reg_papyrus_fn(c, reg, "PapyrusUtil", "SignFloat",        1, SKSE_VM_FLOAT,      2, a_bf,  fn_PU_SignFloat);
    skse_reg_papyrus_fn(c, reg, "PapyrusUtil", "AddValues",        1, SKSE_VM_FLOAT,      1, a_fas, fn_PU_AddValues);
    skse_reg_papyrus_fn(c, reg, "PapyrusUtil", "AddIntValues",     1, SKSE_VM_INT,        1, a_ias, fn_PU_AddIntValues);
    skse_reg_papyrus_fn(c, reg, "PapyrusUtil", "StringSplit",      1, SKSE_VM_STRING_ARR, 2, a_ss,  fn_PU_StringSplit);
    skse_reg_papyrus_fn(c, reg, "PapyrusUtil", "StringJoin",       1, SKSE_VM_STRING,     2, a_sas, fn_PU_StringJoin);
    skse_reg_papyrus_fn(c, reg, "PapyrusUtil", "ClearEmpty",       1, SKSE_VM_STRING_ARR, 1, a_sa,  fn_PU_ClearEmpty);
    skse_reg_papyrus_fn(c, reg, "PapyrusUtil", "ClearNone",        1, SKSE_TYPE_FORM_ARR_MARKER, 1, a_fa, fn_PU_ClearNone);
    skse_reg_papyrus_fn(c, reg, "PapyrusUtil", "SortIntArray",     1, SKSE_VM_NONE,       2, a_iab, fn_PU_SortIntArray);
    skse_reg_papyrus_fn(c, reg, "PapyrusUtil", "SortFloatArray",   1, SKSE_VM_NONE,       2, a_fab, fn_PU_SortFloatArray);
    skse_reg_papyrus_fn(c, reg, "PapyrusUtil", "SortStringArray",  1, SKSE_VM_NONE,       2, a_sab, fn_PU_SortStringArray);
    (void)a_s;

    const PUTypeReg types[] = {
        { "Int",    SKSE_VM_INT,                  SKSE_VM_INT_ARR,                  fn_PU_Arr_Int,    fn_PU_Resize_Int,    fn_PU_Push_Int,    fn_PU_Remove_Int,    fn_PU_RmDupe_Int,    fn_PU_Merge_Int,    fn_PU_Slice_Int,    fn_PU_Count_Int,    fn_PU_Match_Int,    fn_PU_Diff_Int },
        { "Float",  SKSE_VM_FLOAT,                SKSE_VM_FLOAT_ARR,                fn_PU_Arr_Float,  fn_PU_Resize_Float,  fn_PU_Push_Float,  fn_PU_Remove_Float,  fn_PU_RmDupe_Float,  fn_PU_Merge_Float,  fn_PU_Slice_Float,  fn_PU_Count_Float,  fn_PU_Match_Float,  fn_PU_Diff_Float },
        { "String", SKSE_VM_STRING,               SKSE_VM_STRING_ARR,               fn_PU_Arr_String, fn_PU_Resize_String, fn_PU_Push_String, fn_PU_Remove_String, fn_PU_RmDupe_String, fn_PU_Merge_String, fn_PU_Slice_String, fn_PU_Count_String, fn_PU_Match_String, fn_PU_Diff_String },
        { "Bool",   SKSE_VM_BOOL,                 SKSE_VM_BOOL_ARR,                 fn_PU_Arr_Bool,   fn_PU_Resize_Bool,   fn_PU_Push_Bool,   fn_PU_Remove_Bool,   fn_PU_RmDupe_Bool,   fn_PU_Merge_Bool,   fn_PU_Slice_Bool,   fn_PU_Count_Bool,   fn_PU_Match_Bool,   fn_PU_Diff_Bool },
        { "Form",   SKSE_TYPE_FORM_MARKER,        SKSE_TYPE_FORM_ARR_MARKER,        fn_PU_Arr_Form,   fn_PU_Resize_Form,   fn_PU_Push_Form,   fn_PU_Remove_Form,   fn_PU_RmDupe_Form,   fn_PU_Merge_Form,   fn_PU_Slice_Form,   fn_PU_Count_Form,   fn_PU_Match_Form,   fn_PU_Diff_Form },
        { "Alias",  SKSE_TYPE_CLASS_MARKER(SKSE_CLS_ALIAS), SKSE_TYPE_CLASS_ARR_MARKER(SKSE_CLS_ALIAS), fn_PU_Arr_Alias, fn_PU_Resize_Alias, fn_PU_Push_Alias, fn_PU_Remove_Alias, fn_PU_RmDupe_Alias, fn_PU_Merge_Alias, fn_PU_Slice_Alias, fn_PU_Count_Alias, fn_PU_Match_Alias, fn_PU_Diff_Alias },
        { "Actor",  SKSE_TYPE_TYPED_MARKER(0x3E), SKSE_TYPE_TYPED_ARR_MARKER(0x3E), fn_PU_Arr_Actor,  fn_PU_Resize_Actor,  fn_PU_Push_Actor,  fn_PU_Remove_Actor,  fn_PU_RmDupe_Actor,  fn_PU_Merge_Actor,  fn_PU_Slice_Actor,  fn_PU_Count_Actor,  fn_PU_Match_Actor,  fn_PU_Diff_Actor },
        { "ObjRef", SKSE_TYPE_TYPED_MARKER(0x3D), SKSE_TYPE_TYPED_ARR_MARKER(0x3D), fn_PU_Arr_ObjRef, fn_PU_Resize_ObjRef, fn_PU_Push_ObjRef, fn_PU_Remove_ObjRef, fn_PU_RmDupe_ObjRef, fn_PU_Merge_ObjRef, fn_PU_Slice_ObjRef, fn_PU_Count_ObjRef, fn_PU_Match_ObjRef, fn_PU_Diff_ObjRef },
    };

    static const char *const kArrNames[]    = { "IntArray", "FloatArray", "StringArray", "BoolArray", "FormArray", "AliasArray", "ActorArray", "ObjRefArray" };
    static const char *const kResizeNames[] = { "ResizeIntArray", "ResizeFloatArray", "ResizeStringArray", "ResizeBoolArray", "ResizeFormArray", "ResizeAliasArray", "ResizeActorArray", "ResizeObjRefArray" };
    static const char *const kPushNames[]   = { "PushInt", "PushFloat", "PushString", "PushBool", "PushForm", "PushAlias", "PushActor", "PushObjRef" };
    static const char *const kRemNames[]    = { "RemoveInt", "RemoveFloat", "RemoveString", "RemoveBool", "RemoveForm", "RemoveAlias", "RemoveActor", "RemoveObjRef" };
    static const char *const kRmDupNames[]  = { "RemoveDupeInt", "RemoveDupeFloat", "RemoveDupeString", "RemoveDupeBool", "RemoveDupeForm", "RemoveDupeAlias", "RemoveDupeActor", "RemoveDupeObjRef" };
    static const char *const kMergeNames[]  = { "MergeIntArray", "MergeFloatArray", "MergeStringArray", "MergeBoolArray", "MergeFormArray", "MergeAliasArray", "MergeActorArray", "MergeObjRefArray" };
    static const char *const kSliceNames[]  = { "SliceIntArray", "SliceFloatArray", "SliceStringArray", "SliceBoolArray", "SliceFormArray", "SliceAliasArray", "SliceActorArray", "SliceObjRefArray" };
    static const char *const kCountNames[]  = { "CountInt", "CountFloat", "CountString", "CountBool", "CountForm", "CountAlias", "CountActor", "CountObjRef" };
    static const char *const kMatchNames[]  = { "GetMatchingInt", "GetMatchingFloat", "GetMatchingString", "GetMatchingBool", "GetMatchingForm", "GetMatchingAlias", "GetMatchingActor", "GetMatchingObjRef" };
    static const char *const kDiffNames[]   = { "GetDiffInt", "GetDiffFloat", "GetDiffString", "GetDiffBool", "GetDiffForm", "GetDiffAlias", "GetDiffActor", "GetDiffObjRef" };

    for (size_t i = 0u; i < sizeof(types) / sizeof(types[0]); i++) {
        uint32_t et = types[i].elem_type, at = types[i].arr_type;
        uint32_t a_create[2] = { SKSE_VM_INT, et };
        uint32_t a_res[3]    = { at, SKSE_VM_INT, et };
        uint32_t a_push[2]   = { at, et };
        uint32_t a_one[1]    = { at };
        uint32_t a_merge[3]  = { at, at, SKSE_VM_BOOL };
        uint32_t a_slice[3]  = { at, SKSE_VM_INT, SKSE_VM_INT };
        uint32_t a_pair[2]   = { at, at };
        uint32_t a_diff[4]   = { at, at, SKSE_VM_BOOL, SKSE_VM_BOOL };

        skse_reg_papyrus_fn(c, reg, "PapyrusUtil", kArrNames[i],    1, at,          2, a_create, types[i].fn_arr);
        skse_reg_papyrus_fn(c, reg, "PapyrusUtil", kResizeNames[i], 1, at,          3, a_res,    types[i].fn_resize);
        skse_reg_papyrus_fn(c, reg, "PapyrusUtil", kPushNames[i],   1, at,          2, a_push,   types[i].fn_push);
        skse_reg_papyrus_fn(c, reg, "PapyrusUtil", kRemNames[i],    1, at,          2, a_push,   types[i].fn_rm);
        skse_reg_papyrus_fn(c, reg, "PapyrusUtil", kRmDupNames[i],  1, at,          1, a_one,    types[i].fn_rmdupe);
        skse_reg_papyrus_fn(c, reg, "PapyrusUtil", kMergeNames[i],  1, at,          3, a_merge,  types[i].fn_merge);
        skse_reg_papyrus_fn(c, reg, "PapyrusUtil", kSliceNames[i],  1, at,          3, a_slice,  types[i].fn_slice);
        skse_reg_papyrus_fn(c, reg, "PapyrusUtil", kCountNames[i],  1, SKSE_VM_INT, 2, a_push,   types[i].fn_cnt);
        skse_reg_papyrus_fn(c, reg, "PapyrusUtil", kMatchNames[i],  1, at,          2, a_pair,   types[i].fn_match);
        skse_reg_papyrus_fn(c, reg, "PapyrusUtil", kDiffNames[i],   1, at,          4, a_diff,   types[i].fn_diff);
        (void)types[i].suffix;
    }

    // ActorUtil
    static const uint32_t a_au_add[4] = {
        SKSE_TYPE_TYPED_MARKER(0x3Eu), SKSE_TYPE_TYPED_MARKER(0x4Fu), SKSE_VM_INT, SKSE_VM_INT
    };
    static const uint32_t a_au_ap[2] = {
        SKSE_TYPE_TYPED_MARKER(0x3Eu), SKSE_TYPE_TYPED_MARKER(0x4Fu)
    };
    static const uint32_t a_au_a[1] = { SKSE_TYPE_TYPED_MARKER(0x3Eu) };
    static const uint32_t a_au_p[1] = { SKSE_TYPE_TYPED_MARKER(0x4Fu) };

    skse_reg_papyrus_fn(c, reg, "ActorUtil", "AddPackageOverride",       1, SKSE_VM_NONE,                 4, a_au_add, fn_AU_AddPackageOverride);
    skse_reg_papyrus_fn(c, reg, "ActorUtil", "RemovePackageOverride",    1, SKSE_VM_BOOL,                 2, a_au_ap,  fn_AU_RemovePackageOverride);
    skse_reg_papyrus_fn(c, reg, "ActorUtil", "CountPackageOverride",     1, SKSE_VM_INT,                  1, a_au_a,   fn_AU_CountPackageOverride);
    skse_reg_papyrus_fn(c, reg, "ActorUtil", "ClearPackageOverride",     1, SKSE_VM_INT,                  1, a_au_a,   fn_AU_ClearPackageOverride);
    skse_reg_papyrus_fn(c, reg, "ActorUtil", "RemoveAllPackageOverride", 1, SKSE_VM_INT,                  1, a_au_p,   fn_AU_RemoveAllPackageOverride);
    skse_reg_papyrus_fn(c, reg, "ActorUtil", "GetPackageOverride",       1, SKSE_TYPE_TYPED_MARKER(0x4Fu),1, a_au_a,   fn_AU_GetPackageOverride);
}
