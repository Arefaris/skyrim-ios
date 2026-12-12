#include "skse_guest.h"
#include "skse_events.h"
#include "skse_papyrus.h"
#include "skse_scaleform.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

extern void rt_call(CPU *c, uint32_t a);

typedef struct {
    uint32_t gpr[8];
    uint32_t eip;
    uint32_t top;
    uint8_t flags[16];
    double st0;
} SavedCPUState;

static void save_cpu_state(CPU *c, SavedCPUState *s) {
    for (int i = 0; i < 8; i++) s->gpr[i] = REG(c, i * 4);
    s->eip = REG(c, 644);
    memcpy(&s->top, c->r + 8900, sizeof(s->top));
    memcpy(s->flags, c->r + 512, sizeof(s->flags));
    memcpy(&s->st0, c->r + 4352, sizeof(s->st0));
}

static void restore_cpu_state(CPU *c, const SavedCPUState *s) {
    for (int i = 0; i < 8; i++) SETREG(c, i * 4, s->gpr[i]);
    SETREG(c, 644, s->eip);
    memcpy(c->r + 8900, &s->top, sizeof(s->top));
    memcpy(c->r + 512, s->flags, sizeof(s->flags));
    memcpy(c->r + 4352, &s->st0, sizeof(s->st0));
}

static uint32_t skse_call_raw(CPU *c, uint32_t fn_va, int has_ecx, uint32_t ecx_val,
                              int has_eax, uint32_t eax_val, int nargs, const uint32_t *args,
                              double *out_st0, uint32_t *out_edx) {
    if (out_edx) *out_edx = 0;
    if (!c || !MEM || !fn_va) return 0;
    SavedCPUState saved;
    save_cpu_state(c, &saved);

    uint32_t esp = saved.gpr[4];
    esp -= 16u; // alignment cushion
    for (int i = nargs - 1; i >= 0; i--) {
        esp -= 4u;
        P32(esp, args ? args[i] : 0u);
    }
    esp -= 4u;
    P32(esp, SKSE_RET_THUNK);

    if (has_ecx) SETREG(c, R_ECX, ecx_val);
    if (has_eax) SETREG(c, R_EAX, eax_val);
    SETREG(c, R_ESP, esp);

    rt_call(c, fn_va);
    uint32_t ret = REG(c, R_EAX);
    if (out_edx) *out_edx = REG(c, R_EDX);
    if (out_st0) memcpy(out_st0, c->r + 4352, sizeof(*out_st0));

    restore_cpu_state(c, &saved);
    return ret;
}

uint32_t skse_call_cdecl(CPU *c, uint32_t fn_va, int nargs, const uint32_t *args) {
    return skse_call_raw(c, fn_va, 0, 0, 0, 0, nargs, args, NULL, NULL);
}

uint32_t skse_call_thiscall(CPU *c, uint32_t fn_va, uint32_t this_ptr, int nargs, const uint32_t *args) {
    return skse_call_raw(c, fn_va, 1, this_ptr, 0, 0, nargs, args, NULL, NULL);
}

uint32_t skse_call_thiscall_eax(CPU *c, uint32_t fn_va, uint32_t this_ptr, uint32_t eax_arg,
                                int nargs, const uint32_t *args) {
    return skse_call_raw(c, fn_va, 1, this_ptr, 1, eax_arg, nargs, args, NULL, NULL);
}

uint32_t skse_call_vtable(CPU *c, uint32_t obj_ptr, uint32_t vtbl_off, int nargs, const uint32_t *args) {
    if (!obj_ptr || !MEM) return 0;
    uint32_t vtbl = G32(obj_ptr);
    if (!vtbl) return 0;
    uint32_t fn_va = G32(vtbl + vtbl_off);
    if (!fn_va) return 0;
    return skse_call_thiscall(c, fn_va, obj_ptr, nargs, args);
}

// Guest functions that return a float or a double hand it back in ST0, which
// save/restore wipes - skse_call_raw already snapshots it first, so these wrappers
// are the only way to see it. skse_read_st0 reads the register after restore and so
// cannot be used for this. *out_st0 is always written, 0.0 when the call is skipped.
uint32_t skse_call_thiscall_st0(CPU *c, uint32_t fn_va, uint32_t this_ptr, int nargs,
                                const uint32_t *args, double *out_st0) {
    if (out_st0) *out_st0 = 0.0;
    return skse_call_raw(c, fn_va, 1, this_ptr, 0, 0, nargs, args, out_st0, NULL);
}

