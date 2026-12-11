#include "skse_plugins.h"
#include "skse_papyrus.h"
#include "skse_papyrus_internal.h"
#include "skse_guest.h"
#include <math.h>
#include <string.h>

// Verified TESV.exe 1.9.32.0.8 addresses & BSFaceGenAnimationData offsets
// (confirmed in tu_000b3.c g_59ddd0 / g_59db90 / g_59e320 and skse_papyrus_p4b.c):
//   Actor vtable +0x18C -> BSFaceGenAnimationData*
//   BSFaceGenKeyframeMultiple: +0x0C float *values, +0x10 uint32_t count, +0x14 uint8_t isUpdated
//   +0x10 Expression1 (17), +0x28 Expression2 (17), +0x88 Expression3 (17),
//   +0xA0 Modifier2 (17),   +0xD0 Phoneme2 (16), +0x1A6 overrideFlag (byte)
#define MFG_FORMTYPE_ACTOR              0x3Eu
#define MFG_ACTOR_VT_FACEGEN            0x18Cu
#define MFG_FACEGEN_SET_EXPR_OVERRIDE   0x0059DB90u
#define MFG_KF_EXPR1_OFF                0x10u
#define MFG_KF_EXPR2_OFF                0x28u
#define MFG_KF_EXPR3_OFF                0x88u
#define MFG_KF_MODIFIER2_OFF            0xA0u
#define MFG_KF_PHONEME2_OFF             0xD0u
#define MFG_OVERRIDE_FLAG_OFF           0x1A6u
#define MFG_EXPR_COUNT                  17u
#define MFG_MODIFIER_COUNT              17u
#define MFG_PHONEME_COUNT               16u

static uint32_t mfg_get_anim_data(PapyrusCtx *ctx, int actor_arg_idx) {
    if (!ctx || !ctx->c || !MEM) return 0u;
    uint32_t actor = skse_ctx_form(ctx, actor_arg_idx);
    if (!skse_valid_ptr(actor)) return 0u;
    if (MEM[actor + 0x12u] != MFG_FORMTYPE_ACTOR) return 0u;
    uint32_t anim = skse_call_vtable(ctx->c, actor, MFG_ACTOR_VT_FACEGEN, 0, NULL);
    return skse_valid_ptr(anim) ? anim : 0u;
}

static int mfg_kf_write(uint32_t anim, uint32_t kf_off, uint32_t max_cnt, int32_t id, float val) {
    if (!skse_valid_ptr(anim) || id < 0 || (uint32_t)id >= max_cnt) return 0;
    uint32_t kf = anim + kf_off;
    uint32_t vals = G32(kf + 0x0Cu);
    uint32_t cnt = G32(kf + 0x10u);
    if (!skse_valid_ptr(vals) || (uint32_t)id >= cnt) return 0;
    if (val < 0.0f) val = 0.0f;
    if (val > 1.0f) val = 1.0f;
    uint32_t bits = 0u;
    memcpy(&bits, &val, 4u);
    P32(vals + (uint32_t)id * 4u, bits);
    MEM[kf + 0x14u] = 1u;
    return 1;
}

static int mfg_kf_read(uint32_t anim, uint32_t kf_off, uint32_t max_cnt, int32_t id, float *out_val) {
    if (!skse_valid_ptr(anim) || id < 0 || (uint32_t)id >= max_cnt) return 0;
    uint32_t kf = anim + kf_off;
    uint32_t vals = G32(kf + 0x0Cu);
    uint32_t cnt = G32(kf + 0x10u);
    if (!skse_valid_ptr(vals) || (uint32_t)id >= cnt) return 0;
    uint32_t bits = G32(vals + (uint32_t)id * 4u);
    float f = 0.0f;
    memcpy(&f, &bits, 4u);
    if (out_val) *out_val = f;
    return 1;
}

static void mfg_kf_zero(uint32_t anim, uint32_t kf_off, uint32_t max_cnt) {
    if (!skse_valid_ptr(anim)) return;
    uint32_t kf = anim + kf_off;
    uint32_t vals = G32(kf + 0x0Cu);
    uint32_t cnt = G32(kf + 0x10u);
    if (!skse_valid_ptr(vals)) return;
    if (cnt > max_cnt) cnt = max_cnt;
    for (uint32_t i = 0; i < cnt; i++) {
        P32(vals + i * 4u, 0u);
    }
    MEM[kf + 0x14u] = 1u;
}

