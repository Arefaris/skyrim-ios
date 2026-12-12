// SKSE 1.7.3 Papyrus natives, phase 4C: combat styles, magic effects, factions, actor values & NiNode access.
//
// Every function below is declared native by the SKSE 1.7.3 scripts shipped in
// Data/Scripts, so the Papyrus linker needs a binding with the exact signature or
// the whole script fails to load. Signatures here were generated from the shipped
// .pex files and must not be edited; only the bodies are hand-written.
//
// A body marked TODO(phase4) is a safe neutral stub: it returns 0 / false / "" /
// an empty array of the right element type. Never guess a struct offset to replace
// one - a wrong offset reads or writes arbitrary guest memory. Leave the stub.

#include "skse_papyrus_internal.h"
#include "skse_guest.h"
#include <string.h>
#include <strings.h>
#include <math.h>

#define reg_pfn  skse_reg_papyrus_fn
#define p_int    skse_ctx_int
#define p_flt    skse_ctx_float
#define p_bool   skse_ctx_bool
#define p_str    skse_ctx_str
#define p_form   skse_ctx_form
#define p_self   skse_ctx_self_form
#define r_bool   skse_ctx_ret_bool
#define r_int    skse_ctx_ret_int
#define r_flt    skse_ctx_ret_float
#define r_str    skse_ctx_ret_str
#define r_form   skse_ctx_ret_form
#define r_arr    skse_ctx_ret_array

#define valid_ptr skse_valid_ptr

// ---- Verified TESV.exe 1.9.32.0.8 addresses used by this file (not in skse_guest.h) ----
// Both come from the engine's own skill threshold function at 0x0075FE10, which computes
//   pow(level, fSkillUseCurve) * improveMult + improveOffset   (0 once level >= the cap):
//   fld [0x1077374] / fcomp / jne -> return 0     the cap, a 100.0f constant in .rdata
//   fld [0x01B163BC] / call pow                   the fSkillUseCurve value
// The static initialiser at 0x00FE4B60 builds the Setting object 0x01B163B8 from the name
// "fSkillUseCurve"; a Setting keeps its value at +4, so the live float is at 0x01B163BC.
#define TESV_P4C_SKILL_LEVEL_CAP         0x01077374u  // const float
#define TESV_P4C_SKILL_USE_CURVE_VALUE   0x01B163BCu  // float, Setting "fSkillUseCurve" +4
#define TESV_P4C_ACTOR_HAS_PERK          0x006AA190u  // Actor::HasPerk(BGSPerk*), __thiscall, RET 4
#define P4C_PI                           3.14159265358979323846

// ---- shared guest-memory helpers ----

static float rd_f32(uint32_t addr) {
    uint32_t bits = G32(addr);
    float f;
    memcpy(&f, &bits, sizeof f);
    return f;
}

static void wr_f32(uint32_t addr, float v) {
    uint32_t bits;
    memcpy(&bits, &v, sizeof bits);
    P32(addr, bits);
}

static uint16_t rd_u16(uint32_t addr) {
    uint16_t v;
    memcpy(&v, MEM + addr, sizeof v);
    return v;
}

static void wr_u16(uint32_t addr, uint16_t v) {
    memcpy(MEM + addr, &v, sizeof v);
}

// Every TESForm constructor stores its form type byte at +0x12 (0x50 in the TESCombatStyle
// constructor at 0x00496A00, 0x12 in the EffectSetting one at 0x00404630). Returns `form`
// when it is a plausible guest pointer to a form of `form_type`, otherwise 0. Used for the
// receiver and for every form read from or written into a field.
static uint32_t form_of_type(uint32_t form, uint32_t form_type) {
    if (!valid_ptr(form) || MEM[form + 0x12u] != (uint8_t)form_type) return 0u;
    return form;
}

// ---- ActorValueInfo (22) ----

// ActorValueInfo (form type 0x5F). The engine keeps every AV in one table: the global at
// TESV_ACTORVALUELIST_PTR points at a list whose 164 slots (+0x04 + 4 * avId) hold the
// ActorValueInfo*s (lookups at 0x005AD350 and 0x00529331, builder 0x005AD710 in TESV.exe).
// The id is not stored in the form, so it is recovered by finding the form in that table.
// Pinned from the form constructor 0x005AD1B0, loader 0x005AEB80 and the engine's own
// accessors 0x005AD400 (name), 0x005AD5F0 (name -> id, case-insensitive) and 0x005AD690:
//   +0x30  const char *  internal AV name ("OneHanded")
//   +0xB0  float *       AVSK block {use mult, offset mult, improve mult, improve offset};
//                        allocated only for skills (builder, type == 1), so "is a skill"
//                        is exactly "this pointer is non-null"
// The player's per-skill progress lives in PlayerSkills (PlayerCharacter +0x614; first dword
// is a data block, loaders/accessors 0x00760070, 0x00760110, 0x00760150, 0x00760250):
//   data +0x08 + 12 * k  { level, experience, level threshold }   k = avId - 6, 18 skills
//   data +0xE0 +  4 * k  legendary level (int)
// Values on an actor go through the ActorValueOwner base subobject at Actor+0x60 (Actor's RTTI
// hierarchy lists ActorValueOwner at mdisp 0x60; PlayerCharacter inherits it). Its vtable:
// +0x04 GetCurrent, +0x08 GetMaximum, +0x0C GetBase; thiscall (avId), float returned in ST0.
// Vanilla Actor.GetActorValue (0x008DB430) calls +0x04 and GetBaseActorValue (0x008DA720) calls
// +0x0C; Actor::GetActorValuePercentage (0x006A8240) divides +0x04 by +0x08.
// AddSkillExperience: vanilla Game.AdvanceSkill (0x008F0D10) calls PlayerCharacter vtable
// +0x3D8 (0x00733230) with (id, amount, 0, 0) for a skill id in 6..23 and amount > 0; that
// wrapper calls PlayerSkills::AddSkillExperience (0x00760250) with applyUseMult = 1 and
// suppressNotification = 0, and handles level-ups.
#define AVIF_FORM_TYPE         0x5Fu
#define AVIF_NAME              0x30u
#define AVIF_SKILL_DATA        0xB0u
#define AV_SLOT_COUNT          164u
#define AVSK_USE_MULT          0x00u
#define AVSK_OFFSET_MULT       0x04u
#define AVSK_IMPROVE_MULT      0x08u
#define AVSK_IMPROVE_OFFSET    0x0Cu
#define FT_CHARACTER           0x3Eu
#define PLAYER_SKILLS_OFF      0x614u
#define SKILL_FIRST_AV         6u
#define SKILL_COUNT            18u
#define SKILL_ENTRY_BASE       0x08u
#define SKILL_ENTRY_SIZE       12u
#define SKILL_ENTRY_XP         0x04u
#define SKILL_LEGENDARY_BASE   0xE0u
#define ACTOR_AV_OWNER_OFF     0x60u   // ActorValueOwner subobject inside Actor / PlayerCharacter
#define AVOWNER_VT_CURRENT     0x04u
#define AVOWNER_VT_MAXIMUM     0x08u
#define AVOWNER_VT_BASE        0x0Cu
#define PLAYER_VT_ADD_SKILL_EXPERIENCE 0x3D8u

static uint32_t av_info_by_id(uint32_t id) {
    uint32_t list = G32(TESV_ACTORVALUELIST_PTR);
    if (!valid_ptr(list) || id >= AV_SLOT_COUNT) return 0u;
    return form_of_type(G32(list + 4u + 4u * id), AVIF_FORM_TYPE);
}

static int32_t av_id_of_info(uint32_t info) {
    uint32_t list = G32(TESV_ACTORVALUELIST_PTR);
    if (!info || !valid_ptr(list)) return -1;
    for (uint32_t id = 0; id < AV_SLOT_COUNT; id++) {
        if (G32(list + 4u + 4u * id) == info) return (int32_t)id;
    }
    return -1;
}

static uint32_t avif_skill_block(PapyrusCtx *ctx) {
    uint32_t info = form_of_type(p_self(ctx), AVIF_FORM_TYPE);
    uint32_t sd = info ? G32(info + AVIF_SKILL_DATA) : 0u;
    return valid_ptr(sd) ? sd : 0u;
}

static void avsk_get(PapyrusCtx *ctx, uint32_t off) {
    uint32_t sd = avif_skill_block(ctx);
    r_flt(ctx, sd ? rd_f32(sd + off) : 0.0f);
}

static void avsk_set(PapyrusCtx *ctx, uint32_t off) {
    uint32_t sd = avif_skill_block(ctx);
    float v = p_flt(ctx, 0, 0.0f);
    if (sd && isfinite(v)) wr_f32(sd + off, v);
}

// The player's PlayerSkills data block and this skill's index k, or 0 when the receiver is
// not one of the 18 skills (ids 6..23) or the player has no skills yet.
static uint32_t player_skill_data(PapyrusCtx *ctx, uint32_t *k) {
    uint32_t info = form_of_type(p_self(ctx), AVIF_FORM_TYPE);
    int32_t id = info ? av_id_of_info(info) : -1;
    if (id < (int32_t)SKILL_FIRST_AV || id >= (int32_t)(SKILL_FIRST_AV + SKILL_COUNT)) return 0u;
    uint32_t player = form_of_type(G32(TESV_PLAYER_PTR), FT_CHARACTER);
    uint32_t skills = player ? G32(player + PLAYER_SKILLS_OFF) : 0u;
    uint32_t data = valid_ptr(skills) ? G32(skills) : 0u;
    if (!valid_ptr(data)) return 0u;
    *k = (uint32_t)id - SKILL_FIRST_AV;
    return data;
}

// Reads one value off the ActorValueOwner of the Actor argument (arg 0): slot is one of the
// AVOWNER_VT_* offsets. 0.0 when the receiver, the actor or the call is not there.
static void avif_owner_value(PapyrusCtx *ctx, uint32_t slot) {
    uint32_t info = form_of_type(p_self(ctx), AVIF_FORM_TYPE);
    uint32_t actor = form_of_type(p_form(ctx, 0), FT_CHARACTER);
    int32_t id = info ? av_id_of_info(info) : -1;
    double st0 = 0.0;
    if (id >= 0 && actor) {
        uint32_t arg = (uint32_t)id;
        skse_call_vtable_st0(ctx->c, actor + ACTOR_AV_OWNER_OFF, slot, 1, &arg, &st0);
    }
    r_flt(ctx, isfinite(st0) ? (float)st0 : 0.0f);
}

// None AddSkillExperience(Float exp)
static void fn_ActorValueInfo_AddSkillExperience(PapyrusCtx *ctx) {
    // Engine-consistent reading: the same call the vanilla Game.AdvanceSkill native makes,
    // PlayerCharacter vtable +0x3D8 (id, amount, 0, 0), which applies the skill's use mult,
    // shows the usual notification and handles level-ups. What SKSE's own AddSkillExperience
    // passes is unconfirmed; matching the player's in-game experience gain is the least
    // surprising behaviour for a Papyrus caller.
    uint32_t info = form_of_type(p_self(ctx), AVIF_FORM_TYPE);
    int32_t id = info ? av_id_of_info(info) : -1;
    float exp = p_flt(ctx, 0, 0.0f);
    uint32_t player = form_of_type(G32(TESV_PLAYER_PTR), FT_CHARACTER);
    if (!player || id < (int32_t)SKILL_FIRST_AV || id >= (int32_t)(SKILL_FIRST_AV + SKILL_COUNT)) return;
    if (!isfinite(exp) || exp <= 0.0f) return;
    uint32_t bits;
    memcpy(&bits, &exp, sizeof bits);
    uint32_t args[4] = { (uint32_t)id, bits, 0u, 0u };
    skse_call_vtable(ctx->c, player, PLAYER_VT_ADD_SKILL_EXPERIENCE, 4, args);
}
// global actorvalueinfo GetActorValueInfoByID(Int id)
static void fn_ActorValueInfo_GetActorValueInfoByID(PapyrusCtx *ctx) {
    int32_t id = p_int(ctx, 0, -1);
    r_form(ctx, id >= 0 ? av_info_by_id((uint32_t)id) : 0u);
}
// global actorvalueinfo GetActorValueInfoByName(String avName)
static void fn_ActorValueInfo_GetActorValueInfoByName(PapyrusCtx *ctx) {
    // Same match the engine uses (0x005AD5F0): case-insensitive against the internal name.
    const char *name = p_str(ctx, 0);
    if (name && name[0]) {
        for (uint32_t id = 0; id < AV_SLOT_COUNT; id++) {
            uint32_t info = av_info_by_id(id);
            uint32_t nm = info ? G32(info + AVIF_NAME) : 0u;
            if (valid_ptr(nm) && strcasecmp(GSTR(nm), name) == 0) { r_form(ctx, info); return; }
        }
    }
    r_form(ctx, 0);
}
// Float GetBaseValue(Actor akActor)
static void fn_ActorValueInfo_GetBaseValue(PapyrusCtx *ctx) { avif_owner_value(ctx, AVOWNER_VT_BASE); }
// Float GetCurrentValue(Actor akActor)
static void fn_ActorValueInfo_GetCurrentValue(PapyrusCtx *ctx) { avif_owner_value(ctx, AVOWNER_VT_CURRENT); }
// Float GetExperienceForLevel(Int currentLevel)
static void fn_ActorValueInfo_GetExperienceForLevel(PapyrusCtx *ctx) {
    // The engine's own formula (0x0075FE10), fed this skill's improve mult and offset.
    uint32_t sd = avif_skill_block(ctx);
    int32_t lvl = p_int(ctx, 0, -1);
    if (!sd || lvl < 0) { r_flt(ctx, 0.0f); return; }
    float level = (float)lvl;
    if (rd_f32(TESV_P4C_SKILL_LEVEL_CAP) <= level) { r_flt(ctx, 0.0f); return; }
    float curve = rd_f32(TESV_P4C_SKILL_USE_CURVE_VALUE);
    float p = (float)pow((double)level, (double)curve);
    double xp = (double)p * (double)rd_f32(sd + AVSK_IMPROVE_MULT) + (double)rd_f32(sd + AVSK_IMPROVE_OFFSET);
    r_flt(ctx, isfinite(xp) ? (float)xp : 0.0f);
}
// Float GetMaximumValue(Actor akActor)
static void fn_ActorValueInfo_GetMaximumValue(PapyrusCtx *ctx) { avif_owner_value(ctx, AVOWNER_VT_MAXIMUM); }

// BGSSkillPerkTreeNode: children BSTArray at +0x08 (count +0x10), perk at +0x20 (0x5AF08F);
// ActorValueInfo::perkTree at +0xBC (0x5AF333); BGSPerk::nextPerk at +0x48.
#define AVIF_PERK_TREE        0xBCu
#define PERKTREE_CHILDREN_ARR 0x08u
#define PERKTREE_CHILDREN_CNT 0x10u
#define PERKTREE_PERK         0x20u
#define PERK_NEXT_PERK        0x48u
#define P4C_FT_PERK           0x5Cu

