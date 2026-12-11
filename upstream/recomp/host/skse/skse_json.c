#include "skse_json.h"
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

typedef struct {
    char     *key;
    SKSEJson *val;
} SKSEJsonKV;

struct SKSEJson {
    SKSEJsonType type;
    union {
        int     b;
        int64_t i;
        double  f;
        char   *s;
        struct {
            SKSEJson **items;
            size_t     len;
            size_t     cap;
        } arr;
        struct {
            SKSEJsonKV *entries;
            size_t      len;
            size_t      cap;
        } obj;
    } u;
};

static char *json_strdup(const char *s) {
    if (!s) s = "";
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1u);
    if (p) memcpy(p, s, n + 1u);
    return p;
}

static SKSEJson *json_alloc(SKSEJsonType t) {
    SKSEJson *v = (SKSEJson *)calloc(1, sizeof(SKSEJson));
    if (v) v->type = t;
    return v;
}

SKSEJson *skse_json_null(void)  { return json_alloc(SKSE_JSON_NULL); }
SKSEJson *skse_json_bool(int b) { SKSEJson *v = json_alloc(SKSE_JSON_BOOL); if (v) v->u.b = b ? 1 : 0; return v; }
SKSEJson *skse_json_int(int64_t i) { SKSEJson *v = json_alloc(SKSE_JSON_INT); if (v) v->u.i = i; return v; }
SKSEJson *skse_json_float(double f) { SKSEJson *v = json_alloc(SKSE_JSON_FLOAT); if (v) v->u.f = f; return v; }
SKSEJson *skse_json_array(void) { return json_alloc(SKSE_JSON_ARRAY); }
SKSEJson *skse_json_object(void) { return json_alloc(SKSE_JSON_OBJECT); }

SKSEJson *skse_json_str(const char *s) {
    SKSEJson *v = json_alloc(SKSE_JSON_STRING);
    if (!v) return NULL;
    v->u.s = json_strdup(s);
    if (!v->u.s) { free(v); return NULL; }
    return v;
}

void skse_json_free(SKSEJson *v) {
    if (!v) return;
    switch (v->type) {
    case SKSE_JSON_STRING:
        free(v->u.s);
        break;
    case SKSE_JSON_ARRAY:
        for (size_t i = 0; i < v->u.arr.len; i++) skse_json_free(v->u.arr.items[i]);
        free(v->u.arr.items);
        break;
    case SKSE_JSON_OBJECT:
        for (size_t i = 0; i < v->u.obj.len; i++) {
            free(v->u.obj.entries[i].key);
            skse_json_free(v->u.obj.entries[i].val);
        }
        free(v->u.obj.entries);
        break;
    default:
        break;
    }
    free(v);
}

SKSEJson *skse_json_clone(const SKSEJson *v) {
    if (!v) return NULL;
    switch (v->type) {
    case SKSE_JSON_NULL:   return skse_json_null();
    case SKSE_JSON_BOOL:   return skse_json_bool(v->u.b);
    case SKSE_JSON_INT:    return skse_json_int(v->u.i);
    case SKSE_JSON_FLOAT:  return skse_json_float(v->u.f);
    case SKSE_JSON_STRING: return skse_json_str(v->u.s);
    case SKSE_JSON_ARRAY: {
        SKSEJson *a = skse_json_array();
        if (!a) return NULL;
        for (size_t i = 0; i < v->u.arr.len; i++) {
            SKSEJson *c = skse_json_clone(v->u.arr.items[i]);
            if (!c || skse_json_arr_push(a, c) != 0) {
                skse_json_free(c);
                skse_json_free(a);
                return NULL;
            }
        }
        return a;
    }
    case SKSE_JSON_OBJECT: {
        SKSEJson *o = skse_json_object();
        if (!o) return NULL;
        for (size_t i = 0; i < v->u.obj.len; i++) {
            SKSEJson *c = skse_json_clone(v->u.obj.entries[i].val);
            if (!c || skse_json_obj_set(o, v->u.obj.entries[i].key, c, 0) != 0) {
                skse_json_free(c);
                skse_json_free(o);
                return NULL;
            }
        }
        return o;
    }
    }
    return NULL;
}