static int mfg_set_internal(CPU *c, uint32_t anim, int32_t mode, int32_t id, int32_t value) {
    if (!skse_valid_ptr(anim)) return 0;
    if (mode == -1) {
        mfg_kf_zero(anim, MFG_KF_PHONEME2_OFF, MFG_PHONEME_COUNT);
        mfg_kf_zero(anim, MFG_KF_MODIFIER2_OFF, MFG_MODIFIER_COUNT);
        MEM[anim + MFG_OVERRIDE_FLAG_OFF] = 0u;
        uint32_t args[2] = { 0xFFFFFFFFu, 0u };
        skse_call_thiscall(c, MFG_FACEGEN_SET_EXPR_OVERRIDE, anim, 2, args);
        return 1;
    }
    if (value < 0) value = 0;
    if (value > 100) value = 100;
    float f = (float)value / 100.0f;
    if (mode == 0) {
        return mfg_kf_write(anim, MFG_KF_PHONEME2_OFF, MFG_PHONEME_COUNT, id, f);
    }
    if (mode == 1) {
        return mfg_kf_write(anim, MFG_KF_MODIFIER2_OFF, MFG_MODIFIER_COUNT, id, f);
    }
    return 0;
}

static int32_t mfg_get_internal(uint32_t anim, int32_t mode, int32_t id) {
    if (!skse_valid_ptr(anim)) return -1;
    float f = 0.0f;
    if (mode == 0) {
        if (!mfg_kf_read(anim, MFG_KF_PHONEME2_OFF, MFG_PHONEME_COUNT, id, &f)) return -1;
        return (int32_t)lroundf(f * 100.0f);
    }
    if (mode == 1) {
        if (!mfg_kf_read(anim, MFG_KF_MODIFIER2_OFF, MFG_MODIFIER_COUNT, id, &f)) return -1;
        return (int32_t)lroundf(f * 100.0f);
    }
    if (mode == 2) {
        float best = 0.0f, tmp = 0.0f;
        int ok = 0;
        if (mfg_kf_read(anim, MFG_KF_EXPR3_OFF, MFG_EXPR_COUNT, id, &tmp)) { ok = 1; if (tmp > best) best = tmp; }
        if (mfg_kf_read(anim, MFG_KF_EXPR2_OFF, MFG_EXPR_COUNT, id, &tmp)) { ok = 1; if (tmp > best) best = tmp; }
        if (mfg_kf_read(anim, MFG_KF_EXPR1_OFF, MFG_EXPR_COUNT, id, &tmp)) { ok = 1; if (tmp > best) best = tmp; }
        return ok ? (int32_t)lroundf(best * 100.0f) : -1;
    }
    return -1;
}

static void fn_Mfg_SetPhonemeModifier(PapyrusCtx *ctx) {
    uint32_t anim = mfg_get_anim_data(ctx, 0);
    int32_t mode = skse_ctx_int(ctx, 1, -99);
    int32_t id = skse_ctx_int(ctx, 2, -1);
    int32_t val = skse_ctx_int(ctx, 3, 0);
    skse_ctx_ret_bool(ctx, mfg_set_internal(ctx->c, anim, mode, id, val));
}

static void fn_Mfg_GetPhonemeModifier(PapyrusCtx *ctx) {
    uint32_t anim = mfg_get_anim_data(ctx, 0);
    int32_t mode = skse_ctx_int(ctx, 1, -1);
    int32_t id = skse_ctx_int(ctx, 2, -1);
    skse_ctx_ret_int(ctx, mfg_get_internal(anim, mode, id));
}

static void fn_Mfg_GetPhoneme(PapyrusCtx *ctx) {
    uint32_t anim = mfg_get_anim_data(ctx, 0);
    int32_t id = skse_ctx_int(ctx, 1, -1);
    skse_ctx_ret_int(ctx, mfg_get_internal(anim, 0, id));
}

static void fn_Mfg_GetModifier(PapyrusCtx *ctx) {
    uint32_t anim = mfg_get_anim_data(ctx, 0);
    int32_t id = skse_ctx_int(ctx, 1, -1);
    skse_ctx_ret_int(ctx, mfg_get_internal(anim, 1, id));
}

static void fn_Mfg_SetPhoneme(PapyrusCtx *ctx) {
    uint32_t anim = mfg_get_anim_data(ctx, 0);
    int32_t id = skse_ctx_int(ctx, 1, -1);
    int32_t val = skse_ctx_int(ctx, 2, 0);
    skse_ctx_ret_bool(ctx, mfg_set_internal(ctx->c, anim, 0, id, val));
}

