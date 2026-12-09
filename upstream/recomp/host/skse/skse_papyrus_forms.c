#include "skse_papyrus_internal.h"
#include "skse_events.h"
#include "skse_guest.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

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

static int valid_ptr(uint32_t p) {
    return MEM != NULL && p > 0x10000u && p < 0xF0000000u;
}

static uint32_t dh_array_base(uint32_t form_type, uint32_t *out_count) {
    if (out_count) *out_count = 0;
    uint32_t dh = G32(TESV_DATAHANDLER_PTR);
    if (!valid_ptr(dh) || form_type > 134u) return 0;
    uint32_t arr_base = dh + 0x08u + form_type * 12u;
    uint32_t entries = G32(arr_base + 0x00u);
    uint32_t count = G32(arr_base + 0x08u);
    if (!valid_ptr(entries) || count == 0 || count > 65536u) return 0;
    if (out_count) *out_count = count;
    return entries;
}

// ---- Keyword ----

static void fn_Keyword_GetKeyword(PapyrusCtx *ctx) {
    const char *key = p_str(ctx, 0);
    if (!key[0]) { r_form(ctx, 0); return; }
    uint32_t cnt = 0;
    uint32_t entries = dh_array_base(0x04u, &cnt);
    for (uint32_t i = 0; i < cnt; i++) {
        uint32_t kw = G32(entries + i * 4u);
        if (!valid_ptr(kw) || MEM[kw + 0x12u] != 0x04u) continue;
        uint32_t s_va = G32(kw + 0x14u);
        if (valid_ptr(s_va) && strcasecmp(GSTR(s_va), key) == 0) {
            r_form(ctx, kw);
            return;
        }
    }
    r_form(ctx, 0);
}

static void fn_Keyword_GetString(PapyrusCtx *ctx) {
    uint32_t kw = p_self(ctx);
    uint32_t s_va = valid_ptr(kw) ? G32(kw + 0x14u) : 0u;
    r_str(ctx, valid_ptr(s_va) ? GSTR(s_va) : "");
}

// ---- Race ----

static void fn_Race_GetRace(PapyrusCtx *ctx) {
    const char *edid = p_str(ctx, 0);
    if (!edid[0]) { r_form(ctx, 0); return; }
    uint32_t cnt = 0;
    uint32_t entries = dh_array_base(0x0Eu, &cnt);
    for (uint32_t i = 0; i < cnt; i++) {
        uint32_t race = G32(entries + i * 4u);
        if (!valid_ptr(race) || MEM[race + 0x12u] != 0x0Eu) continue;
        uint32_t ed_va = G32(race + 0x1D0u); // TESRace::GetEditorID (0x57A950)
        uint32_t fn_va = G32(race + 0x18u);
        if ((valid_ptr(ed_va) && strcasecmp(GSTR(ed_va), edid) == 0) ||
            (valid_ptr(fn_va) && strcasecmp(GSTR(fn_va), edid) == 0)) {
            r_form(ctx, race);
            return;
        }
    }
    r_form(ctx, 0);
}

// TESRace, from TESRace::Load (0x5786B0): the 0xA4-byte DATA block is copied to +0x80
// ("lea ecx, [esi+0x80]; push 0xA4" at 0x578881), which puts the DATA flags word at
// +0xA0; the skin is stored at +0x34 (0x578CFB) and the default voice types at +0x18C
// male / +0x190 female (0x578C16 / 0x578C22).
//
// This code used +0x38 for the flags, which is the BGSBipedObjectForm vtable pointer
// inside TESRace. A vtable address is even, so bit 0 was always clear and
// GetNumPlayableRaces always returned 0 - no playable race was ever reported.
#define TESV_RACE_FLAGS         0xA0u
#define TESV_RACE_FLAG_PLAYABLE 0x01u
#define TESV_RACE_SKIN          0x34u
#define TESV_RACE_VOICE_MALE    0x18Cu
#define TESV_RACE_VOICE_FEMALE  0x190u

static int race_is_playable(uint32_t race) {
    return valid_ptr(race) && MEM[race + 0x12u] == 0x0Eu &&
           (G32(race + TESV_RACE_FLAGS) & TESV_RACE_FLAG_PLAYABLE) != 0;
}

static void fn_Race_GetNumPlayableRaces(PapyrusCtx *ctx) {
    uint32_t cnt = 0, play = 0;
    uint32_t entries = dh_array_base(0x0Eu, &cnt);
    for (uint32_t i = 0; i < cnt; i++) {
        uint32_t race = G32(entries + i * 4u);
        if (race_is_playable(race)) {
            play++;
        }
    }
    r_int(ctx, (int32_t)play);
}

static void fn_Race_GetNthPlayableRace(PapyrusCtx *ctx) {
    int32_t target = p_int(ctx, 0, -1);
    uint32_t cnt = 0;
    int32_t play = 0;
    uint32_t entries = dh_array_base(0x0Eu, &cnt);
    for (uint32_t i = 0; i < cnt && target >= 0; i++) {
        uint32_t race = G32(entries + i * 4u);
        if (race_is_playable(race)) {
            if (play == target) { r_form(ctx, race); return; }
            play++;
        }
    }
    r_form(ctx, 0);
}

static void fn_Race_GetSkin(PapyrusCtx *ctx) {
    uint32_t race = p_self(ctx);
    uint32_t skin = valid_ptr(race) ? G32(race + TESV_RACE_SKIN) : 0u;
    r_form(ctx, (valid_ptr(skin) && MEM[skin + 0x12u] == 0x1Au) ? skin : 0u);   /* kArmor */
}

static void fn_Race_GetDefaultVoiceType(PapyrusCtx *ctx) {
    uint32_t race = p_self(ctx);
    int female = p_bool(ctx, 0, 0);
    uint32_t vt = valid_ptr(race)
                ? G32(race + (female ? TESV_RACE_VOICE_FEMALE : TESV_RACE_VOICE_MALE)) : 0u;
    r_form(ctx, (valid_ptr(vt) && MEM[vt + 0x12u] == 0x62u) ? vt : 0u);         /* kVoiceType */
}

// ---- TESSpellList shared (Race / ActorBase) ----

static void fn_SpellList_GetSpellCount(PapyrusCtx *ctx) {
    uint32_t form = p_self(ctx);
    uint32_t sl = skse_rtti_cast(ctx->c, form, TESV_RTTI_TESForm, TESV_RTTI_TESSpellList);
    uint32_t data = sl ? G32(sl + 4u) : 0u;
    r_int(ctx, valid_ptr(data) ? (int32_t)G32(data + 12u) : 0);
}

static void fn_SpellList_GetNthSpell(PapyrusCtx *ctx) {
    int32_t idx = p_int(ctx, 0, -1);
    uint32_t form = p_self(ctx);
    uint32_t sl = skse_rtti_cast(ctx->c, form, TESV_RTTI_TESForm, TESV_RTTI_TESSpellList);
    uint32_t data = sl ? G32(sl + 4u) : 0u;
    uint32_t arr = valid_ptr(data) ? G32(data + 0u) : 0u;
    uint32_t cnt = valid_ptr(data) ? G32(data + 12u) : 0u;
    r_form(ctx, (valid_ptr(arr) && idx >= 0 && (uint32_t)idx < cnt) ? G32(arr + (uint32_t)idx * 4u) : 0u);
}

// ---- Armor (TESObjectARMO + BGSBipedObjectForm + TESEnchantableForm) ----
//
// The slot mask and armor type belong to BGSBipedObjectForm, which RTTI places at
// TESObjectARMO+0xE0 (and TESObjectARMA+0x1C): mask at +0x04, armor type at +0x08.
// TESObjectARMO::Load confirms it, writing BOD2 to [form+0xE4] via
// "lea eax, [ebp+0xE4]" at 0x4A235B.
//
// This code used TESBipedModelForm, which RTTI places at TESObjectARMO+0x60 and which
// is the male/female MODEL block: its +0x04 is an embedded TESModelTextureSwap vtable
// pointer and its +0x08 is the model path BSFixedString. So the setters were writing
// a slot mask over a vtable pointer and a weight class over a string pointer.

static void fn_Armor_GetArmorRating(PapyrusCtx *ctx) {
    uint32_t a = p_self(ctx);
    r_int(ctx, valid_ptr(a) ? (int32_t)(G32(a + 0x110u) / 100u) : 0);
}
static void fn_Armor_SetArmorRating(PapyrusCtx *ctx) {
    uint32_t a = p_self(ctx);
    int32_t v = p_int(ctx, 0, 0);
    if (valid_ptr(a) && v >= 0) P32(a + 0x110u, (uint32_t)v * 100u);
}
static void fn_Armor_ModArmorRating(PapyrusCtx *ctx) {
    uint32_t a = p_self(ctx);
    int32_t d = p_int(ctx, 0, 0);
    if (valid_ptr(a)) {
        int32_t cur = (int32_t)G32(a + 0x110u) + d * 100;
        P32(a + 0x110u, (uint32_t)(cur < 0 ? 0 : cur));
    }
}
#define TESV_BIPEDOBJ_SLOT_MASK  0x04u
#define TESV_BIPEDOBJ_ARMOR_TYPE 0x08u

