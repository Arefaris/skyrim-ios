#include "skse_events.h"
#include "skse_guest.h"
#include "skse_scaleform.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAX_MOD_SUBS      256
#define MAX_MENU_SUBS     256
#define MAX_KEY_SUBS      256
#define MAX_CTRL_SUBS     128
#define MAX_NINODE_SUBS   128
#define MAX_SIMPLE_SUBS   128
#define MAX_ACTION_SUBS   128
#define MAX_EVENT_HANDLES 64

typedef struct {
    int used;
    uint64_t handle;
    char event_name[64];
    char callback_name[64];
} ModEventSub;

typedef struct {
    int used;
    uint64_t handle;
    char menu_name[64];
} MenuSub;

typedef struct {
    int used;
    uint64_t handle;
    uint32_t key_code;
} KeySub;

typedef struct {
    int used;
    uint64_t handle;
    char control_name[64];
} ControlSub;

typedef struct {
    int used;
    uint64_t handle;
    uint32_t action_type;
} ActionSub;

typedef struct {
    int used;
    char name[64];
    char target[128];
    int argc;
    SKSEEventArg args[SKSE_MAX_EVENT_ARGS];
} EventHandleSlot;

typedef struct {
    int used;
    char name[64];
    char target[128];
    int argc;
    int cap;
    SKSEEventArg *args;
} UICallbackSlot;

static pthread_mutex_t g_events_lock = PTHREAD_MUTEX_INITIALIZER;
static ModEventSub     g_mod_subs[MAX_MOD_SUBS];
static MenuSub         g_menu_subs[MAX_MENU_SUBS];
static KeySub          g_key_subs[MAX_KEY_SUBS];
static ControlSub      g_ctrl_subs[MAX_CTRL_SUBS];
static uint64_t        g_ninode_subs[MAX_NINODE_SUBS];
static uint64_t        g_cam_subs[MAX_SIMPLE_SUBS];
static uint64_t        g_xhair_subs[MAX_SIMPLE_SUBS];
static ActionSub       g_action_subs[MAX_ACTION_SUBS];
static EventHandleSlot g_mod_handles[MAX_EVENT_HANDLES];
static UICallbackSlot  g_ui_handles[MAX_EVENT_HANDLES];

static int                  g_active_argc;
static const SKSEEventArg  *g_active_args;
static uint32_t             g_fnargs_vtbl_va;
static uint32_t             g_fnargs_obj_va;

void skse_events_init(void) {
    // Initialization done lazily on guest calls or first subscription
}

void skse_events_reset(void) {
    pthread_mutex_lock(&g_events_lock);
    memset(g_mod_subs, 0, sizeof(g_mod_subs));
    memset(g_menu_subs, 0, sizeof(g_menu_subs));
    memset(g_key_subs, 0, sizeof(g_key_subs));
    memset(g_ctrl_subs, 0, sizeof(g_ctrl_subs));
    memset(g_ninode_subs, 0, sizeof(g_ninode_subs));
    memset(g_cam_subs, 0, sizeof(g_cam_subs));
    memset(g_xhair_subs, 0, sizeof(g_xhair_subs));
    memset(g_action_subs, 0, sizeof(g_action_subs));
    memset(g_mod_handles, 0, sizeof(g_mod_handles));
    for (int i = 0; i < MAX_EVENT_HANDLES; i++) {
        free(g_ui_handles[i].args);
        g_ui_handles[i].args = NULL;
    }
    memset(g_ui_handles, 0, sizeof(g_ui_handles));
    g_active_argc = 0;
    g_active_args = NULL;
    g_fnargs_vtbl_va = 0;
    g_fnargs_obj_va = 0;
    pthread_mutex_unlock(&g_events_lock);
}

void skse_events_reg_mod_event(uint64_t handle, const char *event_name, const char *callback_name) {
    if (!handle || !event_name || !event_name[0] || !callback_name || !callback_name[0]) return;
    pthread_mutex_lock(&g_events_lock);
    int free_idx = -1;
    for (int i = 0; i < MAX_MOD_SUBS; i++) {
        if (g_mod_subs[i].used) {
            if (g_mod_subs[i].handle == handle &&
                strcasecmp(g_mod_subs[i].event_name, event_name) == 0) {
                snprintf(g_mod_subs[i].callback_name, sizeof(g_mod_subs[i].callback_name), "%s", callback_name);
                pthread_mutex_unlock(&g_events_lock);
                return;
            }
        } else if (free_idx < 0) {
            free_idx = i;
        }
    }
    if (free_idx >= 0) {
        g_mod_subs[free_idx].used = 1;
        g_mod_subs[free_idx].handle = handle;
        snprintf(g_mod_subs[free_idx].event_name, sizeof(g_mod_subs[free_idx].event_name), "%s", event_name);
        snprintf(g_mod_subs[free_idx].callback_name, sizeof(g_mod_subs[free_idx].callback_name), "%s", callback_name);
    }
    pthread_mutex_unlock(&g_events_lock);
}