SKSEJsonType skse_json_type(const SKSEJson *v) { return v ? v->type : SKSE_JSON_NULL; }

int skse_json_as_bool(const SKSEJson *v, int def) {
    if (!v) return def;
    if (v->type == SKSE_JSON_BOOL) return v->u.b != 0;
    if (v->type == SKSE_JSON_INT) return v->u.i != 0;
    if (v->type == SKSE_JSON_FLOAT) return v->u.f != 0.0;
    return def;
}

int64_t skse_json_as_int(const SKSEJson *v, int64_t def) {
    if (!v) return def;
    if (v->type == SKSE_JSON_INT) return v->u.i;
    if (v->type == SKSE_JSON_FLOAT) return (int64_t)v->u.f;
    if (v->type == SKSE_JSON_BOOL) return v->u.b ? 1 : 0;
    return def;
}

double skse_json_as_float(const SKSEJson *v, double def) {
    if (!v) return def;
    if (v->type == SKSE_JSON_FLOAT) return v->u.f;
    if (v->type == SKSE_JSON_INT) return (double)v->u.i;
    if (v->type == SKSE_JSON_BOOL) return v->u.b ? 1.0 : 0.0;
    return def;
}

const char *skse_json_as_str(const SKSEJson *v, const char *def) {
    if (!v || v->type != SKSE_JSON_STRING || !v->u.s) return def;
    return v->u.s;
}

size_t skse_json_arr_len(const SKSEJson *arr) {
    return (arr && arr->type == SKSE_JSON_ARRAY) ? arr->u.arr.len : 0u;
}

SKSEJson *skse_json_arr_get(const SKSEJson *arr, size_t idx) {
    if (!arr || arr->type != SKSE_JSON_ARRAY || idx >= arr->u.arr.len) return NULL;
    return arr->u.arr.items[idx];
}

int skse_json_arr_insert(SKSEJson *arr, size_t idx, SKSEJson *child) {
    if (!arr || arr->type != SKSE_JSON_ARRAY || !child || idx > arr->u.arr.len) return -1;
    if (arr->u.arr.len == arr->u.arr.cap) {
        size_t ncap = arr->u.arr.cap ? arr->u.arr.cap * 2u : 8u;
        SKSEJson **ni = (SKSEJson **)realloc(arr->u.arr.items, ncap * sizeof(SKSEJson *));
        if (!ni) return -1;
        arr->u.arr.items = ni;
        arr->u.arr.cap = ncap;
    }
    if (idx < arr->u.arr.len) {
        memmove(&arr->u.arr.items[idx + 1u], &arr->u.arr.items[idx],
                (arr->u.arr.len - idx) * sizeof(SKSEJson *));
    }
    arr->u.arr.items[idx] = child;
    arr->u.arr.len++;
    return 0;
}

int skse_json_arr_push(SKSEJson *arr, SKSEJson *child) {
    return arr ? skse_json_arr_insert(arr, arr->u.arr.len, child) : -1;
}

int skse_json_arr_set(SKSEJson *arr, size_t idx, SKSEJson *child) {
    if (!arr || arr->type != SKSE_JSON_ARRAY || !child || idx >= arr->u.arr.len) return -1;
    skse_json_free(arr->u.arr.items[idx]);
    arr->u.arr.items[idx] = child;
    return 0;
}

int skse_json_arr_remove(SKSEJson *arr, size_t idx) {
    if (!arr || arr->type != SKSE_JSON_ARRAY || idx >= arr->u.arr.len) return -1;
    skse_json_free(arr->u.arr.items[idx]);
    if (idx + 1u < arr->u.arr.len) {
        memmove(&arr->u.arr.items[idx], &arr->u.arr.items[idx + 1u],
                (arr->u.arr.len - idx - 1u) * sizeof(SKSEJson *));
    }
    arr->u.arr.len--;
    return 0;
}

void skse_json_arr_clear(SKSEJson *arr) {
    if (!arr || arr->type != SKSE_JSON_ARRAY) return;
    for (size_t i = 0; i < arr->u.arr.len; i++) skse_json_free(arr->u.arr.items[i]);
    arr->u.arr.len = 0;
}

