#include "skse_plugins.h"
#include "skse_papyrus.h"
#include "skse_papyrus_internal.h"
#include "skse_cosave.h"
#include "skse_json.h"
#include "skse_guest.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef enum {
    SU_INT = 0,
    SU_FLOAT = 1,
    SU_STRING = 2,
    SU_FORM = 3,
} SUDataType;

typedef struct {
    SKSEFormRef form;
    char       *key;
    int32_t     i;
    float       f;
    char       *s;
    SKSEFormRef fval;
} SUScalarEntry;

typedef struct {
    int32_t     i;
    float       f;
    char       *s;
    SKSEFormRef fval;
} SUListItem;

typedef struct {
    SKSEFormRef form;
    char       *key;
    SUListItem *items;
    size_t      len;
    size_t      cap;
} SUListEntry;

typedef struct {
    SUScalarEntry *items;
    size_t len, cap;
} SUScalarMap;

typedef struct {
    SUListEntry *items;
    size_t len, cap;
} SUListMap;

static pthread_mutex_t g_su_lock = PTHREAD_MUTEX_INITIALIZER;
static SUScalarMap g_su_scalars[4];
static SUListMap   g_su_lists[4];

static char *su_strdup(const char *s) {
    if (!s) s = "";
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1u);
    if (p) memcpy(p, s, n + 1u);
    return p;
}

static void su_scalar_free(SUScalarEntry *e) {
    free(e->key);
    free(e->s);
}

static void su_list_free(SUListEntry *e, SUDataType t) {
    free(e->key);
    if (t == SU_STRING) {
        for (size_t i = 0u; i < e->len; i++) free(e->items[i].s);
    }
    free(e->items);
}

void skse_plugin_storageutil_reset(void) {
    pthread_mutex_lock(&g_su_lock);
    for (int t = 0; t < 4; t++) {
        for (size_t i = 0u; i < g_su_scalars[t].len; i++) su_scalar_free(&g_su_scalars[t].items[i]);
        free(g_su_scalars[t].items);
        memset(&g_su_scalars[t], 0, sizeof(g_su_scalars[t]));

        for (size_t i = 0u; i < g_su_lists[t].len; i++) su_list_free(&g_su_lists[t].items[i], (SUDataType)t);
        free(g_su_lists[t].items);
        memset(&g_su_lists[t], 0, sizeof(g_su_lists[t]));
    }
    pthread_mutex_unlock(&g_su_lock);
}

static SUScalarEntry *su_scalar_find(SUScalarMap *m, const SKSEFormRef *obj, const char *key, size_t *out_idx) {
    if (!key || !key[0]) return NULL;
    for (size_t i = 0u; i < m->len; i++) {
        if (skse_formref_equal(&m->items[i].form, obj) && strcasecmp(m->items[i].key, key) == 0) {
            if (out_idx) *out_idx = i;
            return &m->items[i];
        }
    }
    return NULL;
}

static SUScalarEntry *su_scalar_upsert(SUScalarMap *m, const SKSEFormRef *obj, const char *key) {
    if (!key || !key[0]) return NULL;
    SUScalarEntry *e = su_scalar_find(m, obj, key, NULL);
    if (e) return e;
    if (m->len == m->cap) {
        size_t ncap = m->cap ? m->cap * 2u : 16u;
        SUScalarEntry *ni = (SUScalarEntry *)realloc(m->items, ncap * sizeof(*ni));
        if (!ni) return NULL;
        m->items = ni;
        m->cap = ncap;
    }
    e = &m->items[m->len++];
    memset(e, 0, sizeof(*e));
    e->form = *obj;
    e->key = su_strdup(key);
    return e;
}

static SUListEntry *su_list_find(SUListMap *m, const SKSEFormRef *obj, const char *key, size_t *out_idx) {
    if (!key || !key[0]) return NULL;
    for (size_t i = 0u; i < m->len; i++) {
        if (skse_formref_equal(&m->items[i].form, obj) && strcasecmp(m->items[i].key, key) == 0) {
            if (out_idx) *out_idx = i;
            return &m->items[i];
        }
    }
    return NULL;
}

static SUListEntry *su_list_upsert(SUListMap *m, const SKSEFormRef *obj, const char *key) {
    if (!key || !key[0]) return NULL;
    SUListEntry *e = su_list_find(m, obj, key, NULL);
    if (e) return e;
    if (m->len == m->cap) {
        size_t ncap = m->cap ? m->cap * 2u : 16u;
        SUListEntry *ni = (SUListEntry *)realloc(m->items, ncap * sizeof(*ni));
        if (!ni) return NULL;
        m->items = ni;
        m->cap = ncap;
    }
    e = &m->items[m->len++];
    memset(e, 0, sizeof(*e));
    e->form = *obj;
    e->key = su_strdup(key);
    return e;
}

static int su_list_item_eq(SUDataType t, const SUListItem *a, const SUListItem *b) {
    switch (t) {
    case SU_INT:    return a->i == b->i;
    case SU_FLOAT:  return fabsf(a->f - b->f) < 1e-6f;
    case SU_STRING: return strcasecmp(a->s ? a->s : "", b->s ? b->s : "") == 0;
    case SU_FORM:   return skse_formref_equal(&a->fval, &b->fval);
    }
    return 0;
}

static int su_list_append_raw(SUListEntry *e, SUDataType t, const SUListItem *it, int allow_dupe) {
    if (!allow_dupe) {
        for (size_t i = 0u; i < e->len; i++) {
            if (su_list_item_eq(t, &e->items[i], it)) return -1;
        }
    }
    if (e->len == e->cap) {
        size_t ncap = e->cap ? e->cap * 2u : 8u;
        SUListItem *ni = (SUListItem *)realloc(e->items, ncap * sizeof(*ni));
        if (!ni) return -1;
        e->items = ni;
        e->cap = ncap;
    }
    SUListItem copy = *it;
    if (t == SU_STRING) copy.s = su_strdup(it->s);
    int idx = (int)e->len;
    e->items[e->len++] = copy;
    return idx;
}

// ---- Scalar Papyrus Functions -------------------------------------------------------------------

static SKSEFormRef ctx_obj_key(PapyrusCtx *ctx, int idx) {
    return skse_formref_from_ptr(skse_ctx_form(ctx, idx));
}

static void fn_SU_SetIntValue(PapyrusCtx *ctx) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    int32_t val = skse_ctx_int(ctx, 2, 0);
    pthread_mutex_lock(&g_su_lock);
    SUScalarEntry *e = su_scalar_upsert(&g_su_scalars[SU_INT], &obj, key);
    if (e) e->i = val;
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_int(ctx, e ? val : 0);
}
static void fn_SU_SetFloatValue(PapyrusCtx *ctx) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    float val = skse_ctx_float(ctx, 2, 0.0f);
    pthread_mutex_lock(&g_su_lock);
    SUScalarEntry *e = su_scalar_upsert(&g_su_scalars[SU_FLOAT], &obj, key);
    if (e) e->f = val;
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_float(ctx, e ? val : 0.0f);
}
static void fn_SU_SetStringValue(PapyrusCtx *ctx) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    const char *val = skse_ctx_str(ctx, 2);
    pthread_mutex_lock(&g_su_lock);
    SUScalarEntry *e = su_scalar_upsert(&g_su_scalars[SU_STRING], &obj, key);
    if (e) { free(e->s); e->s = su_strdup(val); }
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_str(ctx, e ? val : "");
}
static void fn_SU_SetFormValue(PapyrusCtx *ctx) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    uint32_t fptr = skse_ctx_form(ctx, 2);
    SKSEFormRef fv = skse_formref_from_ptr(fptr);
    pthread_mutex_lock(&g_su_lock);
    SUScalarEntry *e = su_scalar_upsert(&g_su_scalars[SU_FORM], &obj, key);
    if (e) e->fval = fv;
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_form(ctx, e ? fptr : 0u);
}

static void fn_SU_GetIntValue(PapyrusCtx *ctx) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    int32_t def = skse_ctx_int(ctx, 2, 0);
    pthread_mutex_lock(&g_su_lock);
    SUScalarEntry *e = su_scalar_find(&g_su_scalars[SU_INT], &obj, key, NULL);
    int32_t res = e ? e->i : def;
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_int(ctx, res);
}
static void fn_SU_GetFloatValue(PapyrusCtx *ctx) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    float def = skse_ctx_float(ctx, 2, 0.0f);
    pthread_mutex_lock(&g_su_lock);
    SUScalarEntry *e = su_scalar_find(&g_su_scalars[SU_FLOAT], &obj, key, NULL);
    float res = e ? e->f : def;
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_float(ctx, res);
}
static void fn_SU_GetStringValue(PapyrusCtx *ctx) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    const char *def = skse_ctx_str(ctx, 2);
    char *copy = NULL;
    pthread_mutex_lock(&g_su_lock);
    SUScalarEntry *e = su_scalar_find(&g_su_scalars[SU_STRING], &obj, key, NULL);
    copy = su_strdup(e && e->s ? e->s : def);
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_str(ctx, copy ? copy : "");
    free(copy);
}
static void fn_SU_GetFormValue(PapyrusCtx *ctx) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    uint32_t def = skse_ctx_form(ctx, 2);
    SKSEFormRef fv = {0};
    int found = 0;
    pthread_mutex_lock(&g_su_lock);
    SUScalarEntry *e = su_scalar_find(&g_su_scalars[SU_FORM], &obj, key, NULL);
    if (e) { fv = e->fval; found = 1; }
    pthread_mutex_unlock(&g_su_lock);
    uint32_t res = found ? skse_formref_resolve_ptr(ctx->c, &fv) : def;
    skse_ctx_ret_form(ctx, res);
}