static uint32_t biped_object_form(PapyrusCtx *ctx) {
    return skse_rtti_cast(ctx->c, p_self(ctx), TESV_RTTI_TESForm, TESV_RTTI_BGSBipedObjectForm);
}
static void fn_Armor_GetSlotMask(PapyrusCtx *ctx) {
    uint32_t b = biped_object_form(ctx);
    r_int(ctx, b ? (int32_t)G32(b + TESV_BIPEDOBJ_SLOT_MASK) : 0);
}
static void fn_Armor_SetSlotMask(PapyrusCtx *ctx) {
    uint32_t b = biped_object_form(ctx);
    if (b) P32(b + TESV_BIPEDOBJ_SLOT_MASK, (uint32_t)p_int(ctx, 0, 0));
}
static void fn_Armor_AddSlotToMask(PapyrusCtx *ctx) {
    uint32_t b = biped_object_form(ctx);
    uint32_t cur = b ? G32(b + TESV_BIPEDOBJ_SLOT_MASK) : 0u;
    uint32_t m = (uint32_t)p_int(ctx, 0, 0);
    if (b) { cur |= m; P32(b + TESV_BIPEDOBJ_SLOT_MASK, cur); }
    r_int(ctx, (int32_t)cur);
}
static void fn_Armor_RemoveSlotFromMask(PapyrusCtx *ctx) {
    uint32_t b = biped_object_form(ctx);
    uint32_t cur = b ? G32(b + TESV_BIPEDOBJ_SLOT_MASK) : 0u;
    uint32_t m = (uint32_t)p_int(ctx, 0, 0);
    if (b) { cur &= ~m; P32(b + TESV_BIPEDOBJ_SLOT_MASK, cur); }
    r_int(ctx, (int32_t)cur);
}
static void fn_Armor_GetWeightClass(PapyrusCtx *ctx) {
    uint32_t b = biped_object_form(ctx);
    r_int(ctx, b ? (int32_t)G32(b + TESV_BIPEDOBJ_ARMOR_TYPE) : 0);
}
static void fn_Armor_SetWeightClass(PapyrusCtx *ctx) {
    uint32_t b = biped_object_form(ctx);
    if (b) P32(b + TESV_BIPEDOBJ_ARMOR_TYPE, (uint32_t)p_int(ctx, 0, 0));
}

// ---- TESEnchantableForm shared (Armor / Weapon) ----

// TESEnchantableForm: { +0x00 vtable, +0x04 EnchantmentItem*, +0x08 ?, +0x0A UInt16
// maxCharge }. Verified against TESV.exe 1.9.32.0.8 (the image this recompilation was
// generated from): RTTI puts the subobject at +0x30 inside TESObjectARMO and at +0x4C
// inside TESObjectWEAP, and both loaders (vtable +0x18) store the subrecords at the
// matching absolute offsets -- TESObjectARMO::Load writes EITM to [form+0x34] at
// 0x4A2779 and EAMT to [form+0x3A] at 0x4A2613, TESObjectWEAP::Load writes EITM to
// [form+0x50] at 0x4A9AEA. So the pointer is at +0x04 and the charge at +0x0A.
//
// This code used +0x08 for the pointer, which is neither field: reading it handed a
// non-form word to skse_pack_form, and writing it clobbered both the unknown field at
// +0x08 and maxCharge at +0x0A. The type check below also rejects an EnchantmentItem
// whose FormID has not been resolved yet.
#define TESV_ENCHANTABLE_ENCHANTMENT 0x04u

static void fn_Enchantable_GetEnchantment(PapyrusCtx *ctx) {
    uint32_t e = skse_rtti_cast(ctx->c, p_self(ctx), TESV_RTTI_TESForm, TESV_RTTI_TESEnchantableForm);
    uint32_t ench = valid_ptr(e) ? G32(e + TESV_ENCHANTABLE_ENCHANTMENT) : 0u;
    r_form(ctx, (valid_ptr(ench) && MEM[ench + 0x12u] == 0x15u) ? ench : 0u);
}
static void fn_Enchantable_SetEnchantment(PapyrusCtx *ctx) {
    uint32_t e = skse_rtti_cast(ctx->c, p_self(ctx), TESV_RTTI_TESForm, TESV_RTTI_TESEnchantableForm);
    uint32_t ench = p_form(ctx, 0);
    if (!valid_ptr(e)) return;
    if (ench && !(valid_ptr(ench) && MEM[ench + 0x12u] == 0x15u)) return;  // not an Enchantment
    P32(e + TESV_ENCHANTABLE_ENCHANTMENT, ench);
}

// ---- Weapon (TESObjectWEAP) ----

static void fn_Weapon_GetBaseDamage(PapyrusCtx *ctx) {
    uint32_t ad = skse_rtti_cast(ctx->c, p_self(ctx), TESV_RTTI_TESForm, TESV_RTTI_TESAttackDamageForm);
    uint16_t d = ad ? (uint16_t)(G32(ad + 0x04u) & 0xFFFFu) : 0u;
    r_int(ctx, (int32_t)d);
}
static void fn_Weapon_SetBaseDamage(PapyrusCtx *ctx) {
    uint32_t ad = skse_rtti_cast(ctx->c, p_self(ctx), TESV_RTTI_TESForm, TESV_RTTI_TESAttackDamageForm);
    int32_t v = p_int(ctx, 0, 0);
    if (ad && v >= 0 && v <= 65535) {
        MEM[ad + 0x04u] = (uint8_t)(v & 0xFF);
        MEM[ad + 0x05u] = (uint8_t)((v >> 8) & 0xFF);
    }
}
// TESObjectWEAP's CRDT block, from the loader at 0x4A9CDA: crit multiplier float at
// +0xF4 (0x4A9D15), crit effect SpellItem* at +0xF8 (0x4A9D0B), crit damage UInt16 at
// +0xFC (0x4A9D1B) and the crit flags byte at +0xFE (0x4A9D22). This code used +0xF8,
// which is the SpellItem pointer, so SetCritDamage wrote a damage number over a form
// pointer that the engine dereferences on a critical hit.
#define TESV_WEAP_CRIT_DAMAGE 0xFCu

static void fn_Weapon_GetCritDamage(PapyrusCtx *ctx) {
    uint32_t w = p_self(ctx);
    r_int(ctx, valid_ptr(w) ? (int32_t)(G32(w + TESV_WEAP_CRIT_DAMAGE) & 0xFFFFu) : 0);
}
static void fn_Weapon_SetCritDamage(PapyrusCtx *ctx) {
    uint32_t w = p_self(ctx);
    int32_t v = p_int(ctx, 0, 0);
    if (valid_ptr(w) && v >= 0 && v <= 65535) {
        MEM[w + TESV_WEAP_CRIT_DAMAGE]      = (uint8_t)(v & 0xFF);
        MEM[w + TESV_WEAP_CRIT_DAMAGE + 1u] = (uint8_t)((v >> 8) & 0xFF);
    }
}
static void fn_Weapon_GetWeaponType(PapyrusCtx *ctx) {
    uint32_t w = p_self(ctx);
    r_int(ctx, valid_ptr(w) ? (int32_t)MEM[w + 0xF1u] : 0);
}
static void fn_Weapon_SetWeaponType(PapyrusCtx *ctx) {
    uint32_t w = p_self(ctx);
    int32_t v = p_int(ctx, 0, 0);
    if (valid_ptr(w) && v >= 0 && v <= 255) MEM[w + 0xF1u] = (uint8_t)v;
}
static float read_f32_off(uint32_t base, uint32_t off) {
    if (!valid_ptr(base)) return 0.0f;
    float f = 0.0f;
    uint32_t bits = G32(base + off);
    memcpy(&f, &bits, 4);
    return f;
}
static void write_f32_off(uint32_t base, uint32_t off, float v) {
    if (!valid_ptr(base)) return;
    uint32_t bits = 0; memcpy(&bits, &v, 4);
    P32(base + off, bits);
}
// TESObjectWEAP's DNAM block starts at +0xC0, not +0xD0: the loader copies 0x34 bytes
// there ("push 0x34; lea ebp, [esi+0xC0]" at 0x4A98F9). These five floats were each
// 0x10 too high, so the getters read neighbouring fields and the setters wrote over
// them; Skyrim.esm values land correctly at the offsets below (dagger speed 1.3 and
// reach 0.7, bow min/max range 500/2000).
#define TESV_WEAP_SPEED     0xC4u
#define TESV_WEAP_REACH     0xC8u
#define TESV_WEAP_MIN_RANGE 0xCCu
#define TESV_WEAP_MAX_RANGE 0xD0u
#define TESV_WEAP_STAGGER   0xDCu