void skse_events_unreg_mod_event(uint64_t handle, const char *event_name) {
    if (!handle || !event_name) return;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_MOD_SUBS; i++) {
        if (g_mod_subs[i].used && g_mod_subs[i].handle == handle &&
            strcasecmp(g_mod_subs[i].event_name, event_name) == 0) {
            g_mod_subs[i].used = 0;
        }
    }
    pthread_mutex_unlock(&g_events_lock);
}

void skse_events_unreg_all_mod_events(uint64_t handle) {
    if (!handle) return;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_MOD_SUBS; i++) {
        if (g_mod_subs[i].used && g_mod_subs[i].handle == handle) {
            g_mod_subs[i].used = 0;
        }
    }
    pthread_mutex_unlock(&g_events_lock);
}

void skse_events_reg_menu(uint64_t handle, const char *menu_name) {
    if (!handle || !menu_name || !menu_name[0]) return;
    pthread_mutex_lock(&g_events_lock);
    int free_idx = -1;
    for (int i = 0; i < MAX_MENU_SUBS; i++) {
        if (g_menu_subs[i].used) {
            if (g_menu_subs[i].handle == handle && strcasecmp(g_menu_subs[i].menu_name, menu_name) == 0) {
                pthread_mutex_unlock(&g_events_lock);
                return;
            }
        } else if (free_idx < 0) {
            free_idx = i;
        }
    }
    if (free_idx >= 0) {
        g_menu_subs[free_idx].used = 1;
        g_menu_subs[free_idx].handle = handle;
        snprintf(g_menu_subs[free_idx].menu_name, sizeof(g_menu_subs[free_idx].menu_name), "%s", menu_name);
    }
    pthread_mutex_unlock(&g_events_lock);
}

void skse_events_unreg_menu(uint64_t handle, const char *menu_name) {
    if (!handle || !menu_name) return;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_MENU_SUBS; i++) {
        if (g_menu_subs[i].used && g_menu_subs[i].handle == handle &&
            strcasecmp(g_menu_subs[i].menu_name, menu_name) == 0) {
            g_menu_subs[i].used = 0;
        }
    }
    pthread_mutex_unlock(&g_events_lock);
}

void skse_events_unreg_all_menus(uint64_t handle) {
    if (!handle) return;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_MENU_SUBS; i++) {
        if (g_menu_subs[i].used && g_menu_subs[i].handle == handle) {
            g_menu_subs[i].used = 0;
        }
    }
    pthread_mutex_unlock(&g_events_lock);
}

void skse_events_reg_key(uint64_t handle, uint32_t key_code) {
    if (!handle || !key_code) return;
    pthread_mutex_lock(&g_events_lock);
    int free_idx = -1;
    for (int i = 0; i < MAX_KEY_SUBS; i++) {
        if (g_key_subs[i].used) {
            if (g_key_subs[i].handle == handle && g_key_subs[i].key_code == key_code) {
                pthread_mutex_unlock(&g_events_lock);
                return;
            }
        } else if (free_idx < 0) {
            free_idx = i;
        }
    }
    if (free_idx >= 0) {
        g_key_subs[free_idx].used = 1;
        g_key_subs[free_idx].handle = handle;
        g_key_subs[free_idx].key_code = key_code;
    }
    pthread_mutex_unlock(&g_events_lock);
}

void skse_events_unreg_key(uint64_t handle, uint32_t key_code) {
    if (!handle) return;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_KEY_SUBS; i++) {
        if (g_key_subs[i].used && g_key_subs[i].handle == handle && g_key_subs[i].key_code == key_code) {
            g_key_subs[i].used = 0;
        }
    }
    pthread_mutex_unlock(&g_events_lock);
}

void skse_events_unreg_all_keys(uint64_t handle) {
    if (!handle) return;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_KEY_SUBS; i++) {
        if (g_key_subs[i].used && g_key_subs[i].handle == handle) {
            g_key_subs[i].used = 0;
        }
    }
    pthread_mutex_unlock(&g_events_lock);
}