static uint32_t avi_collect_perks(PapyrusCtx *ctx, uint32_t actor, int unowned, int all_ranks,
                                  uint32_t *out, uint32_t max_out) {
    uint32_t avi = form_of_type(p_self(ctx), 0x5Fu);
    uint32_t root = avi ? G32(avi + AVIF_PERK_TREE) : 0u;
    if (!valid_ptr(root)) return 0u;

    uint32_t q[256], seen_nodes[256];
    uint32_t qh = 0, qt = 0, sn = 0, n_out = 0;
    q[qt++] = root;
    seen_nodes[sn++] = root;

    while (qh < qt) {
        uint32_t node = q[qh++];
        uint32_t p = form_of_type(G32(node + PERKTREE_PERK), P4C_FT_PERK);
        if (p) {
            if (actor) {
                if (all_ranks) {
                    uint32_t cur = p;
                    for (int r = 0; r < 16 && cur; r++) {
                        int has = unowned || (skse_call_thiscall(ctx->c, TESV_P4C_ACTOR_HAS_PERK, actor, 1, &cur) & 0xFFu);
                        if (has && n_out < max_out) {
                            int dup = 0;
                            for (uint32_t k = 0; k < n_out; k++) if (out[k] == cur) { dup = 1; break; }
                            if (!dup) out[n_out++] = cur;
                        }
                        cur = form_of_type(G32(cur + PERK_NEXT_PERK), P4C_FT_PERK);
                    }
                } else {
                    uint32_t best = 0u, cur = p;
                    for (int r = 0; r < 16 && cur; r++) {
                        if (skse_call_thiscall(ctx->c, TESV_P4C_ACTOR_HAS_PERK, actor, 1, &cur) & 0xFFu) best = cur;
                        cur = form_of_type(G32(cur + PERK_NEXT_PERK), P4C_FT_PERK);
                    }
                    uint32_t pick = best ? best : (unowned ? p : 0u);
                    if (pick && n_out < max_out) {
                        int dup = 0;
                        for (uint32_t k = 0; k < n_out; k++) if (out[k] == pick) { dup = 1; break; }
                        if (!dup) out[n_out++] = pick;
                    }
                }
            } else if (unowned) {
                uint32_t cur = p;
                for (int r = 0; r < (all_ranks ? 16 : 1) && cur; r++) {
                    if (n_out < max_out) {
                        int dup = 0;
                        for (uint32_t k = 0; k < n_out; k++) if (out[k] == cur) { dup = 1; break; }
                        if (!dup) out[n_out++] = cur;
                    }
                    cur = form_of_type(G32(cur + PERK_NEXT_PERK), P4C_FT_PERK);
                }
            }
        }
        uint32_t children = G32(node + PERKTREE_CHILDREN_ARR);
        uint32_t cnt = G32(node + PERKTREE_CHILDREN_CNT);
        if (valid_ptr(children) && cnt <= 256u) {
            for (uint32_t i = 0; i < cnt && qt < 256u; i++) {
                uint32_t ch = G32(children + i * 4u);
                if (!valid_ptr(ch)) continue;
                int seen = 0;
                for (uint32_t j = 0; j < sn; j++) if (seen_nodes[j] == ch) { seen = 1; break; }
                if (!seen && sn < 256u) {
                    seen_nodes[sn++] = ch;
                    q[qt++] = ch;
                }
            }
        }
    }
    return n_out;
}

// None GetPerkTree(FormList list, Actor akActor, Bool unowned, Bool allRanks)
static void fn_ActorValueInfo_GetPerkTree(PapyrusCtx *ctx) {
    uint32_t flist = form_of_type(p_form(ctx, 0), 0x5Bu);  // kList
    if (!flist) return;
    uint32_t actor = form_of_type(p_form(ctx, 1), 0x3Eu);
    int unowned = p_bool(ctx, 2, 1);
    int all_ranks = p_bool(ctx, 3, 0);
    uint32_t perks[256];
    uint32_t n = avi_collect_perks(ctx, actor, unowned, all_ranks, perks, 256u);
    for (uint32_t i = 0; i < n; i++) {
        skse_call_thiscall(ctx->c, TESV_FORMLIST_ADDFORM, flist, 1, &perks[i]);
    }
}
// Perk[] GetPerks(Actor akActor, Bool unowned, Bool allRanks)
static void fn_ActorValueInfo_GetPerks(PapyrusCtx *ctx) {
    uint32_t actor = form_of_type(p_form(ctx, 0), 0x3Eu);
    int unowned = p_bool(ctx, 1, 1);
    int all_ranks = p_bool(ctx, 2, 0);
    uint32_t perks[256];
    uint32_t n = avi_collect_perks(ctx, actor, unowned, all_ranks, perks, 256u);
    skse_ctx_ret_form_arr(ctx, P4C_FT_PERK, perks, n);
}
// Float GetSkillExperience()
static void fn_ActorValueInfo_GetSkillExperience(PapyrusCtx *ctx) {
    uint32_t k = 0, data = player_skill_data(ctx, &k);
    r_flt(ctx, data ? rd_f32(data + SKILL_ENTRY_BASE + SKILL_ENTRY_SIZE * k + SKILL_ENTRY_XP) : 0.0f);
}
// Float GetSkillImproveMult()
static void fn_ActorValueInfo_GetSkillImproveMult(PapyrusCtx *ctx) { avsk_get(ctx, AVSK_IMPROVE_MULT); }
// Float GetSkillImproveOffset()
static void fn_ActorValueInfo_GetSkillImproveOffset(PapyrusCtx *ctx) { avsk_get(ctx, AVSK_IMPROVE_OFFSET); }
// Int GetSkillLegendaryLevel()
static void fn_ActorValueInfo_GetSkillLegendaryLevel(PapyrusCtx *ctx) {
    uint32_t k = 0, data = player_skill_data(ctx, &k);
    r_int(ctx, data ? (int32_t)G32(data + SKILL_LEGENDARY_BASE + 4u * k) : 0);
}
// Float GetSkillOffsetMult()
static void fn_ActorValueInfo_GetSkillOffsetMult(PapyrusCtx *ctx) { avsk_get(ctx, AVSK_OFFSET_MULT); }
// Float GetSkillUseMult()
static void fn_ActorValueInfo_GetSkillUseMult(PapyrusCtx *ctx) { avsk_get(ctx, AVSK_USE_MULT); }
// Bool IsSkill()
static void fn_ActorValueInfo_IsSkill(PapyrusCtx *ctx) { r_bool(ctx, avif_skill_block(ctx) != 0u); }
// None SetSkillExperience(Float exp)
static void fn_ActorValueInfo_SetSkillExperience(PapyrusCtx *ctx) {
    uint32_t k = 0, data = player_skill_data(ctx, &k);
    float exp = p_flt(ctx, 0, -1.0f);
    if (data && isfinite(exp) && exp >= 0.0f) {
        wr_f32(data + SKILL_ENTRY_BASE + SKILL_ENTRY_SIZE * k + SKILL_ENTRY_XP, exp);
    }
}
// None SetSkillImproveMult(Float value)
static void fn_ActorValueInfo_SetSkillImproveMult(PapyrusCtx *ctx) { avsk_set(ctx, AVSK_IMPROVE_MULT); }
// None SetSkillImproveOffset(Float value)
static void fn_ActorValueInfo_SetSkillImproveOffset(PapyrusCtx *ctx) { avsk_set(ctx, AVSK_IMPROVE_OFFSET); }
// None SetSkillLegendaryLevel(Int level)
static void fn_ActorValueInfo_SetSkillLegendaryLevel(PapyrusCtx *ctx) {
    uint32_t k = 0, data = player_skill_data(ctx, &k);
    int32_t level = p_int(ctx, 0, -1);
    if (data && level >= 0) P32(data + SKILL_LEGENDARY_BASE + 4u * k, (uint32_t)level);
}
// None SetSkillOffsetMult(Float value)
static void fn_ActorValueInfo_SetSkillOffsetMult(PapyrusCtx *ctx) { avsk_set(ctx, AVSK_OFFSET_MULT); }
// None SetSkillUseMult(Float value)
static void fn_ActorValueInfo_SetSkillUseMult(PapyrusCtx *ctx) { avsk_set(ctx, AVSK_USE_MULT); }

// ---- CombatStyle (54) ----

// TESCombatStyle (form type 0x50) is the 0x14-byte TESForm header followed by the CSTY
// subrecords copied verbatim into the object, in file order (loader 0x00496800 in
// TESV.exe 1.9.32.0.8; the constructor at 0x00496A00 stores the same defaults there):
//   CSGD  10 floats -> +0x14     CSME  8 floats -> +0x3C     CSCR  4 floats -> +0x5C
//   CSLR   1 float  -> +0x6C     CSFL  8 floats -> +0x70     DATA  flags    -> +0x90
// Field order inside each block is the CSTY record layout (offensive, defensive, group
// offensive, then the six equipment score mults, then avoid threat chance, and so on).
#define CSTY_FORM_TYPE                 0x50u
// CSGD
#define CSTY_OFFENSIVE_MULT            0x14u
#define CSTY_DEFENSIVE_MULT            0x18u
#define CSTY_GROUP_OFFENSIVE_MULT      0x1Cu
#define CSTY_MELEE_MULT                0x20u
#define CSTY_MAGIC_MULT                0x24u
#define CSTY_RANGED_MULT               0x28u
#define CSTY_SHOUT_MULT                0x2Cu
#define CSTY_UNARMED_MULT              0x30u
#define CSTY_STAFF_MULT                0x34u
#define CSTY_AVOID_THREAT_CHANCE       0x38u
// CSME
#define CSTY_MELEE_ATTACK_STAGGERED    0x3Cu
#define CSTY_MELEE_POWER_STAGGERED     0x40u
#define CSTY_MELEE_POWER_BLOCKING      0x44u
#define CSTY_MELEE_BASH                0x48u
#define CSTY_MELEE_BASH_RECOILED       0x4Cu
#define CSTY_MELEE_BASH_ATTACK         0x50u
#define CSTY_MELEE_BASH_POWER_ATTACK   0x54u
#define CSTY_MELEE_SPECIAL_ATTACK      0x58u
// CSCR
#define CSTY_CLOSE_DUELING_CIRCLE      0x5Cu
#define CSTY_CLOSE_DUELING_FALLBACK    0x60u
#define CSTY_CLOSE_FLANK_DISTANCE      0x64u
#define CSTY_CLOSE_STALK_TIME          0x68u
// CSLR
#define CSTY_LONG_STRAFE_MULT          0x6Cu
// CSFL (hover, dive bomb, ground attack, hover time, ground time, perch attack, perch time, flying attack)
#define CSTY_FLIGHT_HOVER_CHANCE       0x70u
#define CSTY_FLIGHT_DIVE_BOMB_CHANCE   0x74u
#define CSTY_FLIGHT_FLYING_ATTACK      0x8Cu
// DATA: 0x1 dueling, 0x2 flanking, 0x4 allow dual wielding
#define CSTY_FLAGS                     0x90u
#define CSTY_FLAG_ALLOW_DUAL_WIELDING  0x4u

static void cs_get(PapyrusCtx *ctx, uint32_t off) {
    uint32_t cs = form_of_type(p_self(ctx), CSTY_FORM_TYPE);
    r_flt(ctx, cs ? rd_f32(cs + off) : 0.0f);
}

static void cs_set(PapyrusCtx *ctx, uint32_t off) {
    uint32_t cs = form_of_type(p_self(ctx), CSTY_FORM_TYPE);
    if (cs) wr_f32(cs + off, p_flt(ctx, 0, 0.0f));
}