size_t skse_json_obj_len(const SKSEJson *obj) {
    return (obj && obj->type == SKSE_JSON_OBJECT) ? obj->u.obj.len : 0u;
}

const char *skse_json_obj_key_at(const SKSEJson *obj, size_t idx) {
    if (!obj || obj->type != SKSE_JSON_OBJECT || idx >= obj->u.obj.len) return NULL;
    return obj->u.obj.entries[idx].key;
}

SKSEJson *skse_json_obj_val_at(const SKSEJson *obj, size_t idx) {
    if (!obj || obj->type != SKSE_JSON_OBJECT || idx >= obj->u.obj.len) return NULL;
    return obj->u.obj.entries[idx].val;
}

static size_t obj_find_idx(const SKSEJson *obj, const char *key, int ci) {
    if (!obj || obj->type != SKSE_JSON_OBJECT || !key) return (size_t)-1;
    for (size_t i = 0; i < obj->u.obj.len; i++) {
        int eq = ci ? (strcasecmp(obj->u.obj.entries[i].key, key) == 0)
                    : (strcmp(obj->u.obj.entries[i].key, key) == 0);
        if (eq) return i;
    }
    return (size_t)-1;
}

SKSEJson *skse_json_obj_get(const SKSEJson *obj, const char *key, int ci) {
    size_t idx = obj_find_idx(obj, key, ci);
    return (idx != (size_t)-1) ? obj->u.obj.entries[idx].val : NULL;
}

int skse_json_obj_set(SKSEJson *obj, const char *key, SKSEJson *val, int ci) {
    if (!obj || obj->type != SKSE_JSON_OBJECT || !key || !val) return -1;
    size_t idx = obj_find_idx(obj, key, ci);
    if (idx != (size_t)-1) {
        skse_json_free(obj->u.obj.entries[idx].val);
        obj->u.obj.entries[idx].val = val;
        return 0;
    }
    if (obj->u.obj.len == obj->u.obj.cap) {
        size_t ncap = obj->u.obj.cap ? obj->u.obj.cap * 2u : 8u;
        SKSEJsonKV *ne = (SKSEJsonKV *)realloc(obj->u.obj.entries, ncap * sizeof(SKSEJsonKV));
        if (!ne) return -1;
        obj->u.obj.entries = ne;
        obj->u.obj.cap = ncap;
    }
    char *nk = json_strdup(key);
    if (!nk) return -1;
    obj->u.obj.entries[obj->u.obj.len].key = nk;
    obj->u.obj.entries[obj->u.obj.len].val = val;
    obj->u.obj.len++;
    return 0;
}

int skse_json_obj_remove(SKSEJson *obj, const char *key, int ci) {
    size_t idx = obj_find_idx(obj, key, ci);
    if (idx == (size_t)-1) return -1;
    free(obj->u.obj.entries[idx].key);
    skse_json_free(obj->u.obj.entries[idx].val);
    if (idx + 1u < obj->u.obj.len) {
        memmove(&obj->u.obj.entries[idx], &obj->u.obj.entries[idx + 1u],
                (obj->u.obj.len - idx - 1u) * sizeof(SKSEJsonKV));
    }
    obj->u.obj.len--;
    return 0;
}

void skse_json_obj_clear(SKSEJson *obj) {
    if (!obj || obj->type != SKSE_JSON_OBJECT) return;
    for (size_t i = 0; i < obj->u.obj.len; i++) {
        free(obj->u.obj.entries[i].key);
        skse_json_free(obj->u.obj.entries[i].val);
    }
    obj->u.obj.len = 0;
}

// ---- Parser -------------------------------------------------------------------------------------

typedef struct {
    const char *p;
    char       *err;
    size_t      err_sz;
    int         depth;
} JParser;

static void jp_err(JParser *jp, const char *msg) {
    if (jp->err && jp->err_sz && !jp->err[0]) snprintf(jp->err, jp->err_sz, "%s", msg);
}