static void su_unset_scalar(PapyrusCtx *ctx, SUDataType t) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    int removed = 0;
    pthread_mutex_lock(&g_su_lock);
    size_t idx = 0u;
    if (su_scalar_find(&g_su_scalars[t], &obj, key, &idx)) {
        su_scalar_free(&g_su_scalars[t].items[idx]);
        g_su_scalars[t].items[idx] = g_su_scalars[t].items[--g_su_scalars[t].len];
        removed = 1;
    }
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_bool(ctx, removed);
}
static void su_has_scalar(PapyrusCtx *ctx, SUDataType t) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    pthread_mutex_lock(&g_su_lock);
    int has = su_scalar_find(&g_su_scalars[t], &obj, key, NULL) != NULL;
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_bool(ctx, has);
}

static void fn_SU_UnsetIntValue(PapyrusCtx *c)    { su_unset_scalar(c, SU_INT); }
static void fn_SU_UnsetFloatValue(PapyrusCtx *c)  { su_unset_scalar(c, SU_FLOAT); }
static void fn_SU_UnsetStringValue(PapyrusCtx *c) { su_unset_scalar(c, SU_STRING); }
static void fn_SU_UnsetFormValue(PapyrusCtx *c)   { su_unset_scalar(c, SU_FORM); }
static void fn_SU_HasIntValue(PapyrusCtx *c)      { su_has_scalar(c, SU_INT); }
static void fn_SU_HasFloatValue(PapyrusCtx *c)    { su_has_scalar(c, SU_FLOAT); }
static void fn_SU_HasStringValue(PapyrusCtx *c)   { su_has_scalar(c, SU_STRING); }
static void fn_SU_HasFormValue(PapyrusCtx *c)     { su_has_scalar(c, SU_FORM); }

static void fn_SU_PluckIntValue(PapyrusCtx *ctx) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    int32_t res = skse_ctx_int(ctx, 2, 0);
    pthread_mutex_lock(&g_su_lock);
    size_t idx = 0u;
    SUScalarEntry *e = su_scalar_find(&g_su_scalars[SU_INT], &obj, key, &idx);
    if (e) {
        res = e->i;
        su_scalar_free(e);
        g_su_scalars[SU_INT].items[idx] = g_su_scalars[SU_INT].items[--g_su_scalars[SU_INT].len];
    }
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_int(ctx, res);
}
static void fn_SU_PluckFloatValue(PapyrusCtx *ctx) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    float res = skse_ctx_float(ctx, 2, 0.0f);
    pthread_mutex_lock(&g_su_lock);
    size_t idx = 0u;
    SUScalarEntry *e = su_scalar_find(&g_su_scalars[SU_FLOAT], &obj, key, &idx);
    if (e) {
        res = e->f;
        su_scalar_free(e);
        g_su_scalars[SU_FLOAT].items[idx] = g_su_scalars[SU_FLOAT].items[--g_su_scalars[SU_FLOAT].len];
    }
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_float(ctx, res);
}
static void fn_SU_PluckStringValue(PapyrusCtx *ctx) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    char *res = NULL;
    pthread_mutex_lock(&g_su_lock);
    size_t idx = 0u;
    SUScalarEntry *e = su_scalar_find(&g_su_scalars[SU_STRING], &obj, key, &idx);
    if (e) {
        res = su_strdup(e->s);
        su_scalar_free(e);
        g_su_scalars[SU_STRING].items[idx] = g_su_scalars[SU_STRING].items[--g_su_scalars[SU_STRING].len];
    }
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_str(ctx, res ? res : skse_ctx_str(ctx, 2));
    free(res);
}
static void fn_SU_PluckFormValue(PapyrusCtx *ctx) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    uint32_t def = skse_ctx_form(ctx, 2);
    SKSEFormRef fv = {0};
    int found = 0;
    pthread_mutex_lock(&g_su_lock);
    size_t idx = 0u;
    SUScalarEntry *e = su_scalar_find(&g_su_scalars[SU_FORM], &obj, key, &idx);
    if (e) {
        fv = e->fval;
        found = 1;
        su_scalar_free(e);
        g_su_scalars[SU_FORM].items[idx] = g_su_scalars[SU_FORM].items[--g_su_scalars[SU_FORM].len];
    }
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_form(ctx, found ? skse_formref_resolve_ptr(ctx->c, &fv) : def);
}

static void fn_SU_AdjustIntValue(PapyrusCtx *ctx) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    int32_t amt = skse_ctx_int(ctx, 2, 0);
    pthread_mutex_lock(&g_su_lock);
    SUScalarEntry *e = su_scalar_upsert(&g_su_scalars[SU_INT], &obj, key);
    if (e) e->i += amt;
    int32_t res = e ? e->i : amt;
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_int(ctx, res);
}
static void fn_SU_AdjustFloatValue(PapyrusCtx *ctx) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    float amt = skse_ctx_float(ctx, 2, 0.0f);
    pthread_mutex_lock(&g_su_lock);
    SUScalarEntry *e = su_scalar_upsert(&g_su_scalars[SU_FLOAT], &obj, key);
    if (e) e->f += amt;
    float res = e ? e->f : amt;
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_float(ctx, res);
}

// ---- List Papyrus Functions ---------------------------------------------------------------------

static void fn_SU_ListAdd(PapyrusCtx *ctx, SUDataType t) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    int allow_dupe = skse_ctx_bool(ctx, 3, 1);
    SUListItem it;
    memset(&it, 0, sizeof(it));
    if (t == SU_INT)         it.i = skse_ctx_int(ctx, 2, 0);
    else if (t == SU_FLOAT)  it.f = skse_ctx_float(ctx, 2, 0.0f);
    else if (t == SU_STRING) it.s = (char *)skse_ctx_str(ctx, 2);
    else                     it.fval = skse_formref_from_ptr(skse_ctx_form(ctx, 2));

    pthread_mutex_lock(&g_su_lock);
    SUListEntry *e = su_list_upsert(&g_su_lists[t], &obj, key);
    int idx = e ? su_list_append_raw(e, t, &it, allow_dupe) : -1;
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_int(ctx, idx);
}

static void ret_su_list_item(PapyrusCtx *ctx, SUDataType t, const SUListItem *it, int ok) {
    switch (t) {
    case SU_INT:    skse_ctx_ret_int(ctx, ok ? it->i : 0); break;
    case SU_FLOAT:  skse_ctx_ret_float(ctx, ok ? it->f : 0.0f); break;
    case SU_STRING: skse_ctx_ret_str(ctx, (ok && it->s) ? it->s : ""); break;
    case SU_FORM:   skse_ctx_ret_form(ctx, ok ? skse_formref_resolve_ptr(ctx->c, &it->fval) : 0u); break;
    }
}

static void fn_SU_ListGet(PapyrusCtx *ctx, SUDataType t) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    int32_t idx = skse_ctx_int(ctx, 2, 0);
    SUListItem copy;
    memset(&copy, 0, sizeof(copy));
    int ok = 0;
    pthread_mutex_lock(&g_su_lock);
    SUListEntry *e = su_list_find(&g_su_lists[t], &obj, key, NULL);
    if (e && idx >= 0 && (size_t)idx < e->len) {
        copy = e->items[idx];
        if (t == SU_STRING) copy.s = su_strdup(copy.s);
        ok = 1;
    }
    pthread_mutex_unlock(&g_su_lock);
    ret_su_list_item(ctx, t, &copy, ok);
    if (ok && t == SU_STRING) free(copy.s);
}

static void fn_SU_ListSet(PapyrusCtx *ctx, SUDataType t) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    int32_t idx = skse_ctx_int(ctx, 2, 0);
    SUListItem written;
    memset(&written, 0, sizeof(written));
    int ok = 0;
    pthread_mutex_lock(&g_su_lock);
    SUListEntry *e = su_list_find(&g_su_lists[t], &obj, key, NULL);
    if (e && idx >= 0 && (size_t)idx < e->len) {
        ok = 1;
        if (t == SU_INT)         e->items[idx].i = skse_ctx_int(ctx, 3, 0);
        else if (t == SU_FLOAT)  e->items[idx].f = skse_ctx_float(ctx, 3, 0.0f);
        else if (t == SU_STRING) { free(e->items[idx].s); e->items[idx].s = su_strdup(skse_ctx_str(ctx, 3)); }
        else                     e->items[idx].fval = skse_formref_from_ptr(skse_ctx_form(ctx, 3));
        written = e->items[idx];
        if (t == SU_STRING) written.s = su_strdup(written.s);
    }
    pthread_mutex_unlock(&g_su_lock);
    ret_su_list_item(ctx, t, &written, ok);
    if (ok && t == SU_STRING) free(written.s);
}

