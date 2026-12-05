#include "skse_scaleform.h"
#include "skse_guest.h"
#include "skse_events.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct {
    char key[96];
    int count;
    double values[32];
} StoredIndexEntry;

#define MAX_STORED_INDICES 64
#define MAX_GFX_FUNCTIONS  32

typedef void (*SKSEGFxFn)(CPU *c, uint32_t params_ptr);

typedef struct {
    const char *name;
    SKSEGFxFn fn;
} SKSEGFxEntry;

static pthread_mutex_t  g_gfx_lock = PTHREAD_MUTEX_INITIALIZER;
static StoredIndexEntry g_stored_indices[MAX_STORED_INDICES];
static int              g_stored_count;
static int              g_log_movies_count;
static uint32_t         g_gfx_vtbl_va;
static uint32_t         g_gfx_handler_objs[MAX_GFX_FUNCTIONS];
static SKSEGFxEntry     g_gfx_funcs[MAX_GFX_FUNCTIONS];
static int              g_gfx_func_count;

void skse_scaleform_reset(void) {
    pthread_mutex_lock(&g_gfx_lock);
    memset(g_stored_indices, 0, sizeof(g_stored_indices));
    g_stored_count = 0;
    g_log_movies_count = 0;
    g_gfx_vtbl_va = 0;
    memset(g_gfx_handler_objs, 0, sizeof(g_gfx_handler_objs));
    pthread_mutex_unlock(&g_gfx_lock);
}

void skse_store_indices(const char *key, const double *vals, int count) {
    if (!key || !key[0]) return;
    if (count < 0) count = 0;
    if (count > 32) count = 32;
    pthread_mutex_lock(&g_gfx_lock);
    int idx = -1;
    for (int i = 0; i < g_stored_count; i++) {
        if (strcasecmp(g_stored_indices[i].key, key) == 0) { idx = i; break; }
    }
    if (idx < 0 && g_stored_count < MAX_STORED_INDICES) {
        idx = g_stored_count++;
    }
    if (idx >= 0) {
        snprintf(g_stored_indices[idx].key, sizeof(g_stored_indices[idx].key), "%s", key);
        g_stored_indices[idx].count = count;
        for (int i = 0; i < count; i++) g_stored_indices[idx].values[i] = vals[i];
    }
    pthread_mutex_unlock(&g_gfx_lock);
}

int skse_load_indices(const char *key, double *out_vals, int max_count) {
    if (!key || !key[0]) return 0;
    pthread_mutex_lock(&g_gfx_lock);
    for (int i = 0; i < g_stored_count; i++) {
        if (strcasecmp(g_stored_indices[i].key, key) == 0) {
            int n = g_stored_indices[i].count;
            if (n > max_count) n = max_count;
            for (int k = 0; k < n; k++) out_vals[k] = g_stored_indices[i].values[k];
            pthread_mutex_unlock(&g_gfx_lock);
            return n;
        }
    }
    pthread_mutex_unlock(&g_gfx_lock);
    return 0;
}

// ---- GFxValue manipulation ----

void skse_gfx_release_val(CPU *c, uint32_t gfx_val) {
    if (!gfx_val || !MEM) return;
    uint32_t tp = G32(gfx_val + 4u);
    if (tp & SKSE_GFX_MANAGED) {
        uint32_t iface = G32(gfx_val + 0u);
        uint32_t data = G32(gfx_val + 8u);
        if (iface) {
            uint32_t args[2] = { gfx_val, data };
            skse_call_thiscall(c, TESV_GFX_OBJECT_RELEASE, iface, 2, args);
        }
        P32(gfx_val + 0u, 0);
    }
    P32(gfx_val + 4u, SKSE_GFX_UNDEFINED);
    P32(gfx_val + 8u, 0);
    P32(gfx_val + 12u, 0);
}

void skse_gfx_set_bool(CPU *c, uint32_t gfx_val, int b) {
    if (!gfx_val || !MEM) return;
    skse_gfx_release_val(c, gfx_val);
    P32(gfx_val + 4u, SKSE_GFX_BOOL);
    MEM[gfx_val + 8u] = b ? 1 : 0;
}