// Bool GetAllowDualWielding()
static void fn_CombatStyle_GetAllowDualWielding(PapyrusCtx *ctx) {
    uint32_t cs = form_of_type(p_self(ctx), CSTY_FORM_TYPE);
    r_bool(ctx, cs && (G32(cs + CSTY_FLAGS) & CSTY_FLAG_ALLOW_DUAL_WIELDING) != 0u);
}
// Float GetAvoidThreatChance()
static void fn_CombatStyle_GetAvoidThreatChance(PapyrusCtx *ctx) { cs_get(ctx, CSTY_AVOID_THREAT_CHANCE); }
// Float GetCloseRangeDuelingCircleMult()
static void fn_CombatStyle_GetCloseRangeDuelingCircleMult(PapyrusCtx *ctx) { cs_get(ctx, CSTY_CLOSE_DUELING_CIRCLE); }
// Float GetCloseRangeDuelingFallbackMult()
static void fn_CombatStyle_GetCloseRangeDuelingFallbackMult(PapyrusCtx *ctx) { cs_get(ctx, CSTY_CLOSE_DUELING_FALLBACK); }
// Float GetCloseRangeFlankingFlankDistance()
static void fn_CombatStyle_GetCloseRangeFlankingFlankDistance(PapyrusCtx *ctx) { cs_get(ctx, CSTY_CLOSE_FLANK_DISTANCE); }
// Float GetCloseRangeFlankingStalkTime()
static void fn_CombatStyle_GetCloseRangeFlankingStalkTime(PapyrusCtx *ctx) { cs_get(ctx, CSTY_CLOSE_STALK_TIME); }
// Float GetDefensiveMult()
static void fn_CombatStyle_GetDefensiveMult(PapyrusCtx *ctx) { cs_get(ctx, CSTY_DEFENSIVE_MULT); }
// Float GetFlightDiveBombChance()
static void fn_CombatStyle_GetFlightDiveBombChance(PapyrusCtx *ctx) { cs_get(ctx, CSTY_FLIGHT_DIVE_BOMB_CHANCE); }
// Float GetFlightFlyingAttackChance()
static void fn_CombatStyle_GetFlightFlyingAttackChance(PapyrusCtx *ctx) { cs_get(ctx, CSTY_FLIGHT_FLYING_ATTACK); }
// Float GetFlightHoverChance()
static void fn_CombatStyle_GetFlightHoverChance(PapyrusCtx *ctx) { cs_get(ctx, CSTY_FLIGHT_HOVER_CHANCE); }
// Float GetGroupOffensiveMult()
static void fn_CombatStyle_GetGroupOffensiveMult(PapyrusCtx *ctx) { cs_get(ctx, CSTY_GROUP_OFFENSIVE_MULT); }
// Float GetLongRangeStrafeMult()
static void fn_CombatStyle_GetLongRangeStrafeMult(PapyrusCtx *ctx) { cs_get(ctx, CSTY_LONG_STRAFE_MULT); }
// Float GetMagicMult()
static void fn_CombatStyle_GetMagicMult(PapyrusCtx *ctx) { cs_get(ctx, CSTY_MAGIC_MULT); }
// Float GetMeleeAttackStaggeredMult()
static void fn_CombatStyle_GetMeleeAttackStaggeredMult(PapyrusCtx *ctx) { cs_get(ctx, CSTY_MELEE_ATTACK_STAGGERED); }
// Float GetMeleeBashAttackMult()
static void fn_CombatStyle_GetMeleeBashAttackMult(PapyrusCtx *ctx) { cs_get(ctx, CSTY_MELEE_BASH_ATTACK); }
// Float GetMeleeBashMult()
static void fn_CombatStyle_GetMeleeBashMult(PapyrusCtx *ctx) { cs_get(ctx, CSTY_MELEE_BASH); }
// Float GetMeleeBashPowerAttackMult()
static void fn_CombatStyle_GetMeleeBashPowerAttackMult(PapyrusCtx *ctx) { cs_get(ctx, CSTY_MELEE_BASH_POWER_ATTACK); }
// Float GetMeleeBashRecoiledMult()
static void fn_CombatStyle_GetMeleeBashRecoiledMult(PapyrusCtx *ctx) { cs_get(ctx, CSTY_MELEE_BASH_RECOILED); }
// Float GetMeleeMult()
static void fn_CombatStyle_GetMeleeMult(PapyrusCtx *ctx) { cs_get(ctx, CSTY_MELEE_MULT); }
// Float GetMeleePowerAttackBlockingMult()
static void fn_CombatStyle_GetMeleePowerAttackBlockingMult(PapyrusCtx *ctx) { cs_get(ctx, CSTY_MELEE_POWER_BLOCKING); }
// Float GetMeleePowerAttackStaggeredMult()
static void fn_CombatStyle_GetMeleePowerAttackStaggeredMult(PapyrusCtx *ctx) { cs_get(ctx, CSTY_MELEE_POWER_STAGGERED); }
// Float GetMeleeSpecialAttackMult()
static void fn_CombatStyle_GetMeleeSpecialAttackMult(PapyrusCtx *ctx) { cs_get(ctx, CSTY_MELEE_SPECIAL_ATTACK); }
// Float GetOffensiveMult()
static void fn_CombatStyle_GetOffensiveMult(PapyrusCtx *ctx) { cs_get(ctx, CSTY_OFFENSIVE_MULT); }
// Float GetRangedMult()
static void fn_CombatStyle_GetRangedMult(PapyrusCtx *ctx) { cs_get(ctx, CSTY_RANGED_MULT); }
// Float GetShoutMult()
static void fn_CombatStyle_GetShoutMult(PapyrusCtx *ctx) { cs_get(ctx, CSTY_SHOUT_MULT); }
// Float GetStaffMult()
static void fn_CombatStyle_GetStaffMult(PapyrusCtx *ctx) { cs_get(ctx, CSTY_STAFF_MULT); }
// Float GetUnarmedMult()
static void fn_CombatStyle_GetUnarmedMult(PapyrusCtx *ctx) { cs_get(ctx, CSTY_UNARMED_MULT); }
// None SetAllowDualWielding(Bool allow)
static void fn_CombatStyle_SetAllowDualWielding(PapyrusCtx *ctx) {
    uint32_t cs = form_of_type(p_self(ctx), CSTY_FORM_TYPE);
    int allow = p_bool(ctx, 0, 0);
    if (!cs) return;
    uint32_t flags = G32(cs + CSTY_FLAGS);
    P32(cs + CSTY_FLAGS, allow ? (flags | CSTY_FLAG_ALLOW_DUAL_WIELDING)
                               : (flags & ~CSTY_FLAG_ALLOW_DUAL_WIELDING));
}
// None SetAvoidThreatChance(Float chance)
static void fn_CombatStyle_SetAvoidThreatChance(PapyrusCtx *ctx) { cs_set(ctx, CSTY_AVOID_THREAT_CHANCE); }
// None SetCloseRangeDuelingCircleMult(Float mult)
static void fn_CombatStyle_SetCloseRangeDuelingCircleMult(PapyrusCtx *ctx) { cs_set(ctx, CSTY_CLOSE_DUELING_CIRCLE); }
// None SetCloseRangeDuelingFallbackMult(Float mult)
static void fn_CombatStyle_SetCloseRangeDuelingFallbackMult(PapyrusCtx *ctx) { cs_set(ctx, CSTY_CLOSE_DUELING_FALLBACK); }
// None SetCloseRangeFlankingFlankDistance(Float mult)
static void fn_CombatStyle_SetCloseRangeFlankingFlankDistance(PapyrusCtx *ctx) { cs_set(ctx, CSTY_CLOSE_FLANK_DISTANCE); }
// None SetCloseRangeFlankingStalkTime(Float mult)
static void fn_CombatStyle_SetCloseRangeFlankingStalkTime(PapyrusCtx *ctx) { cs_set(ctx, CSTY_CLOSE_STALK_TIME); }
// None SetDefensiveMult(Float mult)
static void fn_CombatStyle_SetDefensiveMult(PapyrusCtx *ctx) { cs_set(ctx, CSTY_DEFENSIVE_MULT); }
// None SetFlightDiveBombChance(Float chance)
static void fn_CombatStyle_SetFlightDiveBombChance(PapyrusCtx *ctx) { cs_set(ctx, CSTY_FLIGHT_DIVE_BOMB_CHANCE); }
// None SetFlightFlyingAttackChance(Float mult)
static void fn_CombatStyle_SetFlightFlyingAttackChance(PapyrusCtx *ctx) { cs_set(ctx, CSTY_FLIGHT_FLYING_ATTACK); }
// None SetFlightHoverChance(Float chance)
static void fn_CombatStyle_SetFlightHoverChance(PapyrusCtx *ctx) { cs_set(ctx, CSTY_FLIGHT_HOVER_CHANCE); }
// None SetGroupOffensiveMult(Float mult)
static void fn_CombatStyle_SetGroupOffensiveMult(PapyrusCtx *ctx) { cs_set(ctx, CSTY_GROUP_OFFENSIVE_MULT); }
// None SetLongRangeStrafeMult(Float mult)
static void fn_CombatStyle_SetLongRangeStrafeMult(PapyrusCtx *ctx) { cs_set(ctx, CSTY_LONG_STRAFE_MULT); }
// None SetMagicMult(Float mult)
static void fn_CombatStyle_SetMagicMult(PapyrusCtx *ctx) { cs_set(ctx, CSTY_MAGIC_MULT); }
// None SetMeleeAttackStaggeredMult(Float mult)
static void fn_CombatStyle_SetMeleeAttackStaggeredMult(PapyrusCtx *ctx) { cs_set(ctx, CSTY_MELEE_ATTACK_STAGGERED); }
// None SetMeleeBashAttackMult(Float mult)
static void fn_CombatStyle_SetMeleeBashAttackMult(PapyrusCtx *ctx) { cs_set(ctx, CSTY_MELEE_BASH_ATTACK); }
// None SetMeleeBashMult(Float mult)
static void fn_CombatStyle_SetMeleeBashMult(PapyrusCtx *ctx) { cs_set(ctx, CSTY_MELEE_BASH); }
// None SetMeleeBashPowerAttackMult(Float mult)
static void fn_CombatStyle_SetMeleeBashPowerAttackMult(PapyrusCtx *ctx) { cs_set(ctx, CSTY_MELEE_BASH_POWER_ATTACK); }
// None SetMeleeBashRecoiledMult(Float mult)
static void fn_CombatStyle_SetMeleeBashRecoiledMult(PapyrusCtx *ctx) { cs_set(ctx, CSTY_MELEE_BASH_RECOILED); }
// None SetMeleeMult(Float mult)
static void fn_CombatStyle_SetMeleeMult(PapyrusCtx *ctx) { cs_set(ctx, CSTY_MELEE_MULT); }
// None SetMeleePowerAttackBlockingMult(Float mult)
static void fn_CombatStyle_SetMeleePowerAttackBlockingMult(PapyrusCtx *ctx) { cs_set(ctx, CSTY_MELEE_POWER_BLOCKING); }
// None SetMeleePowerAttackStaggeredMult(Float mult)
static void fn_CombatStyle_SetMeleePowerAttackStaggeredMult(PapyrusCtx *ctx) { cs_set(ctx, CSTY_MELEE_POWER_STAGGERED); }
// None SetMeleeSpecialAttackMult(Float mult)
static void fn_CombatStyle_SetMeleeSpecialAttackMult(PapyrusCtx *ctx) { cs_set(ctx, CSTY_MELEE_SPECIAL_ATTACK); }
// None SetOffensiveMult(Float mult)
static void fn_CombatStyle_SetOffensiveMult(PapyrusCtx *ctx) { cs_set(ctx, CSTY_OFFENSIVE_MULT); }
// None SetRangedMult(Float mult)
static void fn_CombatStyle_SetRangedMult(PapyrusCtx *ctx) { cs_set(ctx, CSTY_RANGED_MULT); }
// None SetShoutMult(Float mult)
static void fn_CombatStyle_SetShoutMult(PapyrusCtx *ctx) { cs_set(ctx, CSTY_SHOUT_MULT); }
// None SetStaffMult(Float mult)
static void fn_CombatStyle_SetStaffMult(PapyrusCtx *ctx) { cs_set(ctx, CSTY_STAFF_MULT); }
// None SetUnarmedMult(Float mult)
static void fn_CombatStyle_SetUnarmedMult(PapyrusCtx *ctx) { cs_set(ctx, CSTY_UNARMED_MULT); }

// ---- Faction (17) ----

// TESFaction (form type 0x0B), pinned from the constructor 0x0055C700, the loader 0x0055C990
// and InitItem 0x0055D0A0 in TESV.exe (the subrecords are copied into the object as stored):
//   +0x30  u32          DATA flags (InitItem tests bit 12, "crime gold use defaults")
//   +0x60  VENV block   u16 start hour, u16 end hour, u32 radius, u8 only buys stolen items,
//                       u8 buy/sell everything not in the list, 2 bytes padding
//   +0x74  BGSListForm* VEND buy/sell list, resolved by InitItem
//   +0x78  TESObjectREFR* VENC merchant container, resolved by InitItem
#define FACT_FORM_TYPE         0x0Bu
#define FACT_FLAGS             0x30u
#define FACT_VENDOR_START      0x60u
#define FACT_VENDOR_END        0x62u
#define FACT_VENDOR_RADIUS     0x64u
#define FACT_ONLY_BUYS_STOLEN  0x68u
#define FACT_NOT_SELL_BUY      0x69u
#define FACT_BUY_SELL_LIST     0x74u
#define FACT_MERCHANT_CONTAINER 0x78u
#define FT_LIST                0x5Bu
#define FT_REFR_FIRST          0x3Du   // placed reference, actor, projectiles ... hazard
#define FT_REFR_LAST           0x46u

static uint32_t fact_self(PapyrusCtx *ctx) { return form_of_type(p_self(ctx), FACT_FORM_TYPE); }

static uint32_t refr_of(uint32_t form) {
    if (!valid_ptr(form)) return 0u;
    uint8_t t = MEM[form + 0x12u];
    return (t >= FT_REFR_FIRST && t <= FT_REFR_LAST) ? form : 0u;
}

static void fact_flags(PapyrusCtx *ctx, int set) {
    uint32_t f = fact_self(ctx);
    uint32_t flag = (uint32_t)p_int(ctx, 0, 0);
    if (!f) return;
    uint32_t cur = G32(f + FACT_FLAGS);
    P32(f + FACT_FLAGS, set ? (cur | flag) : (cur & ~flag));
}

static void fact_get_hour(PapyrusCtx *ctx, uint32_t off) {
    uint32_t f = fact_self(ctx);
    r_int(ctx, f ? (int32_t)rd_u16(f + off) : 0);
}

static void fact_set_hour(PapyrusCtx *ctx, uint32_t off) {
    uint32_t f = fact_self(ctx);
    int32_t v = p_int(ctx, 0, -1);
    if (f && v >= 0 && v <= 0xFFFF) wr_u16(f + off, (uint16_t)v);
}

static void fact_get_byte(PapyrusCtx *ctx, uint32_t off) {
    uint32_t f = fact_self(ctx);
    r_bool(ctx, f && MEM[f + off] != 0);
}

static void fact_set_byte(PapyrusCtx *ctx, uint32_t off) {
    uint32_t f = fact_self(ctx);
    int v = p_bool(ctx, 0, 0);
    if (f) MEM[f + off] = v ? 1u : 0u;
}

// None ClearFactionFlag(Int flag)
static void fn_Faction_ClearFactionFlag(PapyrusCtx *ctx) { fact_flags(ctx, 0); }
// FormList GetBuySellList()
static void fn_Faction_GetBuySellList(PapyrusCtx *ctx) {
    uint32_t f = fact_self(ctx);
    r_form(ctx, f ? form_of_type(G32(f + FACT_BUY_SELL_LIST), FT_LIST) : 0u);
}
// ObjectReference GetMerchantContainer()
static void fn_Faction_GetMerchantContainer(PapyrusCtx *ctx) {
    uint32_t f = fact_self(ctx);
    r_form(ctx, f ? refr_of(G32(f + FACT_MERCHANT_CONTAINER)) : 0u);
}
// Int GetVendorEndHour()
static void fn_Faction_GetVendorEndHour(PapyrusCtx *ctx) { fact_get_hour(ctx, FACT_VENDOR_END); }
// Int GetVendorRadius()
static void fn_Faction_GetVendorRadius(PapyrusCtx *ctx) {
    uint32_t f = fact_self(ctx);
    r_int(ctx, f ? (int32_t)G32(f + FACT_VENDOR_RADIUS) : 0);
}
// Int GetVendorStartHour()
static void fn_Faction_GetVendorStartHour(PapyrusCtx *ctx) { fact_get_hour(ctx, FACT_VENDOR_START); }
// Bool IsFactionFlagSet(Int flag)
static void fn_Faction_IsFactionFlagSet(PapyrusCtx *ctx) {
    uint32_t f = fact_self(ctx);
    uint32_t flag = (uint32_t)p_int(ctx, 0, 0);
    r_bool(ctx, f && flag && (G32(f + FACT_FLAGS) & flag) == flag);
}
// Bool IsNotSellBuy()
static void fn_Faction_IsNotSellBuy(PapyrusCtx *ctx) { fact_get_byte(ctx, FACT_NOT_SELL_BUY); }
// Bool OnlyBuysStolenItems()
static void fn_Faction_OnlyBuysStolenItems(PapyrusCtx *ctx) { fact_get_byte(ctx, FACT_ONLY_BUYS_STOLEN); }
// None SetBuySellList(FormList akList)
static void fn_Faction_SetBuySellList(PapyrusCtx *ctx) {
    uint32_t f = fact_self(ctx);
    uint32_t list = p_form(ctx, 0);
    if (!f) return;
    if (list == 0u) P32(f + FACT_BUY_SELL_LIST, 0u);            // None clears the list
    else if (form_of_type(list, FT_LIST)) P32(f + FACT_BUY_SELL_LIST, list);
}
// None SetFactionFlag(Int flag)
static void fn_Faction_SetFactionFlag(PapyrusCtx *ctx) { fact_flags(ctx, 1); }
// None SetMerchantContainer(ObjectReference akContainer)
static void fn_Faction_SetMerchantContainer(PapyrusCtx *ctx) {
    uint32_t f = fact_self(ctx);
    uint32_t ref = p_form(ctx, 0);
    if (!f) return;
    if (ref == 0u) P32(f + FACT_MERCHANT_CONTAINER, 0u);        // None clears the container
    else if (refr_of(ref)) P32(f + FACT_MERCHANT_CONTAINER, ref);
}
// None SetNotSellBuy(Bool notSellBuy)
static void fn_Faction_SetNotSellBuy(PapyrusCtx *ctx) { fact_set_byte(ctx, FACT_NOT_SELL_BUY); }
// None SetOnlyBuysStolenItems(Bool onlyStolen)
static void fn_Faction_SetOnlyBuysStolenItems(PapyrusCtx *ctx) { fact_set_byte(ctx, FACT_ONLY_BUYS_STOLEN); }
// None SetVendorEndHour(Int hour)
static void fn_Faction_SetVendorEndHour(PapyrusCtx *ctx) { fact_set_hour(ctx, FACT_VENDOR_END); }
// None SetVendorRadius(Int radius)
static void fn_Faction_SetVendorRadius(PapyrusCtx *ctx) {
    uint32_t f = fact_self(ctx);
    int32_t radius = p_int(ctx, 0, -1);
    if (f && radius >= 0) P32(f + FACT_VENDOR_RADIUS, (uint32_t)radius);
}
// None SetVendorStartHour(Int hour)
static void fn_Faction_SetVendorStartHour(PapyrusCtx *ctx) { fact_set_hour(ctx, FACT_VENDOR_START); }