void skse_events_reg_control(uint64_t handle, const char *control_name) {
    if (!handle || !control_name || !control_name[0]) return;
    pthread_mutex_lock(&g_events_lock);
    int free_idx = -1;
    for (int i = 0; i < MAX_CTRL_SUBS; i++) {
        if (g_ctrl_subs[i].used) {
            if (g_ctrl_subs[i].handle == handle && strcasecmp(g_ctrl_subs[i].control_name, control_name) == 0) {
                pthread_mutex_unlock(&g_events_lock);
                return;
            }
        } else if (free_idx < 0) {
            free_idx = i;
        }
    }
    if (free_idx >= 0) {
        g_ctrl_subs[free_idx].used = 1;
        g_ctrl_subs[free_idx].handle = handle;
        snprintf(g_ctrl_subs[free_idx].control_name, sizeof(g_ctrl_subs[free_idx].control_name), "%s", control_name);
    }
    pthread_mutex_unlock(&g_events_lock);
}

void skse_events_unreg_control(uint64_t handle, const char *control_name) {
    if (!handle || !control_name) return;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_CTRL_SUBS; i++) {
        if (g_ctrl_subs[i].used && g_ctrl_subs[i].handle == handle &&
            strcasecmp(g_ctrl_subs[i].control_name, control_name) == 0) {
            g_ctrl_subs[i].used = 0;
        }
    }
    pthread_mutex_unlock(&g_events_lock);
}

void skse_events_unreg_all_controls(uint64_t handle) {
    if (!handle) return;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_CTRL_SUBS; i++) {
        if (g_ctrl_subs[i].used && g_ctrl_subs[i].handle == handle) {
            g_ctrl_subs[i].used = 0;
        }
    }
    pthread_mutex_unlock(&g_events_lock);
}

void skse_events_reg_ninode_update(uint64_t handle) {
    if (!handle) return;
    pthread_mutex_lock(&g_events_lock);
    int free_idx = -1;
    for (int i = 0; i < MAX_NINODE_SUBS; i++) {
        if (g_ninode_subs[i] == handle) {
            pthread_mutex_unlock(&g_events_lock);
            return;
        }
        if (g_ninode_subs[i] == 0 && free_idx < 0) free_idx = i;
    }
    if (free_idx >= 0) g_ninode_subs[free_idx] = handle;
    pthread_mutex_unlock(&g_events_lock);
}

void skse_events_unreg_ninode_update(uint64_t handle) {
    if (!handle) return;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_NINODE_SUBS; i++) {
        if (g_ninode_subs[i] == handle) g_ninode_subs[i] = 0;
    }
    pthread_mutex_unlock(&g_events_lock);
}

static void reg_handle_list(uint64_t *arr, int cap, uint64_t handle) {
    if (!handle) return;
    pthread_mutex_lock(&g_events_lock);
    int free_idx = -1;
    for (int i = 0; i < cap; i++) {
        if (arr[i] == handle) {
            pthread_mutex_unlock(&g_events_lock);
            return;
        }
        if (arr[i] == 0 && free_idx < 0) free_idx = i;
    }
    if (free_idx >= 0) arr[free_idx] = handle;
    pthread_mutex_unlock(&g_events_lock);
}

static void unreg_handle_list(uint64_t *arr, int cap, uint64_t handle) {
    if (!handle) return;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < cap; i++) {
        if (arr[i] == handle) arr[i] = 0;
    }
    pthread_mutex_unlock(&g_events_lock);
}

static int has_handle_subs(const uint64_t *arr, int cap) {
    int found = 0;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < cap; i++) {
        if (arr[i]) { found = 1; break; }
    }
    pthread_mutex_unlock(&g_events_lock);
    return found;
}

void skse_events_reg_camera_state(uint64_t handle)   { reg_handle_list(g_cam_subs, MAX_SIMPLE_SUBS, handle); }
void skse_events_unreg_camera_state(uint64_t handle) { unreg_handle_list(g_cam_subs, MAX_SIMPLE_SUBS, handle); }
int  skse_events_has_camera_state_subs(void)         { return has_handle_subs(g_cam_subs, MAX_SIMPLE_SUBS); }

void skse_events_reg_crosshair_ref(uint64_t handle)   { reg_handle_list(g_xhair_subs, MAX_SIMPLE_SUBS, handle); }
void skse_events_unreg_crosshair_ref(uint64_t handle) { unreg_handle_list(g_xhair_subs, MAX_SIMPLE_SUBS, handle); }
int  skse_events_has_crosshair_ref_subs(void)         { return has_handle_subs(g_xhair_subs, MAX_SIMPLE_SUBS); }

void skse_events_reg_actor_action(uint64_t handle, uint32_t action_type) {
    if (!handle) return;
    pthread_mutex_lock(&g_events_lock);
    int free_idx = -1;
    for (int i = 0; i < MAX_ACTION_SUBS; i++) {
        if (g_action_subs[i].used) {
            if (g_action_subs[i].handle == handle && g_action_subs[i].action_type == action_type) {
                pthread_mutex_unlock(&g_events_lock);
                return;
            }
        } else if (free_idx < 0) {
            free_idx = i;
        }
    }
    if (free_idx >= 0) {
        g_action_subs[free_idx].used = 1;
        g_action_subs[free_idx].handle = handle;
        g_action_subs[free_idx].action_type = action_type;
    }
    pthread_mutex_unlock(&g_events_lock);
}