uint32_t skse_call_vtable_st0(CPU *c, uint32_t obj_ptr, uint32_t vtbl_off, int nargs,
                              const uint32_t *args, double *out_st0) {
    if (out_st0) *out_st0 = 0.0;
    if (!obj_ptr || !MEM) return 0;
    uint32_t vtbl = G32(obj_ptr);
    if (!vtbl) return 0;
    uint32_t fn_va = G32(vtbl + vtbl_off);
    if (!fn_va) return 0;
    return skse_call_thiscall_st0(c, fn_va, obj_ptr, nargs, args, out_st0);
}

double skse_read_st0(CPU *c) {
    double d = 0.0;
    if (c) memcpy(&d, c->r + 4352, sizeof(d));
    return d;
}

uint32_t skse_form_alloc(CPU *c, uint32_t size) {
    uint32_t args[3] = { size, 0u, 0u };
    return skse_call_thiscall(c, TESV_FORMHEAP_ALLOC, TESV_FORMHEAP_SINGLETON, 3, args);
}

void skse_form_free(CPU *c, uint32_t ptr) {
    if (!ptr) return;
    uint32_t args[2] = { ptr, 0u };
    skse_call_thiscall(c, TESV_FORMHEAP_FREE, TESV_FORMHEAP_SINGLETON, 2, args);
}

// Persistent guest string pool for static registrations (fn/class names & interned literals)
typedef struct StrPoolEntry {
    char *str;
    uint32_t guest_va;
    struct StrPoolEntry *next;
} StrPoolEntry;

#define STR_POOL_BUCKETS 256
static StrPoolEntry *g_str_pool[STR_POOL_BUCKETS];
static pthread_mutex_t g_str_pool_lock = PTHREAD_MUTEX_INITIALIZER;

static uint32_t fnv1a_hash(const char *s) {
    uint32_t h = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        h ^= *p;
        h *= 16777619u;
    }
    return h;
}

uint32_t skse_guest_cstr(const char *s) {
    if (!MEM) return 0;
    if (!s) s = "";
    uint32_t b = fnv1a_hash(s) % STR_POOL_BUCKETS;
    pthread_mutex_lock(&g_str_pool_lock);
    for (StrPoolEntry *e = g_str_pool[b]; e; e = e->next) {
        if (strcmp(e->str, s) == 0) {
            uint32_t va = e->guest_va;
            pthread_mutex_unlock(&g_str_pool_lock);
            return va;
        }
    }
    size_t len = strlen(s);
    uint32_t va = gmalloc((uint32_t)(len + 1));
    if (va) {
        memcpy(MEM + va, s, len + 1);
        StrPoolEntry *e = calloc(1, sizeof(*e));
        if (e) {
            e->str = strdup(s);
            e->guest_va = va;
            e->next = g_str_pool[b];
            g_str_pool[b] = e;
        }
    }
    pthread_mutex_unlock(&g_str_pool_lock);
    return va;
}

void skse_fixed_string_init(CPU *c, uint32_t fs_ptr, const char *s) {
    if (!fs_ptr || !MEM) return;
    P32(fs_ptr, 0);
    uint32_t cstr_va = skse_guest_cstr(s ? s : "");
    uint32_t args[1] = { cstr_va };
    skse_call_thiscall(c, TESV_BSFIXEDSTRING_CTOR, fs_ptr, 1, args);
}

void skse_fixed_string_release(CPU *c, uint32_t fs_ptr) {
    if (!fs_ptr || !MEM) return;
    skse_call_thiscall(c, TESV_BSFIXEDSTRING_RELEASE, fs_ptr, 0, NULL);
}

uint32_t skse_get_registry(void) {
    if (!MEM) return 0;
    uint32_t vm = G32(TESV_SKYRIMVM_PTR);
    if (!vm) return 0;
    return G32(vm + TESV_SKYRIMVM_REG_OFF);
}

uint32_t skse_lookup_form_by_id(CPU *c, uint32_t form_id) {
    if (!form_id) return 0;
    uint32_t args[1] = { form_id };
    return skse_call_cdecl(c, TESV_LOOKUP_FORM_BY_ID, 1, args);
}

uint32_t skse_unpack_form(CPU *c, uint32_t vm_val_ptr, uint32_t registry) {
    uint32_t args[2] = { vm_val_ptr, registry };
    return skse_call_cdecl(c, TESV_VMUNPACK_FORM, 2, args);
}