void skse_gfx_set_number(CPU *c, uint32_t gfx_val, double num) {
    if (!gfx_val || !MEM) return;
    skse_gfx_release_val(c, gfx_val);
    P32(gfx_val + 4u, SKSE_GFX_NUMBER);
    memcpy(MEM + gfx_val + 8u, &num, 8);
}

void skse_gfx_set_string(CPU *c, uint32_t movie, uint32_t gfx_val, const char *s) {
    if (!gfx_val || !MEM) return;
    skse_gfx_release_val(c, gfx_val);
    if (movie) {
        uint32_t s_va = skse_guest_cstr(s ? s : "");
        uint32_t args[2] = { gfx_val, s_va };
        skse_call_vtable(c, movie, 0x2c, 2, args);
    } else {
        P32(gfx_val + 4u, SKSE_GFX_STRING);
        P32(gfx_val + 8u, skse_guest_cstr(s ? s : ""));
    }
}

static uint32_t gfx_val_type(uint32_t gfx_val) {
    return G32(gfx_val + 4u) & 0x8fu;
}

double skse_gfx_val_number(uint32_t gfx_val) {
    uint32_t tp = gfx_val_type(gfx_val);
    if (tp == SKSE_GFX_NUMBER) {
        double d = 0.0;
        memcpy(&d, MEM + gfx_val + 8u, 8);
        return d;
    }
    if (tp == SKSE_GFX_BOOL) return MEM[gfx_val + 8u] ? 1.0 : 0.0;
    return 0.0;
}

int skse_gfx_val_bool(uint32_t gfx_val) {
    uint32_t tp = gfx_val_type(gfx_val);
    if (tp == SKSE_GFX_BOOL) return MEM[gfx_val + 8u] != 0;
    if (tp == SKSE_GFX_NUMBER) return skse_gfx_val_number(gfx_val) != 0.0;
    return 0;
}

const char *skse_gfx_val_string(uint32_t gfx_val) {
    uint32_t tp = gfx_val_type(gfx_val);
    if (tp != SKSE_GFX_STRING) return "";
    uint32_t p = G32(gfx_val + 8u);
    if (!p) return "";
    if (G32(gfx_val + 4u) & SKSE_GFX_MANAGED) {
        uint32_t cstr = G32(p);
        return cstr ? GSTR(cstr) : "";
    }
    return GSTR(p);
}

static double gfx_val_number(uint32_t gfx_val) { return skse_gfx_val_number(gfx_val); }
static const char *gfx_val_string(uint32_t gfx_val) { return skse_gfx_val_string(gfx_val); }

int skse_gfx_get_var(CPU *c, uint32_t movie, const char *path, uint32_t out_gfx_val) {
    if (!c || !movie || !path || !out_gfx_val || !MEM) return 0;
    memset(MEM + out_gfx_val, 0, 16);
    uint32_t args[2] = { out_gfx_val, skse_guest_cstr(path) };
    return (skse_call_vtable(c, movie, 0x44, 2, args) & 0xffu) != 0;
}

int skse_gfx_set_var(CPU *c, uint32_t movie, const char *path, uint32_t gfx_val) {
    if (!c || !movie || !path || !gfx_val || !MEM) return 0;
    uint32_t args[3] = { skse_guest_cstr(path), gfx_val, 0u };
    return (skse_call_vtable(c, movie, 0x40, 3, args) & 0xffu) != 0;
}

int skse_gfx_invoke_args(CPU *c, uint32_t movie, const char *path, uint32_t args_arr, uint32_t nargs) {
    if (!c || !movie || !path || !MEM) return 0;
    uint32_t args[3] = { skse_guest_cstr(path), args_arr, nargs };
    return (skse_call_thiscall(c, TESV_GFX_MOVIE_INVOKE, movie, 3, args) & 0xffu) != 0;
}