void skse_events_unreg_actor_action(uint64_t handle, uint32_t action_type) {
    if (!handle) return;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_ACTION_SUBS; i++) {
        if (g_action_subs[i].used && g_action_subs[i].handle == handle &&
            g_action_subs[i].action_type == action_type) {
            g_action_subs[i].used = 0;
        }
    }
    pthread_mutex_unlock(&g_events_lock);
}

int skse_events_has_actor_action_subs(void) {
    int found = 0;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_ACTION_SUBS; i++) {
        if (g_action_subs[i].used) { found = 1; break; }
    }
    pthread_mutex_unlock(&g_events_lock);
    return found;
}

uint32_t skse_events_mod_sub_count(const char *event_name) {
    uint32_t n = 0;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_MOD_SUBS; i++) {
        if (g_mod_subs[i].used && (!event_name || strcasecmp(g_mod_subs[i].event_name, event_name) == 0)) n++;
    }
    pthread_mutex_unlock(&g_events_lock);
    return n;
}

uint32_t skse_events_menu_sub_count(const char *menu_name) {
    uint32_t n = 0;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_MENU_SUBS; i++) {
        if (g_menu_subs[i].used && (!menu_name || strcasecmp(g_menu_subs[i].menu_name, menu_name) == 0)) n++;
    }
    pthread_mutex_unlock(&g_events_lock);
    return n;
}

uint32_t skse_events_key_sub_count(uint32_t key_code) {
    uint32_t n = 0;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_KEY_SUBS; i++) {
        if (g_key_subs[i].used && (!key_code || g_key_subs[i].key_code == key_code)) n++;
    }
    pthread_mutex_unlock(&g_events_lock);
    return n;
}

// ---- ModEvent & UICallback handle pools ----

static int32_t alloc_handle_slot(EventHandleSlot *pool, const char *name, const char *target) {
    if (!name || !name[0]) return 0;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_EVENT_HANDLES; i++) {
        if (!pool[i].used) {
            memset(&pool[i], 0, sizeof(pool[i]));
            pool[i].used = 1;
            snprintf(pool[i].name, sizeof(pool[i].name), "%s", name);
            if (target) snprintf(pool[i].target, sizeof(pool[i].target), "%s", target);
            pthread_mutex_unlock(&g_events_lock);
            return i + 1;
        }
    }
    pthread_mutex_unlock(&g_events_lock);
    return 0;
}

static int push_handle_arg(EventHandleSlot *pool, int32_t handle, const SKSEEventArg *arg) {
    if (handle <= 0 || handle > MAX_EVENT_HANDLES || !arg) return 0;
    pthread_mutex_lock(&g_events_lock);
    EventHandleSlot *s = &pool[handle - 1];
    if (!s->used || s->argc >= SKSE_MAX_EVENT_ARGS) {
        pthread_mutex_unlock(&g_events_lock);
        return 0;
    }
    s->args[s->argc++] = *arg;
    pthread_mutex_unlock(&g_events_lock);
    return 1;
}

static void release_handle_slot(EventHandleSlot *pool, int32_t handle) {
    if (handle <= 0 || handle > MAX_EVENT_HANDLES) return;
    pthread_mutex_lock(&g_events_lock);
    pool[handle - 1].used = 0;
    pthread_mutex_unlock(&g_events_lock);
}

int32_t skse_mod_event_create(const char *event_name) {
    return alloc_handle_slot(g_mod_handles, event_name, NULL);
}

int skse_mod_event_push(int32_t handle, const SKSEEventArg *arg) {
    return push_handle_arg(g_mod_handles, handle, arg);
}

void skse_mod_event_release(int32_t handle) {
    release_handle_slot(g_mod_handles, handle);
}

int32_t skse_ui_callback_create(const char *menu_name, const char *target_path) {
    if (!menu_name || !menu_name[0]) return 0;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_EVENT_HANDLES; i++) {
        if (!g_ui_handles[i].used) {
            free(g_ui_handles[i].args);
            memset(&g_ui_handles[i], 0, sizeof(g_ui_handles[i]));
            g_ui_handles[i].used = 1;
            snprintf(g_ui_handles[i].name, sizeof(g_ui_handles[i].name), "%s", menu_name);
            if (target_path) {
                snprintf(g_ui_handles[i].target, sizeof(g_ui_handles[i].target), "%s", target_path);
            }
            pthread_mutex_unlock(&g_events_lock);
            return i + 1;
        }
    }
    pthread_mutex_unlock(&g_events_lock);
    return 0;
}