uint32_t skse_unpack_alias(CPU *c, uint32_t vm_val_ptr, uint32_t registry) {
    uint32_t args[2] = { vm_val_ptr, registry };
    uint32_t p = skse_call_cdecl(c, TESV_VMUNPACK_ALIAS, 2, args);
    if (!p) p = skse_call_cdecl(c, TESV_VMUNPACK_REFALIAS, 2, args);
    return p;
}

void skse_pack_form(CPU *c, uint32_t registry, uint32_t out_vm_val_ptr, uint32_t form_ptr) {
    uint32_t args[2] = { out_vm_val_ptr, form_ptr };
    skse_call_raw(c, TESV_VMPACK_FORM, 0, 0, 1, registry, 2, args, NULL, NULL);
}

void skse_pack_form_typed(CPU *c, uint32_t registry, uint32_t out_vm_val_ptr,
                          uint32_t form_ptr, uint32_t form_type) {
    if (!out_vm_val_ptr || !MEM) return;
    P32(out_vm_val_ptr + 0u, 0u);
    P32(out_vm_val_ptr + 4u, 0u);
    if (!form_ptr || !registry) return;
    if (form_type == 0u) {
        skse_pack_form(c, registry, out_vm_val_ptr, form_ptr);
        return;
    }

    uint32_t ti = skse_get_form_type_info(c, registry, form_type);
    if (!ti || ti < 0x10u || (ti >= 0x0bu && ti <= 0x0fu) || (ti & 1u)) {
        skse_pack_form(c, registry, out_vm_val_ptr, form_ptr);
        return;
    }

    uint32_t policy = skse_call_vtable(c, registry, 0xB0u, 0, NULL);
    uint32_t p_vt = policy ? G32(policy) : 0u;
    uint32_t fn_handle = p_vt ? G32(p_vt + 0x10u) : 0u;
    if (!fn_handle) {
        skse_pack_form(c, registry, out_vm_val_ptr, form_ptr);
        return;
    }

    uint32_t handle_hi = 0u;
    uint32_t hargs[2] = { form_type, form_ptr };
    uint32_t handle_lo = skse_call_raw(c, fn_handle, 1, policy, 0, 0, 2, hargs, NULL, &handle_hi);

    uint32_t scratch = gmalloc(16u);
    if (!scratch) {
        skse_pack_form(c, registry, out_vm_val_ptr, form_ptr);
        return;
    }
    uint32_t obj_slot = scratch + 0u;
    uint32_t tmp_val  = scratch + 8u;
    P32(obj_slot, 0u);

    uint32_t rargs[4] = { handle_lo, handle_hi, G32(ti + 4u), obj_slot };
    uint32_t resolved = skse_call_vtable(c, registry, 0x6Cu, 4, rargs);
    if ((resolved & 0xFFu) == 0u) {
        uint32_t cargs[2] = { ti + 4u, obj_slot };
        uint32_t created = skse_call_vtable(c, registry, 0x50u, 2, cargs);
        if ((created & 0xFFu) != 0u && G32(obj_slot) != 0u) {
            uint32_t bind_policy = skse_call_vtable(c, registry, 0xB8u, 0, NULL);
            if (bind_policy) {
                uint32_t bargs[3] = { obj_slot, handle_lo, handle_hi };
                skse_call_thiscall(c, TESV_OBJBIND_BINDOBJECT, bind_policy, 3, bargs);
            }
        }
    }

    uint32_t obj = G32(obj_slot);
    if (obj) {
        P32(tmp_val + 0u, ti);
        P32(tmp_val + 4u, 0u);
        skse_vm_value_assign(c, out_vm_val_ptr, tmp_val);
        skse_vm_value_destroy(c, tmp_val);
        uint32_t sargs[1] = { obj_slot };
        skse_call_thiscall(c, TESV_VMVALUE_SETIDENT, out_vm_val_ptr, 1, sargs);
        if (skse_call_thiscall(c, TESV_VMIDENT_DECREF, obj, 0, NULL) == 0u) {
            skse_call_thiscall(c, TESV_VMIDENT_DTOR, obj, 0, NULL);
            skse_form_free(c, obj);
        }
    }
    gfree(scratch);
}