int skse_gfx_set_member(CPU *c, uint32_t obj_val, const char *name, uint32_t member_val) {
    if (!obj_val || !name || !member_val || !MEM) return 0;
    uint32_t iface = G32(obj_val + 0u);
    uint32_t data = G32(obj_val + 8u);
    if (!iface || !data) return 0;
    uint32_t is_disp = (gfx_val_type(obj_val) == SKSE_GFX_DISPLAY) ? 1u : 0u;
    uint32_t args[4] = { data, skse_guest_cstr(name), member_val, is_disp };
    return (skse_call_thiscall(c, TESV_GFX_SET_MEMBER, iface, 4, args) & 0xffu) != 0;
}

int skse_gfx_get_member(CPU *c, uint32_t obj_val, const char *name, uint32_t out_val) {
    if (!obj_val || !name || !out_val || !MEM) return 0;
    memset(MEM + out_val, 0, 16);
    uint32_t iface = G32(obj_val + 0u);
    uint32_t data = G32(obj_val + 8u);
    if (!iface || !data) return 0;
    uint32_t is_disp = (gfx_val_type(obj_val) == SKSE_GFX_DISPLAY) ? 1u : 0u;
    uint32_t args[4] = { data, skse_guest_cstr(name), out_val, is_disp };
    return (skse_call_thiscall(c, TESV_GFX_GET_MEMBER, iface, 4, args) & 0xffu) != 0;
}

int skse_gfx_push_back(CPU *c, uint32_t arr_val, uint32_t elem_val) {
    if (!arr_val || !elem_val || !MEM) return 0;
    uint32_t iface = G32(arr_val + 0u);
    uint32_t data = G32(arr_val + 8u);
    if (!iface || !data) return 0;
    uint32_t args[2] = { data, elem_val };
    return (skse_call_thiscall(c, TESV_GFX_PUSH_BACK, iface, 2, args) & 0xffu) != 0;
}

uint32_t skse_gfx_get_array_size(CPU *c, uint32_t arr_val) {
    if (!arr_val || !MEM) return 0;
    uint32_t iface = G32(arr_val + 0u);
    uint32_t data = G32(arr_val + 8u);
    if (!iface || !data) return 0;
    uint32_t args[1] = { data };
    return skse_call_thiscall(c, TESV_GFX_GET_ARRAY_SIZE, iface, 1, args);
}

int skse_gfx_get_element(CPU *c, uint32_t arr_val, uint32_t idx, uint32_t out_val) {
    if (!arr_val || !out_val || !MEM) return 0;
    memset(MEM + out_val, 0, 16);
    uint32_t iface = G32(arr_val + 0u);
    uint32_t data = G32(arr_val + 8u);
    if (!iface || !data) return 0;
    uint32_t args[3] = { data, idx, out_val };
    return (skse_call_thiscall(c, TESV_GFX_GET_ELEMENT, iface, 3, args) & 0xffu) != 0;
}

static void create_object(CPU *c, uint32_t movie, uint32_t out_val) {
    memset(MEM + out_val, 0, 16);
    uint32_t args[4] = { out_val, 0u, 0u, 0u };
    skse_call_vtable(c, movie, 0x34, 4, args);
}

static void create_array(CPU *c, uint32_t movie, uint32_t out_val) {
    memset(MEM + out_val, 0, 16);
    uint32_t args[1] = { out_val };
    skse_call_vtable(c, movie, 0x38, 1, args);
}

static void set_member_number(CPU *c, uint32_t obj, uint32_t tmp, const char *k, double v) {
    skse_gfx_set_number(c, tmp, v);
    skse_gfx_set_member(c, obj, k, tmp);
    skse_gfx_release_val(c, tmp);
}

static void set_member_string(CPU *c, uint32_t movie, uint32_t obj, uint32_t tmp, const char *k, const char *s) {
    skse_gfx_set_string(c, movie, tmp, s);
    skse_gfx_set_member(c, obj, k, tmp);
    skse_gfx_release_val(c, tmp);
}

// ---- _global.skse Callbacks ----