static void fn_Weapon_GetSpeed(PapyrusCtx *ctx)    { r_flt(ctx, read_f32_off(p_self(ctx), TESV_WEAP_SPEED)); }
static void fn_Weapon_SetSpeed(PapyrusCtx *ctx)    { write_f32_off(p_self(ctx), TESV_WEAP_SPEED, p_flt(ctx, 0, 1.0f)); }
static void fn_Weapon_GetReach(PapyrusCtx *ctx)    { r_flt(ctx, read_f32_off(p_self(ctx), TESV_WEAP_REACH)); }
static void fn_Weapon_SetReach(PapyrusCtx *ctx)    { write_f32_off(p_self(ctx), TESV_WEAP_REACH, p_flt(ctx, 0, 1.0f)); }
static void fn_Weapon_GetMinRange(PapyrusCtx *ctx) { r_flt(ctx, read_f32_off(p_self(ctx), TESV_WEAP_MIN_RANGE)); }
static void fn_Weapon_SetMinRange(PapyrusCtx *ctx) { write_f32_off(p_self(ctx), TESV_WEAP_MIN_RANGE, p_flt(ctx, 0, 0.0f)); }
static void fn_Weapon_GetMaxRange(PapyrusCtx *ctx) { r_flt(ctx, read_f32_off(p_self(ctx), TESV_WEAP_MAX_RANGE)); }
static void fn_Weapon_SetMaxRange(PapyrusCtx *ctx) { write_f32_off(p_self(ctx), TESV_WEAP_MAX_RANGE, p_flt(ctx, 0, 0.0f)); }
static void fn_Weapon_GetStagger(PapyrusCtx *ctx)  { r_flt(ctx, read_f32_off(p_self(ctx), TESV_WEAP_STAGGER)); }
static void fn_Weapon_SetStagger(PapyrusCtx *ctx)  { write_f32_off(p_self(ctx), TESV_WEAP_STAGGER, p_flt(ctx, 0, 0.0f)); }

// ---- MagicItem shared (Spell / Potion / Enchantment / Ingredient / Scroll) ----

static uint32_t magic_nth_effect(uint32_t mi, int32_t idx, uint32_t *out_cnt) {
    if (out_cnt) *out_cnt = 0;
    if (!valid_ptr(mi)) return 0;
    uint32_t entries = G32(mi + 0x34u);
    uint32_t cnt = G32(mi + 0x3Cu);
    if (!valid_ptr(entries) || cnt > 256u) return 0;
    if (out_cnt) *out_cnt = cnt;
    if (idx < 0 || (uint32_t)idx >= cnt) return 0;
    uint32_t eff = G32(entries + (uint32_t)idx * 4u);
    return valid_ptr(eff) ? eff : 0u;
}
static void fn_Magic_GetNumEffects(PapyrusCtx *ctx) {
    uint32_t mi = skse_rtti_cast(ctx->c, p_self(ctx), TESV_RTTI_TESForm, TESV_RTTI_MagicItem);
    r_int(ctx, (mi && G32(mi + 0x3Cu) <= 256u) ? (int32_t)G32(mi + 0x3Cu) : 0);
}
static void fn_Magic_GetNthEffectMag(PapyrusCtx *ctx) {
    uint32_t mi = skse_rtti_cast(ctx->c, p_self(ctx), TESV_RTTI_TESForm, TESV_RTTI_MagicItem);
    uint32_t eff = magic_nth_effect(mi, p_int(ctx, 0, -1), NULL);
    r_flt(ctx, eff ? read_f32_off(eff, 0x00u) : 0.0f);
}
static void fn_Magic_SetNthEffectMag(PapyrusCtx *ctx) {
    uint32_t mi = skse_rtti_cast(ctx->c, p_self(ctx), TESV_RTTI_TESForm, TESV_RTTI_MagicItem);
    uint32_t eff = magic_nth_effect(mi, p_int(ctx, 0, -1), NULL);
    if (eff) write_f32_off(eff, 0x00u, p_flt(ctx, 1, 0.0f));
}
static void fn_Magic_GetNthEffectArea(PapyrusCtx *ctx) {
    uint32_t mi = skse_rtti_cast(ctx->c, p_self(ctx), TESV_RTTI_TESForm, TESV_RTTI_MagicItem);
    uint32_t eff = magic_nth_effect(mi, p_int(ctx, 0, -1), NULL);
    r_int(ctx, eff ? (int32_t)G32(eff + 0x04u) : 0);
}
static void fn_Magic_SetNthEffectArea(PapyrusCtx *ctx) {
    uint32_t mi = skse_rtti_cast(ctx->c, p_self(ctx), TESV_RTTI_TESForm, TESV_RTTI_MagicItem);
    uint32_t eff = magic_nth_effect(mi, p_int(ctx, 0, -1), NULL);
    if (eff) P32(eff + 0x04u, (uint32_t)p_int(ctx, 1, 0));
}
static void fn_Magic_GetNthEffectDur(PapyrusCtx *ctx) {
    uint32_t mi = skse_rtti_cast(ctx->c, p_self(ctx), TESV_RTTI_TESForm, TESV_RTTI_MagicItem);
    uint32_t eff = magic_nth_effect(mi, p_int(ctx, 0, -1), NULL);
    r_int(ctx, eff ? (int32_t)G32(eff + 0x08u) : 0);
}
static void fn_Magic_SetNthEffectDur(PapyrusCtx *ctx) {
    uint32_t mi = skse_rtti_cast(ctx->c, p_self(ctx), TESV_RTTI_TESForm, TESV_RTTI_MagicItem);
    uint32_t eff = magic_nth_effect(mi, p_int(ctx, 0, -1), NULL);
    if (eff) P32(eff + 0x08u, (uint32_t)p_int(ctx, 1, 0));
}
static void fn_Magic_GetNthEffectMGEF(PapyrusCtx *ctx) {
    uint32_t mi = skse_rtti_cast(ctx->c, p_self(ctx), TESV_RTTI_TESForm, TESV_RTTI_MagicItem);
    uint32_t eff = magic_nth_effect(mi, p_int(ctx, 0, -1), NULL);
    r_form(ctx, eff ? G32(eff + 0x0Cu) : 0u);
}
static void fn_Magic_GetCostliestIdx(PapyrusCtx *ctx) {
    uint32_t mi = skse_rtti_cast(ctx->c, p_self(ctx), TESV_RTTI_TESForm, TESV_RTTI_MagicItem);
    if (!mi) { r_int(ctx, 0); return; }
    uint32_t entries = G32(mi + 0x34u), cnt = G32(mi + 0x3Cu);
    if (!valid_ptr(entries) || cnt == 0 || cnt > 256u) { r_int(ctx, 0); return; }
    int32_t best_idx = 0;
    float best_cost = -1.0f;
    for (uint32_t i = 0; i < cnt; i++) {
        uint32_t eff = G32(entries + i * 4u);
        if (!valid_ptr(eff)) continue;
        float cost = read_f32_off(eff, 0x10u);
        if (cost <= 0.0f) cost = read_f32_off(eff, 0x00u);
        if (i == 0 || cost > best_cost) { best_cost = cost; best_idx = (int32_t)i; }
    }
    r_int(ctx, best_idx);
}
static void magic_array_int_or_flt(PapyrusCtx *ctx, int kind) {
    uint32_t mi = skse_rtti_cast(ctx->c, p_self(ctx), TESV_RTTI_TESForm, TESV_RTTI_MagicItem);
    uint32_t entries = mi ? G32(mi + 0x34u) : 0u;
    uint32_t cnt = (mi && valid_ptr(entries) && G32(mi + 0x3Cu) <= 256u) ? G32(mi + 0x3Cu) : 0u;
    uint32_t elem_t = (kind == 0) ? SKSE_VM_FLOAT : SKSE_VM_INT;
    uint32_t arr_t = (kind == 0) ? SKSE_VM_FLOAT_ARR : SKSE_VM_INT_ARR;
    uint32_t out = skse_vm_create_array(ctx->c, elem_t, cnt);
    if (!out) return;
    if (cnt > 0) {
        uint32_t tmp = gmalloc(8u);
        if (tmp) {
            for (uint32_t i = 0; i < cnt; i++) {
                uint32_t eff = G32(entries + i * 4u);
                uint32_t val = valid_ptr(eff) ? G32(eff + (kind == 0 ? 0x00u : (kind == 1 ? 0x04u : 0x08u))) : 0u;
                P32(tmp, elem_t); P32(tmp + 4u, val);
                skse_vm_value_assign(ctx->c, out + 0x14u + i * 8u, tmp);
                skse_vm_value_destroy(ctx->c, tmp);
            }
            gfree(tmp);
        }
    }
    r_arr(ctx, arr_t, out);
}
static void fn_Magic_GetEffectMags(PapyrusCtx *ctx)  { magic_array_int_or_flt(ctx, 0); }
static void fn_Magic_GetEffectAreas(PapyrusCtx *ctx) { magic_array_int_or_flt(ctx, 1); }
static void fn_Magic_GetEffectDurs(PapyrusCtx *ctx)  { magic_array_int_or_flt(ctx, 2); }
static void fn_Magic_GetMagicEffects(PapyrusCtx *ctx) {
    uint32_t ti = skse_get_form_type_info(ctx->c, ctx->reg, 0x12u);
    if (!ti) ti = skse_get_form_type_info(ctx->c, ctx->reg, 0u);
    if (!ti) return;
    uint32_t mi = skse_rtti_cast(ctx->c, p_self(ctx), TESV_RTTI_TESForm, TESV_RTTI_MagicItem);
    uint32_t entries = mi ? G32(mi + 0x34u) : 0u;
    uint32_t cnt = (mi && valid_ptr(entries) && G32(mi + 0x3Cu) <= 256u) ? G32(mi + 0x3Cu) : 0u;
    uint32_t out = skse_vm_create_array(ctx->c, ti, cnt);
    if (!out) return;
    if (cnt > 0) {
        uint32_t tmp = gmalloc(8u);
        if (tmp) {
            for (uint32_t i = 0; i < cnt; i++) {
                uint32_t eff = G32(entries + i * 4u);
                uint32_t mg = valid_ptr(eff) ? G32(eff + 0x0Cu) : 0u;
                P32(tmp, 0); P32(tmp + 4u, 0);
                if (valid_ptr(mg)) skse_pack_form_typed(ctx->c, ctx->reg, tmp, mg, 0x12u);
                skse_vm_value_assign(ctx->c, out + 0x14u + i * 8u, tmp);
                skse_vm_value_destroy(ctx->c, tmp);
            }
            gfree(tmp);
        }
    }
    r_arr(ctx, ti | 1u, out);
}