// Papyrus classes that are not TESForm subclasses still get their VMTypeInfo out of
// the registry's form-type slot (+0x28), under their own VM type ids: the engine asks
// for 0x88 (Alias / BGSBaseAlias) at 0x00915F27 and for 0x89 (ReferenceAlias /
// BGSRefAlias) at 0x008C7DB7. Returns 0 for a class we have no verified id for, so
// callers fall back to the plain Form type rather than inventing one.
uint32_t skse_get_class_type_info(CPU *c, uint32_t registry, const char *class_name) {
    if (!class_name || !class_name[0]) return 0;
    uint32_t id = 0;
    if (strcasecmp(class_name, "Alias") == 0)               id = 0x88u;
    else if (strcasecmp(class_name, "ReferenceAlias") == 0) id = 0x89u;
    else return 0;
    return skse_get_form_type_info(c, registry, id);
}

// BGSBaseAlias is not a TESForm, so it has its own packer. Same shape as
// TESV_VMPACK_FORM: EAX carries the registry, the two stack arguments are the output
// VMValue and the object. Verified at 0x00917010, which is what the vanilla
// Quest.GetAlias implementation (0x009152C0) calls.
void skse_pack_alias(CPU *c, uint32_t registry, uint32_t out_vm_val_ptr, uint32_t alias_ptr) {
    uint32_t args[2] = { out_vm_val_ptr, alias_ptr };
    skse_call_raw(c, TESV_VMPACK_ALIAS, 0, 0, 1, registry, 2, args, NULL, NULL);
}

// ReferenceAlias packer (0x008CE300, identical to 0x00917010 except it requests type id 0x89).
void skse_pack_refalias(CPU *c, uint32_t registry, uint32_t out_vm_val_ptr, uint32_t alias_ptr) {
    uint32_t args[2] = { out_vm_val_ptr, alias_ptr };
    skse_call_raw(c, TESV_VMPACK_REFALIAS, 0, 0, 1, registry, 2, args, NULL, NULL);
}

uint32_t skse_get_form_type_info(CPU *c, uint32_t registry, uint32_t form_type) {
    if (!c || !registry || !MEM) return 0;
    uint32_t slot = gmalloc(8);
    if (!slot) return 0;
    P32(slot, 0);
    P32(slot + 4, 0);
    if (form_type == 0) {
        uint32_t args[2] = { slot, registry };
        skse_call_cdecl(c, TESV_VMGET_FORM_TYPEINFO, 2, args);
    } else {
        uint32_t args[2] = { form_type, slot };
        skse_call_vtable(c, registry, 0x28, 2, args);
    }
    uint32_t type_info = G32(slot);
    gfree(slot);
    return type_info;
}

uint32_t skse_vm_create_array(CPU *c, uint32_t elem_type, uint32_t len) {
    uint32_t reg = skse_get_registry();
    if (!reg || !MEM) return 0;
    uint32_t scratch = gmalloc(16);
    if (!scratch) return 0;
    P32(scratch + 0, elem_type);
    P32(scratch + 4, 0);
    uint32_t args[3] = { scratch, len, scratch + 4 };
    uint32_t ok = skse_call_vtable(c, reg, 0x54, 3, args);
    uint32_t arr = (ok & 0xffu) ? G32(scratch + 4) : 0;
    gfree(scratch);
    return arr;
}

void skse_vm_value_assign(CPU *c, uint32_t dst_vm_val, uint32_t src_vm_val) {
    uint32_t args[1] = { src_vm_val };
    skse_call_thiscall(c, TESV_VMVALUE_ASSIGN, dst_vm_val, 1, args);
}

void skse_vm_value_destroy(CPU *c, uint32_t vm_val) {
    skse_call_thiscall(c, TESV_VMVALUE_DESTROY, vm_val, 0, NULL);
}

uint32_t skse_rtti_cast(CPU *c, uint32_t ptr, uint32_t from_rtti, uint32_t to_rtti) {
    if (!c || !MEM || ptr <= 0x10000u || ptr >= 0xF0000000u || !from_rtti || !to_rtti) return 0;
    uint32_t args[5] = { ptr, 0u, from_rtti, to_rtti, 0u };
    uint32_t res = skse_call_cdecl(c, TESV_RTDYNAMICCAST, 5, args);
    return (res > 0x10000u && res < 0xF0000000u) ? res : 0u;
}