// ---- MagicEffect (37) ----

// EffectSetting (form type 0x12): the 0x98-byte DATA subrecord is copied verbatim to +0x38
// (loader 0x004047E0; the properties constructor 0x00403C20 is called on +0x38). The
// accessors already in skse_papyrus_forms.c (base cost +0x3C, associated skill +0x44, minimum
// skill +0x60, casting type +0x88, delivery +0x8C) sit at DATA offsets 0x04/0x0C/0x28/0x50/
// 0x54, which pins the base and the field order. Form-valued fields hold resolved pointers
// once the engine has run the form's InitItem (vtable +0x4C, 0x00404BB0), which is the state
// Papyrus sees.
#define MGEF_FORM_TYPE                 0x12u
#define MGEF_FLAGS                     0x38u
#define MGEF_RESISTANCE                0x48u   // actor value id, -1 for none
#define MGEF_ASSOCIATED_SKILL          0x44u   // actor value id, -1 for none
#define MGEF_LIGHT                     0x50u   // TESObjectLIGH
#define MGEF_HIT_SHADER                0x58u   // TESEffectShader
#define MGEF_ENCHANT_SHADER            0x5Cu   // TESEffectShader
#define MGEF_MIN_SKILL                 0x60u
#define MGEF_AREA                      0x64u   // spellmaking area
#define MGEF_CAST_TIME                 0x68u   // spellmaking casting time (float)
#define MGEF_PROJECTILE                0x80u   // BGSProjectile
#define MGEF_EXPLOSION                 0x84u   // BGSExplosion
#define MGEF_CASTING_ART               0x94u   // BGSArtObject
#define MGEF_HIT_EFFECT_ART            0x98u   // BGSArtObject
#define MGEF_IMPACT_DATA_SET           0x9Cu   // BGSImpactDataSet
#define MGEF_SKILL_USAGE_MULT          0xA0u   // float
#define MGEF_ENCHANT_ART               0xACu   // BGSArtObject
#define MGEF_EQUIP_ABILITY             0xB8u   // SpellItem
#define MGEF_IMAGE_SPACE_MOD           0xBCu   // TESImageSpaceModifier
#define MGEF_PERK                      0xC0u   // BGSPerk

// FormType ids of the classes above (the byte every constructor stores at +0x12).
#define FT_SPELL                       0x16u
#define FT_LIGHT                       0x1Fu
#define FT_PROJECTILE                  0x32u
#define FT_EFFECT_SHADER               0x55u
#define FT_EXPLOSION                   0x57u
#define FT_IMAGE_SPACE_MODIFIER        0x5Au
#define FT_PERK                        0x5Cu
#define FT_IMPACT_DATA_SET             0x65u
#define FT_ART                         0x7Du

// Actor value names by id, in the order TESV.exe registers them (ActorValueList
// initialiser at 0x005AD830). MagicEffect resistance and associated skill are stored as ids.
static const char *const k_av_names[] = {
    "Aggression", "Confidence", "Energy", "Morality", "Mood", "Assistance",
    "OneHanded", "TwoHanded", "Marksman", "Block", "Smithing", "HeavyArmor", "LightArmor",
    "Pickpocket", "Lockpicking", "Sneak", "Alchemy", "Speechcraft",
    "Alteration", "Conjuration", "Destruction", "Illusion", "Restoration", "Enchanting",
    "Health", "Magicka", "Stamina", "HealRate", "MagickaRate", "StaminaRate", "SpeedMult",
    "InventoryWeight", "CarryWeight", "CritChance", "MeleeDamage", "UnarmedDamage", "Mass",
    "VoicePoints", "VoiceRate", "DamageResist", "PoisonResist", "FireResist", "ElectricResist",
    "FrostResist", "MagicResist", "DiseaseResist", "PerceptionCondition", "EnduranceCondition",
    "LeftAttackCondition", "RightAttackCondition", "LeftMobilityCondition",
    "RightMobilityCondition", "BrainCondition", "Paralysis", "Invisibility", "NightEye",
    "DetectLifeRange", "WaterBreathing", "WaterWalking", "IgnoreCrippledLimbs", "Fame",
    "Infamy", "JumpingBonus", "WardPower", "RightItemCharge", "ArmorPerks", "ShieldPerks",
    "WardDeflection", "Variable01", "Variable02", "Variable03", "Variable04", "Variable05",
    "Variable06", "Variable07", "Variable08", "Variable09", "Variable10", "BowSpeedBonus",
    "FavorActive", "FavorsPerDay", "FavorsPerDayTimer", "LeftItemCharge", "AbsorbChance",
    "Blindness", "WeaponSpeedMult", "ShoutRecoveryMult", "BowStaggerBonus", "Telekinesis",
    "FavorPointsBonus", "LastBribedIntimidated", "LastFlattered", "MovementNoiseMult",
    "BypassVendorStolenCheck", "BypassVendorKeywordCheck", "WaitingForPlayer",
    "OneHandedMod", "TwoHandedMod", "MarksmanMod", "BlockMod", "SmithingMod", "HeavyArmorMod",
    "LightArmorMod", "PickPocketMod", "LockpickingMod", "SneakMod", "AlchemyMod",
    "SpeechcraftMod", "AlterationMod", "ConjurationMod", "DestructionMod", "IllusionMod",
    "RestorationMod", "EnchantingMod", "OneHandedSkillAdvance", "TwoHandedSkillAdvance",
    "MarksmanSkillAdvance", "BlockSkillAdvance", "SmithingSkillAdvance",
    "HeavyArmorSkillAdvance", "LightArmorSkillAdvance", "PickPocketSkillAdvance",
    "LockpickingSkillAdvance", "SneakSkillAdvance", "AlchemySkillAdvance",
    "SpeechcraftSkillAdvance", "AlterationSkillAdvance", "ConjurationSkillAdvance",
    "DestructionSkillAdvance", "IllusionSkillAdvance", "RestorationSkillAdvance",
    "EnchantingSkillAdvance", "LeftWeaponSpeedMult", "DragonSouls", "CombatHealthRegenMult",
    "OneHandedPowerMod", "TwoHandedPowerMod", "MarksmanPowerMod", "BlockPowerMod",
    "SmithingPowerMod", "HeavyArmorPowerMod", "LightArmorPowerMod", "PickPocketPowerMod",
    "LockpickingPowerMod", "SneakPowerMod", "AlchemyPowerMod", "SpeechcraftPowerMod",
    "AlterationPowerMod", "ConjurationPowerMod", "DestructionPowerMod", "IllusionPowerMod",
    "RestorationPowerMod", "EnchantingPowerMod", "DragonRend", "AttackDamageMult",
    "HealRateMult", "MagickaRateMult", "StaminaRateMult", "WerewolfPerks", "VampirePerks",
    "GrabActorOffset", "Grabbed", "DEPRECATED05", "ReflectDamage",
};
#define AV_NAME_COUNT ((uint32_t)(sizeof(k_av_names) / sizeof(k_av_names[0])))

static int32_t av_id_by_name(const char *name) {
    for (uint32_t i = 0; i < AV_NAME_COUNT; i++) {
        if (strcasecmp(k_av_names[i], name) == 0) return (int32_t)i;
    }
    return -1;
}

// Exported through skse_papyrus_internal.h so other files can name actor values the way the
// engine does. Matching is case-insensitive and takes the first hit, like the engine's own
// name lookup (0x005AD5F0); "" and "None" mean no actor value.
const char *skse_av_name(int32_t av_id) {
    return (av_id >= 0 && (uint32_t)av_id < AV_NAME_COUNT) ? k_av_names[av_id] : "";
}

int32_t skse_av_id(const char *name) {
    if (!name || !name[0] || strcasecmp(name, "None") == 0) return -1;
    return av_id_by_name(name);
}

static uint32_t mgef_self(PapyrusCtx *ctx) { return form_of_type(p_self(ctx), MGEF_FORM_TYPE); }

static void mgef_get_int(PapyrusCtx *ctx, uint32_t off) {
    uint32_t m = mgef_self(ctx);
    r_int(ctx, m ? (int32_t)G32(m + off) : 0);
}

static void mgef_set_int(PapyrusCtx *ctx, uint32_t off) {
    uint32_t m = mgef_self(ctx);
    if (m) P32(m + off, (uint32_t)p_int(ctx, 0, 0));
}

static void mgef_get_flt(PapyrusCtx *ctx, uint32_t off) {
    uint32_t m = mgef_self(ctx);
    r_flt(ctx, m ? rd_f32(m + off) : 0.0f);
}

static void mgef_set_flt(PapyrusCtx *ctx, uint32_t off) {
    uint32_t m = mgef_self(ctx);
    if (m) wr_f32(m + off, p_flt(ctx, 0, 0.0f));
}

// A form-valued field is only handed to Papyrus (or overwritten) when the form is of the
// field's own class, so a stale or unresolved value is never returned as a pointer.
static void mgef_get_form(PapyrusCtx *ctx, uint32_t off, uint32_t form_type) {
    uint32_t m = mgef_self(ctx);
    r_form(ctx, m ? form_of_type(G32(m + off), form_type) : 0u);
}

static void mgef_set_form(PapyrusCtx *ctx, uint32_t off, uint32_t form_type) {
    uint32_t m = mgef_self(ctx);
    uint32_t f = p_form(ctx, 0);
    if (!m) return;
    if (f == 0u) P32(m + off, 0u);                       // None clears the field
    else if (form_of_type(f, form_type)) P32(m + off, f);
}

// Actor value fields: "" or "None" clears to -1 (the engine default); an unknown name is ignored.
static void mgef_set_av(PapyrusCtx *ctx, uint32_t off) {
    uint32_t m = mgef_self(ctx);
    const char *name = p_str(ctx, 0);
    if (!m || !name) return;
    if (!name[0] || strcasecmp(name, "None") == 0) { P32(m + off, 0xFFFFFFFFu); return; }
    int32_t id = av_id_by_name(name);
    if (id >= 0) P32(m + off, (uint32_t)id);
}

static void mgef_flags(PapyrusCtx *ctx, int set) {
    uint32_t m = mgef_self(ctx);
    uint32_t flag = (uint32_t)p_int(ctx, 0, 0);
    if (!m) return;
    uint32_t cur = G32(m + MGEF_FLAGS);
    P32(m + MGEF_FLAGS, set ? (cur | flag) : (cur & ~flag));
}