static void gfx_fn_Log(CPU *c, uint32_t params) {
    uint32_t argc = G32(params + 0x14u);
    uint32_t args = G32(params + 0x10u);
    if (argc >= 1 && args) {
        fprintf(stderr, "[skse-ui] %s\n", gfx_val_string(args));
    }
    (void)c;
}

static void gfx_fn_AllowTextInput(CPU *c, uint32_t params) {
    uint32_t argc = G32(params + 0x14u);
    uint32_t args = G32(params + 0x10u);
    if (argc < 1 || !args) return;
    int allow = (gfx_val_type(args) == SKSE_GFX_BOOL) ? (MEM[args + 8u] != 0) : (gfx_val_number(args) != 0.0);
    uint32_t im = G32(TESV_INPUTMANAGER_PTR);
    if (im) {
        uint32_t a[1] = { allow ? 1u : 0u };
        skse_call_thiscall(c, TESV_ALLOW_TEXT_INPUT, im, 1, a);
    }
}

static void gfx_fn_SendModEvent(CPU *c, uint32_t params) {
    uint32_t argc = G32(params + 0x14u);
    uint32_t args = G32(params + 0x10u);
    if (argc < 1 || !args) return;
    char ev[64] = "";
    char str_arg[256] = "";
    float num_arg = 0.0f;
    uint32_t form_id = 0;

    snprintf(ev, sizeof(ev), "%s", gfx_val_string(args + 0u));
    if (argc >= 2 && gfx_val_type(args + 16u) == SKSE_GFX_STRING) {
        snprintf(str_arg, sizeof(str_arg), "%s", gfx_val_string(args + 16u));
    }
    if (argc >= 3) {
        num_arg = (float)gfx_val_number(args + 32u);
    }
    if (argc >= 4) {
        form_id = (uint32_t)gfx_val_number(args + 48u);
    }
    skse_events_send_mod_event(c, ev, str_arg, num_arg, form_id);
}

static void gfx_fn_OpenOrCloseMenu(CPU *c, uint32_t params, uint32_t msg_type) {
    uint32_t argc = G32(params + 0x14u);
    uint32_t args = G32(params + 0x10u);
    if (argc < 1 || !args) return;
    const char *name = gfx_val_string(args);
    uint32_t uimq = G32(TESV_UIMESSAGEQUEUE_PTR);
    if (!uimq || !name || !name[0]) return;
    uint32_t scratch = gmalloc(8);
    if (!scratch) return;
    skse_fixed_string_init(c, scratch, name);
    uint32_t a[3] = { scratch, msg_type, 0u };
    skse_call_thiscall(c, TESV_UIMESSAGE_ADD, uimq, 3, a);
    skse_fixed_string_release(c, scratch);
    gfree(scratch);
}

static void gfx_fn_CloseMenu(CPU *c, uint32_t params) {
    gfx_fn_OpenOrCloseMenu(c, params, 3u);
}

static void gfx_fn_OpenMenu(CPU *c, uint32_t params) {
    gfx_fn_OpenOrCloseMenu(c, params, 1u);
}

static void gfx_fn_GetMappedKey(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    if (ret) skse_gfx_set_number(c, ret, -1.0);
}

static void gfx_fn_GetMappedControl(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    uint32_t movie = G32(params + 0x04u);
    if (ret) skse_gfx_set_string(c, movie, ret, "");
}

static void gfx_fn_GetLastControl(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    uint32_t movie = G32(params + 0x04u);
    if (ret) skse_gfx_set_string(c, movie, ret, "");
}

static void gfx_fn_GetLastKeycode(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    if (ret) skse_gfx_set_number(c, ret, 0.0);
}