static void jp_skip_ws(JParser *jp) {
    while (*jp->p == ' ' || *jp->p == '\t' || *jp->p == '\r' || *jp->p == '\n') jp->p++;
}

static int parse_hex4(const char *p, uint32_t *out) {
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        unsigned char c = (unsigned char)p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (uint32_t)(c - 'A' + 10);
        else return -1;
    }
    *out = v;
    return 0;
}

static void buf_append_utf8(char **buf, size_t *len, size_t *cap, uint32_t cp) {
    char tmp[4];
    size_t n = 0;
    if (cp <= 0x7Fu) { tmp[0] = (char)cp; n = 1; }
    else if (cp <= 0x7FFu) { tmp[0] = (char)(0xC0u | (cp >> 6)); tmp[1] = (char)(0x80u | (cp & 0x3Fu)); n = 2; }
    else if (cp <= 0xFFFFu) {
        tmp[0] = (char)(0xE0u | (cp >> 12));
        tmp[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        tmp[2] = (char)(0x80u | (cp & 0x3Fu));
        n = 3;
    } else {
        tmp[0] = (char)(0xF0u | (cp >> 18));
        tmp[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        tmp[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        tmp[3] = (char)(0x80u | (cp & 0x3Fu));
        n = 4;
    }
    if (*len + n + 1u > *cap) {
        size_t ncap = *cap ? *cap * 2u : 64u;
        while (ncap < *len + n + 1u) ncap *= 2u;
        char *nb = (char *)realloc(*buf, ncap);
        if (!nb) return;
        *buf = nb;
        *cap = ncap;
    }
    memcpy(*buf + *len, tmp, n);
    *len += n;
    (*buf)[*len] = '\0';
}

static char *jp_parse_raw_string(JParser *jp) {
    if (*jp->p != '"') { jp_err(jp, "expected '\"'"); return NULL; }
    jp->p++;
    size_t cap = 64u, len = 0u;
    char *buf = (char *)malloc(cap);
    if (!buf) return NULL;
    buf[0] = '\0';
    while (*jp->p && *jp->p != '"') {
        unsigned char ch = (unsigned char)*jp->p;
        if (ch < 0x20u) { jp_err(jp, "unescaped control character in string"); free(buf); return NULL; }
        if (ch == '\\') {
            jp->p++;
            char esc = *jp->p;
            if (!esc) { jp_err(jp, "unterminated escape sequence"); free(buf); return NULL; }
            jp->p++;
            switch (esc) {
            case '"':  case '\\': case '/': buf_append_utf8(&buf, &len, &cap, (unsigned char)esc); break;
            case 'b':  buf_append_utf8(&buf, &len, &cap, '\b'); break;
            case 'f':  buf_append_utf8(&buf, &len, &cap, '\f'); break;
            case 'n':  buf_append_utf8(&buf, &len, &cap, '\n'); break;
            case 'r':  buf_append_utf8(&buf, &len, &cap, '\r'); break;
            case 't':  buf_append_utf8(&buf, &len, &cap, '\t'); break;
            case 'u': {
                uint32_t u1 = 0;
                if (parse_hex4(jp->p, &u1) != 0) { jp_err(jp, "invalid \\uXXXX escape"); free(buf); return NULL; }
                jp->p += 4;
                if (u1 >= 0xD800u && u1 <= 0xDBFFu && jp->p[0] == '\\' && jp->p[1] == 'u') {
                    uint32_t u2 = 0;
                    if (parse_hex4(jp->p + 2, &u2) == 0 && u2 >= 0xDC00u && u2 <= 0xDFFFu) {
                        jp->p += 6;
                        u1 = 0x10000u + (((u1 - 0xD800u) << 10) | (u2 - 0xDC00u));
                    }
                }
                buf_append_utf8(&buf, &len, &cap, u1);
                break;
            }
            default:
                jp_err(jp, "invalid escape character");
                free(buf);
                return NULL;
            }
        } else {
            if (len + 2u > cap) {
                size_t ncap = cap * 2u;
                char *nb = (char *)realloc(buf, ncap);
                if (!nb) { free(buf); return NULL; }
                buf = nb;
                cap = ncap;
            }
            buf[len++] = (char)ch;
            buf[len] = '\0';
            jp->p++;
        }
    }
    if (*jp->p != '"') { jp_err(jp, "unterminated string"); free(buf); return NULL; }
    jp->p++;
    return buf;
}

static SKSEJson *jp_parse_value(JParser *jp);

static SKSEJson *jp_parse_number(JParser *jp) {
    const char *start = jp->p;
    if (*jp->p == '-') jp->p++;
    if (*jp->p == '0') {
        jp->p++;
    } else if (*jp->p >= '1' && *jp->p <= '9') {
        while (*jp->p >= '0' && *jp->p <= '9') jp->p++;
    } else {
        jp_err(jp, "invalid number");
        return NULL;
    }
    int is_float = 0;
    if (*jp->p == '.') {
        is_float = 1;
        jp->p++;
        if (*jp->p < '0' || *jp->p > '9') { jp_err(jp, "invalid decimal fraction"); return NULL; }
        while (*jp->p >= '0' && *jp->p <= '9') jp->p++;
    }
    if (*jp->p == 'e' || *jp->p == 'E') {
        is_float = 1;
        jp->p++;
        if (*jp->p == '+' || *jp->p == '-') jp->p++;
        if (*jp->p < '0' || *jp->p > '9') { jp_err(jp, "invalid exponent"); return NULL; }
        while (*jp->p >= '0' && *jp->p <= '9') jp->p++;
    }
    size_t nlen = (size_t)(jp->p - start);
    char tmp[128];
    if (nlen >= sizeof(tmp)) nlen = sizeof(tmp) - 1u;
    memcpy(tmp, start, nlen);
    tmp[nlen] = '\0';
    if (!is_float) {
        errno = 0;
        long long iv = strtoll(tmp, NULL, 10);
        if (errno == 0) return skse_json_int((int64_t)iv);
    }
    return skse_json_float(strtod(tmp, NULL));
}

static SKSEJson *jp_parse_value(JParser *jp) {
    jp_skip_ws(jp);
    if (jp->depth >= 128) { jp_err(jp, "maximum JSON nesting depth exceeded"); return NULL; }
    char ch = *jp->p;
    if (!ch) { jp_err(jp, "unexpected end of JSON input"); return NULL; }
    if (ch == 'n' && strncmp(jp->p, "null", 4) == 0)  { jp->p += 4; return skse_json_null(); }
    if (ch == 't' && strncmp(jp->p, "true", 4) == 0)  { jp->p += 4; return skse_json_bool(1); }
    if (ch == 'f' && strncmp(jp->p, "false", 5) == 0) { jp->p += 5; return skse_json_bool(0); }
    if (ch == '"') {
        char *s = jp_parse_raw_string(jp);
        if (!s) return NULL;
        SKSEJson *v = json_alloc(SKSE_JSON_STRING);
        if (!v) { free(s); return NULL; }
        v->u.s = s;
        return v;
    }
    if (ch == '-' || (ch >= '0' && ch <= '9')) return jp_parse_number(jp);
    if (ch == '[') {
        jp->p++;
        jp->depth++;
        SKSEJson *arr = skse_json_array();
        if (!arr) { jp->depth--; return NULL; }
        jp_skip_ws(jp);
        if (*jp->p == ']') { jp->p++; jp->depth--; return arr; }
        for (;;) {
            SKSEJson *el = jp_parse_value(jp);
            if (!el || skse_json_arr_push(arr, el) != 0) {
                skse_json_free(el);
                skse_json_free(arr);
                jp->depth--;
                return NULL;
            }
            jp_skip_ws(jp);
            if (*jp->p == ',') { jp->p++; continue; }
            if (*jp->p == ']') { jp->p++; break; }
            jp_err(jp, "expected ',' or ']' in array");
            skse_json_free(arr);
            jp->depth--;
            return NULL;
        }
        jp->depth--;
        return arr;
    }
    if (ch == '{') {
        jp->p++;
        jp->depth++;
        SKSEJson *obj = skse_json_object();
        if (!obj) { jp->depth--; return NULL; }
        jp_skip_ws(jp);
        if (*jp->p == '}') { jp->p++; jp->depth--; return obj; }
        for (;;) {
            jp_skip_ws(jp);
            char *k = jp_parse_raw_string(jp);
            if (!k) { skse_json_free(obj); jp->depth--; return NULL; }
            jp_skip_ws(jp);
            if (*jp->p != ':') {
                jp_err(jp, "expected ':' after object key");
                free(k);
                skse_json_free(obj);
                jp->depth--;
                return NULL;
            }
            jp->p++;
            SKSEJson *val = jp_parse_value(jp);
            if (!val || skse_json_obj_set(obj, k, val, 0) != 0) {
                free(k);
                skse_json_free(val);
                skse_json_free(obj);
                jp->depth--;
                return NULL;
            }
            free(k);
            jp_skip_ws(jp);
            if (*jp->p == ',') { jp->p++; continue; }
            if (*jp->p == '}') { jp->p++; break; }
            jp_err(jp, "expected ',' or '}' in object");
            skse_json_free(obj);
            jp->depth--;
            return NULL;
        }
        jp->depth--;
        return obj;
    }
    jp_err(jp, "unexpected character in JSON");
    return NULL;
}

SKSEJson *skse_json_parse(const char *src, char *err_buf, size_t err_sz) {
    if (err_buf && err_sz) err_buf[0] = '\0';
    if (!src) {
        if (err_buf && err_sz) snprintf(err_buf, err_sz, "empty input");
        return NULL;
    }
    // Skip optional UTF-8 BOM
    if ((unsigned char)src[0] == 0xEFu && (unsigned char)src[1] == 0xBBu && (unsigned char)src[2] == 0xBFu) {
        src += 3;
    }
    JParser jp = { src, err_buf, err_sz, 0 };
    SKSEJson *root = jp_parse_value(&jp);
    if (!root) return NULL;
    jp_skip_ws(&jp);
    if (*jp.p != '\0') {
        jp_err(&jp, "trailing characters after JSON root");
        skse_json_free(root);
        return NULL;
    }
    return root;
}

// ---- Serializer ---------------------------------------------------------------------------------

typedef struct {
    char  *buf;
    size_t len;
    size_t cap;
} JStrBuf;

static int js_append(JStrBuf *b, const char *s, size_t n) {
    if (b->len + n + 1u > b->cap) {
        size_t ncap = b->cap ? b->cap * 2u : 256u;
        while (ncap < b->len + n + 1u) ncap *= 2u;
        char *nb = (char *)realloc(b->buf, ncap);
        if (!nb) return -1;
        b->buf = nb;
        b->cap = ncap;
    }
    memcpy(b->buf + b->len, s, n);
    b->len += n;
    b->buf[b->len] = '\0';
    return 0;
}

static int js_append_cstr(JStrBuf *b, const char *s) { return js_append(b, s, strlen(s)); }

static int js_append_indent(JStrBuf *b, int depth) {
    for (int i = 0; i < depth; i++) {
        if (js_append(b, "  ", 2u) != 0) return -1;
    }
    return 0;
}

static int js_append_escaped_str(JStrBuf *b, const char *s) {
    if (!s) s = "";
    if (js_append(b, "\"", 1u) != 0) return -1;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        unsigned char c = *p;
        switch (c) {
        case '"':  if (js_append(b, "\\\"", 2u) != 0) return -1; break;
        case '\\': if (js_append(b, "\\\\", 2u) != 0) return -1; break;
        case '\b': if (js_append(b, "\\b", 2u) != 0) return -1; break;
        case '\f': if (js_append(b, "\\f", 2u) != 0) return -1; break;
        case '\n': if (js_append(b, "\\n", 2u) != 0) return -1; break;
        case '\r': if (js_append(b, "\\r", 2u) != 0) return -1; break;
        case '\t': if (js_append(b, "\\t", 2u) != 0) return -1; break;
        default:
            if (c < 0x20u) {
                char esc[8];
                snprintf(esc, sizeof(esc), "\\u%04x", (unsigned)c);
                if (js_append_cstr(b, esc) != 0) return -1;
            } else {
                if (js_append(b, (const char *)p, 1u) != 0) return -1;
            }
            break;
        }
    }
    return js_append(b, "\"", 1u);
}

static int js_emit(JStrBuf *b, const SKSEJson *v, int pretty, int depth) {
    if (!v || v->type == SKSE_JSON_NULL) return js_append_cstr(b, "null");
    switch (v->type) {
    case SKSE_JSON_BOOL:
        return js_append_cstr(b, v->u.b ? "true" : "false");
    case SKSE_JSON_INT: {
        char num[64];
        snprintf(num, sizeof(num), "%lld", (long long)v->u.i);
        return js_append_cstr(b, num);
    }
    case SKSE_JSON_FLOAT: {
        char num[64];
        double d = isfinite(v->u.f) ? v->u.f : 0.0;
        snprintf(num, sizeof(num), "%.9g", d);
        return js_append_cstr(b, num);
    }
    case SKSE_JSON_STRING:
        return js_append_escaped_str(b, v->u.s);
    case SKSE_JSON_ARRAY:
        if (v->u.arr.len == 0u) return js_append(b, "[]", 2u);
        if (js_append(b, "[", 1u) != 0) return -1;
        for (size_t i = 0; i < v->u.arr.len; i++) {
            if (i > 0u && js_append(b, ",", 1u) != 0) return -1;
            if (pretty) {
                if (js_append(b, "\n", 1u) != 0 || js_append_indent(b, depth + 1) != 0) return -1;
            }
            if (js_emit(b, v->u.arr.items[i], pretty, depth + 1) != 0) return -1;
        }
        if (pretty) {
            if (js_append(b, "\n", 1u) != 0 || js_append_indent(b, depth) != 0) return -1;
        }
        return js_append(b, "]", 1u);
    case SKSE_JSON_OBJECT:
        if (v->u.obj.len == 0u) return js_append(b, "{}", 2u);
        if (js_append(b, "{", 1u) != 0) return -1;
        for (size_t i = 0; i < v->u.obj.len; i++) {
            if (i > 0u && js_append(b, ",", 1u) != 0) return -1;
            if (pretty) {
                if (js_append(b, "\n", 1u) != 0 || js_append_indent(b, depth + 1) != 0) return -1;
            }
            if (js_append_escaped_str(b, v->u.obj.entries[i].key) != 0) return -1;
            if (js_append_cstr(b, pretty ? ": " : ":") != 0) return -1;
            if (js_emit(b, v->u.obj.entries[i].val, pretty, depth + 1) != 0) return -1;
        }
        if (pretty) {
            if (js_append(b, "\n", 1u) != 0 || js_append_indent(b, depth) != 0) return -1;
        }
        return js_append(b, "}", 1u);
    default:
        return js_append_cstr(b, "null");
    }
}

char *skse_json_stringify(const SKSEJson *v, int pretty) {
    JStrBuf b = { NULL, 0u, 0u };
    if (js_emit(&b, v, pretty, 0) != 0) {
        free(b.buf);
        return NULL;
    }
    return b.buf;
}

// ---- Host Filesystem Helpers --------------------------------------------------------------------

const char *skse_host_game_root(void) {
    const char *root = getenv("SKYRIM_ROOT");
    if (!root || !root[0]) root = getenv("FNV_ROOT");
    if (!root || !root[0]) root = ".";
    return root;
}

void skse_host_user_docs_dir(char *out, size_t out_sz) {
    if (!out || out_sz == 0u) return;
    const char *ud = getenv("SKYRIM_USER_DIR");
    if (!ud || !ud[0]) ud = getenv("FNV_USER_DIR");
    if (ud && ud[0]) {
        snprintf(out, out_sz, "%s", ud);
    } else {
        snprintf(out, out_sz, "%s/UserDocuments", skse_host_game_root());
    }
}

int skse_host_mkdir_p(const char *dir_path) {
    if (!dir_path || !dir_path[0]) return -1;
    char tmp[PATH_MAX];
    size_t len = strlen(dir_path);
    if (len >= sizeof(tmp)) return -1;
    memcpy(tmp, dir_path, len + 1u);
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

int skse_host_mkdir_parent(const char *file_path) {
    if (!file_path || !file_path[0]) return -1;
    char tmp[PATH_MAX];
    size_t len = strlen(file_path);
    if (len >= sizeof(tmp)) return -1;
    memcpy(tmp, file_path, len + 1u);
    char *slash = strrchr(tmp, '/');
    if (!slash || slash == tmp) return 0;
    *slash = '\0';
    return skse_host_mkdir_p(tmp);
}

int skse_host_write_file_atomic(const char *path, const void *data, size_t len) {
    if (!path || !path[0]) return -1;
    if (skse_host_mkdir_parent(path) != 0) return -1;
    char tmp_path[PATH_MAX];
    if (snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path) >= (int)sizeof(tmp_path)) return -1;
    FILE *fp = fopen(tmp_path, "wb");
    if (!fp) return -1;
    size_t wrote = (len > 0u && data) ? fwrite(data, 1u, len, fp) : 0u;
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

char *skse_host_read_file_text(const char *path, size_t *out_len) {
    if (out_len) *out_len = 0u;
    if (!path || !path[0]) return NULL;
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    if (fseek(fp, 0, SEEK_END) != 0) { fclose(fp); return NULL; }
    long sz = ftell(fp);
    if (sz < 0 || sz > 64 * 1024 * 1024) { fclose(fp); return NULL; }
    if (fseek(fp, 0, SEEK_SET) != 0) { fclose(fp); return NULL; }
    char *buf = (char *)malloc((size_t)sz + 1u);
    if (!buf) { fclose(fp); return NULL; }
    size_t got = sz > 0 ? fread(buf, 1u, (size_t)sz, fp) : 0u;
    fclose(fp);
    buf[got] = '\0';
    if (out_len) *out_len = got;
    return buf;
}

SKSEJson *skse_json_load_file(const char *path, char *err_buf, size_t err_sz) {
    if (err_buf && err_sz) err_buf[0] = '\0';
    size_t len = 0u;
    char *txt = skse_host_read_file_text(path, &len);
    if (!txt) {
        if (err_buf && err_sz) snprintf(err_buf, err_sz, "file not found or unreadable");
        return NULL;
    }
    SKSEJson *root = skse_json_parse(txt, err_buf, err_sz);
    free(txt);
    return root;
}

int skse_json_save_file(const char *path, const SKSEJson *root, int pretty) {
    if (!path || !root) return -1;
    char *txt = skse_json_stringify(root, pretty);
    if (!txt) return -1;
    int rc = skse_host_write_file_atomic(path, txt, strlen(txt));
    free(txt);
    return rc;
}

int skse_sanitize_rel_path(const char *in, char *out, size_t out_sz) {
    if (!out || out_sz < 2u) return -1;
    out[0] = '\0';
    if (!in || !in[0]) return -1;

    char tmp[1024];
    size_t j = 0u;
    for (size_t i = 0u; in[i] && j + 1u < sizeof(tmp); i++) {
        char c = in[i];
        if (c == '\\') c = '/';
        if (j == 0u && c == '/') continue;
        if (j > 0u && c == '/' && tmp[j - 1u] == '/') continue;
        tmp[j++] = c;
    }
    tmp[j] = '\0';
    // Strip trailing slashes
    while (j > 0u && tmp[j - 1u] == '/') tmp[--j] = '\0';
    if (j == 0u || strchr(tmp, ':') != NULL) return -1;

    // Reject '.' and '..' path components
    const char *p = tmp;
    while (*p) {
        const char *slash = strchr(p, '/');
        size_t comp_len = slash ? (size_t)(slash - p) : strlen(p);
        if ((comp_len == 1u && p[0] == '.') || (comp_len == 2u && p[0] == '.' && p[1] == '.')) {
            return -1;
        }
        if (!slash) break;
        p = slash + 1;
    }
    if (j >= out_sz) return -1;
    memcpy(out, tmp, j + 1u);
    return 0;
}
