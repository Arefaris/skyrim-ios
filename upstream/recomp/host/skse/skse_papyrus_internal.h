#pragma once
#include <stdint.h>
#include "host.h"
#include "skse_guest.h"

#define SKSE_TYPE_FORM_MARKER          0xFFFFFF01u
#define SKSE_TYPE_FORM_ARR_MARKER      0xFFFFFF02u
#define SKSE_TYPE_TYPED_MARKER(ft)     (0xFFFE0000u | ((uint32_t)(ft) & 0xFFu))
#define SKSE_TYPE_TYPED_ARR_MARKER(ft) (0xFFFD0000u | ((uint32_t)(ft) & 0xFFu))

typedef struct {
    CPU *c;
    uint32_t reg;
    uint32_t base_val;
    uint32_t frame;
    uint32_t page_off;
    uint32_t res_val;
    int nargs;
} PapyrusCtx;

typedef void (*SKSEPapyrusFn)(PapyrusCtx *ctx);

uint32_t    skse_ctx_raw_arg(PapyrusCtx *ctx, int idx);
int32_t     skse_ctx_int(PapyrusCtx *ctx, int idx, int32_t def);
float       skse_ctx_float(PapyrusCtx *ctx, int idx, float def);
int         skse_ctx_bool(PapyrusCtx *ctx, int idx, int def);
const char *skse_ctx_str(PapyrusCtx *ctx, int idx);
uint32_t    skse_ctx_form(PapyrusCtx *ctx, int idx);
uint32_t    skse_ctx_self_form(PapyrusCtx *ctx);

void skse_ctx_ret_bool(PapyrusCtx *ctx, int b);
void skse_ctx_ret_int(PapyrusCtx *ctx, int32_t val);
void skse_ctx_ret_float(PapyrusCtx *ctx, float val);
void skse_ctx_ret_str(PapyrusCtx *ctx, const char *s);
void skse_ctx_ret_form(PapyrusCtx *ctx, uint32_t form_ptr);
void skse_ctx_ret_array(PapyrusCtx *ctx, uint32_t arr_type, uint32_t arr_ptr);

void skse_reg_papyrus_fn(CPU *c, uint32_t reg, const char *cls, const char *name,
                         int is_static, uint32_t ret_type, int nargs,
                         const uint32_t *arg_types, SKSEPapyrusFn fn);

void skse_register_phase3_papyrus(CPU *c, uint32_t reg);