static void gfx_fn_GetModList(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    uint32_t movie = G32(params + 0x04u);
    if (!ret || !movie) return;
    create_array(c, movie, ret);
    uint32_t dh = G32(TESV_DATAHANDLER_PTR);
    if (!dh) return;
    uint32_t tmp = gmalloc(16);
    if (!tmp) return;
    memset(MEM + tmp, 0, 16);
    uint32_t node = dh + 0x694u;
    int guard = 0;
    while (node && guard++ < 512) {
        uint32_t mod_info = G32(node + 0u);
        if (mod_info) {
            uint8_t idx = MEM[mod_info + 0x40Cu];
            if (idx != 0xFFu) {
                const char *fname = GSTR(mod_info + 0x20u);
                if (fname && fname[0]) {
                    skse_gfx_set_string(c, movie, tmp, fname);
                    skse_gfx_push_back(c, ret, tmp);
                    skse_gfx_release_val(c, tmp);
                }
            }
        }
        node = G32(node + 4u);
    }
    gfree(tmp);
}

static void gfx_fn_GetPluginInfo(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    if (ret) skse_gfx_release_val(c, ret);
}

static void gfx_fn_StoreIndices(CPU *c, uint32_t params) {
    uint32_t argc = G32(params + 0x14u);
    uint32_t args = G32(params + 0x10u);
    if (argc < 2 || !args) return;
    const char *key = gfx_val_string(args + 0u);
    uint32_t arr_val = args + 16u;
    if (gfx_val_type(arr_val) != SKSE_GFX_ARRAY) return;
    uint32_t sz = skse_gfx_get_array_size(c, arr_val);
    if (sz > 32) sz = 32;
    double vals[32];
    uint32_t tmp = gmalloc(16);
    if (!tmp) return;
    for (uint32_t i = 0; i < sz; i++) {
        memset(MEM + tmp, 0, 16);
        skse_gfx_get_element(c, arr_val, i, tmp);
        vals[i] = gfx_val_number(tmp);
        skse_gfx_release_val(c, tmp);
    }
    gfree(tmp);
    skse_store_indices(key, vals, (int)sz);
}

static void gfx_fn_LoadIndices(CPU *c, uint32_t params) {
    uint32_t argc = G32(params + 0x14u);
    uint32_t args = G32(params + 0x10u);
    uint32_t movie = G32(params + 0x04u);
    if (argc < 2 || !args || !movie) return;
    const char *key = gfx_val_string(args + 0u);
    uint32_t arr_val = args + 16u;
    if (gfx_val_type(arr_val) != SKSE_GFX_ARRAY) return;
    double vals[32];
    int n = skse_load_indices(key, vals, 32);
    if (n <= 0) return;
    uint32_t tmp = gmalloc(16);
    if (!tmp) return;
    memset(MEM + tmp, 0, 16);
    for (int i = 0; i < n; i++) {
        skse_gfx_set_number(c, tmp, vals[i]);
        skse_gfx_push_back(c, arr_val, tmp);
        skse_gfx_release_val(c, tmp);
    }
    gfree(tmp);
}

static void gfx_fn_ExtendForm(CPU *c, uint32_t params) {
    uint32_t argc = G32(params + 0x14u);
    uint32_t args = G32(params + 0x10u);
    uint32_t movie = G32(params + 0x04u);
    if (argc < 2 || !args || !movie) return;
    uint32_t form_id = (uint32_t)gfx_val_number(args + 0u);
    uint32_t obj = args + 16u;
    uint32_t form = skse_lookup_form_by_id(c, form_id);
    if (!form) return;

    uint32_t tmp = gmalloc(16);
    if (!tmp) return;
    memset(MEM + tmp, 0, 16);

    uint8_t ftype = MEM[form + 0x12u];
    uint32_t flags = G32(form + 0x08u);
    uint32_t fid = G32(form + 0x0Cu);
    set_member_number(c, obj, tmp, "formType", (double)ftype);
    set_member_number(c, obj, tmp, "formId", (double)fid);
    set_member_number(c, obj, tmp, "flags", (double)flags);

    const char *name = skse_form_get_name(form);
    if (name && name[0]) {
        set_member_string(c, movie, obj, tmp, "name", name);
    }
    uint32_t gv_args[1] = { form };
    uint32_t value = skse_call_cdecl(c, TESV_FORM_GOLD_VALUE, 1, gv_args);
    set_member_number(c, obj, tmp, "value", (double)(int32_t)value);
    gfree(tmp);
}