// ---- MagicEffect (EffectSetting) ----

static void fn_MGEF_GetBaseCost(PapyrusCtx *ctx)    { r_flt(ctx, read_f32_off(p_self(ctx), 0x3Cu)); }
static void fn_MGEF_SetBaseCost(PapyrusCtx *ctx)    { write_f32_off(p_self(ctx), 0x3Cu, p_flt(ctx, 0, 0.0f)); }
static void fn_MGEF_GetCastingType(PapyrusCtx *ctx) { uint32_t m = p_self(ctx); r_int(ctx, valid_ptr(m) ? (int32_t)G32(m + 0x88u) : 0); }
static void fn_MGEF_GetDeliveryType(PapyrusCtx *ctx){ uint32_t m = p_self(ctx); r_int(ctx, valid_ptr(m) ? (int32_t)G32(m + 0x8Cu) : 0); }
static void fn_MGEF_GetSkillLevel(PapyrusCtx *ctx)  { uint32_t m = p_self(ctx); r_int(ctx, valid_ptr(m) ? (int32_t)G32(m + 0x60u) : 0); }
// EffectSetting's associated skill is the actor value at properties+0x0C, i.e.
// form+0x44 with the properties block at +0x38. This used to resolve only the six
// magic schools, which disagreed with MagicEffect.SetAssociatedSkill for every other
// actor value; both now go through the engine's own ActorValueList names.
static void fn_MGEF_GetAssocSkill(PapyrusCtx *ctx) {
    uint32_t m = p_self(ctx);
    int32_t av = valid_ptr(m) ? (int32_t)G32(m + 0x44u) : -1;
    r_str(ctx, skse_av_name(av));
}

// ---- ObjectReference ----

static void fn_ObjRef_GetDisplayName(PapyrusCtx *ctx) {
    uint32_t ref = p_self(ctx);
    if (valid_ptr(ref)) {
        uint32_t s_va = skse_call_thiscall(ctx->c, TESV_OBJREF_GETDISPLAYNAME, ref, 0, NULL);
        if (valid_ptr(s_va)) { r_str(ctx, GSTR(s_va)); return; }
        uint32_t base = G32(ref + 0x24u);
        if (valid_ptr(base)) { r_str(ctx, skse_form_get_name(base)); return; }
    }
    r_str(ctx, "");
}
static uint32_t objref_container(PapyrusCtx *ctx, uint32_t *out_cnt, uint32_t *out_arr) {
    if (out_cnt) *out_cnt = 0;
    if (out_arr) *out_arr = 0;
    uint32_t ref = p_self(ctx);
    uint32_t base = valid_ptr(ref) ? G32(ref + 0x24u) : 0u;
    uint32_t cntr = valid_ptr(base) ? skse_rtti_cast(ctx->c, base, TESV_RTTI_TESForm, TESV_RTTI_TESContainer) : 0u;
    if (!cntr) return 0;
    uint32_t entries = G32(cntr + 0x04u);
    uint32_t num = G32(cntr + 0x08u);
    if (!valid_ptr(entries) || num > 4096u) return 0;
    if (out_arr) *out_arr = entries;
    if (out_cnt) *out_cnt = num;
    return cntr;
}
static void fn_ObjRef_GetNumItems(PapyrusCtx *ctx) {
    uint32_t cnt = 0;
    objref_container(ctx, &cnt, NULL);
    r_int(ctx, (int32_t)cnt);
}
static void fn_ObjRef_GetNthForm(PapyrusCtx *ctx) {
    int32_t idx = p_int(ctx, 0, -1);
    uint32_t cnt = 0, entries = 0;
    objref_container(ctx, &cnt, &entries);
    if (entries && idx >= 0 && (uint32_t)idx < cnt) {
        uint32_t e = G32(entries + (uint32_t)idx * 4u);
        r_form(ctx, valid_ptr(e) ? G32(e + 0x04u) : 0u);
        return;
    }
    r_form(ctx, 0);
}
static void fn_ObjRef_GetContainerForms(PapyrusCtx *ctx) {
    uint32_t ti = skse_get_form_type_info(ctx->c, ctx->reg, 0u);
    if (!ti) return;
    uint32_t cnt = 0, entries = 0;
    objref_container(ctx, &cnt, &entries);
    uint32_t out = skse_vm_create_array(ctx->c, ti, cnt);
    if (!out) return;
    if (cnt > 0 && entries) {
        uint32_t tmp = gmalloc(8u);
        if (tmp) {
            for (uint32_t i = 0; i < cnt; i++) {
                uint32_t e = G32(entries + i * 4u);
                uint32_t f = valid_ptr(e) ? G32(e + 0x04u) : 0u;
                P32(tmp, 0); P32(tmp + 4u, 0);
                if (valid_ptr(f)) skse_pack_form(ctx->c, ctx->reg, tmp, f);
                skse_vm_value_assign(ctx->c, out + 0x14u + i * 8u, tmp);
                skse_vm_value_destroy(ctx->c, tmp);
            }
            gfree(tmp);
        }
    }
    r_arr(ctx, ti | 1u, out);
}
static void fn_ObjRef_GetTotalWeight(PapyrusCtx *ctx) {
    uint32_t cnt = 0, entries = 0;
    objref_container(ctx, &cnt, &entries);
    float total = 0.0f;
    for (uint32_t i = 0; entries && i < cnt; i++) {
        uint32_t e = G32(entries + i * 4u);
        if (!valid_ptr(e)) continue;
        int32_t count = (int32_t)G32(e + 0x00u);
        uint32_t f = G32(e + 0x04u);
        uint32_t wf = valid_ptr(f) ? skse_rtti_cast(ctx->c, f, TESV_RTTI_TESForm, TESV_RTTI_TESWeightForm) : 0u;
        if (wf && count > 0) total += (float)count * read_f32_off(wf, 0x04u);
    }
    r_flt(ctx, total);
}
static void fn_ObjRef_IsHarvested(PapyrusCtx *ctx) {
    uint32_t ref = p_self(ctx);
    r_bool(ctx, valid_ptr(ref) ? ((G32(ref + 0x08u) & 0x2000u) != 0) : 0);
}
static void fn_ObjRef_SetHarvested(PapyrusCtx *ctx) {
    uint32_t ref = p_self(ctx);
    int h = p_bool(ctx, 0, 0);
    if (valid_ptr(ref)) {
        uint32_t f = G32(ref + 0x08u);
        P32(ref + 0x08u, h ? (f | 0x2000u) : (f & ~0x2000u));
    }
}
static uint32_t forms_ref_from_handle(PapyrusCtx *ctx, uint32_t handle) {
    if (!handle || handle == G32(0x01310630u)) return 0u;
    uint32_t tmp = gmalloc(8u);
    if (!tmp) return 0u;
    P32(tmp, handle);
    P32(tmp + 4u, 0u);
    uint32_t args[2] = { tmp, tmp + 4u };
    skse_call_cdecl(ctx->c, TESV_LOOKUP_REF_BY_HANDLE, 2, args);
    uint32_t ref = G32(tmp + 4u);
    gfree(tmp);
    if (!valid_ptr(ref)) return 0u;
    uint32_t rc = __atomic_sub_fetch((uint32_t *)(void *)(MEM + ref + 0x18u), 1u, __ATOMIC_ACQ_REL);
    if ((rc & 0x3FFu) == 0u) {
        skse_call_vtable(ctx->c, ref + 0x14u, 4u, 0, NULL);
        return 0u;
    }
    return (MEM[ref + 0x12u] >= 0x3Du && MEM[ref + 0x12u] <= 0x46u) ? ref : 0u;
}