int skse_ui_callback_push(int32_t handle, const SKSEEventArg *arg) {
    if (handle <= 0 || handle > MAX_EVENT_HANDLES || !arg) return 0;
    pthread_mutex_lock(&g_events_lock);
    UICallbackSlot *s = &g_ui_handles[handle - 1];
    if (!s->used || s->argc >= SKSE_MAX_UI_CALLBACK_ARGS) {
        pthread_mutex_unlock(&g_events_lock);
        return 0;
    }
    if (s->argc >= s->cap) {
        int new_cap = s->cap ? s->cap * 2 : 16;
        if (new_cap > SKSE_MAX_UI_CALLBACK_ARGS) new_cap = SKSE_MAX_UI_CALLBACK_ARGS;
        SKSEEventArg *p = (SKSEEventArg *)realloc(s->args, sizeof(SKSEEventArg) * (size_t)new_cap);
        if (!p) {
            pthread_mutex_unlock(&g_events_lock);
            return 0;
        }
        s->args = p;
        s->cap = new_cap;
    }
    s->args[s->argc++] = *arg;
    pthread_mutex_unlock(&g_events_lock);
    return 1;
}

void skse_ui_callback_release(int32_t handle) {
    if (handle <= 0 || handle > MAX_EVENT_HANDLES) return;
    pthread_mutex_lock(&g_events_lock);
    g_ui_handles[handle - 1].used = 0;
    g_ui_handles[handle - 1].argc = 0;
    free(g_ui_handles[handle - 1].args);
    g_ui_handles[handle - 1].args = NULL;
    g_ui_handles[handle - 1].cap = 0;
    pthread_mutex_unlock(&g_events_lock);
}

// ---- Guest IFunctionArguments::Copy & QueueEvent ----

static void ensure_fnargs_object(void) {
    if (!MEM || (g_fnargs_vtbl_va && g_fnargs_obj_va)) return;
    g_fnargs_vtbl_va = gmalloc(8);
    g_fnargs_obj_va = gmalloc(8);
    if (g_fnargs_vtbl_va) {
        P32(g_fnargs_vtbl_va + 0, SKSE_THUNK_FNARGS_DTOR);
        P32(g_fnargs_vtbl_va + 4, SKSE_THUNK_FNARGS_COPY);
    }
    if (g_fnargs_obj_va) {
        P32(g_fnargs_obj_va + 0, g_fnargs_vtbl_va);
        P32(g_fnargs_obj_va + 4, 0);
    }
}

void skse_events_fnargs_copy_thunk(CPU *c) {
    uint32_t dst_arr = ARG(c, 0);
    if (!dst_arr || !MEM) {
        RET(c, 0, 1);
        return;
    }
    int argc = g_active_argc;
    const SKSEEventArg *args = g_active_args;
    uint32_t resize_args[1] = { (uint32_t)argc };
    skse_call_thiscall(c, TESV_BSSCRA_RESIZE_VMVAL, dst_arr, 1, resize_args);
    uint32_t data_ptr = G32(dst_arr + 4);
    uint32_t reg = skse_get_registry();
    uint32_t tmp_val = (argc > 0 && data_ptr) ? gmalloc(16) : 0;

    if (tmp_val && data_ptr && args) {
        for (int i = 0; i < argc; i++) {
            const SKSEEventArg *a = &args[i];
            uint32_t dst_el = data_ptr + (uint32_t)(i * 8);
            P32(tmp_val, 0);
            P32(tmp_val + 4, 0);
            switch (a->kind) {
            case SKSE_ARG_BOOL:
                P32(tmp_val, SKSE_VM_BOOL);
                P32(tmp_val + 4, a->i32 ? 1u : 0u);
                skse_vm_value_assign(c, dst_el, tmp_val);
                break;
            case SKSE_ARG_INT:
                P32(tmp_val, SKSE_VM_INT);
                P32(tmp_val + 4, (uint32_t)a->i32);
                skse_vm_value_assign(c, dst_el, tmp_val);
                break;
            case SKSE_ARG_FLOAT: {
                uint32_t fbits = 0;
                memcpy(&fbits, &a->f32, 4);
                P32(tmp_val, SKSE_VM_FLOAT);
                P32(tmp_val + 4, fbits);
                skse_vm_value_assign(c, dst_el, tmp_val);
                break;
            }
            case SKSE_ARG_STRING:
                skse_fixed_string_init(c, tmp_val + 4, a->str);
                P32(tmp_val, SKSE_VM_STRING);
                skse_vm_value_assign(c, dst_el, tmp_val);
                skse_vm_value_destroy(c, tmp_val);
                break;
            case SKSE_ARG_FORM: {
                uint32_t form = a->form_id ? skse_lookup_form_by_id(c, a->form_id) : 0u;
                if (reg) {
                    if (form) {
                        skse_pack_form_typed(c, reg, tmp_val, form, a->form_type);
                    } else {
                        uint32_t ti = skse_get_form_type_info(c, reg, a->form_type);
                        P32(tmp_val + 0u, (ti >= 0x10u && !(ti & 1u)) ? ti : 0u);
                        P32(tmp_val + 4u, 0u);
                    }
                    skse_vm_value_assign(c, dst_el, tmp_val);
                    skse_vm_value_destroy(c, tmp_val);
                }
                break;
            }
            default:
                break;
            }
        }
    }
    if (tmp_val) gfree(tmp_val);
    RET(c, 1, 1);
}