static void fn_SU_ListPluck(PapyrusCtx *ctx, SUDataType t) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    int32_t idx = skse_ctx_int(ctx, 2, 0);
    SUListItem removed;
    memset(&removed, 0, sizeof(removed));
    int ok = 0;
    pthread_mutex_lock(&g_su_lock);
    SUListEntry *e = su_list_find(&g_su_lists[t], &obj, key, NULL);
    if (e && idx >= 0 && (size_t)idx < e->len) {
        ok = 1;
        removed = e->items[idx];
        if ((size_t)idx + 1u < e->len) {
            memmove(&e->items[idx], &e->items[idx + 1], (e->len - (size_t)idx - 1u) * sizeof(SUListItem));
        }
        e->len--;
    }
    pthread_mutex_unlock(&g_su_lock);
    if (ok) {
        ret_su_list_item(ctx, t, &removed, 1);
        if (t == SU_STRING) free(removed.s);
    } else {
        if (t == SU_INT)         skse_ctx_ret_int(ctx, skse_ctx_int(ctx, 3, 0));
        else if (t == SU_FLOAT)  skse_ctx_ret_float(ctx, skse_ctx_float(ctx, 3, 0.0f));
        else if (t == SU_STRING) skse_ctx_ret_str(ctx, skse_ctx_str(ctx, 3));
        else                     skse_ctx_ret_form(ctx, skse_ctx_form(ctx, 3));
    }
}

static void fn_SU_ListShiftPop(PapyrusCtx *ctx, SUDataType t, int is_pop) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    SUListItem item;
    memset(&item, 0, sizeof(item));
    int ok = 0;
    pthread_mutex_lock(&g_su_lock);
    SUListEntry *e = su_list_find(&g_su_lists[t], &obj, key, NULL);
    if (e && e->len > 0u) {
        ok = 1;
        size_t pos = is_pop ? (e->len - 1u) : 0u;
        item = e->items[pos];
        if (!is_pop && e->len > 1u) memmove(&e->items[0], &e->items[1], (e->len - 1u) * sizeof(SUListItem));
        e->len--;
    }
    pthread_mutex_unlock(&g_su_lock);
    ret_su_list_item(ctx, t, &item, ok);
    if (ok && t == SU_STRING) free(item.s);
}

static void fn_SU_IntListAdjust(PapyrusCtx *ctx) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    int32_t idx = skse_ctx_int(ctx, 2, 0);
    int32_t amt = skse_ctx_int(ctx, 3, 0);
    int32_t res = 0;
    pthread_mutex_lock(&g_su_lock);
    SUListEntry *e = su_list_find(&g_su_lists[SU_INT], &obj, key, NULL);
    if (e && idx >= 0 && (size_t)idx < e->len) {
        e->items[idx].i += amt;
        res = e->items[idx].i;
    }
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_int(ctx, res);
}

static void fn_SU_FloatListAdjust(PapyrusCtx *ctx) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    int32_t idx = skse_ctx_int(ctx, 2, 0);
    float amt = skse_ctx_float(ctx, 3, 0.0f);
    float res = 0.0f;
    pthread_mutex_lock(&g_su_lock);
    SUListEntry *e = su_list_find(&g_su_lists[SU_FLOAT], &obj, key, NULL);
    if (e && idx >= 0 && (size_t)idx < e->len) {
        e->items[idx].f += amt;
        res = e->items[idx].f;
    }
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_float(ctx, res);
}

static SUListItem ctx_su_val(PapyrusCtx *ctx, SUDataType t, int idx) {
    SUListItem it;
    memset(&it, 0, sizeof(it));
    if (t == SU_INT)         it.i = skse_ctx_int(ctx, idx, 0);
    else if (t == SU_FLOAT)  it.f = skse_ctx_float(ctx, idx, 0.0f);
    else if (t == SU_STRING) it.s = (char *)skse_ctx_str(ctx, idx);
    else                     it.fval = skse_formref_from_ptr(skse_ctx_form(ctx, idx));
    return it;
}

static void fn_SU_ListRemove(PapyrusCtx *ctx, SUDataType t) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    SUListItem val = ctx_su_val(ctx, t, 2);
    int all = skse_ctx_bool(ctx, 3, 1);
    int32_t removed = 0;
    pthread_mutex_lock(&g_su_lock);
    SUListEntry *e = su_list_find(&g_su_lists[t], &obj, key, NULL);
    if (e) {
        size_t i = 0u;
        while (i < e->len) {
            if (su_list_item_eq(t, &e->items[i], &val)) {
                if (t == SU_STRING) free(e->items[i].s);
                if (i + 1u < e->len) memmove(&e->items[i], &e->items[i + 1u], (e->len - i - 1u) * sizeof(SUListItem));
                e->len--;
                removed++;
                if (!all) break;
            } else {
                i++;
            }
        }
    }
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_int(ctx, removed);
}

static void fn_SU_ListInsert(PapyrusCtx *ctx, SUDataType t) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    int32_t idx = skse_ctx_int(ctx, 2, 0);
    SUListItem val = ctx_su_val(ctx, t, 3);
    int ok = 0;
    pthread_mutex_lock(&g_su_lock);
    SUListEntry *e = su_list_upsert(&g_su_lists[t], &obj, key);
    if (e && idx >= 0 && (size_t)idx <= e->len) {
        if (e->len == e->cap) {
            size_t ncap = e->cap ? e->cap * 2u : 8u;
            SUListItem *ni = (SUListItem *)realloc(e->items, ncap * sizeof(*ni));
            if (ni) { e->items = ni; e->cap = ncap; }
        }
        if (e->len < e->cap) {
            if ((size_t)idx < e->len) {
                memmove(&e->items[idx + 1], &e->items[idx], (e->len - (size_t)idx) * sizeof(SUListItem));
            }
            if (t == SU_STRING) val.s = su_strdup(val.s);
            e->items[idx] = val;
            e->len++;
            ok = 1;
        }
    }
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_bool(ctx, ok);
}

static void fn_SU_ListRemoveAt(PapyrusCtx *ctx, SUDataType t) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    int32_t idx = skse_ctx_int(ctx, 2, 0);
    int ok = 0;
    pthread_mutex_lock(&g_su_lock);
    SUListEntry *e = su_list_find(&g_su_lists[t], &obj, key, NULL);
    if (e && idx >= 0 && (size_t)idx < e->len) {
        if (t == SU_STRING) free(e->items[idx].s);
        if ((size_t)idx + 1u < e->len) {
            memmove(&e->items[idx], &e->items[idx + 1], (e->len - (size_t)idx - 1u) * sizeof(SUListItem));
        }
        e->len--;
        ok = 1;
    }
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_bool(ctx, ok);
}

static void fn_SU_ListClear(PapyrusCtx *ctx, SUDataType t) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    int32_t old = 0;
    pthread_mutex_lock(&g_su_lock);
    size_t idx = 0u;
    SUListEntry *e = su_list_find(&g_su_lists[t], &obj, key, &idx);
    if (e) {
        old = (int32_t)e->len;
        su_list_free(e, t);
        g_su_lists[t].items[idx] = g_su_lists[t].items[--g_su_lists[t].len];
    }
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_int(ctx, old);
}

static void fn_SU_ListCount(PapyrusCtx *ctx, SUDataType t) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    pthread_mutex_lock(&g_su_lock);
    SUListEntry *e = su_list_find(&g_su_lists[t], &obj, key, NULL);
    int32_t cnt = e ? (int32_t)e->len : 0;
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_int(ctx, cnt);
}

static void fn_SU_ListCountValue(PapyrusCtx *ctx, SUDataType t) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    SUListItem val = ctx_su_val(ctx, t, 2);
    int exclude = skse_ctx_bool(ctx, 3, 0);
    int32_t cnt = 0;
    pthread_mutex_lock(&g_su_lock);
    SUListEntry *e = su_list_find(&g_su_lists[t], &obj, key, NULL);
    if (e) {
        for (size_t i = 0u; i < e->len; i++) {
            int eq = su_list_item_eq(t, &e->items[i], &val);
            if ((exclude && !eq) || (!exclude && eq)) cnt++;
        }
    }
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_int(ctx, cnt);
}

static void fn_SU_ListFind(PapyrusCtx *ctx, SUDataType t) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    SUListItem val = ctx_su_val(ctx, t, 2);
    int32_t pos = -1;
    pthread_mutex_lock(&g_su_lock);
    SUListEntry *e = su_list_find(&g_su_lists[t], &obj, key, NULL);
    if (e) {
        for (size_t i = 0u; i < e->len; i++) {
            if (su_list_item_eq(t, &e->items[i], &val)) { pos = (int32_t)i; break; }
        }
    }
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_int(ctx, pos);
}

static void fn_SU_ListHas(PapyrusCtx *ctx, SUDataType t) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    SUListItem val = ctx_su_val(ctx, t, 2);
    int has = 0;
    pthread_mutex_lock(&g_su_lock);
    SUListEntry *e = su_list_find(&g_su_lists[t], &obj, key, NULL);
    if (e) {
        for (size_t i = 0u; i < e->len; i++) {
            if (su_list_item_eq(t, &e->items[i], &val)) { has = 1; break; }
        }
    }
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_bool(ctx, has);
}

static int su_cmp_int(const void *a, const void *b) {
    const SUListItem *x = a, *y = b;
    return (x->i > y->i) - (x->i < y->i);
}
static int su_cmp_flt(const void *a, const void *b) {
    const SUListItem *x = a, *y = b;
    return (x->f > y->f) - (x->f < y->f);
}
static int su_cmp_str(const void *a, const void *b) {
    const SUListItem *x = a, *y = b;
    return strcasecmp(x->s ? x->s : "", y->s ? y->s : "");
}
static int su_cmp_form(const void *a, const void *b) {
    const SUListItem *x = a, *y = b;
    uint32_t fx = skse_formref_resolve_id(&x->fval);
    uint32_t fy = skse_formref_resolve_id(&y->fval);
    return (fx > fy) - (fx < fy);
}