// None ClearEffectFlag(Int flag)
static void fn_MagicEffect_ClearEffectFlag(PapyrusCtx *ctx) { mgef_flags(ctx, 0); }
// Int GetArea()
static void fn_MagicEffect_GetArea(PapyrusCtx *ctx) { mgef_get_int(ctx, MGEF_AREA); }
// Float GetCastTime()
static void fn_MagicEffect_GetCastTime(PapyrusCtx *ctx) { mgef_get_flt(ctx, MGEF_CAST_TIME); }
// Art GetCastingArt()
static void fn_MagicEffect_GetCastingArt(PapyrusCtx *ctx) { mgef_get_form(ctx, MGEF_CASTING_ART, FT_ART); }
// Art GetEnchantArt()
static void fn_MagicEffect_GetEnchantArt(PapyrusCtx *ctx) { mgef_get_form(ctx, MGEF_ENCHANT_ART, FT_ART); }
// EffectShader GetEnchantShader()
static void fn_MagicEffect_GetEnchantShader(PapyrusCtx *ctx) { mgef_get_form(ctx, MGEF_ENCHANT_SHADER, FT_EFFECT_SHADER); }
// Spell GetEquipAbility()
static void fn_MagicEffect_GetEquipAbility(PapyrusCtx *ctx) { mgef_get_form(ctx, MGEF_EQUIP_ABILITY, FT_SPELL); }
// Explosion GetExplosion()
static void fn_MagicEffect_GetExplosion(PapyrusCtx *ctx) { mgef_get_form(ctx, MGEF_EXPLOSION, FT_EXPLOSION); }
// Art GetHitEffectArt()
static void fn_MagicEffect_GetHitEffectArt(PapyrusCtx *ctx) { mgef_get_form(ctx, MGEF_HIT_EFFECT_ART, FT_ART); }
// EffectShader GetHitShader()
static void fn_MagicEffect_GetHitShader(PapyrusCtx *ctx) { mgef_get_form(ctx, MGEF_HIT_SHADER, FT_EFFECT_SHADER); }
// ImageSpaceModifier GetImageSpaceMod()
static void fn_MagicEffect_GetImageSpaceMod(PapyrusCtx *ctx) { mgef_get_form(ctx, MGEF_IMAGE_SPACE_MOD, FT_IMAGE_SPACE_MODIFIER); }
// ImpactDataSet GetImpactDataSet()
static void fn_MagicEffect_GetImpactDataSet(PapyrusCtx *ctx) { mgef_get_form(ctx, MGEF_IMPACT_DATA_SET, FT_IMPACT_DATA_SET); }
// Light GetLight()
static void fn_MagicEffect_GetLight(PapyrusCtx *ctx) { mgef_get_form(ctx, MGEF_LIGHT, FT_LIGHT); }
// Perk GetPerk()
static void fn_MagicEffect_GetPerk(PapyrusCtx *ctx) { mgef_get_form(ctx, MGEF_PERK, FT_PERK); }
// Projectile GetProjectile()
static void fn_MagicEffect_GetProjectile(PapyrusCtx *ctx) { mgef_get_form(ctx, MGEF_PROJECTILE, FT_PROJECTILE); }
// String GetResistance()
static void fn_MagicEffect_GetResistance(PapyrusCtx *ctx) {
    uint32_t m = mgef_self(ctx);
    uint32_t id = m ? G32(m + MGEF_RESISTANCE) : 0xFFFFFFFFu;   // -1 (no resistance) is out of range
    r_str(ctx, skse_av_name((int32_t)id));
}
// Float GetSkillUsageMult()
static void fn_MagicEffect_GetSkillUsageMult(PapyrusCtx *ctx) { mgef_get_flt(ctx, MGEF_SKILL_USAGE_MULT); }
// Bool IsEffectFlagSet(Int flag)
static void fn_MagicEffect_IsEffectFlagSet(PapyrusCtx *ctx) {
    uint32_t m = mgef_self(ctx);
    uint32_t flag = (uint32_t)p_int(ctx, 0, 0);
    r_bool(ctx, m && flag && (G32(m + MGEF_FLAGS) & flag) == flag);
}
// None SetArea(Int area)
static void fn_MagicEffect_SetArea(PapyrusCtx *ctx) { mgef_set_int(ctx, MGEF_AREA); }
// None SetAssociatedSkill(String skill)
static void fn_MagicEffect_SetAssociatedSkill(PapyrusCtx *ctx) { mgef_set_av(ctx, MGEF_ASSOCIATED_SKILL); }
// None SetCastTime(Float castTime)
static void fn_MagicEffect_SetCastTime(PapyrusCtx *ctx) { mgef_set_flt(ctx, MGEF_CAST_TIME); }
// None SetCastingArt(Art obj)
static void fn_MagicEffect_SetCastingArt(PapyrusCtx *ctx) { mgef_set_form(ctx, MGEF_CASTING_ART, FT_ART); }
// None SetEffectFlag(Int flag)
static void fn_MagicEffect_SetEffectFlag(PapyrusCtx *ctx) { mgef_flags(ctx, 1); }
// None SetEnchantArt(Art obj)
static void fn_MagicEffect_SetEnchantArt(PapyrusCtx *ctx) { mgef_set_form(ctx, MGEF_ENCHANT_ART, FT_ART); }
// None SetEnchantShader(EffectShader obj)
static void fn_MagicEffect_SetEnchantShader(PapyrusCtx *ctx) { mgef_set_form(ctx, MGEF_ENCHANT_SHADER, FT_EFFECT_SHADER); }
// None SetEquipAbility(Spell obj)
static void fn_MagicEffect_SetEquipAbility(PapyrusCtx *ctx) { mgef_set_form(ctx, MGEF_EQUIP_ABILITY, FT_SPELL); }
// None SetExplosion(Explosion obj)
static void fn_MagicEffect_SetExplosion(PapyrusCtx *ctx) { mgef_set_form(ctx, MGEF_EXPLOSION, FT_EXPLOSION); }
// None SetHitEffectArt(Art obj)
static void fn_MagicEffect_SetHitEffectArt(PapyrusCtx *ctx) { mgef_set_form(ctx, MGEF_HIT_EFFECT_ART, FT_ART); }
// None SetHitShader(EffectShader obj)
static void fn_MagicEffect_SetHitShader(PapyrusCtx *ctx) { mgef_set_form(ctx, MGEF_HIT_SHADER, FT_EFFECT_SHADER); }
// None SetImageSpaceMod(ImageSpaceModifier obj)
static void fn_MagicEffect_SetImageSpaceMod(PapyrusCtx *ctx) { mgef_set_form(ctx, MGEF_IMAGE_SPACE_MOD, FT_IMAGE_SPACE_MODIFIER); }
// None SetImpactDataSet(ImpactDataSet obj)
static void fn_MagicEffect_SetImpactDataSet(PapyrusCtx *ctx) { mgef_set_form(ctx, MGEF_IMPACT_DATA_SET, FT_IMPACT_DATA_SET); }
// None SetLight(Light obj)
static void fn_MagicEffect_SetLight(PapyrusCtx *ctx) { mgef_set_form(ctx, MGEF_LIGHT, FT_LIGHT); }
// None SetPerk(Perk obj)
static void fn_MagicEffect_SetPerk(PapyrusCtx *ctx) { mgef_set_form(ctx, MGEF_PERK, FT_PERK); }
// None SetProjectile(Projectile obj)
static void fn_MagicEffect_SetProjectile(PapyrusCtx *ctx) { mgef_set_form(ctx, MGEF_PROJECTILE, FT_PROJECTILE); }
// None SetResistance(String skill)
static void fn_MagicEffect_SetResistance(PapyrusCtx *ctx) { mgef_set_av(ctx, MGEF_RESISTANCE); }
// None SetSkillLevel(Int level)
static void fn_MagicEffect_SetSkillLevel(PapyrusCtx *ctx) { mgef_set_int(ctx, MGEF_MIN_SKILL); }
// None SetSkillUsageMult(Float usageMult)
static void fn_MagicEffect_SetSkillUsageMult(PapyrusCtx *ctx) { mgef_set_flt(ctx, MGEF_SKILL_USAGE_MULT); }

// ---- NetImmerse (26) ----

// NetImmerse node reads. Only reads are implemented: every offset and call below is pinned
// from TESV.exe, and nothing here writes to a node.
//   ref -> 3D root: TESObjectREFR::GetNiRootNode(bool firstPerson), vtable +0x1BC (0x004E69E0
//       for references and actors, which ignore the flag and call GetNiNode, slot +0x1C0 =
//       0x004D52C0 = loadedState->node; the player override 0x00735080 returns the
//       first-person root when the flag is set). Vanilla ObjectReference.HasNode (native
//       0x009028A0) calls slot +0x1C0 and tests the result the same way.
//   node by name: NiAVObject::GetObjectByName(BSFixedString *name), vtable +0x9C, thiscall,
//       ret 4, returns the node or NULL (NiAVObject 0x00AAF450 compares the node name at +0x08
//       with *name, i.e. name is the address of a BSFixedString holding the pooled string;
//       NiNode 0x00AAE1D0 checks itself then recurses into its children). Vanilla HasNode
//       (0x009028A0) calls it on the root with its String argument passed straight through.
//   NiAVObject +0x20 local NiTransform, +0x54 world NiTransform (UpdateWorldData 0x00AB5370
//       reads parent+0x54 and +0x20 and writes +0x54; constructor 0x00AAF7C0 initialises both
//       with 0x00ABD300); UpdateDownwardPass at vtable +0xA4 (0x00AAF4F0 / NiNode 0x00AAD9A0,
//       __thiscall, 2 args: {NiUpdateData*, uint32 updateControllers=0}, RET 8).
//   NiTransform: 3x3 rotation (9 floats, row major, identity diagonal at +0x00/+0x10/+0x20),
//       translation x,y,z at +0x24/+0x28/+0x2C, scale at +0x30.
#define REF_VT_GET_NI_ROOT_NODE    0x1BCu
#define NIAV_VT_GET_OBJECT_BY_NAME 0x9Cu
#define NIAV_VT_UPDATE_DOWNWARD    0xA4u
#define NIAV_LOCAL_TRANSFORM       0x20u
#define NIAV_WORLD_TRANSFORM       0x54u
#define NITRANSFORM_POS            0x24u
#define NITRANSFORM_SCALE          0x30u

static uint32_t ni_find_in_root(CPU *c, uint32_t root, const char *name) {
    if (!valid_ptr(root) || !name) return 0u;
    if (!name[0]) return root;  // empty node name resolves to root NiNode
    uint32_t fs = gmalloc(8u);
    if (!fs) return 0u;
    skse_fixed_string_init(c, fs, name);
    uint32_t node = skse_call_vtable(c, root, NIAV_VT_GET_OBJECT_BY_NAME, 1, &fs);
    skse_fixed_string_release(c, fs);
    gfree(fs);
    return valid_ptr(node) ? node : 0u;
}

// args: ref at ref_arg, node name at name_arg, firstPerson flag at fp_arg. Returns the
// NiAVObject* or 0 when the reference has no loaded 3D or no node of that name.
static uint32_t ni_resolve(PapyrusCtx *ctx, int ref_arg, int name_arg, int fp_arg) {
    uint32_t ref = refr_of(p_form(ctx, ref_arg));
    const char *name = p_str(ctx, name_arg);
    if (!ref || !name) return 0u;
    uint32_t first_person = p_bool(ctx, fp_arg, 0) ? 1u : 0u;
    uint32_t root = skse_call_vtable(ctx->c, ref, REF_VT_GET_NI_ROOT_NODE, 1, &first_person);
    return ni_find_in_root(ctx->c, root, name);
}

uint32_t skse_ni_find_node(CPU *c, uint32_t ref, const char *name, int first_person) {
    if (!c || !MEM || !valid_ptr(ref) || !name) return 0u;
    uint32_t fp = first_person ? 1u : 0u;
    uint32_t root = skse_call_vtable(c, ref, REF_VT_GET_NI_ROOT_NODE, 1, &fp);
    return ni_find_in_root(c, root, name);
}

static void ni_update_node(CPU *c, uint32_t node) {
    if (!valid_ptr(node)) return;
    uint32_t ud = gmalloc(8u);
    if (!ud) return;
    P32(ud + 0u, 0u);  // fTime = 0.0f
    P32(ud + 4u, 0u);  // flags = 0 (update transforms, skip controllers)
    uint32_t args[2] = { ud, 0u };
    skse_call_vtable(c, node, NIAV_VT_UPDATE_DOWNWARD, 2, args);
    gfree(ud);
}

void skse_ni_update_node(CPU *c, uint32_t node) {
    ni_update_node(c, node);
}

// Fills the first n elements of the Float[] argument. False (and no write) unless the argument
// is a Float[] with at least n elements.
static int ni_fill_float_vals(PapyrusCtx *ctx, int arr_arg, const float *vals, uint32_t n) {
    uint32_t v = skse_ctx_raw_arg(ctx, arr_arg);
    uint32_t len = 0;
    uint32_t arr = skse_ctx_arr(ctx, arr_arg, &len);
    if (!v || G32(v) != SKSE_VM_FLOAT_ARR || !arr || len < n) return 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t e = skse_arr_elem(arr, i);
        if (!e) return 0;
        uint32_t bits = 0;
        memcpy(&bits, &vals[i], 4);
        P32(e + 0u, SKSE_VM_FLOAT);
        P32(e + 4u, bits);
    }
    return 1;
}

static int ni_fill_floats(PapyrusCtx *ctx, int arr_arg, uint32_t src, uint32_t n) {
    uint32_t v = skse_ctx_raw_arg(ctx, arr_arg);
    uint32_t len = 0;
    uint32_t arr = skse_ctx_arr(ctx, arr_arg, &len);
    if (!v || G32(v) != SKSE_VM_FLOAT_ARR || !arr || len < n) return 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t e = skse_arr_elem(arr, i);
        if (!e) return 0;
        P32(e + 0u, SKSE_VM_FLOAT);
        P32(e + 4u, G32(src + 4u * i));
    }
    return 1;
}

static int ni_read_floats(PapyrusCtx *ctx, int arr_arg, float *out, uint32_t n) {
    uint32_t len = 0;
    uint32_t arr = skse_ctx_arr(ctx, arr_arg, &len);
    if (!arr || len < n) return 0;
    for (uint32_t i = 0; i < n; i++) out[i] = skse_arr_float(arr, i, 0.0f);
    return 1;
}

static void ni_pos_array(PapyrusCtx *ctx, uint32_t xform) {
    uint32_t node = ni_resolve(ctx, 0, 1, 3);
    r_bool(ctx, node && ni_fill_floats(ctx, 2, node + xform + NITRANSFORM_POS, 3u));
}

static void ni_pos_axis(PapyrusCtx *ctx, uint32_t xform, uint32_t axis) {
    uint32_t node = ni_resolve(ctx, 0, 1, 2);
    r_flt(ctx, node ? rd_f32(node + xform + NITRANSFORM_POS + 4u * axis) : 0.0f);
}

static void ni_rot_matrix(PapyrusCtx *ctx, uint32_t xform) {
    uint32_t node = ni_resolve(ctx, 0, 1, 3);
    r_bool(ctx, node && ni_fill_floats(ctx, 2, node + xform, 9u));
}

static void ni_rot_euler(PapyrusCtx *ctx, uint32_t xform) {
    uint32_t node = ni_resolve(ctx, 0, 1, 3);
    if (!node) { r_bool(ctx, 0); return; }
    float r00 = rd_f32(node + xform + 0x00u), r01 = rd_f32(node + xform + 0x04u), r02 = rd_f32(node + xform + 0x08u);
    float r10 = rd_f32(node + xform + 0x0Cu), r11 = rd_f32(node + xform + 0x10u), r12 = rd_f32(node + xform + 0x14u);
    float r22 = rd_f32(node + xform + 0x20u);
    float rx, ry, rz;
    if (r02 < 1.0f) {
        if (r02 > -1.0f) {
            ry = asinf(r02);
            rx = atan2f(-r12, r22);
            rz = atan2f(-r01, r00);
        } else {
            ry = -(float)(P4C_PI * 0.5);
            rx = -atan2f(r10, r11);
            rz = 0.0f;
        }
    } else {
        ry = (float)(P4C_PI * 0.5);
        rx = atan2f(r10, r11);
        rz = 0.0f;
    }
    const float rad2deg = (float)(180.0 / P4C_PI);
    float deg[3] = { rx * rad2deg, ry * rad2deg, rz * rad2deg };
    r_bool(ctx, ni_fill_float_vals(ctx, 2, deg, 3u));
}