static void queue_papyrus_event(CPU *c, uint64_t handle, const char *callback_name,
                                int argc, const SKSEEventArg *args) {
    if (!c || !MEM || !handle || !callback_name || !callback_name[0]) return;
    uint32_t reg = skse_get_registry();
    if (!reg) return;
    ensure_fnargs_object();
    if (!g_fnargs_obj_va) return;

    uint32_t scratch = gmalloc(8);
    if (!scratch) return;
    skse_fixed_string_init(c, scratch, callback_name);

    int prev_argc = g_active_argc;
    const SKSEEventArg *prev_args = g_active_args;
    g_active_argc = argc;
    g_active_args = args;

    uint32_t qargs[4] = {
        (uint32_t)(handle & 0xffffffffu),
        (uint32_t)(handle >> 32),
        scratch,
        g_fnargs_obj_va
    };
    skse_call_vtable(c, reg, 0x8c, 4, qargs);

    g_active_argc = prev_argc;
    g_active_args = prev_args;
    skse_fixed_string_release(c, scratch);
    gfree(scratch);
}

int skse_mod_event_send(CPU *c, int32_t handle) {
    if (handle <= 0 || handle > MAX_EVENT_HANDLES) return 0;
    char ev_name[64] = "";
    SKSEEventArg copy_args[SKSE_MAX_EVENT_ARGS];
    int argc = 0;

    pthread_mutex_lock(&g_events_lock);
    EventHandleSlot *s = &g_mod_handles[handle - 1];
    if (!s->used) {
        pthread_mutex_unlock(&g_events_lock);
        return 0;
    }
    snprintf(ev_name, sizeof(ev_name), "%s", s->name);
    argc = s->argc;
    if (argc > 0) memcpy(copy_args, s->args, sizeof(SKSEEventArg) * (size_t)argc);
    s->used = 0;

    uint64_t targets[MAX_MOD_SUBS];
    char callbacks[MAX_MOD_SUBS][64];
    int ntargets = 0;
    for (int i = 0; i < MAX_MOD_SUBS; i++) {
        if (g_mod_subs[i].used && strcasecmp(g_mod_subs[i].event_name, ev_name) == 0) {
            targets[ntargets] = g_mod_subs[i].handle;
            snprintf(callbacks[ntargets], 64, "%s", g_mod_subs[i].callback_name);
            ntargets++;
        }
    }
    pthread_mutex_unlock(&g_events_lock);

    for (int i = 0; i < ntargets; i++) {
        queue_papyrus_event(c, targets[i], callbacks[i], argc, copy_args);
    }
    return 1;
}

void skse_events_queue_receiver_event(CPU *c, uint32_t receiver_form_ptr, const char *event_name,
                                      int argc, const SKSEEventArg *args) {
    if (!c || !MEM || !receiver_form_ptr || receiver_form_ptr <= 0x10000u ||
        receiver_form_ptr >= 0xF0000000u || !event_name || !event_name[0]) {
        return;
    }
    uint32_t reg = skse_get_registry();
    if (!reg) return;
    uint32_t policy = skse_call_vtable(c, reg, 0xB0u, 0, NULL);
    uint32_t p_vt = policy ? G32(policy) : 0u;
    uint32_t fn_create = p_vt ? G32(p_vt + 0x10u) : 0u;
    if (!fn_create) return;

    uint32_t ftype = (uint32_t)MEM[receiver_form_ptr + 0x12u];
    uint32_t hi = 0u;
    uint32_t hargs[2] = { ftype, receiver_form_ptr };
    uint32_t lo = skse_call_raw(c, fn_create, 1, policy, 0, 0, 2, hargs, NULL, &hi);
    uint64_t handle = ((uint64_t)hi << 32) | (uint64_t)lo;
    if (!handle) return;
    queue_papyrus_event(c, handle, event_name, argc, args);
}