static void fn_SU_ListSort(PapyrusCtx *ctx, SUDataType t) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    pthread_mutex_lock(&g_su_lock);
    SUListEntry *e = su_list_find(&g_su_lists[t], &obj, key, NULL);
    if (e && e->len > 1u) {
        int (*cmp)(const void *, const void *) =
            (t == SU_INT) ? su_cmp_int :
            (t == SU_FLOAT) ? su_cmp_flt :
            (t == SU_STRING) ? su_cmp_str : su_cmp_form;
        qsort(e->items, e->len, sizeof(SUListItem), cmp);
    }
    pthread_mutex_unlock(&g_su_lock);
}

static void fn_SU_ListCopyOrSlice(PapyrusCtx *ctx, SUDataType t, int is_slice) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    uint32_t arr_len = 0u;
    uint32_t arr = skse_ctx_arr(ctx, 2, &arr_len);
    int32_t start = is_slice ? skse_ctx_int(ctx, 3, 0) : 0;
    if (!arr || arr_len == 0u || start < 0) {
        if (!is_slice) skse_ctx_ret_bool(ctx, 0);
        return;
    }

    pthread_mutex_lock(&g_su_lock);
    SUListEntry *e = su_list_find(&g_su_lists[t], &obj, key, NULL);
    if (!e || (size_t)start >= e->len) {
        pthread_mutex_unlock(&g_su_lock);
        if (!is_slice) skse_ctx_ret_bool(ctx, e != NULL);
        return;
    }
    size_t avail = e->len - (size_t)start;
    size_t copy_n = avail < arr_len ? avail : arr_len;
    SUListItem *tmp = copy_n ? (SUListItem *)calloc(copy_n, sizeof(SUListItem)) : NULL;
    if (tmp) {
        for (size_t i = 0u; i < copy_n; i++) {
            tmp[i] = e->items[(size_t)start + i];
            if (t == SU_STRING) tmp[i].s = su_strdup(tmp[i].s);
        }
    }
    pthread_mutex_unlock(&g_su_lock);

    if (tmp) {
        for (size_t i = 0u; i < copy_n; i++) {
            if (t == SU_INT)         skse_arr_set_int(ctx, arr, (uint32_t)i, tmp[i].i);
            else if (t == SU_FLOAT)  skse_arr_set_float(ctx, arr, (uint32_t)i, tmp[i].f);
            else if (t == SU_STRING) { skse_arr_set_str(ctx, arr, (uint32_t)i, tmp[i].s); free(tmp[i].s); }
            else                     skse_arr_set_form(ctx, arr, (uint32_t)i, skse_formref_resolve_ptr(ctx->c, &tmp[i].fval));
        }
        free(tmp);
    }
    if (!is_slice) skse_ctx_ret_bool(ctx, 1);
}

static void fn_SU_ListResize(PapyrusCtx *ctx, SUDataType t) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    int32_t to_len = skse_ctx_int(ctx, 2, 0);
    if (to_len < 0) to_len = 0;
    if (to_len > 4096) to_len = 4096;
    SUListItem filler = ctx_su_val(ctx, t, 3);
    pthread_mutex_lock(&g_su_lock);
    SUListEntry *e = su_list_upsert(&g_su_lists[t], &obj, key);
    if (e) {
        size_t target = (size_t)to_len;
        if (target < e->len) {
            if (t == SU_STRING) {
                for (size_t i = target; i < e->len; i++) free(e->items[i].s);
            }
            e->len = target;
        } else if (target > e->len) {
            if (target > e->cap) {
                SUListItem *ni = (SUListItem *)realloc(e->items, target * sizeof(SUListItem));
                if (ni) { e->items = ni; e->cap = target; }
            }
            while (e->len < target && e->len < e->cap) {
                SUListItem copy = filler;
                if (t == SU_STRING) copy.s = su_strdup(filler.s);
                e->items[e->len++] = copy;
            }
        }
    }
    int32_t res = e ? (int32_t)e->len : 0;
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_int(ctx, res);
}

static void fn_SU_ListToArray(PapyrusCtx *ctx, SUDataType t) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *key = skse_ctx_str(ctx, 1);
    pthread_mutex_lock(&g_su_lock);
    SUListEntry *e = su_list_find(&g_su_lists[t], &obj, key, NULL);
    size_t n = (e && e->len) ? e->len : 0u;
    if (n > 4096u) n = 4096u;
    SUListItem *snap = n ? (SUListItem *)calloc(n, sizeof(SUListItem)) : NULL;
    if (snap && e) {
        for (size_t i = 0u; i < n; i++) {
            snap[i] = e->items[i];
            if (t == SU_STRING) snap[i].s = su_strdup(snap[i].s);
        }
    }
    pthread_mutex_unlock(&g_su_lock);

    if (t == SU_INT) {
        int32_t *v = n ? (int32_t *)malloc(n * sizeof(int32_t)) : NULL;
        for (size_t i = 0u; i < n && v && snap; i++) v[i] = snap[i].i;
        skse_ctx_ret_int_arr(ctx, v, (uint32_t)n);
        free(v);
    } else if (t == SU_FLOAT) {
        float *v = n ? (float *)malloc(n * sizeof(float)) : NULL;
        for (size_t i = 0u; i < n && v && snap; i++) v[i] = snap[i].f;
        skse_ctx_ret_flt_arr(ctx, v, (uint32_t)n);
        free(v);
    } else if (t == SU_STRING) {
        const char **v = n ? (const char **)malloc(n * sizeof(const char *)) : NULL;
        for (size_t i = 0u; i < n && v && snap; i++) v[i] = snap[i].s ? snap[i].s : "";
        skse_ctx_ret_str_arr(ctx, v, (uint32_t)n);
        free((void *)v);
        if (snap) for (size_t i = 0u; i < n; i++) free(snap[i].s);
    } else {
        uint32_t *v = n ? (uint32_t *)malloc(n * sizeof(uint32_t)) : NULL;
        for (size_t i = 0u; i < n && v && snap; i++) v[i] = skse_formref_resolve_ptr(ctx->c, &snap[i].fval);
        skse_ctx_ret_form_arr(ctx, 0u, v, (uint32_t)n);
        free(v);
    }
    free(snap);
}

#define DEFINE_SU_LIST_WRAPPERS(Prefix, T) \
    static void fn_SU_##Prefix##ListAdd(PapyrusCtx *c)        { fn_SU_ListAdd(c, T); } \
    static void fn_SU_##Prefix##ListGet(PapyrusCtx *c)        { fn_SU_ListGet(c, T); } \
    static void fn_SU_##Prefix##ListSet(PapyrusCtx *c)        { fn_SU_ListSet(c, T); } \
    static void fn_SU_##Prefix##ListPluck(PapyrusCtx *c)      { fn_SU_ListPluck(c, T); } \
    static void fn_SU_##Prefix##ListShift(PapyrusCtx *c)      { fn_SU_ListShiftPop(c, T, 0); } \
    static void fn_SU_##Prefix##ListPop(PapyrusCtx *c)        { fn_SU_ListShiftPop(c, T, 1); } \
    static void fn_SU_##Prefix##ListRemove(PapyrusCtx *c)     { fn_SU_ListRemove(c, T); } \
    static void fn_SU_##Prefix##ListInsert(PapyrusCtx *c)     { fn_SU_ListInsert(c, T); } \
    static void fn_SU_##Prefix##ListRemoveAt(PapyrusCtx *c)   { fn_SU_ListRemoveAt(c, T); } \
    static void fn_SU_##Prefix##ListClear(PapyrusCtx *c)      { fn_SU_ListClear(c, T); } \
    static void fn_SU_##Prefix##ListCount(PapyrusCtx *c)      { fn_SU_ListCount(c, T); } \
    static void fn_SU_##Prefix##ListCountValue(PapyrusCtx *c) { fn_SU_ListCountValue(c, T); } \
    static void fn_SU_##Prefix##ListFind(PapyrusCtx *c)       { fn_SU_ListFind(c, T); } \
    static void fn_SU_##Prefix##ListHas(PapyrusCtx *c)        { fn_SU_ListHas(c, T); } \
    static void fn_SU_##Prefix##ListSort(PapyrusCtx *c)       { fn_SU_ListSort(c, T); } \
    static void fn_SU_##Prefix##ListSlice(PapyrusCtx *c)      { fn_SU_ListCopyOrSlice(c, T, 1); } \
    static void fn_SU_##Prefix##ListResize(PapyrusCtx *c)     { fn_SU_ListResize(c, T); } \
    static void fn_SU_##Prefix##ListCopy(PapyrusCtx *c)       { fn_SU_ListCopyOrSlice(c, T, 0); } \
    static void fn_SU_##Prefix##ListToArray(PapyrusCtx *c)    { fn_SU_ListToArray(c, T); }

DEFINE_SU_LIST_WRAPPERS(Int,    SU_INT)
DEFINE_SU_LIST_WRAPPERS(Float,  SU_FLOAT)
DEFINE_SU_LIST_WRAPPERS(String, SU_STRING)
DEFINE_SU_LIST_WRAPPERS(Form,   SU_FORM)