static void fn_ObjRef_GetEnableParent(PapyrusCtx *ctx) {
    uint32_t ref = p_self(ctx);
    if (!valid_ptr(ref)) { r_form(ctx, 0); return; }
    uint32_t ex_t = 0x36u; // ExtraEnableStateParent
    uint32_t ex = skse_call_thiscall(ctx->c, 0x0040A8A0u, ref + 0x48u, 1, &ex_t);
    uint32_t handle = valid_ptr(ex) ? G32(ex + 0x0Cu) : 0u;
    r_form(ctx, forms_ref_from_handle(ctx, handle));
}

// ---- ActorBase & Actor ----

static void fn_ActorBase_GetWeight(PapyrusCtx *ctx) { r_flt(ctx, read_f32_off(p_self(ctx), 0x12Cu)); }
static void fn_ActorBase_SetWeight(PapyrusCtx *ctx) { write_f32_off(p_self(ctx), 0x12Cu, p_flt(ctx, 0, 50.0f)); }
static void fn_ActorBase_GetHeight(PapyrusCtx *ctx) { r_flt(ctx, read_f32_off(p_self(ctx), 0x128u)); }
static void fn_ActorBase_SetHeight(PapyrusCtx *ctx) { write_f32_off(p_self(ctx), 0x128u, p_flt(ctx, 0, 1.0f)); }
// TESNPC form pointers, from TESNPC::Load (0x565180) and TESNPC::InitItem (0x5689A0):
//   skin           +0x9C   store at 0x565901
//   combat style   +0x118  InitItem resolves it with __RTDynamicCast to TESCombatStyle
//                          and stores the result at 0x568BB2
//   default outfit +0x13C  the DOFT handler stores it at 0x565F29
//   sleep outfit   +0x140  store at 0x565F67  (+0x138 is the far skin, an Armor)
// This code used +0x100, +0x104 and +0x138/+0x13C, so GetSkin and GetCombatStyle read
// unrelated words and GetOutfit returned the far skin for the default outfit and the
// default outfit for the sleeping one. Each read is type-checked, so a stale or
// unresolved value comes back as None rather than as a wrongly typed object.
#define TESV_NPC_SKIN          0x9Cu
#define TESV_NPC_COMBAT_STYLE  0x118u
#define TESV_NPC_OUTFIT        0x13Cu
#define TESV_NPC_SLEEP_OUTFIT  0x140u

static void npc_ret_typed_form(PapyrusCtx *ctx, uint32_t off, uint8_t form_type) {
    uint32_t npc = p_self(ctx);
    uint32_t f = valid_ptr(npc) ? G32(npc + off) : 0u;
    r_form(ctx, (valid_ptr(f) && MEM[f + 0x12u] == form_type) ? f : 0u);
}
static void fn_ActorBase_GetCombatStyle(PapyrusCtx *ctx) {
    npc_ret_typed_form(ctx, TESV_NPC_COMBAT_STYLE, 0x50u);   /* kCombatStyle */
}
static void fn_ActorBase_GetOutfit(PapyrusCtx *ctx) {
    int sleep = p_bool(ctx, 0, 0);
    npc_ret_typed_form(ctx, sleep ? TESV_NPC_SLEEP_OUTFIT : TESV_NPC_OUTFIT, 0x7Cu); /* kOutfit */
}
static void fn_ActorBase_GetSkin(PapyrusCtx *ctx) {
    npc_ret_typed_form(ctx, TESV_NPC_SKIN, 0x1Au);           /* kArmor */
}

static void fn_Actor_GetSpellCount(PapyrusCtx *ctx) {
    uint32_t actor = p_self(ctx);
    uint32_t base = valid_ptr(actor) ? G32(actor + 0x24u) : 0u;
    uint32_t sl = valid_ptr(base) ? skse_rtti_cast(ctx->c, base, TESV_RTTI_TESForm, TESV_RTTI_TESSpellList) : 0u;
    uint32_t data = sl ? G32(sl + 4u) : 0u;
    r_int(ctx, valid_ptr(data) ? (int32_t)G32(data + 12u) : 0);
}
static void fn_Actor_GetNthSpell(PapyrusCtx *ctx) {
    int32_t idx = p_int(ctx, 0, -1);
    uint32_t actor = p_self(ctx);
    uint32_t base = valid_ptr(actor) ? G32(actor + 0x24u) : 0u;
    uint32_t sl = valid_ptr(base) ? skse_rtti_cast(ctx->c, base, TESV_RTTI_TESForm, TESV_RTTI_TESSpellList) : 0u;
    uint32_t data = sl ? G32(sl + 4u) : 0u;
    uint32_t arr = valid_ptr(data) ? G32(data + 0u) : 0u;
    uint32_t cnt = valid_ptr(data) ? G32(data + 12u) : 0u;
    r_form(ctx, (valid_ptr(arr) && idx >= 0 && (uint32_t)idx < cnt) ? G32(arr + (uint32_t)idx * 4u) : 0u);
}
static void fn_Actor_IsSwimming(PapyrusCtx *ctx) {
    uint32_t actor = p_self(ctx);
    // Condition::IsSwimming (0x0050AAF0 -> 0x006F0F90): bit 0x0400 of ActorState::flags1 at +0x68.
    r_bool(ctx, valid_ptr(actor) ? ((G32(actor + 0x68u) & 0x0400u) != 0) : 0);
}
static void fn_Actor_GetWornForm(PapyrusCtx *ctx) {
    uint32_t slot_mask = (uint32_t)p_int(ctx, 0, 0);
    r_form(ctx, skse_actor_get_worn_form(ctx->c, p_self(ctx), slot_mask));
}
static void fn_Actor_QueueNiNodeUpdate(PapyrusCtx *ctx) {
    skse_events_dispatch_ninode_update(ctx->c, p_self(ctx));
}
static void fn_Actor_RegenerateHead(PapyrusCtx *ctx) {
    uint32_t actor = p_self(ctx);
    if (!valid_ptr(actor)) return;
    uint32_t fg = skse_call_vtable(ctx->c, actor, 0x184u, 0, NULL);
    if (valid_ptr(fg)) skse_call_cdecl(ctx->c, 0x005AA210u, 1, &fg);
}
static void fn_Actor_ResetExpressionOverrides(PapyrusCtx *ctx) {
    uint32_t actor = p_self(ctx);
    if (!valid_ptr(actor)) return;
    uint32_t anim = skse_call_vtable(ctx->c, actor, 0x18Cu, 0, NULL);
    if (valid_ptr(anim)) {
        MEM[anim + 0x1A6u] = 0u;
        uint32_t args[2] = { 0xFFFFFFFFu, 0u };
        skse_call_thiscall(ctx->c, 0x0059DB90u, anim, 2, args);
    }
}

// ---- Quest ----