static int ni_relative_vec(PapyrusCtx *ctx, int fp_arg, float out[3]) {
    uint32_t ref = refr_of(p_form(ctx, 0));
    const char *nameA = p_str(ctx, 1);
    const char *nameB = p_str(ctx, 2);
    if (!ref || !nameA || !nameB) return 0;
    uint32_t first_person = p_bool(ctx, fp_arg, 0) ? 1u : 0u;
    uint32_t root = skse_call_vtable(ctx->c, ref, REF_VT_GET_NI_ROOT_NODE, 1, &first_person);
    uint32_t nodeA = ni_find_in_root(ctx->c, root, nameA);
    uint32_t nodeB = ni_find_in_root(ctx->c, root, nameB);
    if (!nodeA || !nodeB) return 0;
    for (uint32_t i = 0; i < 3; i++) {
        out[i] = rd_f32(nodeB + NIAV_WORLD_TRANSFORM + NITRANSFORM_POS + 4u * i) -
                 rd_f32(nodeA + NIAV_WORLD_TRANSFORM + NITRANSFORM_POS + 4u * i);
    }
    return 1;
}

// global Bool GetNodeLocalPosition(ObjectReference ref, String node, Float[] in, Bool firstPerson)
static void fn_NetImmerse_GetNodeLocalPosition(PapyrusCtx *ctx) { ni_pos_array(ctx, NIAV_LOCAL_TRANSFORM); }
// global Float GetNodeLocalPositionX(ObjectReference ref, String node, Bool firstPerson)
static void fn_NetImmerse_GetNodeLocalPositionX(PapyrusCtx *ctx) { ni_pos_axis(ctx, NIAV_LOCAL_TRANSFORM, 0u); }
// global Float GetNodeLocalPositionY(ObjectReference ref, String node, Bool firstPerson)
static void fn_NetImmerse_GetNodeLocalPositionY(PapyrusCtx *ctx) { ni_pos_axis(ctx, NIAV_LOCAL_TRANSFORM, 1u); }
// global Float GetNodeLocalPositionZ(ObjectReference ref, String node, Bool firstPerson)
static void fn_NetImmerse_GetNodeLocalPositionZ(PapyrusCtx *ctx) { ni_pos_axis(ctx, NIAV_LOCAL_TRANSFORM, 2u); }
// global Bool GetNodeLocalRotationEuler(ObjectReference ref, String node, Float[] in, Bool firstPerson)
static void fn_NetImmerse_GetNodeLocalRotationEuler(PapyrusCtx *ctx) { ni_rot_euler(ctx, NIAV_LOCAL_TRANSFORM); }
// global Bool GetNodeLocalRotationMatrix(ObjectReference ref, String node, Float[] in, Bool firstPerson)
static void fn_NetImmerse_GetNodeLocalRotationMatrix(PapyrusCtx *ctx) { ni_rot_matrix(ctx, NIAV_LOCAL_TRANSFORM); }
// global Float GetNodeScale(ObjectReference ref, String node, Bool firstPerson)
static void fn_NetImmerse_GetNodeScale(PapyrusCtx *ctx) { uint32_t node = ni_resolve(ctx, 0, 1, 2); r_flt(ctx, node ? rd_f32(node + NIAV_LOCAL_TRANSFORM + NITRANSFORM_SCALE) : 0.0f); }
// global Bool GetNodeWorldPosition(ObjectReference ref, String node, Float[] in, Bool firstPerson)
static void fn_NetImmerse_GetNodeWorldPosition(PapyrusCtx *ctx) { ni_pos_array(ctx, NIAV_WORLD_TRANSFORM); }
// global Float GetNodeWorldPositionX(ObjectReference ref, String node, Bool firstPerson)
static void fn_NetImmerse_GetNodeWorldPositionX(PapyrusCtx *ctx) { ni_pos_axis(ctx, NIAV_WORLD_TRANSFORM, 0u); }
// global Float GetNodeWorldPositionY(ObjectReference ref, String node, Bool firstPerson)
static void fn_NetImmerse_GetNodeWorldPositionY(PapyrusCtx *ctx) { ni_pos_axis(ctx, NIAV_WORLD_TRANSFORM, 1u); }
// global Float GetNodeWorldPositionZ(ObjectReference ref, String node, Bool firstPerson)
static void fn_NetImmerse_GetNodeWorldPositionZ(PapyrusCtx *ctx) { ni_pos_axis(ctx, NIAV_WORLD_TRANSFORM, 2u); }
// global Bool GetNodeWorldRotationEuler(ObjectReference ref, String node, Float[] in, Bool firstPerson)
static void fn_NetImmerse_GetNodeWorldRotationEuler(PapyrusCtx *ctx) { ni_rot_euler(ctx, NIAV_WORLD_TRANSFORM); }
// global Bool GetNodeWorldRotationMatrix(ObjectReference ref, String node, Float[] in, Bool firstPerson)
static void fn_NetImmerse_GetNodeWorldRotationMatrix(PapyrusCtx *ctx) { ni_rot_matrix(ctx, NIAV_WORLD_TRANSFORM); }
// global Bool GetRelativeNodePosition(ObjectReference ref, String nodeA, String nodeB, Float[] in, Bool firstPerson)
static void fn_NetImmerse_GetRelativeNodePosition(PapyrusCtx *ctx) {
    float d[3];
    r_bool(ctx, ni_relative_vec(ctx, 4, d) && ni_fill_float_vals(ctx, 3, d, 3u));
}
// global Float GetRelativeNodePositionX(ObjectReference ref, String nodeA, String nodeB, Bool firstPerson)
static void fn_NetImmerse_GetRelativeNodePositionX(PapyrusCtx *ctx) { float d[3]; r_flt(ctx, ni_relative_vec(ctx, 3, d) ? d[0] : 0.0f); }
// global Float GetRelativeNodePositionY(ObjectReference ref, String nodeA, String nodeB, Bool firstPerson)
static void fn_NetImmerse_GetRelativeNodePositionY(PapyrusCtx *ctx) { float d[3]; r_flt(ctx, ni_relative_vec(ctx, 3, d) ? d[1] : 0.0f); }
// global Float GetRelativeNodePositionZ(ObjectReference ref, String nodeA, String nodeB, Bool firstPerson)
static void fn_NetImmerse_GetRelativeNodePositionZ(PapyrusCtx *ctx) { float d[3]; r_flt(ctx, ni_relative_vec(ctx, 3, d) ? d[2] : 0.0f); }
// global Bool HasNode(ObjectReference ref, String node, Bool firstPerson)
static void fn_NetImmerse_HasNode(PapyrusCtx *ctx) { r_bool(ctx, ni_resolve(ctx, 0, 1, 2) != 0u); }
// global Bool SetNodeLocalPosition(ObjectReference ref, String node, Float[] in, Bool firstPerson)
static void fn_NetImmerse_SetNodeLocalPosition(PapyrusCtx *ctx) {
    float v[3];
    uint32_t node = ni_resolve(ctx, 0, 1, 3);
    if (!node || !ni_read_floats(ctx, 2, v, 3u)) { r_bool(ctx, 0); return; }
    for (uint32_t i = 0; i < 3; i++) wr_f32(node + NIAV_LOCAL_TRANSFORM + NITRANSFORM_POS + 4u * i, v[i]);
    ni_update_node(ctx->c, node);
    r_bool(ctx, 1);
}
static void ni_set_pos_axis(PapyrusCtx *ctx, uint32_t axis) {
    uint32_t node = ni_resolve(ctx, 0, 1, 3);
    if (!node) return;
    wr_f32(node + NIAV_LOCAL_TRANSFORM + NITRANSFORM_POS + 4u * axis, p_flt(ctx, 2, 0.0f));
    ni_update_node(ctx->c, node);
}
// global None SetNodeLocalPositionX(ObjectReference ref, String node, Float x, Bool firstPerson)
static void fn_NetImmerse_SetNodeLocalPositionX(PapyrusCtx *ctx) { ni_set_pos_axis(ctx, 0u); }
// global None SetNodeLocalPositionY(ObjectReference ref, String node, Float y, Bool firstPerson)
static void fn_NetImmerse_SetNodeLocalPositionY(PapyrusCtx *ctx) { ni_set_pos_axis(ctx, 1u); }
// global None SetNodeLocalPositionZ(ObjectReference ref, String node, Float z, Bool firstPerson)
static void fn_NetImmerse_SetNodeLocalPositionZ(PapyrusCtx *ctx) { ni_set_pos_axis(ctx, 2u); }
// global Bool SetNodeLocalRotationEuler(ObjectReference ref, String node, Float[] in, Bool firstPerson)
static void fn_NetImmerse_SetNodeLocalRotationEuler(PapyrusCtx *ctx) {
    float deg[3];
    uint32_t node = ni_resolve(ctx, 0, 1, 3);
    if (!node || !ni_read_floats(ctx, 2, deg, 3u)) { r_bool(ctx, 0); return; }
    const float deg2rad = (float)(P4C_PI / 180.0);
    float rx = deg[0] * deg2rad, ry = deg[1] * deg2rad, rz = deg[2] * deg2rad;
    float cx = cosf(rx), sx = sinf(rx);
    float cy = cosf(ry), sy = sinf(ry);
    float cz = cosf(rz), sz = sinf(rz);
    float m[9] = {
        cy * cz,             -cy * sz,             sy,
        sx * sy * cz + cx * sz, -sx * sy * sz + cx * cz, -sx * cy,
        -cx * sy * cz + sx * sz, cx * sy * sz + sx * cz,  cx * cy,
    };
    for (uint32_t i = 0; i < 9; i++) wr_f32(node + NIAV_LOCAL_TRANSFORM + 4u * i, m[i]);
    ni_update_node(ctx->c, node);
    r_bool(ctx, 1);
}
// global Bool SetNodeLocalRotationMatrix(ObjectReference ref, String node, Float[] in, Bool firstPerson)
static void fn_NetImmerse_SetNodeLocalRotationMatrix(PapyrusCtx *ctx) {
    float m[9];
    uint32_t node = ni_resolve(ctx, 0, 1, 3);
    if (!node || !ni_read_floats(ctx, 2, m, 9u)) { r_bool(ctx, 0); return; }
    for (uint32_t i = 0; i < 9; i++) wr_f32(node + NIAV_LOCAL_TRANSFORM + 4u * i, m[i]);
    ni_update_node(ctx->c, node);
    r_bool(ctx, 1);
}
// global None SetNodeScale(ObjectReference ref, String node, Float scale, Bool firstPerson)
static void fn_NetImmerse_SetNodeScale(PapyrusCtx *ctx) {
    uint32_t node = ni_resolve(ctx, 0, 1, 3);
    if (!node) return;
    wr_f32(node + NIAV_LOCAL_TRANSFORM + NITRANSFORM_SCALE, p_flt(ctx, 2, 1.0f));
    ni_update_node(ctx->c, node);
}
static void ni_apply_texture_set_geom(CPU *c, uint32_t geom, uint32_t tset) {
    if (!valid_ptr(geom)) return;
    uint32_t sp = G32(geom + 0xACu);
    if (!valid_ptr(sp)) return;
    uint32_t r1[2] = { 0x01BA82E0u, sp };
    uint32_t r2[2] = { 0x01BA8304u, sp };
    if (!(skse_call_cdecl(c, 0x0042A940u, 2, r1) & 1u) &&
        !(skse_call_cdecl(c, 0x0042A940u, 2, r2) & 1u)) {
        return;
    }
    uint32_t bs_ts = skse_call_thiscall(c, 0x00502460u, tset, 0, NULL);
    if (!valid_ptr(bs_ts)) return;
    skse_call_thiscall(c, 0x00454EB0u, sp, 0, NULL);
    uint32_t mat = G32(sp + 0x3Cu);
    if (valid_ptr(mat)) {
        skse_call_thiscall(c, 0x004B7A20u, mat + 0x50u, 1, &bs_ts);
        skse_call_vtable(c, mat, 0x24u, 0, NULL);
        uint32_t z = 0u;
        skse_call_thiscall(c, 0x00C89810u, sp, 1, &z);
        uint32_t gdata = skse_call_vtable(c, geom, 0x1Cu, 0, NULL);
        skse_call_thiscall(c, 0x00C89DD0u, sp, 1, &gdata);
    }
}

static void ni_apply_texture_set_rec(CPU *c, uint32_t obj, uint32_t tset, int depth) {
    if (!valid_ptr(obj) || depth > 32) return;
    uint32_t geom = skse_call_vtable(c, obj, 0x20u, 0, NULL);
    if (valid_ptr(geom)) {
        ni_apply_texture_set_geom(c, geom, tset);
        return;
    }
    uint32_t ninode = skse_call_vtable(c, obj, 0x0Cu, 0, NULL);
    if (!valid_ptr(ninode)) return;
    uint32_t arr = G32(ninode + 0xACu);
    uint32_t cnt = (uint32_t)(MEM[ninode + 0xB2u] | ((uint32_t)MEM[ninode + 0xB3u] << 8));
    if (!valid_ptr(arr) || cnt > 1024u) return;
    for (uint32_t i = 0; i < cnt; i++) {
        uint32_t child = G32(arr + i * 4u);
        if (valid_ptr(child)) ni_apply_texture_set_rec(c, child, tset, depth + 1);
    }
}

// global None SetNodeTextureSet(ObjectReference ref, String node, TextureSet tSet, Bool firstPerson)
static void fn_NetImmerse_SetNodeTextureSet(PapyrusCtx *ctx) {
    uint32_t node = ni_resolve(ctx, 0, 1, 3);
    uint32_t tset = p_form(ctx, 2);
    if (!node || !valid_ptr(tset) || MEM[tset + 0x12u] != 0x07u) return;
    ni_apply_texture_set_rec(ctx->c, node, tset, 0);
}