// ---- Bulk Clear / Count / Export / Import -------------------------------------------------------

static int starts_with_ci(const char *s, const char *prefix) {
    if (!prefix || !prefix[0]) return 1;
    size_t n = strlen(prefix);
    return strncasecmp(s, prefix, n) == 0;
}

static int32_t clear_scalar_prefix_locked(SUDataType t, const SKSEFormRef *only_obj, const char *prefix) {
    int32_t removed = 0;
    size_t i = 0u;
    while (i < g_su_scalars[t].len) {
        SUScalarEntry *e = &g_su_scalars[t].items[i];
        int match_obj = !only_obj || skse_formref_equal(&e->form, only_obj);
        if (match_obj && starts_with_ci(e->key, prefix)) {
            su_scalar_free(e);
            g_su_scalars[t].items[i] = g_su_scalars[t].items[--g_su_scalars[t].len];
            removed++;
        } else {
            i++;
        }
    }
    return removed;
}

static int32_t clear_list_prefix_locked(SUDataType t, const SKSEFormRef *only_obj, const char *prefix) {
    int32_t removed = 0;
    size_t i = 0u;
    while (i < g_su_lists[t].len) {
        SUListEntry *e = &g_su_lists[t].items[i];
        int match_obj = !only_obj || skse_formref_equal(&e->form, only_obj);
        if (match_obj && starts_with_ci(e->key, prefix)) {
            su_list_free(e, t);
            g_su_lists[t].items[i] = g_su_lists[t].items[--g_su_lists[t].len];
            removed++;
        } else {
            i++;
        }
    }
    return removed;
}

static void fn_SU_ClearAllPrefix(PapyrusCtx *ctx) {
    const char *prefix = skse_ctx_str(ctx, 0);
    int32_t total = 0;
    pthread_mutex_lock(&g_su_lock);
    for (int t = 0; t < 4; t++) {
        total += clear_scalar_prefix_locked((SUDataType)t, NULL, prefix);
        total += clear_list_prefix_locked((SUDataType)t, NULL, prefix);
    }
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_int(ctx, total);
}

static void fn_SU_ClearAllObjPrefix(PapyrusCtx *ctx) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    const char *prefix = skse_ctx_str(ctx, 1);
    int32_t total = 0;
    pthread_mutex_lock(&g_su_lock);
    for (int t = 0; t < 4; t++) {
        total += clear_scalar_prefix_locked((SUDataType)t, &obj, prefix);
        total += clear_list_prefix_locked((SUDataType)t, &obj, prefix);
    }
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_int(ctx, total);
}

#define DEFINE_SU_CLEAR_OBJ_PREFIX(Name, IsList, Type) \
    static void fn_SU_##Name(PapyrusCtx *ctx) { \
        SKSEFormRef obj = ctx_obj_key(ctx, 0); \
        const char *p = skse_ctx_str(ctx, 1); \
        pthread_mutex_lock(&g_su_lock); \
        int32_t n = IsList ? clear_list_prefix_locked(Type, &obj, p) \
                           : clear_scalar_prefix_locked(Type, &obj, p); \
        pthread_mutex_unlock(&g_su_lock); \
        skse_ctx_ret_int(ctx, n); \
    }

DEFINE_SU_CLEAR_OBJ_PREFIX(ClearObjIntPrefix,        0, SU_INT)
DEFINE_SU_CLEAR_OBJ_PREFIX(ClearObjFloatPrefix,      0, SU_FLOAT)
DEFINE_SU_CLEAR_OBJ_PREFIX(ClearObjStringPrefix,     0, SU_STRING)
DEFINE_SU_CLEAR_OBJ_PREFIX(ClearObjFormPrefix,       0, SU_FORM)
DEFINE_SU_CLEAR_OBJ_PREFIX(ClearObjIntListPrefix,    1, SU_INT)
DEFINE_SU_CLEAR_OBJ_PREFIX(ClearObjFloatListPrefix,  1, SU_FLOAT)
DEFINE_SU_CLEAR_OBJ_PREFIX(ClearObjStringListPrefix, 1, SU_STRING)
DEFINE_SU_CLEAR_OBJ_PREFIX(ClearObjFormListPrefix,   1, SU_FORM)

static void fn_SU_ClearAll(PapyrusCtx *ctx) {
    (void)ctx;
    skse_plugin_storageutil_reset();
}
static void fn_SU_ClearObj(PapyrusCtx *ctx) {
    SKSEFormRef obj = ctx_obj_key(ctx, 0);
    pthread_mutex_lock(&g_su_lock);
    for (int t = 0; t < 4; t++) {
        clear_scalar_prefix_locked((SUDataType)t, &obj, "");
        clear_list_prefix_locked((SUDataType)t, &obj, "");
    }
    pthread_mutex_unlock(&g_su_lock);
}
static void fn_SU_DebugCleanup(PapyrusCtx *ctx) {
    int32_t removed = 0;
    pthread_mutex_lock(&g_su_lock);
    for (int t = 0; t < 4; t++) {
        size_t i = 0u;
        while (i < g_su_scalars[t].len) {
            SUScalarEntry *e = &g_su_scalars[t].items[i];
            if (e->form.form_id != 0u && skse_formref_resolve_id(&e->form) == 0u) {
                su_scalar_free(e);
                g_su_scalars[t].items[i] = g_su_scalars[t].items[--g_su_scalars[t].len];
                removed++;
            } else i++;
        }
        i = 0u;
        while (i < g_su_lists[t].len) {
            SUListEntry *e = &g_su_lists[t].items[i];
            if (e->form.form_id != 0u && skse_formref_resolve_id(&e->form) == 0u) {
                su_list_free(e, (SUDataType)t);
                g_su_lists[t].items[i] = g_su_lists[t].items[--g_su_lists[t].len];
                removed++;
            } else i++;
        }
    }
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_int(ctx, removed);
}

#define DEFINE_SU_COUNT(Name, IsList, Type) \
    static void fn_SU_##Name(PapyrusCtx *ctx) { \
        pthread_mutex_lock(&g_su_lock); \
        int32_t n = IsList ? (int32_t)g_su_lists[Type].len : (int32_t)g_su_scalars[Type].len; \
        pthread_mutex_unlock(&g_su_lock); \
        skse_ctx_ret_int(ctx, n); \
    }

DEFINE_SU_COUNT(CountIntValue,    0, SU_INT)
DEFINE_SU_COUNT(CountFloatValue,  0, SU_FLOAT)
DEFINE_SU_COUNT(CountStringValue, 0, SU_STRING)
DEFINE_SU_COUNT(CountFormValue,   0, SU_FORM)
DEFINE_SU_COUNT(CountIntList,     1, SU_INT)
DEFINE_SU_COUNT(CountFloatList,   1, SU_FLOAT)
DEFINE_SU_COUNT(CountStringList,  1, SU_STRING)
DEFINE_SU_COUNT(CountFormList,    1, SU_FORM)

static void fn_SU_CountAll(PapyrusCtx *ctx) {
    int32_t total = 0;
    pthread_mutex_lock(&g_su_lock);
    for (int t = 0; t < 4; t++) {
        total += (int32_t)g_su_scalars[t].len + (int32_t)g_su_lists[t].len;
    }
    pthread_mutex_unlock(&g_su_lock);
    skse_ctx_ret_int(ctx, total);
}

// ---- Cosave & ImportFile / ExportFile JSON ------------------------------------------------------

static const char *const kSUScalarNames[4] = { "int", "float", "string", "form" };
static const char *const kSUListNames[4]   = { "intList", "floatList", "stringList", "formList" };