static void fn_Quest_GetNumAliases(PapyrusCtx *ctx) {
    uint32_t q = p_self(ctx);
    uint32_t cnt = valid_ptr(q) ? G32(q + 0x38u) : 0u;
    r_int(ctx, cnt <= 1024u ? (int32_t)cnt : 0);
}
// A BGSBaseAlias is not a TESForm, so skse_pack_form is the wrong packer for it: it
// asks the registry for the *Form* VMTypeInfo and builds the handle through the form
// handle policy. The engine has a parallel alias packer at 0x00917010, which is what
// the vanilla Quest.GetAlias implementation uses; skse_pack_alias wraps it. A null or
// bogus alias leaves the VMValue as None, which Papyrus handles.
static void pack_alias(PapyrusCtx *ctx, uint32_t alias_ptr) {
    uint32_t tmp = gmalloc(8u);
    if (!tmp) return;
    P32(tmp, 0);
    P32(tmp + 4u, 0);
    if (valid_ptr(alias_ptr) && ctx->reg) {
        skse_pack_alias(ctx->c, ctx->reg, tmp, alias_ptr);
    }
    skse_vm_value_assign(ctx->c, ctx->res_val, tmp);
    skse_vm_value_destroy(ctx->c, tmp);
    gfree(tmp);
}
static void fn_Quest_GetNthAlias(PapyrusCtx *ctx) {
    int32_t idx = p_int(ctx, 0, -1);
    uint32_t q = p_self(ctx);
    uint32_t entries = valid_ptr(q) ? G32(q + 0x30u) : 0u;
    uint32_t cnt = valid_ptr(q) ? G32(q + 0x38u) : 0u;
    uint32_t al = (valid_ptr(entries) && cnt <= 1024u && idx >= 0 && (uint32_t)idx < cnt) ? G32(entries + (uint32_t)idx * 4u) : 0u;
    pack_alias(ctx, al);
}
static void fn_Quest_GetAliasById(PapyrusCtx *ctx) {
    int32_t aid = p_int(ctx, 0, -1);
    uint32_t q = p_self(ctx);
    uint32_t u = (uint32_t)aid;
    uint32_t al = (valid_ptr(q) && aid >= 0) ? skse_call_thiscall(ctx->c, TESV_QUEST_GETALIAS, q, 1, &u) : 0u;
    pack_alias(ctx, al);
}
static void fn_Quest_GetAliasByName(PapyrusCtx *ctx) {
    const char *name = p_str(ctx, 0);
    uint32_t q = p_self(ctx);
    uint32_t entries = valid_ptr(q) ? G32(q + 0x30u) : 0u;
    uint32_t cnt = valid_ptr(q) ? G32(q + 0x38u) : 0u;
    if (valid_ptr(entries) && cnt <= 1024u && name[0]) {
        for (uint32_t i = 0; i < cnt; i++) {
            uint32_t al = G32(entries + i * 4u);
            uint32_t nm_va = valid_ptr(al) ? G32(al + 0x04u) : 0u;
            if (valid_ptr(nm_va) && strcasecmp(GSTR(nm_va), name) == 0) {
                pack_alias(ctx, al);
                return;
            }
        }
    }
    pack_alias(ctx, 0);
}
static void fn_Quest_GetPriority(PapyrusCtx *ctx) {
    uint32_t q = p_self(ctx);
    r_int(ctx, valid_ptr(q) ? (int32_t)MEM[q + 0x82u] : 0); // TESQuest::Load DNAM (0x56DD92)
}
// ---- Cell ----

static void fn_Cell_GetNumRefs(PapyrusCtx *ctx) {
    int32_t ft = p_int(ctx, 0, 0);
    uint32_t cell = p_self(ctx);
    uint32_t entries = valid_ptr(cell) ? G32(cell + 0x4Cu) : 0u;
    uint32_t total = valid_ptr(cell) ? G32(cell + 0x54u) : 0u;
    if (!valid_ptr(entries) || total > 65536u) { r_int(ctx, 0); return; }
    if (ft == 0) { r_int(ctx, (int32_t)total); return; }
    int32_t matched = 0;
    for (uint32_t i = 0; i < total; i++) {
        uint32_t ref = G32(entries + i * 4u);
        if (!valid_ptr(ref)) continue;
        uint32_t base = G32(ref + 0x24u);
        if (valid_ptr(base) && MEM[base + 0x12u] == (uint8_t)ft) matched++;
    }
    r_int(ctx, matched);
}
static void fn_Cell_GetNthRef(PapyrusCtx *ctx) {
    int32_t idx = p_int(ctx, 0, -1);
    int32_t ft = p_int(ctx, 1, 0);
    uint32_t cell = p_self(ctx);
    uint32_t entries = valid_ptr(cell) ? G32(cell + 0x4Cu) : 0u;
    uint32_t total = valid_ptr(cell) ? G32(cell + 0x54u) : 0u;
    if (!valid_ptr(entries) || total > 65536u || idx < 0) { r_form(ctx, 0); return; }
    if (ft == 0) {
        r_form(ctx, ((uint32_t)idx < total) ? G32(entries + (uint32_t)idx * 4u) : 0u);
        return;
    }
    int32_t matched = 0;
    for (uint32_t i = 0; i < total; i++) {
        uint32_t ref = G32(entries + i * 4u);
        if (!valid_ptr(ref)) continue;
        uint32_t base = G32(ref + 0x24u);
        if (valid_ptr(base) && MEM[base + 0x12u] == (uint8_t)ft) {
            if (matched == idx) { r_form(ctx, ref); return; }
            matched++;
        }
    }
    r_form(ctx, 0);
}
static void fn_Cell_GetWaterLevel(PapyrusCtx *ctx) { r_flt(ctx, read_f32_off(p_self(ctx), 0x80u)); }

// ---- LeveledList shared (LeveledItem / LeveledActor / LeveledSpell) ----

static void fn_Leveled_GetChanceNone(PapyrusCtx *ctx) {
    uint32_t ll = skse_rtti_cast(ctx->c, p_self(ctx), TESV_RTTI_TESForm, TESV_RTTI_TESLeveledList);
    r_int(ctx, ll ? (int32_t)MEM[ll + 0x08u] : 0);
}
static void fn_Leveled_SetChanceNone(PapyrusCtx *ctx) {
    uint32_t ll = skse_rtti_cast(ctx->c, p_self(ctx), TESV_RTTI_TESForm, TESV_RTTI_TESLeveledList);
    int32_t c = p_int(ctx, 0, 0);
    if (ll && c >= 0 && c <= 100) MEM[ll + 0x08u] = (uint8_t)c;
}
static void fn_Leveled_GetNumForms(PapyrusCtx *ctx) {
    uint32_t ll = skse_rtti_cast(ctx->c, p_self(ctx), TESV_RTTI_TESForm, TESV_RTTI_TESLeveledList);
    r_int(ctx, ll ? (int32_t)MEM[ll + 0x0Au] : 0);
}
static uint32_t leveled_entry(PapyrusCtx *ctx, int32_t idx) {
    uint32_t ll = skse_rtti_cast(ctx->c, p_self(ctx), TESV_RTTI_TESForm, TESV_RTTI_TESLeveledList);
    uint32_t entries = ll ? G32(ll + 0x04u) : 0u;
    uint32_t cnt = ll ? MEM[ll + 0x0Au] : 0u;
    if (!valid_ptr(entries) || idx < 0 || (uint32_t)idx >= cnt) return 0;
    return entries + (uint32_t)idx * 12u;
}
static void fn_Leveled_GetNthForm(PapyrusCtx *ctx)  { uint32_t e = leveled_entry(ctx, p_int(ctx, 0, -1)); r_form(ctx, e ? G32(e + 0x00u) : 0u); }
static void fn_Leveled_GetNthCount(PapyrusCtx *ctx) { uint32_t e = leveled_entry(ctx, p_int(ctx, 0, -1)); r_int(ctx, e ? (int32_t)(G32(e + 0x04u) & 0xFFFFu) : 0); }
static void fn_Leveled_GetNthLevel(PapyrusCtx *ctx) { uint32_t e = leveled_entry(ctx, p_int(ctx, 0, -1)); r_int(ctx, e ? (int32_t)(G32(e + 0x04u) >> 16) : 0); }

// ---- Bulk Registration ----

// Enchantment.pex declares the nine scalar effect accessors but none of the four
// array ones, so with_arrays is 0 for it.
static void register_magic_item_cls(CPU *c, uint32_t reg, const char *cls, int with_arrays) {
    uint32_t a_i[]   = { SKSE_VM_INT };
    uint32_t a_if[]  = { SKSE_VM_INT, SKSE_VM_FLOAT };
    uint32_t a_ii[]  = { SKSE_VM_INT, SKSE_VM_INT };
    reg_pfn(c, reg, cls, "GetNumEffects",             0, SKSE_VM_INT,                       0, NULL, fn_Magic_GetNumEffects);
    reg_pfn(c, reg, cls, "GetNthEffectMagnitude",     0, SKSE_VM_FLOAT,                     1, a_i,  fn_Magic_GetNthEffectMag);
    reg_pfn(c, reg, cls, "SetNthEffectMagnitude",     0, SKSE_VM_NONE,                      2, a_if, fn_Magic_SetNthEffectMag);
    reg_pfn(c, reg, cls, "GetNthEffectArea",          0, SKSE_VM_INT,                       1, a_i,  fn_Magic_GetNthEffectArea);
    reg_pfn(c, reg, cls, "SetNthEffectArea",          0, SKSE_VM_NONE,                      2, a_ii, fn_Magic_SetNthEffectArea);
    reg_pfn(c, reg, cls, "GetNthEffectDuration",      0, SKSE_VM_INT,                       1, a_i,  fn_Magic_GetNthEffectDur);
    reg_pfn(c, reg, cls, "SetNthEffectDuration",      0, SKSE_VM_NONE,                      2, a_ii, fn_Magic_SetNthEffectDur);
    reg_pfn(c, reg, cls, "GetNthEffectMagicEffect",   0, SKSE_TYPE_TYPED_MARKER(0x12),      1, a_i,  fn_Magic_GetNthEffectMGEF);
    reg_pfn(c, reg, cls, "GetCostliestEffectIndex",   0, SKSE_VM_INT,                       0, NULL, fn_Magic_GetCostliestIdx);
    if (!with_arrays) return;
    reg_pfn(c, reg, cls, "GetEffectMagnitudes",       0, SKSE_VM_FLOAT_ARR,                 0, NULL, fn_Magic_GetEffectMags);
    reg_pfn(c, reg, cls, "GetEffectAreas",            0, SKSE_VM_INT_ARR,                   0, NULL, fn_Magic_GetEffectAreas);
    reg_pfn(c, reg, cls, "GetEffectDurations",        0, SKSE_VM_INT_ARR,                   0, NULL, fn_Magic_GetEffectDurs);
    reg_pfn(c, reg, cls, "GetMagicEffects",           0, SKSE_TYPE_TYPED_ARR_MARKER(0x12),  0, NULL, fn_Magic_GetMagicEffects);
}