static void fn_Mfg_SetModifier(PapyrusCtx *ctx) {
    uint32_t anim = mfg_get_anim_data(ctx, 0);
    int32_t id = skse_ctx_int(ctx, 1, -1);
    int32_t val = skse_ctx_int(ctx, 2, 0);
    skse_ctx_ret_bool(ctx, mfg_set_internal(ctx->c, anim, 1, id, val));
}

static void mfg_find_dominant_expr(uint32_t anim, int32_t *out_idx, float *out_val) {
    int32_t best_idx = 0;
    float best_val = 0.0f;
    static const uint32_t kExprOffs[3] = { MFG_KF_EXPR3_OFF, MFG_KF_EXPR2_OFF, MFG_KF_EXPR1_OFF };
    for (int i = 0; i < (int)MFG_EXPR_COUNT; i++) {
        for (int k = 0; k < 3; k++) {
            float v = 0.0f;
            if (mfg_kf_read(anim, kExprOffs[k], MFG_EXPR_COUNT, i, &v) && v > best_val) {
                best_val = v;
                best_idx = i;
            }
        }
    }
    if (out_idx) *out_idx = (best_val > 0.001f) ? best_idx : 0;
    if (out_val) *out_val = (best_val > 0.001f) ? best_val : 0.0f;
}

static void fn_Mfg_GetExpression(PapyrusCtx *ctx) {
    uint32_t anim = mfg_get_anim_data(ctx, 0);
    if (!anim) { skse_ctx_ret_int(ctx, -1); return; }
    int32_t idx = 0;
    mfg_find_dominant_expr(anim, &idx, NULL);
    skse_ctx_ret_int(ctx, idx);
}

static void fn_Mfg_GetExpressionValue(PapyrusCtx *ctx) {
    uint32_t anim = mfg_get_anim_data(ctx, 0);
    if (!anim) { skse_ctx_ret_int(ctx, -1); return; }
    float v = 0.0f;
    mfg_find_dominant_expr(anim, NULL, &v);
    skse_ctx_ret_int(ctx, (int32_t)lroundf(v * 100.0f));
}

static void fn_Mfg_Reset(PapyrusCtx *ctx) {
    uint32_t anim = mfg_get_anim_data(ctx, 0);
    skse_ctx_ret_bool(ctx, mfg_set_internal(ctx->c, anim, -1, 0, 0));
}

void skse_register_plugin_mfg(CPU *c, uint32_t reg) {
    uint32_t act_t = SKSE_TYPE_TYPED_MARKER(MFG_FORMTYPE_ACTOR);
    const uint32_t a_act[1]    = { act_t };
    const uint32_t a_act_i[2]  = { act_t, SKSE_VM_INT };
    const uint32_t a_act_ii[3] = { act_t, SKSE_VM_INT, SKSE_VM_INT };
    const uint32_t a_act_iii[4]= { act_t, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_INT };

    skse_reg_papyrus_fn(c, reg, "MfgConsoleFunc", "SetPhonemeModifier", 1, SKSE_VM_BOOL, 4, a_act_iii, fn_Mfg_SetPhonemeModifier);
    skse_reg_papyrus_fn(c, reg, "MfgConsoleFunc", "GetPhonemeModifier", 1, SKSE_VM_INT,  3, a_act_ii,  fn_Mfg_GetPhonemeModifier);
    skse_reg_papyrus_fn(c, reg, "MfgConsoleFunc", "GetPhoneme",         1, SKSE_VM_INT,  2, a_act_i,   fn_Mfg_GetPhoneme);
    skse_reg_papyrus_fn(c, reg, "MfgConsoleFunc", "GetModifier",        1, SKSE_VM_INT,  2, a_act_i,   fn_Mfg_GetModifier);
    skse_reg_papyrus_fn(c, reg, "MfgConsoleFunc", "SetPhoneme",         1, SKSE_VM_BOOL, 3, a_act_ii,  fn_Mfg_SetPhoneme);
    skse_reg_papyrus_fn(c, reg, "MfgConsoleFunc", "SetModifier",        1, SKSE_VM_BOOL, 3, a_act_ii,  fn_Mfg_SetModifier);
    skse_reg_papyrus_fn(c, reg, "MfgConsoleFunc", "GetExpression",      1, SKSE_VM_INT,  1, a_act,     fn_Mfg_GetExpression);
    skse_reg_papyrus_fn(c, reg, "MfgConsoleFunc", "GetExpressionValue", 1, SKSE_VM_INT,  1, a_act,     fn_Mfg_GetExpressionValue);
    skse_reg_papyrus_fn(c, reg, "MfgConsoleFunc", "Reset",              1, SKSE_VM_BOOL, 1, a_act,     fn_Mfg_Reset);
}