static void gfx_fn_ExtendData(CPU *c, uint32_t params) {
    (void)c;
    uint32_t argc = G32(params + 0x14u);
    uint32_t args = G32(params + 0x10u);
    uint32_t movie = G32(params + 0x04u);
    if (argc < 1 || !args || !movie) return;
    uint32_t b_extend = (gfx_val_type(args) == SKSE_GFX_BOOL) ? (MEM[args + 8u] != 0) : 1;
    (void)b_extend;
    // ExtendForm handles item object enrichment dynamically when SkyUI inspects selected/entry objects.
}

static void gfx_fn_Noop(CPU *c, uint32_t params) {
    (void)c; (void)params;
}

static void gfx_fn_ReturnZero(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    if (ret) skse_gfx_set_number(c, ret, 0.0);
}

static void register_gfx_table(void) {
    if (g_gfx_func_count > 0) return;
    const SKSEGFxEntry table[] = {
        { "Log", gfx_fn_Log },
        { "AllowTextInput", gfx_fn_AllowTextInput },
        { "SendModEvent", gfx_fn_SendModEvent },
        { "CloseMenu", gfx_fn_CloseMenu },
        { "OpenMenu", gfx_fn_OpenMenu },
        { "GetMappedKey", gfx_fn_GetMappedKey },
        { "GetMappedControl", gfx_fn_GetMappedControl },
        { "GetLastControl", gfx_fn_GetLastControl },
        { "GetLastKeycode", gfx_fn_GetLastKeycode },
        { "GetModList", gfx_fn_GetModList },
        { "GetPluginInfo", gfx_fn_GetPluginInfo },
        { "GetINISetting", gfx_fn_ReturnZero },
        { "SetINISetting", gfx_fn_Noop },
        { "StoreIndices", gfx_fn_StoreIndices },
        { "LoadIndices", gfx_fn_LoadIndices },
        { "ForceContainerCategorization", gfx_fn_Noop },
        { "EnableMapMenuMouseWheel", gfx_fn_Noop },
        { "ExtendData", gfx_fn_ExtendData },
        { "ExtendForm", gfx_fn_ExtendForm },
        { "ExtendAlchemyCategories", gfx_fn_Noop },
        { "RequestActorValues", gfx_fn_Noop },
        { "RequestActivePlayerEffects", gfx_fn_Noop },
        { "StartRemapMode", gfx_fn_Noop },
    };
    int n = (int)(sizeof(table) / sizeof(table[0]));
    if (n > MAX_GFX_FUNCTIONS) n = MAX_GFX_FUNCTIONS;
    for (int i = 0; i < n; i++) g_gfx_funcs[i] = table[i];
    g_gfx_func_count = n;
}

static void ensure_gfx_handlers(void) {
    register_gfx_table();
    if (!g_gfx_vtbl_va) {
        g_gfx_vtbl_va = gmalloc(8);
        P32(g_gfx_vtbl_va + 0, SKSE_THUNK_GFX_DTOR);
        P32(g_gfx_vtbl_va + 4, SKSE_THUNK_GFX_CALL);
    }
    for (int i = 0; i < g_gfx_func_count; i++) {
        if (!g_gfx_handler_objs[i]) {
            uint32_t obj = gmalloc(8);
            if (obj) {
                P32(obj + 0, g_gfx_vtbl_va);
                P32(obj + 4, 0x00100000u); // large static refCount so GFx GC never frees it
                g_gfx_handler_objs[i] = obj;
            }
        }
    }
}

void skse_scaleform_call_thunk(CPU *c) {
    uint32_t params = ARG(c, 0);
    if (!params || !MEM) {
        RET(c, 0, 1);
        return;
    }
    uint32_t fn_id = G32(params + 0x18u);
    if (fn_id < (uint32_t)g_gfx_func_count && g_gfx_funcs[fn_id].fn) {
        g_gfx_funcs[fn_id].fn(c, params);
    }
    RET(c, 0, 1);
}