static SKSEJson *su_export_filtered(const char *restrict_key, int restrict_type,
                                    const SKSEFormRef *restrict_form, int restrict_global, int key_contains) {
    SKSEJson *root = skse_json_object();
    if (!root) return NULL;
    char formbuf[320];

    pthread_mutex_lock(&g_su_lock);
    for (int t = 0; t < 4; t++) {
        if (restrict_type >= 0 && restrict_type != t) continue;
        SKSEJson *arr = skse_json_array();
        for (size_t i = 0u; i < g_su_scalars[t].len; i++) {
            const SUScalarEntry *e = &g_su_scalars[t].items[i];
            if (restrict_global && e->form.form_id != 0u) continue;
            if (restrict_form && restrict_form->form_id != 0u && !skse_formref_equal(&e->form, restrict_form)) continue;
            if (restrict_key && restrict_key[0]) {
                if (key_contains ? (strcasestr(e->key, restrict_key) == NULL)
                                 : (strcasecmp(e->key, restrict_key) != 0)) continue;
            }
            SKSEJson *row = skse_json_object();
            if (e->form.form_id != 0u) {
                skse_formref_encode_pu(&e->form, formbuf, sizeof(formbuf));
                skse_json_obj_set(row, "form", skse_json_str(formbuf), 0);
            } else {
                skse_json_obj_set(row, "form", skse_json_str(""), 0);
            }
            skse_json_obj_set(row, "key", skse_json_str(e->key), 0);
            if (t == SU_INT)         skse_json_obj_set(row, "value", skse_json_int(e->i), 0);
            else if (t == SU_FLOAT)  skse_json_obj_set(row, "value", skse_json_float((double)e->f), 0);
            else if (t == SU_STRING) skse_json_obj_set(row, "value", skse_json_str(e->s), 0);
            else {
                skse_formref_encode_pu(&e->fval, formbuf, sizeof(formbuf));
                skse_json_obj_set(row, "value", skse_json_str(formbuf), 0);
            }
            skse_json_arr_push(arr, row);
        }
        skse_json_obj_set(root, kSUScalarNames[t], arr, 0);
    }

    for (int t = 0; t < 4; t++) {
        if (restrict_type >= 0 && restrict_type != (t + 4)) continue;
        SKSEJson *arr = skse_json_array();
        for (size_t i = 0u; i < g_su_lists[t].len; i++) {
            const SUListEntry *e = &g_su_lists[t].items[i];
            if (restrict_global && e->form.form_id != 0u) continue;
            if (restrict_form && restrict_form->form_id != 0u && !skse_formref_equal(&e->form, restrict_form)) continue;
            if (restrict_key && restrict_key[0]) {
                if (key_contains ? (strcasestr(e->key, restrict_key) == NULL)
                                 : (strcasecmp(e->key, restrict_key) != 0)) continue;
            }
            SKSEJson *row = skse_json_object();
            if (e->form.form_id != 0u) {
                skse_formref_encode_pu(&e->form, formbuf, sizeof(formbuf));
                skse_json_obj_set(row, "form", skse_json_str(formbuf), 0);
            } else {
                skse_json_obj_set(row, "form", skse_json_str(""), 0);
            }
            skse_json_obj_set(row, "key", skse_json_str(e->key), 0);
            SKSEJson *vals = skse_json_array();
            for (size_t j = 0u; j < e->len; j++) {
                if (t == SU_INT)         skse_json_arr_push(vals, skse_json_int(e->items[j].i));
                else if (t == SU_FLOAT)  skse_json_arr_push(vals, skse_json_float((double)e->items[j].f));
                else if (t == SU_STRING) skse_json_arr_push(vals, skse_json_str(e->items[j].s));
                else {
                    skse_formref_encode_pu(&e->items[j].fval, formbuf, sizeof(formbuf));
                    skse_json_arr_push(vals, skse_json_str(formbuf));
                }
            }
            skse_json_obj_set(row, "value", vals, 0);
            skse_json_arr_push(arr, row);
        }
        skse_json_obj_set(root, kSUListNames[t], arr, 0);
    }
    pthread_mutex_unlock(&g_su_lock);
    return root;
}

static void su_import_filtered(const SKSEJson *root, const char *restrict_key, int restrict_type,
                               const SKSEFormRef *restrict_form, int restrict_global, int key_contains) {
    if (!root || skse_json_type(root) != SKSE_JSON_OBJECT) return;
    pthread_mutex_lock(&g_su_lock);
    for (int t = 0; t < 4; t++) {
        if (restrict_type >= 0 && restrict_type != t) continue;
        SKSEJson *arr = skse_json_obj_get(root, kSUScalarNames[t], 1);
        size_t n = skse_json_arr_len(arr);
        for (size_t i = 0u; i < n; i++) {
            SKSEJson *row = skse_json_arr_get(arr, i);
            const char *fstr = skse_json_as_str(skse_json_obj_get(row, "form", 1), "");
            const char *key  = skse_json_as_str(skse_json_obj_get(row, "key", 1), "");
            SKSEJson   *jv   = skse_json_obj_get(row, "value", 1);
            if (!key[0] || !jv) continue;
            SKSEFormRef obj = {0};
            if (fstr[0]) skse_formref_decode_pu(fstr, &obj);
            if (restrict_global && obj.form_id != 0u) continue;
            if (restrict_form && restrict_form->form_id != 0u && !skse_formref_equal(&obj, restrict_form)) continue;
            if (restrict_key && restrict_key[0]) {
                if (key_contains ? (strcasestr(key, restrict_key) == NULL)
                                 : (strcasecmp(key, restrict_key) != 0)) continue;
            }
            SUScalarEntry *e = su_scalar_upsert(&g_su_scalars[t], &obj, key);
            if (!e) continue;
            if (t == SU_INT)         e->i = (int32_t)skse_json_as_int(jv, 0);
            else if (t == SU_FLOAT)  e->f = (float)skse_json_as_float(jv, 0.0);
            else if (t == SU_STRING) { free(e->s); e->s = su_strdup(skse_json_as_str(jv, "")); }
            else                     skse_formref_decode_pu(skse_json_as_str(jv, ""), &e->fval);
        }
    }

    for (int t = 0; t < 4; t++) {
        if (restrict_type >= 0 && restrict_type != (t + 4)) continue;
        SKSEJson *arr = skse_json_obj_get(root, kSUListNames[t], 1);
        size_t n = skse_json_arr_len(arr);
        for (size_t i = 0u; i < n; i++) {
            SKSEJson *row = skse_json_arr_get(arr, i);
            const char *fstr = skse_json_as_str(skse_json_obj_get(row, "form", 1), "");
            const char *key  = skse_json_as_str(skse_json_obj_get(row, "key", 1), "");
            SKSEJson   *vals = skse_json_obj_get(row, "value", 1);
            if (!key[0] || skse_json_type(vals) != SKSE_JSON_ARRAY) continue;
            SKSEFormRef obj = {0};
            if (fstr[0]) skse_formref_decode_pu(fstr, &obj);
            if (restrict_global && obj.form_id != 0u) continue;
            if (restrict_form && restrict_form->form_id != 0u && !skse_formref_equal(&obj, restrict_form)) continue;
            if (restrict_key && restrict_key[0]) {
                if (key_contains ? (strcasestr(key, restrict_key) == NULL)
                                 : (strcasecmp(key, restrict_key) != 0)) continue;
            }
            SUListEntry *e = su_list_upsert(&g_su_lists[t], &obj, key);
            if (!e) continue;
            if (t == SU_STRING) { for (size_t k = 0u; k < e->len; k++) free(e->items[k].s); }
            e->len = 0u;
            size_t vn = skse_json_arr_len(vals);
            for (size_t j = 0u; j < vn; j++) {
                SKSEJson *el = skse_json_arr_get(vals, j);
                SUListItem it;
                memset(&it, 0, sizeof(it));
                if (t == SU_INT)         it.i = (int32_t)skse_json_as_int(el, 0);
                else if (t == SU_FLOAT)  it.f = (float)skse_json_as_float(el, 0.0);
                else if (t == SU_STRING) it.s = (char *)skse_json_as_str(el, "");
                else                     skse_formref_decode_pu(skse_json_as_str(el, ""), &it.fval);
                su_list_append_raw(e, (SUDataType)t, &it, 1);
            }
        }
    }
    pthread_mutex_unlock(&g_su_lock);
}

SKSEJson *skse_storageutil_export_json(void) {
    return su_export_filtered(NULL, -1, NULL, 0, 0);
}

void skse_storageutil_import_json(const SKSEJson *root) {
    su_import_filtered(root, NULL, -1, NULL, 0, 0);
}

static int su_build_export_path(const char *file_name, char *out, size_t out_sz) {
    char rel[512];
    if (skse_sanitize_rel_path(file_name, rel, sizeof(rel)) != 0) return -1;
    char docs[768];
    skse_host_user_docs_dir(docs, sizeof(docs));
    size_t rl = strlen(rel);
    int has_json = (rl >= 5u && strcasecmp(rel + rl - 5u, ".json") == 0);
    if (snprintf(out, out_sz, "%s/My Games/Skyrim/SKSE/Plugins/StorageUtilData/%s%s",
                 docs, rel, has_json ? "" : ".json") >= (int)out_sz) {
        return -1;
    }
    return 0;
}

static void fn_SU_FileExists(PapyrusCtx *ctx) {
    char path[1400];
    int exists = 0;
    if (su_build_export_path(skse_ctx_str(ctx, 0), path, sizeof(path)) == 0) {
        FILE *fp = fopen(path, "rb");
        if (fp) { fclose(fp); exists = 1; }
    }
    skse_ctx_ret_bool(ctx, exists);
}

static void fn_SU_ImportFile(PapyrusCtx *ctx) {
    char path[1400];
    if (su_build_export_path(skse_ctx_str(ctx, 0), path, sizeof(path)) != 0) {
        skse_ctx_ret_bool(ctx, 0);
        return;
    }
    SKSEJson *root = skse_json_load_file(path, NULL, 0u);
    if (!root) { skse_ctx_ret_bool(ctx, 0); return; }
    const char *rkey = skse_ctx_str(ctx, 1);
    int rtype = skse_ctx_int(ctx, 2, -1);
    SKSEFormRef rform = skse_formref_from_ptr(skse_ctx_form(ctx, 3));
    int rglob = skse_ctx_bool(ctx, 4, 0);
    int kcont = skse_ctx_bool(ctx, 5, 0);
    su_import_filtered(root, rkey, rtype, rform.form_id ? &rform : NULL, rglob, kcont);
    skse_json_free(root);
    skse_ctx_ret_bool(ctx, 1);
}