int skse_ui_callback_send(CPU *c, int32_t handle) {
    if (!c || handle <= 0 || handle > MAX_EVENT_HANDLES) return 0;
    char menu_name[64] = "";
    char target[128] = "";
    SKSEEventArg *copy_args = NULL;
    int argc = 0;

    pthread_mutex_lock(&g_events_lock);
    UICallbackSlot *s = &g_ui_handles[handle - 1];
    if (!s->used) {
        pthread_mutex_unlock(&g_events_lock);
        return 0;
    }
    snprintf(menu_name, sizeof(menu_name), "%s", s->name);
    snprintf(target, sizeof(target), "%s", s->target);
    argc = s->argc;
    copy_args = s->args;
    s->args = NULL;
    s->argc = 0;
    s->cap = 0;
    s->used = 0;
    pthread_mutex_unlock(&g_events_lock);

    int ok = skse_scaleform_invoke_from_events(c, menu_name, target, argc, copy_args);
    free(copy_args);
    return ok;
}

void skse_events_dispatch_ninode_update(CPU *c, uint32_t actor_ptr) {
    if (!c || !MEM || !actor_ptr || actor_ptr <= 0x10000u || actor_ptr >= 0xF0000000u) return;
    uint32_t form_id = G32(actor_ptr + 0x0Cu);
    if (!form_id) return;

    uint64_t targets[MAX_NINODE_SUBS];
    int ntargets = 0;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_NINODE_SUBS; i++) {
        if (g_ninode_subs[i]) targets[ntargets++] = g_ninode_subs[i];
    }
    pthread_mutex_unlock(&g_events_lock);
    if (!ntargets) return;

    SKSEEventArg arg;
    memset(&arg, 0, sizeof(arg));
    arg.kind = SKSE_ARG_FORM;
    arg.form_id = form_id;
    arg.form_type = 0x3Du; // Form/Alias/ActiveMagicEffect.OnNiNodeUpdate(ObjectReference akActor)
    for (int i = 0; i < ntargets; i++) {
        queue_papyrus_event(c, targets[i], "OnNiNodeUpdate", 1, &arg);
    }
}

void skse_events_dispatch_camera_state(CPU *c, int32_t old_state, int32_t new_state) {
    if (!c || !MEM) return;
    uint64_t targets[MAX_SIMPLE_SUBS];
    int ntargets = 0;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_SIMPLE_SUBS; i++) {
        if (g_cam_subs[i]) targets[ntargets++] = g_cam_subs[i];
    }
    pthread_mutex_unlock(&g_events_lock);
    if (!ntargets) return;

    SKSEEventArg args[2];
    memset(args, 0, sizeof(args));
    args[0].kind = SKSE_ARG_INT;
    args[0].i32 = old_state;
    args[1].kind = SKSE_ARG_INT;
    args[1].i32 = new_state;
    for (int i = 0; i < ntargets; i++) {
        queue_papyrus_event(c, targets[i], "OnPlayerCameraState", 2, args);
    }
}

void skse_events_dispatch_crosshair_ref(CPU *c, uint32_t ref_ptr) {
    if (!c || !MEM) return;
    uint64_t targets[MAX_SIMPLE_SUBS];
    int ntargets = 0;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_SIMPLE_SUBS; i++) {
        if (g_xhair_subs[i]) targets[ntargets++] = g_xhair_subs[i];
    }
    pthread_mutex_unlock(&g_events_lock);
    if (!ntargets) return;

    SKSEEventArg arg;
    memset(&arg, 0, sizeof(arg));
    arg.kind = SKSE_ARG_FORM;
    arg.form_id = (ref_ptr > 0x10000u && ref_ptr < 0xF0000000u) ? G32(ref_ptr + 0x0Cu) : 0u;
    arg.form_type = 0x3Du; // ObjectReference
    for (int i = 0; i < ntargets; i++) {
        queue_papyrus_event(c, targets[i], "OnCrosshairRefChange", 1, &arg);
    }
}

void skse_events_dispatch_actor_action(CPU *c, uint32_t action_type, uint32_t actor_ptr,
                                       uint32_t source_ptr, uint32_t slot) {
    if (!c || !MEM || actor_ptr <= 0x10000u || actor_ptr >= 0xF0000000u) return;
    uint64_t targets[MAX_ACTION_SUBS];
    int ntargets = 0;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_ACTION_SUBS; i++) {
        if (g_action_subs[i].used && g_action_subs[i].action_type == action_type) {
            targets[ntargets++] = g_action_subs[i].handle;
        }
    }
    pthread_mutex_unlock(&g_events_lock);
    if (!ntargets) return;

    SKSEEventArg args[4];
    memset(args, 0, sizeof(args));
    args[0].kind = SKSE_ARG_INT;
    args[0].i32 = (int32_t)action_type;
    args[1].kind = SKSE_ARG_FORM;
    args[1].form_id = G32(actor_ptr + 0x0Cu);
    args[1].form_type = 0x3Eu; // Actor
    args[2].kind = SKSE_ARG_FORM;
    args[2].form_id = (source_ptr > 0x10000u && source_ptr < 0xF0000000u) ? G32(source_ptr + 0x0Cu) : 0u;
    args[2].form_type = 0u; // Form
    args[3].kind = SKSE_ARG_INT;
    args[3].i32 = (int32_t)slot;
    for (int i = 0; i < ntargets; i++) {
        queue_papyrus_event(c, targets[i], "OnActorAction", 4, args);
    }
}

