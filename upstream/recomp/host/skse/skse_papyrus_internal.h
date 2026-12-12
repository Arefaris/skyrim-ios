#pragma once
#include <stdint.h>
#include "host.h"
#include "skse_guest.h"

#define SKSE_TYPE_FORM_MARKER          0xFFFFFF01u
#define SKSE_TYPE_FORM_ARR_MARKER      0xFFFFFF02u
#define SKSE_TYPE_TYPED_MARKER(ft)     (0xFFFE0000u | ((uint32_t)(ft) & 0xFFu))
#define SKSE_TYPE_TYPED_ARR_MARKER(ft) (0xFFFD0000u | ((uint32_t)(ft) & 0xFFu))
#define SKSE_TYPE_CLASS_MARKER(ci)     (0xFFFC0000u | ((uint32_t)(ci) & 0xFFu))
#define SKSE_TYPE_CLASS_ARR_MARKER(ci) (0xFFFB0000u | ((uint32_t)(ci) & 0xFFu))

// Papyrus classes that are not TESForm subclasses, so GetFormTypeInfo cannot name them.
enum {
    SKSE_CLS_ALIAS          = 0,
    SKSE_CLS_REFERENCEALIAS = 1,
    SKSE_CLS_COUNT          = 2,
};

typedef struct {
    CPU *c;
    uint32_t reg;
    uint32_t base_val;
    uint32_t frame;
    uint32_t page_off;
    uint32_t res_val;
    int nargs;
    uint32_t ret_form_type;
} PapyrusCtx;

typedef void (*SKSEPapyrusFn)(PapyrusCtx *ctx);

int         skse_valid_ptr(uint32_t p);

// Actor value id <-> name, spelled as the engine's own ActorValueList names them.
// Defined in skse_papyrus_p4c.c, which owns the table read out of the engine's
// initialiser. skse_av_name returns "" and skse_av_id returns -1 when unknown.
const char *skse_av_name(int32_t av_id);
int32_t     skse_av_id(const char *name);

uint32_t    skse_ctx_raw_arg(PapyrusCtx *ctx, int idx);
int32_t     skse_ctx_int(PapyrusCtx *ctx, int idx, int32_t def);
float       skse_ctx_float(PapyrusCtx *ctx, int idx, float def);
int         skse_ctx_bool(PapyrusCtx *ctx, int idx, int def);
const char *skse_ctx_str(PapyrusCtx *ctx, int idx);
uint32_t    skse_ctx_form(PapyrusCtx *ctx, int idx);
uint32_t    skse_ctx_alias(PapyrusCtx *ctx, int idx);
uint32_t    skse_ctx_self_form(PapyrusCtx *ctx);
uint64_t    skse_ctx_self_handle(PapyrusCtx *ctx);

void skse_ctx_ret_bool(PapyrusCtx *ctx, int b);
void skse_ctx_ret_int(PapyrusCtx *ctx, int32_t val);
void skse_ctx_ret_float(PapyrusCtx *ctx, float val);
void skse_ctx_ret_str(PapyrusCtx *ctx, const char *s);
void skse_ctx_ret_form(PapyrusCtx *ctx, uint32_t form_ptr);
void skse_ctx_ret_alias(PapyrusCtx *ctx, uint32_t alias_ptr);
void skse_ctx_ret_refalias(PapyrusCtx *ctx, uint32_t alias_ptr);
void skse_ctx_ret_array(PapyrusCtx *ctx, uint32_t arr_type, uint32_t arr_ptr);

// Array argument access: returns the guest VMArray pointer (0 when the argument is
// None) and writes its length. Elements live at arr + 0x14 + i*8 as VMValue pairs.
uint32_t    skse_ctx_arr(PapyrusCtx *ctx, int idx, uint32_t *out_len);
uint32_t    skse_arr_elem(uint32_t arr, uint32_t idx);
int32_t     skse_arr_int(uint32_t arr, uint32_t idx, int32_t def);
float       skse_arr_float(uint32_t arr, uint32_t idx, float def);
const char *skse_arr_str(uint32_t arr, uint32_t idx);
int         skse_arr_bool(uint32_t arr, uint32_t idx, int def);
uint32_t    skse_arr_form(PapyrusCtx *ctx, uint32_t arr, uint32_t idx);
uint32_t    skse_arr_alias(PapyrusCtx *ctx, uint32_t arr, uint32_t idx);

void skse_arr_set_int(PapyrusCtx *ctx, uint32_t arr, uint32_t idx, int32_t val);
void skse_arr_set_float(PapyrusCtx *ctx, uint32_t arr, uint32_t idx, float val);
void skse_arr_set_str(PapyrusCtx *ctx, uint32_t arr, uint32_t idx, const char *val);
void skse_arr_set_form(PapyrusCtx *ctx, uint32_t arr, uint32_t idx, uint32_t form_ptr);

uint32_t    skse_form_id_of(uint32_t form_ptr);
void        skse_refresh_mod_name_cache(void);
const char *skse_cached_mod_name(uint8_t mod_idx);
int         skse_cached_mod_index(const char *mod_name);
void        skse_set_cached_mod_name_for_test(uint8_t mod_idx, const char *mod_name);

// Array returns. form_type is a FormType id (0 == plain Form); forms may be NULL
// when n == 0. Each helper assigns the result and leaves the guest array owned by
// the VM.
void skse_ctx_ret_form_arr(PapyrusCtx *ctx, uint32_t form_type, const uint32_t *forms, uint32_t n);
void skse_ctx_ret_alias_arr(PapyrusCtx *ctx, uint32_t cls_idx, const uint32_t *aliases, uint32_t n);
void skse_ctx_ret_int_arr(PapyrusCtx *ctx, const int32_t *vals, uint32_t n);
void skse_ctx_ret_flt_arr(PapyrusCtx *ctx, const float *vals, uint32_t n);
void skse_ctx_ret_bool_arr(PapyrusCtx *ctx, const uint8_t *vals, uint32_t n);
void skse_ctx_ret_str_arr(PapyrusCtx *ctx, const char *const *vals, uint32_t n);

// Worn item lookup shared with phase 3 Actor.GetWornForm (defined in skse_papyrus_p4b.c).
uint32_t skse_actor_get_worn_form(CPU *c, uint32_t actor, uint32_t slot_mask);
// Player tint mask array accessors (defined in skse_papyrus_p4b.c).
uint32_t skse_player_tint_count(void);
uint32_t skse_player_tint_at(uint32_t idx);
// NiNode / NiAVObject helpers (defined in skse_papyrus_p4c.c).
uint32_t skse_ni_find_node(CPU *c, uint32_t ref, const char *name, int first_person);
void     skse_ni_update_node(CPU *c, uint32_t node);
void     skse_ni_apply_texture_set(CPU *c, uint32_t node, uint32_t tset);

void skse_reg_papyrus_fn(CPU *c, uint32_t reg, const char *cls, const char *name,
                         int is_static, uint32_t ret_type, int nargs,
                         const uint32_t *arg_types, SKSEPapyrusFn fn);

void skse_register_phase3_papyrus(CPU *c, uint32_t reg);
void skse_register_phase4a_papyrus(CPU *c, uint32_t reg);
void skse_register_phase4b_papyrus(CPU *c, uint32_t reg);
void skse_p4b_reset(void);
void skse_register_phase4c_papyrus(CPU *c, uint32_t reg);