static void fn_SU_ExportFile(PapyrusCtx *ctx) {
    char path[1400];
    if (su_build_export_path(skse_ctx_str(ctx, 0), path, sizeof(path)) != 0) {
        skse_ctx_ret_bool(ctx, 0);
        return;
    }
    const char *rkey = skse_ctx_str(ctx, 1);
    int rtype = skse_ctx_int(ctx, 2, -1);
    SKSEFormRef rform = skse_formref_from_ptr(skse_ctx_form(ctx, 3));
    int rglob = skse_ctx_bool(ctx, 4, 0);
    int kcont = skse_ctx_bool(ctx, 5, 0);
    int append = skse_ctx_bool(ctx, 6, 1);

    SKSEJson *root = su_export_filtered(rkey, rtype, rform.form_id ? &rform : NULL, rglob, kcont);
    if (!root) { skse_ctx_ret_bool(ctx, 0); return; }
    if (append) {
        SKSEJson *existing = skse_json_load_file(path, NULL, 0u);
        if (existing && skse_json_type(existing) == SKSE_JSON_OBJECT) {
            for (size_t i = 0u; i < skse_json_obj_len(existing); i++) {
                const char *sec = skse_json_obj_key_at(existing, i);
                SKSEJson *earr = skse_json_obj_val_at(existing, i);
                SKSEJson *narr = skse_json_obj_get(root, sec, 0);
                if (narr && skse_json_type(earr) == SKSE_JSON_ARRAY) {
                    size_t ne = skse_json_arr_len(earr);
                    for (size_t j = 0u; j < ne; j++) {
                        SKSEJson *c = skse_json_clone(skse_json_arr_get(earr, j));
                        if (c) skse_json_arr_push(narr, c);
                    }
                }
            }
        }
        skse_json_free(existing);
    }
    int ok = (skse_json_save_file(path, root, 1) == 0);
    skse_json_free(root);
    skse_ctx_ret_bool(ctx, ok);
}

// ---- Registration -------------------------------------------------------------------------------

typedef struct {
    const char *prefix;
    uint32_t    val_type;
    uint32_t    arr_type;
    SKSEPapyrusFn add, get, set, pluck, shift, pop, rm, ins, rmat, clr, cnt, cntval, find, has, sort, slice, resize, copy, toarr;
} SUListReg;