const char *skse_form_get_name(uint32_t form_ptr) {
    if (!form_ptr || !MEM) return "";
    // TESFullName component sits after TESForm (0x14 bytes) on TESObjectWEAP/ARMO/MISC/ALCH/INGR/BOOK/KEYM/SLGM/AMMO/NPC_/ACTI/CONT/DOOR/LIGH/STAT
    uint8_t ftype = MEM[form_ptr + 0x12];
    uint32_t fs = 0;
    switch (ftype) {
    case 0x16: case 0x17: case 0x18: case 0x19: case 0x1A: case 0x1B:
    case 0x1C: case 0x1D: case 0x1E: case 0x1F: case 0x20: case 0x21:
    case 0x23: case 0x24: case 0x26: case 0x29: case 0x2A: case 0x2B:
    case 0x2D: case 0x2E: case 0x30: case 0x31:
        // Standard TESFullName mixin at +0x14 (vtable +0x00, BSFixedString name at +0x04)
        fs = G32(form_ptr + 0x18);
        break;
    default:
        break;
    }
    if (fs > 0x10000u && fs < 0xF0000000u) {
        return GSTR(fs);
    }
    return "";
}

uint32_t skse_get_movie_view(CPU *c, const char *menu_name) {
    (void)c;
    if (!MEM || !menu_name || !menu_name[0]) return 0;
    uint32_t mm = G32(TESV_MENUMANAGER_PTR);
    if (mm <= 0x10000u || mm >= 0xF0000000u) return 0;
    uint32_t menu_table = mm + 0xA4u;
    uint32_t cap = G32(menu_table + 0x04u);
    uint32_t entries = G32(menu_table + 0x18u);
    if (cap == 0 || cap > 4096u || entries <= 0x10000u || entries >= 0xF0000000u) return 0;
    for (uint32_t i = 0; i < cap; i++) {
        uint32_t ent = entries + i * 16u;
        if (G32(ent + 0x0Cu) == 0u) continue;
        uint32_t name_va = G32(ent + 0x00u);
        if (name_va <= 0x10000u || name_va >= 0xF0000000u) continue;
        const char *nm = GSTR(name_va);
        if (nm && strcasecmp(nm, menu_name) == 0) {
            uint32_t imenu = G32(ent + 0x04u);
            if (imenu <= 0x10000u || imenu >= 0xF0000000u) return 0;
            uint32_t view = G32(imenu + 0x08u); // IMenu::view
            return (view > 0x10000u && view < 0xF0000000u) ? view : 0;
        }
    }
    return 0;
}

int skse_is_menu_open(CPU *c, const char *menu_name) {
    if (!c || !MEM || !menu_name || !menu_name[0]) return 0;
    uint32_t mm = G32(TESV_MENUMANAGER_PTR);
    if (!mm) return 0;
    uint32_t scratch = gmalloc(8);
    if (!scratch) return 0;
    skse_fixed_string_init(c, scratch, menu_name);
    uint32_t args[1] = { scratch };
    uint32_t r = skse_call_thiscall(c, TESV_MENUMANAGER_IS_OPEN, mm, 1, args);
    skse_fixed_string_release(c, scratch);
    gfree(scratch);
    return (r & 0xffu) != 0;
}

void skse_core_init(void) {
    skse_events_init();
}

void skse_core_reset(void) {
    skse_events_reset();
    skse_papyrus_reset();
    skse_scaleform_reset();
}

void rt_skse_call(CPU *c, uint32_t a) {
    if (a == SKSE_RET_THUNK) {
        uint32_t sp = REG(c, R_ESP);
        SETREG(c, R_ESP, sp + 4);
        return;
    }
    if (a == SKSE_THUNK_PAPYRUS_RUN) {
        skse_papyrus_run_thunk(c);
        return;
    }
    if (a == SKSE_THUNK_FNARGS_DTOR) {
        RET(c, 0, 1);
        return;
    }
    if (a == SKSE_THUNK_FNARGS_COPY) {
        skse_events_fnargs_copy_thunk(c);
        return;
    }
    if (a == SKSE_THUNK_CUSTOMMENU_CREATE) {
        skse_custom_menu_create_thunk(c);
        return;
    }
    if (a == SKSE_THUNK_GFX_CALL) {
        skse_scaleform_call_thunk(c);
        return;
    }
    if (a == SKSE_THUNK_GFX_DTOR) {
        RET(c, 0, 1);
        return;
    }
    fprintf(stderr, "[skse] unknown thunk %#x\n", a);
    RET(c, 0, 0);
}