// LeveledActor.pex has no ChanceNone accessors and LeveledSpell.pex has no
// GetNthCount, so each subclass gets only what its own script declares.
#define SKSE_LVL_CHANCE_NONE 1
#define SKSE_LVL_NTH_COUNT   2

static void register_leveled_cls(CPU *c, uint32_t reg, const char *cls, int have) {
    uint32_t a_i[] = { SKSE_VM_INT };
    if (have & SKSE_LVL_CHANCE_NONE) {
        reg_pfn(c, reg, cls, "GetChanceNone", 0, SKSE_VM_INT,       0, NULL, fn_Leveled_GetChanceNone);
        reg_pfn(c, reg, cls, "SetChanceNone", 0, SKSE_VM_NONE,      1, a_i,  fn_Leveled_SetChanceNone);
    }
    reg_pfn(c, reg, cls, "GetNumForms",   0, SKSE_VM_INT,           0, NULL, fn_Leveled_GetNumForms);
    reg_pfn(c, reg, cls, "GetNthForm",    0, SKSE_TYPE_FORM_MARKER, 1, a_i,  fn_Leveled_GetNthForm);
    if (have & SKSE_LVL_NTH_COUNT) {
        reg_pfn(c, reg, cls, "GetNthCount", 0, SKSE_VM_INT,         1, a_i,  fn_Leveled_GetNthCount);
    }
    reg_pfn(c, reg, cls, "GetNthLevel",   0, SKSE_VM_INT,           1, a_i,  fn_Leveled_GetNthLevel);
}