void skse_ni_apply_texture_set(CPU *c, uint32_t node, uint32_t tset) {
    if (!c || !MEM || !valid_ptr(node) || !valid_ptr(tset) || MEM[tset + 0x12u] != 0x07u) return;
    ni_apply_texture_set_rec(c, node, tset, 0);
}
void skse_register_phase4c_papyrus(CPU *c, uint32_t reg) {
    { // ---- ActorValueInfo (22) ----
        uint32_t a_f[] = { SKSE_VM_FLOAT };
        uint32_t a_i[] = { SKSE_VM_INT };
        uint32_t a_s[] = { SKSE_VM_STRING };
        uint32_t a_t3e[] = { SKSE_TYPE_TYPED_MARKER(0x3E) };
        uint32_t a_t3e_b_b[] = { SKSE_TYPE_TYPED_MARKER(0x3E), SKSE_VM_BOOL, SKSE_VM_BOOL };
        uint32_t a_t5b_t3e_b_b[] = { SKSE_TYPE_TYPED_MARKER(0x5B), SKSE_TYPE_TYPED_MARKER(0x3E), SKSE_VM_BOOL, SKSE_VM_BOOL };
        reg_pfn(c, reg, "ActorValueInfo", "AddSkillExperience", 0, SKSE_VM_NONE, 1, a_f, fn_ActorValueInfo_AddSkillExperience);
        reg_pfn(c, reg, "ActorValueInfo", "GetActorValueInfoByID", 1, SKSE_TYPE_TYPED_MARKER(0x5F), 1, a_i, fn_ActorValueInfo_GetActorValueInfoByID);
        reg_pfn(c, reg, "ActorValueInfo", "GetActorValueInfoByName", 1, SKSE_TYPE_TYPED_MARKER(0x5F), 1, a_s, fn_ActorValueInfo_GetActorValueInfoByName);
        reg_pfn(c, reg, "ActorValueInfo", "GetBaseValue", 0, SKSE_VM_FLOAT, 1, a_t3e, fn_ActorValueInfo_GetBaseValue);
        reg_pfn(c, reg, "ActorValueInfo", "GetCurrentValue", 0, SKSE_VM_FLOAT, 1, a_t3e, fn_ActorValueInfo_GetCurrentValue);
        reg_pfn(c, reg, "ActorValueInfo", "GetExperienceForLevel", 0, SKSE_VM_FLOAT, 1, a_i, fn_ActorValueInfo_GetExperienceForLevel);
        reg_pfn(c, reg, "ActorValueInfo", "GetMaximumValue", 0, SKSE_VM_FLOAT, 1, a_t3e, fn_ActorValueInfo_GetMaximumValue);
        reg_pfn(c, reg, "ActorValueInfo", "GetPerkTree", 0, SKSE_VM_NONE, 4, a_t5b_t3e_b_b, fn_ActorValueInfo_GetPerkTree);
        reg_pfn(c, reg, "ActorValueInfo", "GetPerks", 0, SKSE_TYPE_TYPED_ARR_MARKER(0x5C), 3, a_t3e_b_b, fn_ActorValueInfo_GetPerks);
        reg_pfn(c, reg, "ActorValueInfo", "GetSkillExperience", 0, SKSE_VM_FLOAT, 0, NULL, fn_ActorValueInfo_GetSkillExperience);
        reg_pfn(c, reg, "ActorValueInfo", "GetSkillImproveMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_ActorValueInfo_GetSkillImproveMult);
        reg_pfn(c, reg, "ActorValueInfo", "GetSkillImproveOffset", 0, SKSE_VM_FLOAT, 0, NULL, fn_ActorValueInfo_GetSkillImproveOffset);
        reg_pfn(c, reg, "ActorValueInfo", "GetSkillLegendaryLevel", 0, SKSE_VM_INT, 0, NULL, fn_ActorValueInfo_GetSkillLegendaryLevel);
        reg_pfn(c, reg, "ActorValueInfo", "GetSkillOffsetMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_ActorValueInfo_GetSkillOffsetMult);
        reg_pfn(c, reg, "ActorValueInfo", "GetSkillUseMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_ActorValueInfo_GetSkillUseMult);
        reg_pfn(c, reg, "ActorValueInfo", "IsSkill", 0, SKSE_VM_BOOL, 0, NULL, fn_ActorValueInfo_IsSkill);
        reg_pfn(c, reg, "ActorValueInfo", "SetSkillExperience", 0, SKSE_VM_NONE, 1, a_f, fn_ActorValueInfo_SetSkillExperience);
        reg_pfn(c, reg, "ActorValueInfo", "SetSkillImproveMult", 0, SKSE_VM_NONE, 1, a_f, fn_ActorValueInfo_SetSkillImproveMult);
        reg_pfn(c, reg, "ActorValueInfo", "SetSkillImproveOffset", 0, SKSE_VM_NONE, 1, a_f, fn_ActorValueInfo_SetSkillImproveOffset);
        reg_pfn(c, reg, "ActorValueInfo", "SetSkillLegendaryLevel", 0, SKSE_VM_NONE, 1, a_i, fn_ActorValueInfo_SetSkillLegendaryLevel);
        reg_pfn(c, reg, "ActorValueInfo", "SetSkillOffsetMult", 0, SKSE_VM_NONE, 1, a_f, fn_ActorValueInfo_SetSkillOffsetMult);
        reg_pfn(c, reg, "ActorValueInfo", "SetSkillUseMult", 0, SKSE_VM_NONE, 1, a_f, fn_ActorValueInfo_SetSkillUseMult);
    }
    { // ---- CombatStyle (54) ----
        uint32_t a_b[] = { SKSE_VM_BOOL };
        uint32_t a_f[] = { SKSE_VM_FLOAT };
        reg_pfn(c, reg, "CombatStyle", "GetAllowDualWielding", 0, SKSE_VM_BOOL, 0, NULL, fn_CombatStyle_GetAllowDualWielding);
        reg_pfn(c, reg, "CombatStyle", "GetAvoidThreatChance", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetAvoidThreatChance);
        reg_pfn(c, reg, "CombatStyle", "GetCloseRangeDuelingCircleMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetCloseRangeDuelingCircleMult);
        reg_pfn(c, reg, "CombatStyle", "GetCloseRangeDuelingFallbackMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetCloseRangeDuelingFallbackMult);
        reg_pfn(c, reg, "CombatStyle", "GetCloseRangeFlankingFlankDistance", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetCloseRangeFlankingFlankDistance);
        reg_pfn(c, reg, "CombatStyle", "GetCloseRangeFlankingStalkTime", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetCloseRangeFlankingStalkTime);
        reg_pfn(c, reg, "CombatStyle", "GetDefensiveMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetDefensiveMult);
        reg_pfn(c, reg, "CombatStyle", "GetFlightDiveBombChance", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetFlightDiveBombChance);
        reg_pfn(c, reg, "CombatStyle", "GetFlightFlyingAttackChance", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetFlightFlyingAttackChance);
        reg_pfn(c, reg, "CombatStyle", "GetFlightHoverChance", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetFlightHoverChance);
        reg_pfn(c, reg, "CombatStyle", "GetGroupOffensiveMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetGroupOffensiveMult);
        reg_pfn(c, reg, "CombatStyle", "GetLongRangeStrafeMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetLongRangeStrafeMult);
        reg_pfn(c, reg, "CombatStyle", "GetMagicMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetMagicMult);
        reg_pfn(c, reg, "CombatStyle", "GetMeleeAttackStaggeredMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetMeleeAttackStaggeredMult);
        reg_pfn(c, reg, "CombatStyle", "GetMeleeBashAttackMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetMeleeBashAttackMult);
        reg_pfn(c, reg, "CombatStyle", "GetMeleeBashMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetMeleeBashMult);
        reg_pfn(c, reg, "CombatStyle", "GetMeleeBashPowerAttackMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetMeleeBashPowerAttackMult);
        reg_pfn(c, reg, "CombatStyle", "GetMeleeBashRecoiledMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetMeleeBashRecoiledMult);
        reg_pfn(c, reg, "CombatStyle", "GetMeleeMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetMeleeMult);
        reg_pfn(c, reg, "CombatStyle", "GetMeleePowerAttackBlockingMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetMeleePowerAttackBlockingMult);
        reg_pfn(c, reg, "CombatStyle", "GetMeleePowerAttackStaggeredMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetMeleePowerAttackStaggeredMult);
        reg_pfn(c, reg, "CombatStyle", "GetMeleeSpecialAttackMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetMeleeSpecialAttackMult);
        reg_pfn(c, reg, "CombatStyle", "GetOffensiveMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetOffensiveMult);
        reg_pfn(c, reg, "CombatStyle", "GetRangedMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetRangedMult);
        reg_pfn(c, reg, "CombatStyle", "GetShoutMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetShoutMult);
        reg_pfn(c, reg, "CombatStyle", "GetStaffMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetStaffMult);
        reg_pfn(c, reg, "CombatStyle", "GetUnarmedMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_CombatStyle_GetUnarmedMult);
        reg_pfn(c, reg, "CombatStyle", "SetAllowDualWielding", 0, SKSE_VM_NONE, 1, a_b, fn_CombatStyle_SetAllowDualWielding);
        reg_pfn(c, reg, "CombatStyle", "SetAvoidThreatChance", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetAvoidThreatChance);
        reg_pfn(c, reg, "CombatStyle", "SetCloseRangeDuelingCircleMult", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetCloseRangeDuelingCircleMult);
        reg_pfn(c, reg, "CombatStyle", "SetCloseRangeDuelingFallbackMult", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetCloseRangeDuelingFallbackMult);
        reg_pfn(c, reg, "CombatStyle", "SetCloseRangeFlankingFlankDistance", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetCloseRangeFlankingFlankDistance);
        reg_pfn(c, reg, "CombatStyle", "SetCloseRangeFlankingStalkTime", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetCloseRangeFlankingStalkTime);
        reg_pfn(c, reg, "CombatStyle", "SetDefensiveMult", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetDefensiveMult);
        reg_pfn(c, reg, "CombatStyle", "SetFlightDiveBombChance", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetFlightDiveBombChance);
        reg_pfn(c, reg, "CombatStyle", "SetFlightFlyingAttackChance", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetFlightFlyingAttackChance);
        reg_pfn(c, reg, "CombatStyle", "SetFlightHoverChance", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetFlightHoverChance);
        reg_pfn(c, reg, "CombatStyle", "SetGroupOffensiveMult", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetGroupOffensiveMult);
        reg_pfn(c, reg, "CombatStyle", "SetLongRangeStrafeMult", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetLongRangeStrafeMult);
        reg_pfn(c, reg, "CombatStyle", "SetMagicMult", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetMagicMult);
        reg_pfn(c, reg, "CombatStyle", "SetMeleeAttackStaggeredMult", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetMeleeAttackStaggeredMult);
        reg_pfn(c, reg, "CombatStyle", "SetMeleeBashAttackMult", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetMeleeBashAttackMult);
        reg_pfn(c, reg, "CombatStyle", "SetMeleeBashMult", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetMeleeBashMult);
        reg_pfn(c, reg, "CombatStyle", "SetMeleeBashPowerAttackMult", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetMeleeBashPowerAttackMult);
        reg_pfn(c, reg, "CombatStyle", "SetMeleeBashRecoiledMult", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetMeleeBashRecoiledMult);
        reg_pfn(c, reg, "CombatStyle", "SetMeleeMult", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetMeleeMult);
        reg_pfn(c, reg, "CombatStyle", "SetMeleePowerAttackBlockingMult", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetMeleePowerAttackBlockingMult);
        reg_pfn(c, reg, "CombatStyle", "SetMeleePowerAttackStaggeredMult", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetMeleePowerAttackStaggeredMult);
        reg_pfn(c, reg, "CombatStyle", "SetMeleeSpecialAttackMult", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetMeleeSpecialAttackMult);
        reg_pfn(c, reg, "CombatStyle", "SetOffensiveMult", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetOffensiveMult);
        reg_pfn(c, reg, "CombatStyle", "SetRangedMult", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetRangedMult);
        reg_pfn(c, reg, "CombatStyle", "SetShoutMult", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetShoutMult);
        reg_pfn(c, reg, "CombatStyle", "SetStaffMult", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetStaffMult);
        reg_pfn(c, reg, "CombatStyle", "SetUnarmedMult", 0, SKSE_VM_NONE, 1, a_f, fn_CombatStyle_SetUnarmedMult);
    }
    { // ---- Faction (17) ----
        uint32_t a_b[] = { SKSE_VM_BOOL };
        uint32_t a_i[] = { SKSE_VM_INT };
        uint32_t a_t3d[] = { SKSE_TYPE_TYPED_MARKER(0x3D) };
        uint32_t a_t5b[] = { SKSE_TYPE_TYPED_MARKER(0x5B) };
        reg_pfn(c, reg, "Faction", "ClearFactionFlag", 0, SKSE_VM_NONE, 1, a_i, fn_Faction_ClearFactionFlag);
        reg_pfn(c, reg, "Faction", "GetBuySellList", 0, SKSE_TYPE_TYPED_MARKER(0x5B), 0, NULL, fn_Faction_GetBuySellList);
        reg_pfn(c, reg, "Faction", "GetMerchantContainer", 0, SKSE_TYPE_TYPED_MARKER(0x3D), 0, NULL, fn_Faction_GetMerchantContainer);
        reg_pfn(c, reg, "Faction", "GetVendorEndHour", 0, SKSE_VM_INT, 0, NULL, fn_Faction_GetVendorEndHour);
        reg_pfn(c, reg, "Faction", "GetVendorRadius", 0, SKSE_VM_INT, 0, NULL, fn_Faction_GetVendorRadius);
        reg_pfn(c, reg, "Faction", "GetVendorStartHour", 0, SKSE_VM_INT, 0, NULL, fn_Faction_GetVendorStartHour);
        reg_pfn(c, reg, "Faction", "IsFactionFlagSet", 0, SKSE_VM_BOOL, 1, a_i, fn_Faction_IsFactionFlagSet);
        reg_pfn(c, reg, "Faction", "IsNotSellBuy", 0, SKSE_VM_BOOL, 0, NULL, fn_Faction_IsNotSellBuy);
        reg_pfn(c, reg, "Faction", "OnlyBuysStolenItems", 0, SKSE_VM_BOOL, 0, NULL, fn_Faction_OnlyBuysStolenItems);
        reg_pfn(c, reg, "Faction", "SetBuySellList", 0, SKSE_VM_NONE, 1, a_t5b, fn_Faction_SetBuySellList);
        reg_pfn(c, reg, "Faction", "SetFactionFlag", 0, SKSE_VM_NONE, 1, a_i, fn_Faction_SetFactionFlag);
        reg_pfn(c, reg, "Faction", "SetMerchantContainer", 0, SKSE_VM_NONE, 1, a_t3d, fn_Faction_SetMerchantContainer);
        reg_pfn(c, reg, "Faction", "SetNotSellBuy", 0, SKSE_VM_NONE, 1, a_b, fn_Faction_SetNotSellBuy);
        reg_pfn(c, reg, "Faction", "SetOnlyBuysStolenItems", 0, SKSE_VM_NONE, 1, a_b, fn_Faction_SetOnlyBuysStolenItems);
        reg_pfn(c, reg, "Faction", "SetVendorEndHour", 0, SKSE_VM_NONE, 1, a_i, fn_Faction_SetVendorEndHour);
        reg_pfn(c, reg, "Faction", "SetVendorRadius", 0, SKSE_VM_NONE, 1, a_i, fn_Faction_SetVendorRadius);
        reg_pfn(c, reg, "Faction", "SetVendorStartHour", 0, SKSE_VM_NONE, 1, a_i, fn_Faction_SetVendorStartHour);
    }
    { // ---- MagicEffect (37) ----
        uint32_t a_f[] = { SKSE_VM_FLOAT };
        uint32_t a_i[] = { SKSE_VM_INT };
        uint32_t a_s[] = { SKSE_VM_STRING };
        uint32_t a_t16[] = { SKSE_TYPE_TYPED_MARKER(0x16) };
        uint32_t a_t1f[] = { SKSE_TYPE_TYPED_MARKER(0x1F) };
        uint32_t a_t32[] = { SKSE_TYPE_TYPED_MARKER(0x32) };
        uint32_t a_t55[] = { SKSE_TYPE_TYPED_MARKER(0x55) };
        uint32_t a_t57[] = { SKSE_TYPE_TYPED_MARKER(0x57) };
        uint32_t a_t5a[] = { SKSE_TYPE_TYPED_MARKER(0x5A) };
        uint32_t a_t5c[] = { SKSE_TYPE_TYPED_MARKER(0x5C) };
        uint32_t a_t65[] = { SKSE_TYPE_TYPED_MARKER(0x65) };
        uint32_t a_t7d[] = { SKSE_TYPE_TYPED_MARKER(0x7D) };
        reg_pfn(c, reg, "MagicEffect", "ClearEffectFlag", 0, SKSE_VM_NONE, 1, a_i, fn_MagicEffect_ClearEffectFlag);
        reg_pfn(c, reg, "MagicEffect", "GetArea", 0, SKSE_VM_INT, 0, NULL, fn_MagicEffect_GetArea);
        reg_pfn(c, reg, "MagicEffect", "GetCastTime", 0, SKSE_VM_FLOAT, 0, NULL, fn_MagicEffect_GetCastTime);
        reg_pfn(c, reg, "MagicEffect", "GetCastingArt", 0, SKSE_TYPE_TYPED_MARKER(0x7D), 0, NULL, fn_MagicEffect_GetCastingArt);
        reg_pfn(c, reg, "MagicEffect", "GetEnchantArt", 0, SKSE_TYPE_TYPED_MARKER(0x7D), 0, NULL, fn_MagicEffect_GetEnchantArt);
        reg_pfn(c, reg, "MagicEffect", "GetEnchantShader", 0, SKSE_TYPE_TYPED_MARKER(0x55), 0, NULL, fn_MagicEffect_GetEnchantShader);
        reg_pfn(c, reg, "MagicEffect", "GetEquipAbility", 0, SKSE_TYPE_TYPED_MARKER(0x16), 0, NULL, fn_MagicEffect_GetEquipAbility);
        reg_pfn(c, reg, "MagicEffect", "GetExplosion", 0, SKSE_TYPE_TYPED_MARKER(0x57), 0, NULL, fn_MagicEffect_GetExplosion);
        reg_pfn(c, reg, "MagicEffect", "GetHitEffectArt", 0, SKSE_TYPE_TYPED_MARKER(0x7D), 0, NULL, fn_MagicEffect_GetHitEffectArt);
        reg_pfn(c, reg, "MagicEffect", "GetHitShader", 0, SKSE_TYPE_TYPED_MARKER(0x55), 0, NULL, fn_MagicEffect_GetHitShader);
        reg_pfn(c, reg, "MagicEffect", "GetImageSpaceMod", 0, SKSE_TYPE_TYPED_MARKER(0x5A), 0, NULL, fn_MagicEffect_GetImageSpaceMod);
        reg_pfn(c, reg, "MagicEffect", "GetImpactDataSet", 0, SKSE_TYPE_TYPED_MARKER(0x65), 0, NULL, fn_MagicEffect_GetImpactDataSet);
        reg_pfn(c, reg, "MagicEffect", "GetLight", 0, SKSE_TYPE_TYPED_MARKER(0x1F), 0, NULL, fn_MagicEffect_GetLight);
        reg_pfn(c, reg, "MagicEffect", "GetPerk", 0, SKSE_TYPE_TYPED_MARKER(0x5C), 0, NULL, fn_MagicEffect_GetPerk);
        reg_pfn(c, reg, "MagicEffect", "GetProjectile", 0, SKSE_TYPE_TYPED_MARKER(0x32), 0, NULL, fn_MagicEffect_GetProjectile);
        reg_pfn(c, reg, "MagicEffect", "GetResistance", 0, SKSE_VM_STRING, 0, NULL, fn_MagicEffect_GetResistance);
        reg_pfn(c, reg, "MagicEffect", "GetSkillUsageMult", 0, SKSE_VM_FLOAT, 0, NULL, fn_MagicEffect_GetSkillUsageMult);
        reg_pfn(c, reg, "MagicEffect", "IsEffectFlagSet", 0, SKSE_VM_BOOL, 1, a_i, fn_MagicEffect_IsEffectFlagSet);
        reg_pfn(c, reg, "MagicEffect", "SetArea", 0, SKSE_VM_NONE, 1, a_i, fn_MagicEffect_SetArea);
        reg_pfn(c, reg, "MagicEffect", "SetAssociatedSkill", 0, SKSE_VM_NONE, 1, a_s, fn_MagicEffect_SetAssociatedSkill);
        reg_pfn(c, reg, "MagicEffect", "SetCastTime", 0, SKSE_VM_NONE, 1, a_f, fn_MagicEffect_SetCastTime);
        reg_pfn(c, reg, "MagicEffect", "SetCastingArt", 0, SKSE_VM_NONE, 1, a_t7d, fn_MagicEffect_SetCastingArt);
        reg_pfn(c, reg, "MagicEffect", "SetEffectFlag", 0, SKSE_VM_NONE, 1, a_i, fn_MagicEffect_SetEffectFlag);
        reg_pfn(c, reg, "MagicEffect", "SetEnchantArt", 0, SKSE_VM_NONE, 1, a_t7d, fn_MagicEffect_SetEnchantArt);
        reg_pfn(c, reg, "MagicEffect", "SetEnchantShader", 0, SKSE_VM_NONE, 1, a_t55, fn_MagicEffect_SetEnchantShader);
        reg_pfn(c, reg, "MagicEffect", "SetEquipAbility", 0, SKSE_VM_NONE, 1, a_t16, fn_MagicEffect_SetEquipAbility);
        reg_pfn(c, reg, "MagicEffect", "SetExplosion", 0, SKSE_VM_NONE, 1, a_t57, fn_MagicEffect_SetExplosion);
        reg_pfn(c, reg, "MagicEffect", "SetHitEffectArt", 0, SKSE_VM_NONE, 1, a_t7d, fn_MagicEffect_SetHitEffectArt);
        reg_pfn(c, reg, "MagicEffect", "SetHitShader", 0, SKSE_VM_NONE, 1, a_t55, fn_MagicEffect_SetHitShader);
        reg_pfn(c, reg, "MagicEffect", "SetImageSpaceMod", 0, SKSE_VM_NONE, 1, a_t5a, fn_MagicEffect_SetImageSpaceMod);
        reg_pfn(c, reg, "MagicEffect", "SetImpactDataSet", 0, SKSE_VM_NONE, 1, a_t65, fn_MagicEffect_SetImpactDataSet);
        reg_pfn(c, reg, "MagicEffect", "SetLight", 0, SKSE_VM_NONE, 1, a_t1f, fn_MagicEffect_SetLight);
        reg_pfn(c, reg, "MagicEffect", "SetPerk", 0, SKSE_VM_NONE, 1, a_t5c, fn_MagicEffect_SetPerk);
        reg_pfn(c, reg, "MagicEffect", "SetProjectile", 0, SKSE_VM_NONE, 1, a_t32, fn_MagicEffect_SetProjectile);
        reg_pfn(c, reg, "MagicEffect", "SetResistance", 0, SKSE_VM_NONE, 1, a_s, fn_MagicEffect_SetResistance);
        reg_pfn(c, reg, "MagicEffect", "SetSkillLevel", 0, SKSE_VM_NONE, 1, a_i, fn_MagicEffect_SetSkillLevel);
        reg_pfn(c, reg, "MagicEffect", "SetSkillUsageMult", 0, SKSE_VM_NONE, 1, a_f, fn_MagicEffect_SetSkillUsageMult);
    }
    { // ---- NetImmerse (26) ----
        uint32_t a_t3d_s_b[] = { SKSE_TYPE_TYPED_MARKER(0x3D), SKSE_VM_STRING, SKSE_VM_BOOL };
        uint32_t a_t3d_s_f_b[] = { SKSE_TYPE_TYPED_MARKER(0x3D), SKSE_VM_STRING, SKSE_VM_FLOAT, SKSE_VM_BOOL };
        uint32_t a_t3d_s_fa_b[] = { SKSE_TYPE_TYPED_MARKER(0x3D), SKSE_VM_STRING, SKSE_VM_FLOAT_ARR, SKSE_VM_BOOL };
        uint32_t a_t3d_s_s_b[] = { SKSE_TYPE_TYPED_MARKER(0x3D), SKSE_VM_STRING, SKSE_VM_STRING, SKSE_VM_BOOL };
        uint32_t a_t3d_s_s_fa_b[] = { SKSE_TYPE_TYPED_MARKER(0x3D), SKSE_VM_STRING, SKSE_VM_STRING, SKSE_VM_FLOAT_ARR, SKSE_VM_BOOL };
        uint32_t a_t3d_s_t07_b[] = { SKSE_TYPE_TYPED_MARKER(0x3D), SKSE_VM_STRING, SKSE_TYPE_TYPED_MARKER(0x07), SKSE_VM_BOOL };
        reg_pfn(c, reg, "NetImmerse", "GetNodeLocalPosition", 1, SKSE_VM_BOOL, 4, a_t3d_s_fa_b, fn_NetImmerse_GetNodeLocalPosition);
        reg_pfn(c, reg, "NetImmerse", "GetNodeLocalPositionX", 1, SKSE_VM_FLOAT, 3, a_t3d_s_b, fn_NetImmerse_GetNodeLocalPositionX);
        reg_pfn(c, reg, "NetImmerse", "GetNodeLocalPositionY", 1, SKSE_VM_FLOAT, 3, a_t3d_s_b, fn_NetImmerse_GetNodeLocalPositionY);
        reg_pfn(c, reg, "NetImmerse", "GetNodeLocalPositionZ", 1, SKSE_VM_FLOAT, 3, a_t3d_s_b, fn_NetImmerse_GetNodeLocalPositionZ);
        reg_pfn(c, reg, "NetImmerse", "GetNodeLocalRotationEuler", 1, SKSE_VM_BOOL, 4, a_t3d_s_fa_b, fn_NetImmerse_GetNodeLocalRotationEuler);
        reg_pfn(c, reg, "NetImmerse", "GetNodeLocalRotationMatrix", 1, SKSE_VM_BOOL, 4, a_t3d_s_fa_b, fn_NetImmerse_GetNodeLocalRotationMatrix);
        reg_pfn(c, reg, "NetImmerse", "GetNodeScale", 1, SKSE_VM_FLOAT, 3, a_t3d_s_b, fn_NetImmerse_GetNodeScale);
        reg_pfn(c, reg, "NetImmerse", "GetNodeWorldPosition", 1, SKSE_VM_BOOL, 4, a_t3d_s_fa_b, fn_NetImmerse_GetNodeWorldPosition);
        reg_pfn(c, reg, "NetImmerse", "GetNodeWorldPositionX", 1, SKSE_VM_FLOAT, 3, a_t3d_s_b, fn_NetImmerse_GetNodeWorldPositionX);
        reg_pfn(c, reg, "NetImmerse", "GetNodeWorldPositionY", 1, SKSE_VM_FLOAT, 3, a_t3d_s_b, fn_NetImmerse_GetNodeWorldPositionY);
        reg_pfn(c, reg, "NetImmerse", "GetNodeWorldPositionZ", 1, SKSE_VM_FLOAT, 3, a_t3d_s_b, fn_NetImmerse_GetNodeWorldPositionZ);
        reg_pfn(c, reg, "NetImmerse", "GetNodeWorldRotationEuler", 1, SKSE_VM_BOOL, 4, a_t3d_s_fa_b, fn_NetImmerse_GetNodeWorldRotationEuler);
        reg_pfn(c, reg, "NetImmerse", "GetNodeWorldRotationMatrix", 1, SKSE_VM_BOOL, 4, a_t3d_s_fa_b, fn_NetImmerse_GetNodeWorldRotationMatrix);
        reg_pfn(c, reg, "NetImmerse", "GetRelativeNodePosition", 1, SKSE_VM_BOOL, 5, a_t3d_s_s_fa_b, fn_NetImmerse_GetRelativeNodePosition);
        reg_pfn(c, reg, "NetImmerse", "GetRelativeNodePositionX", 1, SKSE_VM_FLOAT, 4, a_t3d_s_s_b, fn_NetImmerse_GetRelativeNodePositionX);
        reg_pfn(c, reg, "NetImmerse", "GetRelativeNodePositionY", 1, SKSE_VM_FLOAT, 4, a_t3d_s_s_b, fn_NetImmerse_GetRelativeNodePositionY);
        reg_pfn(c, reg, "NetImmerse", "GetRelativeNodePositionZ", 1, SKSE_VM_FLOAT, 4, a_t3d_s_s_b, fn_NetImmerse_GetRelativeNodePositionZ);
        reg_pfn(c, reg, "NetImmerse", "HasNode", 1, SKSE_VM_BOOL, 3, a_t3d_s_b, fn_NetImmerse_HasNode);
        reg_pfn(c, reg, "NetImmerse", "SetNodeLocalPosition", 1, SKSE_VM_BOOL, 4, a_t3d_s_fa_b, fn_NetImmerse_SetNodeLocalPosition);
        reg_pfn(c, reg, "NetImmerse", "SetNodeLocalPositionX", 1, SKSE_VM_NONE, 4, a_t3d_s_f_b, fn_NetImmerse_SetNodeLocalPositionX);
        reg_pfn(c, reg, "NetImmerse", "SetNodeLocalPositionY", 1, SKSE_VM_NONE, 4, a_t3d_s_f_b, fn_NetImmerse_SetNodeLocalPositionY);
        reg_pfn(c, reg, "NetImmerse", "SetNodeLocalPositionZ", 1, SKSE_VM_NONE, 4, a_t3d_s_f_b, fn_NetImmerse_SetNodeLocalPositionZ);
        reg_pfn(c, reg, "NetImmerse", "SetNodeLocalRotationEuler", 1, SKSE_VM_BOOL, 4, a_t3d_s_fa_b, fn_NetImmerse_SetNodeLocalRotationEuler);
        reg_pfn(c, reg, "NetImmerse", "SetNodeLocalRotationMatrix", 1, SKSE_VM_BOOL, 4, a_t3d_s_fa_b, fn_NetImmerse_SetNodeLocalRotationMatrix);
        reg_pfn(c, reg, "NetImmerse", "SetNodeScale", 1, SKSE_VM_NONE, 4, a_t3d_s_f_b, fn_NetImmerse_SetNodeScale);
        reg_pfn(c, reg, "NetImmerse", "SetNodeTextureSet", 1, SKSE_VM_NONE, 4, a_t3d_s_t07_b, fn_NetImmerse_SetNodeTextureSet);
    }
}