void skse_hook_scaleform_load_movie(CPU *c) {
    if (!c || !MEM) return;
    // At L_a60f16 (right before CALL 0x00926020 _root.InitExtensions), ESI holds GFxMovieView *
    uint32_t movie = REG(c, 24); // R_ESI
    if (!movie) return;

    ensure_gfx_handlers();
    uint32_t mem = gmalloc(48);
    if (!mem) return;
    memset(MEM + mem, 0, 48);
    uint32_t skse_obj = mem + 0u;
    uint32_t ver_obj  = mem + 16u;
    uint32_t tmp_val  = mem + 32u;

    create_object(c, movie, skse_obj);
    if (gfx_val_type(skse_obj) == SKSE_GFX_OBJECT) {
        create_object(c, movie, ver_obj);
        if (gfx_val_type(ver_obj) == SKSE_GFX_OBJECT) {
            set_member_number(c, ver_obj, tmp_val, "major", (double)SKSE_VERSION_MAJOR);
            set_member_number(c, ver_obj, tmp_val, "minor", (double)SKSE_VERSION_MINOR);
            set_member_number(c, ver_obj, tmp_val, "beta",  (double)SKSE_VERSION_BETA);
            set_member_number(c, ver_obj, tmp_val, "releaseIdx", (double)SKSE_VERSION_RELEASE_IDX);
            skse_gfx_set_member(c, skse_obj, "version", ver_obj);
            skse_gfx_release_val(c, ver_obj);
        }

        for (int i = 0; i < g_gfx_func_count; i++) {
            if (!g_gfx_handler_objs[i]) continue;
            memset(MEM + tmp_val, 0, 16);
            uint32_t cf_args[3] = { tmp_val, g_gfx_handler_objs[i], (uint32_t)i };
            skse_call_vtable(c, movie, 0x3c, 3, cf_args);
            skse_gfx_set_member(c, skse_obj, g_gfx_funcs[i].name, tmp_val);
            skse_gfx_release_val(c, tmp_val);
        }

        skse_gfx_set_var(c, movie, "_global.skse", skse_obj);
        skse_gfx_release_val(c, skse_obj);

        g_log_movies_count++;
        if (g_log_movies_count <= 5) {
            fprintf(stderr, "[skse] injected _global.skse into GFxMovieView %#x (#%d)\n",
                    movie, g_log_movies_count);
        }
    }
    gfree(mem);
}

int skse_scaleform_invoke_from_events(CPU *c, const char *menu_name, const char *target,
                                      int argc, const SKSEEventArg *args) {
    if (!c || !MEM || !menu_name || !target || !target[0]) return 0;
    uint32_t movie = skse_get_movie_view(c, menu_name);
    if (!movie) return 0;

    uint32_t buf = (argc > 0) ? gmalloc((uint32_t)(argc * 16)) : 0;
    if (argc > 0 && !buf) return 0;
    if (buf) memset(MEM + buf, 0, (size_t)argc * 16u);

    for (int i = 0; i < argc; i++) {
        uint32_t v = buf + (uint32_t)(i * 16);
        switch (args[i].kind) {
        case SKSE_ARG_BOOL:
            skse_gfx_set_bool(c, v, args[i].i32);
            break;
        case SKSE_ARG_INT:
            skse_gfx_set_number(c, v, (double)args[i].i32);
            break;
        case SKSE_ARG_FLOAT:
            skse_gfx_set_number(c, v, (double)args[i].f32);
            break;
        case SKSE_ARG_STRING:
            skse_gfx_set_string(c, movie, v, args[i].str);
            break;
        case SKSE_ARG_FORM:
            skse_gfx_set_number(c, v, (double)args[i].form_id);
            break;
        default:
            break;
        }
    }

    int ok = skse_gfx_invoke_args(c, movie, target, buf, (uint32_t)argc);
    for (int i = 0; i < argc; i++) {
        skse_gfx_release_val(c, buf + (uint32_t)(i * 16));
    }
    if (buf) gfree(buf);
    return ok;
}