void skse_register_phase3_papyrus(CPU *c, uint32_t reg) {
    uint32_t a_i[]    = { SKSE_VM_INT };
    uint32_t a_ii[]   = { SKSE_VM_INT, SKSE_VM_INT };
    uint32_t a_f[]    = { SKSE_VM_FLOAT };
    uint32_t a_b[]    = { SKSE_VM_BOOL };
    uint32_t a_s[]    = { SKSE_VM_STRING };
    uint32_t a_ench[] = { SKSE_TYPE_TYPED_MARKER(0x15) };

    // Keyword
    reg_pfn(c, reg, "Keyword", "GetKeyword", 1, SKSE_TYPE_TYPED_MARKER(0x04), 1, a_s,  fn_Keyword_GetKeyword);
    reg_pfn(c, reg, "Keyword", "GetString",  0, SKSE_VM_STRING,               0, NULL, fn_Keyword_GetString);

    // Race
    reg_pfn(c, reg, "Race", "GetRace",             1, SKSE_TYPE_TYPED_MARKER(0x0E), 1, a_s,  fn_Race_GetRace);
    reg_pfn(c, reg, "Race", "GetNumPlayableRaces", 1, SKSE_VM_INT,                  0, NULL, fn_Race_GetNumPlayableRaces);
    reg_pfn(c, reg, "Race", "GetNthPlayableRace",  1, SKSE_TYPE_TYPED_MARKER(0x0E), 1, a_i,  fn_Race_GetNthPlayableRace);
    reg_pfn(c, reg, "Race", "GetSpellCount",       0, SKSE_VM_INT,                  0, NULL, fn_SpellList_GetSpellCount);
    reg_pfn(c, reg, "Race", "GetNthSpell",         0, SKSE_TYPE_TYPED_MARKER(0x16), 1, a_i,  fn_SpellList_GetNthSpell);
    reg_pfn(c, reg, "Race", "GetSkin",             0, SKSE_TYPE_TYPED_MARKER(0x1A), 0, NULL, fn_Race_GetSkin);
    reg_pfn(c, reg, "Race", "GetDefaultVoiceType", 0, SKSE_TYPE_TYPED_MARKER(0x62), 1, a_b,  fn_Race_GetDefaultVoiceType);

    // Armor
    reg_pfn(c, reg, "Armor", "GetArmorRating",    0, SKSE_VM_INT,                  0, NULL,   fn_Armor_GetArmorRating);
    reg_pfn(c, reg, "Armor", "SetArmorRating",    0, SKSE_VM_NONE,                 1, a_i,    fn_Armor_SetArmorRating);
    reg_pfn(c, reg, "Armor", "ModArmorRating",    0, SKSE_VM_NONE,                 1, a_i,    fn_Armor_ModArmorRating);
    reg_pfn(c, reg, "Armor", "GetSlotMask",       0, SKSE_VM_INT,                  0, NULL,   fn_Armor_GetSlotMask);
    reg_pfn(c, reg, "Armor", "SetSlotMask",       0, SKSE_VM_NONE,                 1, a_i,    fn_Armor_SetSlotMask);
    reg_pfn(c, reg, "Armor", "AddSlotToMask",     0, SKSE_VM_INT,                  1, a_i,    fn_Armor_AddSlotToMask);
    reg_pfn(c, reg, "Armor", "RemoveSlotFromMask",0, SKSE_VM_INT,                  1, a_i,    fn_Armor_RemoveSlotFromMask);
    reg_pfn(c, reg, "Armor", "GetWeightClass",    0, SKSE_VM_INT,                  0, NULL,   fn_Armor_GetWeightClass);
    reg_pfn(c, reg, "Armor", "SetWeightClass",    0, SKSE_VM_NONE,                 1, a_i,    fn_Armor_SetWeightClass);
    reg_pfn(c, reg, "Armor", "GetEnchantment",    0, SKSE_TYPE_TYPED_MARKER(0x15), 0, NULL,   fn_Enchantable_GetEnchantment);
    reg_pfn(c, reg, "Armor", "SetEnchantment",    0, SKSE_VM_NONE,                 1, a_ench, fn_Enchantable_SetEnchantment);

    // Weapon
    reg_pfn(c, reg, "Weapon", "GetBaseDamage",  0, SKSE_VM_INT,                  0, NULL,   fn_Weapon_GetBaseDamage);
    reg_pfn(c, reg, "Weapon", "SetBaseDamage",  0, SKSE_VM_NONE,                 1, a_i,    fn_Weapon_SetBaseDamage);
    reg_pfn(c, reg, "Weapon", "GetCritDamage",  0, SKSE_VM_INT,                  0, NULL,   fn_Weapon_GetCritDamage);
    reg_pfn(c, reg, "Weapon", "SetCritDamage",  0, SKSE_VM_NONE,                 1, a_i,    fn_Weapon_SetCritDamage);
    reg_pfn(c, reg, "Weapon", "GetWeaponType",  0, SKSE_VM_INT,                  0, NULL,   fn_Weapon_GetWeaponType);
    reg_pfn(c, reg, "Weapon", "SetWeaponType",  0, SKSE_VM_NONE,                 1, a_i,    fn_Weapon_SetWeaponType);
    reg_pfn(c, reg, "Weapon", "GetSpeed",       0, SKSE_VM_FLOAT,                0, NULL,   fn_Weapon_GetSpeed);
    reg_pfn(c, reg, "Weapon", "SetSpeed",       0, SKSE_VM_NONE,                 1, a_f,    fn_Weapon_SetSpeed);
    reg_pfn(c, reg, "Weapon", "GetReach",       0, SKSE_VM_FLOAT,                0, NULL,   fn_Weapon_GetReach);
    reg_pfn(c, reg, "Weapon", "SetReach",       0, SKSE_VM_NONE,                 1, a_f,    fn_Weapon_SetReach);
    reg_pfn(c, reg, "Weapon", "GetMinRange",    0, SKSE_VM_FLOAT,                0, NULL,   fn_Weapon_GetMinRange);
    reg_pfn(c, reg, "Weapon", "SetMinRange",    0, SKSE_VM_NONE,                 1, a_f,    fn_Weapon_SetMinRange);
    reg_pfn(c, reg, "Weapon", "GetMaxRange",    0, SKSE_VM_FLOAT,                0, NULL,   fn_Weapon_GetMaxRange);
    reg_pfn(c, reg, "Weapon", "SetMaxRange",    0, SKSE_VM_NONE,                 1, a_f,    fn_Weapon_SetMaxRange);
    reg_pfn(c, reg, "Weapon", "GetStagger",     0, SKSE_VM_FLOAT,                0, NULL,   fn_Weapon_GetStagger);
    reg_pfn(c, reg, "Weapon", "SetStagger",     0, SKSE_VM_NONE,                 1, a_f,    fn_Weapon_SetStagger);
    reg_pfn(c, reg, "Weapon", "GetEnchantment", 0, SKSE_TYPE_TYPED_MARKER(0x15), 0, NULL,   fn_Enchantable_GetEnchantment);
    reg_pfn(c, reg, "Weapon", "SetEnchantment", 0, SKSE_VM_NONE,                 1, a_ench, fn_Enchantable_SetEnchantment);

    // MagicItem subclasses
    register_magic_item_cls(c, reg, "Spell",       1);
    register_magic_item_cls(c, reg, "Potion",      1);
    register_magic_item_cls(c, reg, "Enchantment", 0);
    register_magic_item_cls(c, reg, "Ingredient",  1);
    register_magic_item_cls(c, reg, "Scroll",      1);

    // MagicEffect
    reg_pfn(c, reg, "MagicEffect", "GetBaseCost",        0, SKSE_VM_FLOAT,  0, NULL, fn_MGEF_GetBaseCost);
    reg_pfn(c, reg, "MagicEffect", "SetBaseCost",        0, SKSE_VM_NONE,   1, a_f,  fn_MGEF_SetBaseCost);
    reg_pfn(c, reg, "MagicEffect", "GetCastingType",     0, SKSE_VM_INT,    0, NULL, fn_MGEF_GetCastingType);
    reg_pfn(c, reg, "MagicEffect", "GetDeliveryType",    0, SKSE_VM_INT,    0, NULL, fn_MGEF_GetDeliveryType);
    reg_pfn(c, reg, "MagicEffect", "GetSkillLevel",      0, SKSE_VM_INT,    0, NULL, fn_MGEF_GetSkillLevel);
    reg_pfn(c, reg, "MagicEffect", "GetAssociatedSkill", 0, SKSE_VM_STRING, 0, NULL, fn_MGEF_GetAssocSkill);

    // ObjectReference
    reg_pfn(c, reg, "ObjectReference", "GetDisplayName",    0, SKSE_VM_STRING,            0, NULL, fn_ObjRef_GetDisplayName);
    reg_pfn(c, reg, "ObjectReference", "GetNumItems",       0, SKSE_VM_INT,               0, NULL, fn_ObjRef_GetNumItems);
    reg_pfn(c, reg, "ObjectReference", "GetNthForm",        0, SKSE_TYPE_FORM_MARKER,     1, a_i,  fn_ObjRef_GetNthForm);
    reg_pfn(c, reg, "ObjectReference", "GetContainerForms", 0, SKSE_TYPE_FORM_ARR_MARKER, 0, NULL, fn_ObjRef_GetContainerForms);
    reg_pfn(c, reg, "ObjectReference", "GetTotalItemWeight",0, SKSE_VM_FLOAT,             0, NULL, fn_ObjRef_GetTotalWeight);
    reg_pfn(c, reg, "ObjectReference", "IsHarvested",       0, SKSE_VM_BOOL,              0, NULL, fn_ObjRef_IsHarvested);
    reg_pfn(c, reg, "ObjectReference", "SetHarvested",      0, SKSE_VM_NONE,              1, a_b,  fn_ObjRef_SetHarvested);
    reg_pfn(c, reg, "ObjectReference", "GetEnableParent",   0, SKSE_TYPE_TYPED_MARKER(0x3D),0,NULL,fn_ObjRef_GetEnableParent);

    // ActorBase & Actor
    reg_pfn(c, reg, "ActorBase", "GetSpellCount",  0, SKSE_VM_INT,                  0, NULL, fn_SpellList_GetSpellCount);
    reg_pfn(c, reg, "ActorBase", "GetNthSpell",    0, SKSE_TYPE_TYPED_MARKER(0x16), 1, a_i,  fn_SpellList_GetNthSpell);
    reg_pfn(c, reg, "ActorBase", "GetWeight",      0, SKSE_VM_FLOAT,                0, NULL, fn_ActorBase_GetWeight);
    reg_pfn(c, reg, "ActorBase", "SetWeight",      0, SKSE_VM_NONE,                 1, a_f,  fn_ActorBase_SetWeight);
    reg_pfn(c, reg, "ActorBase", "GetHeight",      0, SKSE_VM_FLOAT,                0, NULL, fn_ActorBase_GetHeight);
    reg_pfn(c, reg, "ActorBase", "SetHeight",      0, SKSE_VM_NONE,                 1, a_f,  fn_ActorBase_SetHeight);
    reg_pfn(c, reg, "ActorBase", "GetCombatStyle", 0, SKSE_TYPE_TYPED_MARKER(0x50), 0, NULL, fn_ActorBase_GetCombatStyle);
    reg_pfn(c, reg, "ActorBase", "GetOutfit",      0, SKSE_TYPE_TYPED_MARKER(0x7C), 1, a_b,  fn_ActorBase_GetOutfit);
    reg_pfn(c, reg, "ActorBase", "GetSkin",        0, SKSE_TYPE_TYPED_MARKER(0x1A), 0, NULL, fn_ActorBase_GetSkin);

    reg_pfn(c, reg, "Actor", "GetSpellCount",            0, SKSE_VM_INT,                  0, NULL, fn_Actor_GetSpellCount);
    reg_pfn(c, reg, "Actor", "GetNthSpell",              0, SKSE_TYPE_TYPED_MARKER(0x16), 1, a_i,  fn_Actor_GetNthSpell);
    reg_pfn(c, reg, "Actor", "GetWornForm",              0, SKSE_TYPE_FORM_MARKER,        1, a_i,  fn_Actor_GetWornForm);
    reg_pfn(c, reg, "Actor", "IsSwimming",               0, SKSE_VM_BOOL,                 0, NULL, fn_Actor_IsSwimming);
    reg_pfn(c, reg, "Actor", "QueueNiNodeUpdate",        0, SKSE_VM_NONE,                 0, NULL, fn_Actor_QueueNiNodeUpdate);
    reg_pfn(c, reg, "Actor", "RegenerateHead",           0, SKSE_VM_NONE,                 0, NULL, fn_Actor_RegenerateHead);
    reg_pfn(c, reg, "Actor", "ResetExpressionOverrides", 0, SKSE_VM_NONE,                 0, NULL, fn_Actor_ResetExpressionOverrides);

    // Quest
    reg_pfn(c, reg, "Quest", "GetNumAliases",  0, SKSE_VM_INT,                  0, NULL, fn_Quest_GetNumAliases);
    reg_pfn(c, reg, "Quest", "GetNthAlias",    0, SKSE_TYPE_CLASS_MARKER(SKSE_CLS_ALIAS), 1, a_i,  fn_Quest_GetNthAlias);
    reg_pfn(c, reg, "Quest", "GetAliasById",   0, SKSE_TYPE_CLASS_MARKER(SKSE_CLS_ALIAS), 1, a_i,  fn_Quest_GetAliasById);
    reg_pfn(c, reg, "Quest", "GetAliasByName", 0, SKSE_TYPE_CLASS_MARKER(SKSE_CLS_ALIAS), 1, a_s,  fn_Quest_GetAliasByName);
    reg_pfn(c, reg, "Quest", "GetPriority",    0, SKSE_VM_INT,                  0, NULL, fn_Quest_GetPriority);

    // Cell
    reg_pfn(c, reg, "Cell", "GetNumRefs",    0, SKSE_VM_INT,                  1, a_i,  fn_Cell_GetNumRefs);
    reg_pfn(c, reg, "Cell", "GetNthRef",     0, SKSE_TYPE_TYPED_MARKER(0x3D), 2, a_ii, fn_Cell_GetNthRef);
    reg_pfn(c, reg, "Cell", "GetWaterLevel", 0, SKSE_VM_FLOAT,                0, NULL, fn_Cell_GetWaterLevel);

    // LeveledList subclasses
    register_leveled_cls(c, reg, "LeveledItem",  SKSE_LVL_CHANCE_NONE | SKSE_LVL_NTH_COUNT);
    register_leveled_cls(c, reg, "LeveledActor", SKSE_LVL_NTH_COUNT);
    register_leveled_cls(c, reg, "LeveledSpell", SKSE_LVL_CHANCE_NONE);
}