void skse_register_plugin_storageutil(CPU *c, uint32_t reg) {
    static const uint32_t a_s[]   = { SKSE_VM_STRING };
    static const uint32_t a_fs[]  = { SKSE_TYPE_FORM_MARKER, SKSE_VM_STRING };
    static const uint32_t a_f[]   = { SKSE_TYPE_FORM_MARKER };
    static const uint32_t a_fsi[] = { SKSE_TYPE_FORM_MARKER, SKSE_VM_STRING, SKSE_VM_INT };
    static const uint32_t a_fsf[] = { SKSE_TYPE_FORM_MARKER, SKSE_VM_STRING, SKSE_VM_FLOAT };
    static const uint32_t a_fss[] = { SKSE_TYPE_FORM_MARKER, SKSE_VM_STRING, SKSE_VM_STRING };
    static const uint32_t a_fsF[] = { SKSE_TYPE_FORM_MARKER, SKSE_VM_STRING, SKSE_TYPE_FORM_MARKER };
    static const uint32_t a_fsii[]= { SKSE_TYPE_FORM_MARKER, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT };
    static const uint32_t a_fsif[]= { SKSE_TYPE_FORM_MARKER, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_FLOAT };
    static const uint32_t a_imp[] = { SKSE_VM_STRING, SKSE_VM_STRING, SKSE_VM_INT, SKSE_TYPE_FORM_MARKER, SKSE_VM_BOOL, SKSE_VM_BOOL };
    static const uint32_t a_exp[] = { SKSE_VM_STRING, SKSE_VM_STRING, SKSE_VM_INT, SKSE_TYPE_FORM_MARKER, SKSE_VM_BOOL, SKSE_VM_BOOL, SKSE_VM_BOOL };

    // Scalars
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "SetIntValue",      1, SKSE_VM_INT,           3, a_fsi, fn_SU_SetIntValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "SetFloatValue",    1, SKSE_VM_FLOAT,         3, a_fsf, fn_SU_SetFloatValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "SetStringValue",   1, SKSE_VM_STRING,        3, a_fss, fn_SU_SetStringValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "SetFormValue",     1, SKSE_TYPE_FORM_MARKER, 3, a_fsF, fn_SU_SetFormValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "GetIntValue",      1, SKSE_VM_INT,           3, a_fsi, fn_SU_GetIntValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "GetFloatValue",    1, SKSE_VM_FLOAT,         3, a_fsf, fn_SU_GetFloatValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "GetStringValue",   1, SKSE_VM_STRING,        3, a_fss, fn_SU_GetStringValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "GetFormValue",     1, SKSE_TYPE_FORM_MARKER, 3, a_fsF, fn_SU_GetFormValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "UnsetIntValue",    1, SKSE_VM_BOOL,          2, a_fs,  fn_SU_UnsetIntValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "UnsetFloatValue",  1, SKSE_VM_BOOL,          2, a_fs,  fn_SU_UnsetFloatValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "UnsetStringValue", 1, SKSE_VM_BOOL,          2, a_fs,  fn_SU_UnsetStringValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "UnsetFormValue",   1, SKSE_VM_BOOL,          2, a_fs,  fn_SU_UnsetFormValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "HasIntValue",      1, SKSE_VM_BOOL,          2, a_fs,  fn_SU_HasIntValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "HasFloatValue",    1, SKSE_VM_BOOL,          2, a_fs,  fn_SU_HasFloatValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "HasStringValue",   1, SKSE_VM_BOOL,          2, a_fs,  fn_SU_HasStringValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "HasFormValue",     1, SKSE_VM_BOOL,          2, a_fs,  fn_SU_HasFormValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "PluckIntValue",    1, SKSE_VM_INT,           3, a_fsi, fn_SU_PluckIntValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "PluckFloatValue",  1, SKSE_VM_FLOAT,         3, a_fsf, fn_SU_PluckFloatValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "PluckStringValue", 1, SKSE_VM_STRING,        3, a_fss, fn_SU_PluckStringValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "PluckFormValue",   1, SKSE_TYPE_FORM_MARKER, 3, a_fsF, fn_SU_PluckFormValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "AdjustIntValue",   1, SKSE_VM_INT,           3, a_fsi, fn_SU_AdjustIntValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "AdjustFloatValue", 1, SKSE_VM_FLOAT,         3, a_fsf, fn_SU_AdjustFloatValue);

    skse_reg_papyrus_fn(c, reg, "StorageUtil", "IntListAdjust",   1, SKSE_VM_INT,   4, a_fsii, fn_SU_IntListAdjust);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "FloatListAdjust", 1, SKSE_VM_FLOAT, 4, a_fsif, fn_SU_FloatListAdjust);

    const SUListReg lregs[4] = {
        { "Int",    SKSE_VM_INT,           SKSE_VM_INT_ARR,           fn_SU_IntListAdd,    fn_SU_IntListGet,    fn_SU_IntListSet,    fn_SU_IntListPluck,    fn_SU_IntListShift,    fn_SU_IntListPop,    fn_SU_IntListRemove,    fn_SU_IntListInsert,    fn_SU_IntListRemoveAt,    fn_SU_IntListClear,    fn_SU_IntListCount,    fn_SU_IntListCountValue,    fn_SU_IntListFind,    fn_SU_IntListHas,    fn_SU_IntListSort,    fn_SU_IntListSlice,    fn_SU_IntListResize,    fn_SU_IntListCopy,    fn_SU_IntListToArray },
        { "Float",  SKSE_VM_FLOAT,         SKSE_VM_FLOAT_ARR,         fn_SU_FloatListAdd,  fn_SU_FloatListGet,  fn_SU_FloatListSet,  fn_SU_FloatListPluck,  fn_SU_FloatListShift,  fn_SU_FloatListPop,  fn_SU_FloatListRemove,  fn_SU_FloatListInsert,  fn_SU_FloatListRemoveAt,  fn_SU_FloatListClear,  fn_SU_FloatListCount,  fn_SU_FloatListCountValue,  fn_SU_FloatListFind,  fn_SU_FloatListHas,  fn_SU_FloatListSort,  fn_SU_FloatListSlice,  fn_SU_FloatListResize,  fn_SU_FloatListCopy,  fn_SU_FloatListToArray },
        { "String", SKSE_VM_STRING,        SKSE_VM_STRING_ARR,        fn_SU_StringListAdd, fn_SU_StringListGet, fn_SU_StringListSet, fn_SU_StringListPluck, fn_SU_StringListShift, fn_SU_StringListPop, fn_SU_StringListRemove, fn_SU_StringListInsert, fn_SU_StringListRemoveAt, fn_SU_StringListClear, fn_SU_StringListCount, fn_SU_StringListCountValue, fn_SU_StringListFind, fn_SU_StringListHas, fn_SU_StringListSort, fn_SU_StringListSlice, fn_SU_StringListResize, fn_SU_StringListCopy, fn_SU_StringListToArray },
        { "Form",   SKSE_TYPE_FORM_MARKER, SKSE_TYPE_FORM_ARR_MARKER, fn_SU_FormListAdd,   fn_SU_FormListGet,   fn_SU_FormListSet,   fn_SU_FormListPluck,   fn_SU_FormListShift,   fn_SU_FormListPop,   fn_SU_FormListRemove,   fn_SU_FormListInsert,   fn_SU_FormListRemoveAt,   fn_SU_FormListClear,   fn_SU_FormListCount,   fn_SU_FormListCountValue,   fn_SU_FormListFind,   fn_SU_FormListHas,   fn_SU_FormListSort,   fn_SU_FormListSlice,   fn_SU_FormListResize,   fn_SU_FormListCopy,   fn_SU_FormListToArray },
    };

    for (int t = 0; t < 4; t++) {
        uint32_t vt = lregs[t].val_type, at = lregs[t].arr_type;
        const char *p = lregs[t].prefix;
        char nm[64];
        uint32_t a_add[4]   = { SKSE_TYPE_FORM_MARKER, SKSE_VM_STRING, vt, SKSE_VM_BOOL };
        uint32_t a_get[3]   = { SKSE_TYPE_FORM_MARKER, SKSE_VM_STRING, SKSE_VM_INT };
        uint32_t a_set[4]   = { SKSE_TYPE_FORM_MARKER, SKSE_VM_STRING, SKSE_VM_INT, vt };
        uint32_t a_plk[4]   = { SKSE_TYPE_FORM_MARKER, SKSE_VM_STRING, SKSE_VM_INT, vt };
        uint32_t a_find[3]  = { SKSE_TYPE_FORM_MARKER, SKSE_VM_STRING, vt };
        uint32_t a_slc[4]   = { SKSE_TYPE_FORM_MARKER, SKSE_VM_STRING, at, SKSE_VM_INT };
        uint32_t a_res[4]   = { SKSE_TYPE_FORM_MARKER, SKSE_VM_STRING, SKSE_VM_INT, vt };
        uint32_t a_cpy[3]   = { SKSE_TYPE_FORM_MARKER, SKSE_VM_STRING, at };

        // Store string literals persistently? reg_fn only stores const char* pointer directly,
        // so pass static literal names per type.
        static const char *const kNames[4][19] = {
            { "IntListAdd","IntListGet","IntListSet","IntListPluck","IntListShift","IntListPop","IntListRemove","IntListInsert","IntListRemoveAt","IntListClear","IntListCount","IntListCountValue","IntListFind","IntListHas","IntListSort","IntListSlice","IntListResize","IntListCopy","IntListToArray" },
            { "FloatListAdd","FloatListGet","FloatListSet","FloatListPluck","FloatListShift","FloatListPop","FloatListRemove","FloatListInsert","FloatListRemoveAt","FloatListClear","FloatListCount","FloatListCountValue","FloatListFind","FloatListHas","FloatListSort","FloatListSlice","FloatListResize","FloatListCopy","FloatListToArray" },
            { "StringListAdd","StringListGet","StringListSet","StringListPluck","StringListShift","StringListPop","StringListRemove","StringListInsert","StringListRemoveAt","StringListClear","StringListCount","StringListCountValue","StringListFind","StringListHas","StringListSort","StringListSlice","StringListResize","StringListCopy","StringListToArray" },
            { "FormListAdd","FormListGet","FormListSet","FormListPluck","FormListShift","FormListPop","FormListRemove","FormListInsert","FormListRemoveAt","FormListClear","FormListCount","FormListCountValue","FormListFind","FormListHas","FormListSort","FormListSlice","FormListResize","FormListCopy","FormListToArray" },
        };
        (void)p; (void)nm;
        skse_reg_papyrus_fn(c, reg, "StorageUtil", kNames[t][0],  1, SKSE_VM_INT,  4, a_add,  lregs[t].add);
        skse_reg_papyrus_fn(c, reg, "StorageUtil", kNames[t][1],  1, vt,           3, a_get,  lregs[t].get);
        skse_reg_papyrus_fn(c, reg, "StorageUtil", kNames[t][2],  1, vt,           4, a_set,  lregs[t].set);
        skse_reg_papyrus_fn(c, reg, "StorageUtil", kNames[t][3],  1, vt,           4, a_plk,  lregs[t].pluck);
        skse_reg_papyrus_fn(c, reg, "StorageUtil", kNames[t][4],  1, vt,           2, a_fs,   lregs[t].shift);
        skse_reg_papyrus_fn(c, reg, "StorageUtil", kNames[t][5],  1, vt,           2, a_fs,   lregs[t].pop);
        skse_reg_papyrus_fn(c, reg, "StorageUtil", kNames[t][6],  1, SKSE_VM_INT,  4, a_add,  lregs[t].rm);
        skse_reg_papyrus_fn(c, reg, "StorageUtil", kNames[t][7],  1, SKSE_VM_BOOL, 4, a_set,  lregs[t].ins);
        skse_reg_papyrus_fn(c, reg, "StorageUtil", kNames[t][8],  1, SKSE_VM_BOOL, 3, a_get,  lregs[t].rmat);
        skse_reg_papyrus_fn(c, reg, "StorageUtil", kNames[t][9],  1, SKSE_VM_INT,  2, a_fs,   lregs[t].clr);
        skse_reg_papyrus_fn(c, reg, "StorageUtil", kNames[t][10], 1, SKSE_VM_INT,  2, a_fs,   lregs[t].cnt);
        skse_reg_papyrus_fn(c, reg, "StorageUtil", kNames[t][11], 1, SKSE_VM_INT,  4, a_add,  lregs[t].cntval);
        skse_reg_papyrus_fn(c, reg, "StorageUtil", kNames[t][12], 1, SKSE_VM_INT,  3, a_find, lregs[t].find);
        skse_reg_papyrus_fn(c, reg, "StorageUtil", kNames[t][13], 1, SKSE_VM_BOOL, 3, a_find, lregs[t].has);
        skse_reg_papyrus_fn(c, reg, "StorageUtil", kNames[t][14], 1, SKSE_VM_NONE, 2, a_fs,   lregs[t].sort);
        skse_reg_papyrus_fn(c, reg, "StorageUtil", kNames[t][15], 1, SKSE_VM_NONE, 4, a_slc,  lregs[t].slice);
        skse_reg_papyrus_fn(c, reg, "StorageUtil", kNames[t][16], 1, SKSE_VM_INT,  4, a_res,  lregs[t].resize);
        skse_reg_papyrus_fn(c, reg, "StorageUtil", kNames[t][17], 1, SKSE_VM_BOOL, 3, a_cpy,  lregs[t].copy);
        skse_reg_papyrus_fn(c, reg, "StorageUtil", kNames[t][18], 1, at,           2, a_fs,   lregs[t].toarr);
    }

    // Cleanup, Counts, Export/Import
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "ClearAllPrefix",           1, SKSE_VM_INT,  1, a_s,  fn_SU_ClearAllPrefix);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "ClearAllObjPrefix",        1, SKSE_VM_INT,  2, a_fs, fn_SU_ClearAllObjPrefix);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "ClearObjIntPrefix",        1, SKSE_VM_INT,  2, a_fs, fn_SU_ClearObjIntPrefix);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "ClearObjFloatPrefix",      1, SKSE_VM_INT,  2, a_fs, fn_SU_ClearObjFloatPrefix);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "ClearObjStringPrefix",     1, SKSE_VM_INT,  2, a_fs, fn_SU_ClearObjStringPrefix);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "ClearObjFormPrefix",       1, SKSE_VM_INT,  2, a_fs, fn_SU_ClearObjFormPrefix);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "ClearObjIntListPrefix",    1, SKSE_VM_INT,  2, a_fs, fn_SU_ClearObjIntListPrefix);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "ClearObjFloatListPrefix",  1, SKSE_VM_INT,  2, a_fs, fn_SU_ClearObjFloatListPrefix);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "ClearObjStringListPrefix", 1, SKSE_VM_INT,  2, a_fs, fn_SU_ClearObjStringListPrefix);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "ClearObjFormListPrefix",   1, SKSE_VM_INT,  2, a_fs, fn_SU_ClearObjFormListPrefix);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "ClearAll",                 1, SKSE_VM_NONE, 0, NULL, fn_SU_ClearAll);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "ClearObj",                 1, SKSE_VM_NONE, 1, a_f,  fn_SU_ClearObj);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "DebugCleanup",             1, SKSE_VM_INT,  0, NULL, fn_SU_DebugCleanup);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "CountIntValue",            1, SKSE_VM_INT,  0, NULL, fn_SU_CountIntValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "CountFloatValue",          1, SKSE_VM_INT,  0, NULL, fn_SU_CountFloatValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "CountStringValue",         1, SKSE_VM_INT,  0, NULL, fn_SU_CountStringValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "CountFormValue",           1, SKSE_VM_INT,  0, NULL, fn_SU_CountFormValue);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "CountIntList",             1, SKSE_VM_INT,  0, NULL, fn_SU_CountIntList);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "CountFloatList",           1, SKSE_VM_INT,  0, NULL, fn_SU_CountFloatList);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "CountStringList",          1, SKSE_VM_INT,  0, NULL, fn_SU_CountStringList);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "CountFormList",            1, SKSE_VM_INT,  0, NULL, fn_SU_CountFormList);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "CountAll",                 1, SKSE_VM_INT,  0, NULL, fn_SU_CountAll);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "FileExists",               1, SKSE_VM_BOOL, 1, a_s,   fn_SU_FileExists);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "ImportFile",               1, SKSE_VM_BOOL, 6, a_imp, fn_SU_ImportFile);
    skse_reg_papyrus_fn(c, reg, "StorageUtil", "ExportFile",               1, SKSE_VM_BOOL, 7, a_exp, fn_SU_ExportFile);
}