void skse_events_send_mod_event(CPU *c, const char *event_name, const char *str_arg,
                                float num_arg, uint32_t sender_form_id) {
    if (!c || !event_name || !event_name[0]) return;
    SKSEEventArg args[4];
    memset(args, 0, sizeof(args));
    args[0].kind = SKSE_ARG_STRING;
    snprintf(args[0].str, sizeof(args[0].str), "%s", event_name);
    args[1].kind = SKSE_ARG_STRING;
    snprintf(args[1].str, sizeof(args[1].str), "%s", str_arg ? str_arg : "");
    args[2].kind = SKSE_ARG_FLOAT;
    args[2].f32 = num_arg;
    args[3].kind = SKSE_ARG_FORM;
    args[3].form_id = sender_form_id;

    uint64_t targets[MAX_MOD_SUBS];
    char callbacks[MAX_MOD_SUBS][64];
    int ntargets = 0;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_MOD_SUBS; i++) {
        if (g_mod_subs[i].used && strcasecmp(g_mod_subs[i].event_name, event_name) == 0) {
            targets[ntargets] = g_mod_subs[i].handle;
            snprintf(callbacks[ntargets], 64, "%s", g_mod_subs[i].callback_name);
            ntargets++;
        }
    }
    pthread_mutex_unlock(&g_events_lock);

    for (int i = 0; i < ntargets; i++) {
        queue_papyrus_event(c, targets[i], callbacks[i], 4, args);
    }
}

void skse_events_dispatch_menu(CPU *c, const char *menu_name, int opening) {
    if (!c || !menu_name || !menu_name[0]) return;
    uint64_t targets[MAX_MENU_SUBS];
    int ntargets = 0;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_MENU_SUBS; i++) {
        if (g_menu_subs[i].used && strcasecmp(g_menu_subs[i].menu_name, menu_name) == 0) {
            targets[ntargets++] = g_menu_subs[i].handle;
        }
    }
    pthread_mutex_unlock(&g_events_lock);
    if (!ntargets) return;

    SKSEEventArg arg;
    memset(&arg, 0, sizeof(arg));
    arg.kind = SKSE_ARG_STRING;
    snprintf(arg.str, sizeof(arg.str), "%s", menu_name);
    const char *cb = opening ? "OnMenuOpen" : "OnMenuClose";
    for (int i = 0; i < ntargets; i++) {
        queue_papyrus_event(c, targets[i], cb, 1, &arg);
    }
}

void skse_events_dispatch_key(CPU *c, uint32_t dx_key, int down, float hold_sec) {
    if (!c || !dx_key) return;
    uint64_t targets[MAX_KEY_SUBS];
    int ntargets = 0;
    pthread_mutex_lock(&g_events_lock);
    for (int i = 0; i < MAX_KEY_SUBS; i++) {
        if (g_key_subs[i].used && g_key_subs[i].key_code == dx_key) {
            targets[ntargets++] = g_key_subs[i].handle;
        }
    }
    pthread_mutex_unlock(&g_events_lock);
    if (!ntargets) return;

    SKSEEventArg args[2];
    memset(args, 0, sizeof(args));
    args[0].kind = SKSE_ARG_INT;
    args[0].i32 = (int32_t)dx_key;
    args[1].kind = SKSE_ARG_FLOAT;
    args[1].f32 = hold_sec;
    for (int i = 0; i < ntargets; i++) {
        queue_papyrus_event(c, targets[i], down ? "OnKeyDown" : "OnKeyUp", down ? 1 : 2, args);
    }
}

void skse_hook_ui_message(CPU *c) {
    if (!c || !MEM) return;
    uint32_t fs_ptr = ARG(c, 0);
    uint32_t msg_type = ARG(c, 1);
    if (msg_type != 1u && msg_type != 3u) return;
    if (!fs_ptr || fs_ptr < 0x10000u || fs_ptr >= 0xF0000000u) return;
    uint32_t str_va = G32(fs_ptr);
    if (!str_va || str_va < 0x10000u || str_va >= 0xF0000000u) return;
    const char *name = GSTR(str_va);
    if (!name || !name[0]) return;
    skse_events_dispatch_menu(c, name, msg_type == 1u);
}
