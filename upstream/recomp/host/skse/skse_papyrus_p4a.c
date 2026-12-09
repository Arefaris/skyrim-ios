// SKSE 1.7.3 Papyrus natives, phase 4A: items, equipment & appearance forms.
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
#include "skse_events.h"
#include "skse_guest.h"
#include <math.h>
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

#define valid_ptr skse_valid_ptr

// ---- Verified TESV.exe 1.9.32.0.8 addresses (sha256 d97eb0cc...) NOT yet in skse_guest.h ----
// To be migrated into skse_guest.h; each carries the disassembly evidence it was pinned from.
//
// Function:
//   0x00A51210  BSFixedString::operator=(const char*), __thiscall, ecx = BSFixedString*, RET 4.
//               The loader's TESIcon / BGSMessageIcon path setters 0x447B80 / 0x44B780 are
//               "add ecx, 4|8; push str; call 0xA51210"; it interns the new string and releases
//               the old reference (0xA51C20).
//   0x00406EF0  MagicItem::CalculateMagickaCost(Actor *caster), __thiscall, RET 4, float in ST0.
//   vtbl +0x24  TESForm::CreateDuplicateForm(bool, void*), __thiscall (0x00451980, RET 8).
//   BGSColorForm (0x85): +0x1C CNAM RGBA bytes [r,g,b,a] (0x4F8EE8).
//   TESWeather (0x36): +0x558 DATA block (19B): +0x55C sunGlare, +0x55D sunDamage (Skyrim.esm WTHR).
// RTTI TypeDescriptors (the TESObjectWEAP / TESObjectARMO class-hierarchy descriptors list them):
//   0x0123B114  TESModelTextureSwap  (WEAP +0x28; swap array +0x14, count +0x18)
//   0x0123B0A0  TESBoundObject       (cast target of BGSConstructibleObject InitItem helper 0x455A70)
// Vtable (data):
//   0x0108E46C  BGSStandardSoundDef  (ctor 0x501700 stores it; the SNDR loader 0x500930 keeps the
//               object at BGSSoundDescriptorForm+0x18)
#define P4A_TESV_BSFIXEDSTRING_ASSIGN    0x00A51210u
#define P4A_TESV_MAGICITEM_CALC_COST     0x00406EF0u
#define P4A_VTBL_CREATE_DUPLICATE        0x24u
#define P4A_RTTI_TESMODELTEXTURESWAP     0x0123B114u
#define P4A_RTTI_TESBOUNDOBJECT          0x0123B0A0u
#define P4A_VTBL_BGSSTANDARDSOUNDDEF     0x0108E46Cu

// FormType ids (FormType.psc, docs/SKSE-PAPYRUS.md); each also confirmed against the form-type
// byte its class constructor stores at +0x12 in TESV.exe.
#define P4A_FT_KEYWORD           0x04u  // kKeyword
#define P4A_FT_TEXTURESET        0x07u  // kTextureSet
#define P4A_FT_GLOBAL            0x09u  // kGlobal
#define P4A_FT_HEADPART          0x0Cu  // kHeadPart
#define P4A_FT_RACE              0x0Eu  // kRace
#define P4A_FT_SOUND             0x0Fu  // kSound
#define P4A_FT_ENCHANTMENT       0x15u  // kEnchantment
#define P4A_FT_SPELL             0x16u  // kSpell
#define P4A_FT_SCROLL            0x17u  // kScrollItem
#define P4A_FT_ARMOR             0x1Au  // kArmor
#define P4A_FT_BOOK              0x1Bu  // kBook
#define P4A_FT_INGREDIENT        0x1Eu  // kIngredient
#define P4A_FT_APPARATUS         0x21u  // kApparatus
#define P4A_FT_STATIC            0x22u  // kStatic
#define P4A_FT_TREE              0x26u  // kTree
#define P4A_FT_FLORA             0x27u  // kFlora
#define P4A_FT_WEAPON            0x29u  // kWeapon
#define P4A_FT_AMMO              0x2Au  // kAmmo
#define P4A_FT_LEVELED_CHAR      0x2Cu  // kLeveledCharacter
#define P4A_FT_POTION            0x2Eu  // kPotion
#define P4A_FT_CONSTRUCTIBLE     0x31u  // kConstructibleObject
#define P4A_FT_PROJECTILE        0x32u  // kProjectile
#define P4A_FT_SOULGEM           0x34u  // kSoulGem
#define P4A_FT_LEVELED_ITEM      0x35u  // kLeveledItem
#define P4A_FT_WEATHER           0x36u  // kWeather
#define P4A_FT_LEVELED_SPELL     0x52u  // kLeveledSpell
#define P4A_FT_LIST              0x5Bu  // kList
#define P4A_FT_PERK              0x5Cu  // kPerk
#define P4A_FT_ARMA              0x66u  // kARMA
#define P4A_FT_WORDOFPOWER       0x76u  // kWordOfPower
#define P4A_FT_SHOUT             0x77u  // kShout
#define P4A_FT_EQUIPSLOT         0x78u  // kEquipSlot
#define P4A_FT_OUTFIT            0x7Cu  // kOutfit
#define P4A_FT_ART               0x7Du  // kArt
#define P4A_FT_SOUNDDESC         0x80u  // kSoundDescriptor
#define P4A_FT_COLOR             0x85u  // kColorForm

static void bsfs_assign(PapyrusCtx *ctx, uint32_t fs_va, const char *s);

// ---- Shared helpers ----
//
// Every offset below was read from TESV.exe (constructor, loader at vtable +0x18, InitItem at
// vtable +0x4C, RTTI class hierarchy) and cross-checked against Skyrim.esm; the layout notes sit
// next to the group of functions that use them. A function whose layout could not be pinned that
// way stays a neutral TODO(phase4) stub.

// The script `self` form, or 0 unless it really is of the class's FormType.
static uint32_t self_of_type(PapyrusCtx *ctx, uint32_t form_type) {
    uint32_t f = p_self(ctx);
    return (valid_ptr(f) && MEM[f + 0x12u] == (uint8_t)form_type) ? f : 0u;
}

// ---- TESModel path (Art, Weapon) ----

static uint32_t model_of(PapyrusCtx *ctx, uint32_t form_type) {
    uint32_t f = self_of_type(ctx, form_type);
    return f ? skse_rtti_cast(ctx->c, f, TESV_RTTI_TESForm, TESV_RTTI_TESModel) : 0u;
}
static void model_get_path(PapyrusCtx *ctx, uint32_t form_type) {
    uint32_t m = model_of(ctx, form_type);
    uint32_t p = m ? G32(m + 4u) : 0u;
    r_str(ctx, valid_ptr(p) ? GSTR(p) : "");
}
static void model_set_path(PapyrusCtx *ctx, uint32_t form_type) {
    uint32_t m = model_of(ctx, form_type);
    if (m) bsfs_assign(ctx, m + 4u, p_str(ctx, 0));
}

// ---- TESContainer requirement list (ConstructibleObject) ----

// TESContainer::Entry for requirement idx, or 0. *out_cnt receives the entry count (0 when the
// array is unreachable). The container is a member of the recipe at +0x14, not a base class.
static uint32_t cobj_entry(PapyrusCtx *ctx, int32_t idx, uint32_t *out_cnt) {
    if (out_cnt) *out_cnt = 0;
    uint32_t cobj = self_of_type(ctx, P4A_FT_CONSTRUCTIBLE);
    uint32_t entries = cobj ? G32(cobj + 0x18u) : 0u;
    uint32_t num = cobj ? G32(cobj + 0x1Cu) : 0u;
    if (!valid_ptr(entries) || num > 256u) return 0;
    if (out_cnt) *out_cnt = num;
    if (idx < 0 || (uint32_t)idx >= num) return 0;
    uint32_t e = G32(entries + (uint32_t)idx * 4u);
    return valid_ptr(e) ? e : 0u;
}

// ---- TESLeveledList entries (LeveledItem / LeveledActor / LeveledSpell) ----

static uint32_t leveled_entry_p4a(PapyrusCtx *ctx, uint32_t form_type, int32_t idx) {
    uint32_t f = self_of_type(ctx, form_type);
    uint32_t ll = f ? skse_rtti_cast(ctx->c, f, TESV_RTTI_TESForm, TESV_RTTI_TESLeveledList) : 0u;
    uint32_t entries = ll ? G32(ll + 0x04u) : 0u;
    uint32_t cnt = ll ? MEM[ll + 0x0Au] : 0u;
    if (!valid_ptr(entries) || idx < 0 || (uint32_t)idx >= cnt) return 0;
    return entries + (uint32_t)idx * 12u;
}
// Writes one u16 half of the entry's {count, level} word: off 4 = count, off 6 = level.
static void leveled_set_u16(PapyrusCtx *ctx, uint32_t form_type, uint32_t off) {
    int32_t idx = p_int(ctx, 0, -1);
    int32_t v = p_int(ctx, 1, -1);
    uint32_t e = leveled_entry_p4a(ctx, form_type, idx);
    if (!e || v < 0 || v > 65535) return;
    MEM[e + off]      = (uint8_t)(v & 0xFF);
    MEM[e + off + 1u] = (uint8_t)((v >> 8) & 0xFF);
}

// ---- ColorComponent: pure ARGB / HSV arithmetic, no guest memory ----
//
// argb is 0xAARRGGBB. Hue is in degrees [0, 360); saturation and value are [0, 1].
// Setters clamp, preserve the untouched channels (alpha included) and return the new argb.

static uint32_t cc_byte_i(int32_t v) { return v < 0 ? 0u : (v > 255 ? 255u : (uint32_t)v); }
static uint32_t cc_byte_f(float v) {  // [0, 1] -> [0, 255], NaN -> 0
    if (!(v > 0.0f)) return 0u;
    if (v >= 1.0f) return 255u;
    return (uint32_t)(v * 255.0f + 0.5f);
}
static float cc_unit(float v) { return !(v > 0.0f) ? 0.0f : (v > 1.0f ? 1.0f : v); }

static void cc_to_hsv(uint32_t argb, float *h, float *s, float *v) {
    float r = (float)((argb >> 16) & 0xFFu) / 255.0f;
    float g = (float)((argb >> 8) & 0xFFu) / 255.0f;
    float b = (float)(argb & 0xFFu) / 255.0f;
    float mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
    float mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    float d = mx - mn;
    float hue = 0.0f;
    if (d > 0.0f) {
        if (mx == r)      hue = 60.0f * fmodf((g - b) / d, 6.0f);
        else if (mx == g) hue = 60.0f * (((b - r) / d) + 2.0f);
        else              hue = 60.0f * (((r - g) / d) + 4.0f);
        if (hue < 0.0f) hue += 360.0f;
    }
    *h = hue;
    *s = mx > 0.0f ? d / mx : 0.0f;
    *v = mx;
}
// Keeps the alpha byte of `argb`, replaces RGB with the colour for (h, s, v).
static uint32_t cc_from_hsv(uint32_t argb, float h, float s, float v) {
    s = cc_unit(s);
    v = cc_unit(v);
    h = fmodf(h, 360.0f);
    if (!(h >= 0.0f)) h = (h < 0.0f) ? h + 360.0f : 0.0f;
    if (!(h < 360.0f)) h = 0.0f;
    float c = v * s;
    float hp = h / 60.0f;
    float x = c * (1.0f - fabsf(fmodf(hp, 2.0f) - 1.0f));
    float r = 0.0f, g = 0.0f, b = 0.0f;
    switch ((int)hp) {
    case 0:  r = c;    g = x;    b = 0.0f; break;
    case 1:  r = x;    g = c;    b = 0.0f; break;
    case 2:  r = 0.0f; g = c;    b = x;    break;
    case 3:  r = 0.0f; g = x;    b = c;    break;
    case 4:  r = x;    g = 0.0f; b = c;    break;
    default: r = c;    g = 0.0f; b = x;    break;
    }
    float m = v - c;
    return (argb & 0xFF000000u) | (cc_byte_f(r + m) << 16) | (cc_byte_f(g + m) << 8) | cc_byte_f(b + m);
}


// ---- Layouts read from TESV.exe 1.9.32.0.8 (sha256 d97eb0cc...), see docs/SKSE-PAPYRUS.md ----
//
// Method: component base offsets come from the MSVC RTTI class-hierarchy descriptor of each
// form class; field offsets come from the form's constructor, its record loader (vtable +0x18)
// and InitItem (vtable +0x4C); data values were cross-checked against Skyrim.esm.
//
// TESObjectWEAP (form type 0x29), offsets from the form base:
//   +0x28 TESModelTextureSwap (path BSFixedString at +4)      -> model path   0x2C
//   +0x44 TESIcon             (path BSFixedString at +4)      -> icon path    0x48
//   +0x4C TESEnchantableForm  {+4 EnchantmentItem*, +8 u16, +0xA u16 amount (EAMT, loader 0x4A9D2A)}
//   +0x78 BGSEquipType        {+4 BGSEquipSlot*, InitItem 0x44A9B0 keeps it only if form type 0x78}
//   +0x84 BGSMessageIcon      {+4 TESIcon{+4 path}}           -> msg icon path 0x8C
//   +0xC0 DNAM block: +0xE4 skill AV (-1 or 6..23), +0xE8 resist AV (-1 or 39..45),
//         +0xF1 weapon type (loader 0x4A8600 copies DNAM disk fields into this block)
//   +0xF4 crit multiplier (float)  +0xF8 SpellItem* crit effect (InitItem 0x4AA3C0 casts to SpellItem)
//   +0xFC crit damage (u16)        +0xFE crit flags (bit 0 = effect on death)   [CRDT loader 0x4A9CDA]
//   +0x124 TESObjectSTAT* (WNAM)   +0x128 TESObjectWEAP* template (CNAM)
// TESObjectARMA (form type 0x66): +0x14 TESRaceForm, +0x1C BGSBipedObjectForm {+4 slot mask, +8 armor type}
//   (BOD2 loader 0x4A1070 writes ARMA+0x20) - ARMA has NO TESBipedModelForm.
// Actor value names (registration function 0x5AD830, call 0x5AD710(this, id, name, ...)):
//   skills 6..23, resists 39..45.

#define WEAP_ENCH_AMOUNT   0x56u
#define WEAP_EQUIP_SLOT    0x7Cu
#define WEAP_SKILL_AV      0xE4u
#define WEAP_RESIST_AV     0xE8u
#define WEAP_CRIT_MULT     0xF4u
#define WEAP_CRIT_EFFECT   0xF8u
#define WEAP_CRIT_FLAGS    0xFEu
#define WEAP_STATIC_MODEL  0x124u
#define WEAP_TEMPLATE      0x128u
#define WEAP_ICON_PATH     0x48u
#define WEAP_MSGICON_PATH  0x8Cu
#define ARMA_SLOT_MASK     0x20u


// A form pointer field: returns it only when it points at a form of the expected type.
static uint32_t form_field(uint32_t base, uint32_t off, uint32_t form_type) {
    uint32_t f = base ? G32(base + off) : 0u;
    return (valid_ptr(f) && MEM[f + 0x12u] == (uint8_t)form_type) ? f : 0u;
}
// Stores arg `idx` into a form pointer field when it is None or of the expected type.
static void form_field_set(PapyrusCtx *ctx, uint32_t base, uint32_t off, uint32_t form_type, int idx) {
    uint32_t f = p_form(ctx, idx);
    if (!base) return;
    if (f == 0u || (valid_ptr(f) && MEM[f + 0x12u] == (uint8_t)form_type)) P32(base + off, f);
}
static void str_field_get(PapyrusCtx *ctx, uint32_t base, uint32_t off) {
    uint32_t s = base ? G32(base + off) : 0u;
    r_str(ctx, valid_ptr(s) ? GSTR(s) : "");
}
static void str_field_set(PapyrusCtx *ctx, uint32_t base, uint32_t off, int idx) {
    if (base) bsfs_assign(ctx, base + off, p_str(ctx, idx));
}
static float f32_field(uint32_t base, uint32_t off) {
    float f = 0.0f;
    uint32_t bits = base ? G32(base + off) : 0u;
    memcpy(&f, &bits, 4);
    return f;
}

// TESObjectARMO (form type 0x1A), offsets from the form base:
//   +0x60 TESBipedModelForm {+4/+0x20 TESModelTextureSwap male/female (path at +4 of each),
//                            +0x3C/+0x44 TESIcon male/female, +0x4C/+0x58 BGSMessageIcon male/female}
//         -> model path 0x68 / 0x84, icon path 0xA0 / 0xA8, message icon path 0xB4 / 0xC0
//         (MOD2/MOD4/ICON/ICO2/MICO/MIC2 handlers of the ARMO loader 0x4A22B0)
//   +0xE0 BGSBipedObjectForm {+4 slot mask, +8 armor type}  (NOT TESBipedModelForm)
//   +0x110 armor rating*100   +0x114 tArray<TESObjectARMA*> {ptr, capacity, count at +0x11C}
// TESObjectARMA (form type 0x66): models[firstPerson][female] are TESModelTextureSwap at
//   0x34, 0x50 (third person male/female) and 0x6C, 0x88 (first person male/female) (MOD2..MOD5);
//   +0xB4 tArray<TESRace*> additional races {ptr, capacity, count at +0xBC}, elements form type 0x0E
//   (InitItem 0x4A1440).
// TESModelTextureSwap: +4 path BSFixedString, +0x14 swap array ptr, +0x18 count; entry (0xC bytes)
//   {+0 BGSTextureSet*, +4 s32 3D index, +8 BSFixedString name} (InitItem 0x454F00 casts +0 to
//   BGSTextureSet).

#define ARMO_MODEL_PATH    0x68u
#define ARMO_ICON_PATH     0xA0u
#define ARMO_MSGICON_PATH  0xB4u
#define ARMO_ADDON_ARR     0x114u
#define ARMO_ADDON_CNT     0x11Cu
#define ARMA_MODELS        0x34u
#define ARMA_RACE_ARR      0xB4u
#define ARMA_RACE_CNT      0xBCu
#define TS_PATH            0x04u
#define TS_SWAP_ARR        0x14u
#define TS_SWAP_CNT        0x18u


static void bsfs_assign(PapyrusCtx *ctx, uint32_t fs_va, const char *s) {
    uint32_t cstr = skse_guest_cstr(s ? s : "");
    if (cstr) skse_call_thiscall(ctx->c, P4A_TESV_BSFIXEDSTRING_ASSIGN, fs_va, 1, &cstr);
}

// ---- tArray<T*> of forms: {ptr +0, capacity +4, count +8} ----
static uint32_t tarray_count(uint32_t base, uint32_t arr_off, uint32_t cnt_off) {
    uint32_t arr = base ? G32(base + arr_off) : 0u;
    uint32_t cnt = base ? G32(base + cnt_off) : 0u;
    return (valid_ptr(arr) && cnt <= 256u) ? cnt : 0u;
}
static uint32_t tarray_form(uint32_t base, uint32_t arr_off, uint32_t cnt_off, int32_t n, uint32_t form_type) {
    if (n < 0 || (uint32_t)n >= tarray_count(base, arr_off, cnt_off)) return 0;
    uint32_t f = G32(G32(base + arr_off) + (uint32_t)n * 4u);
    return (valid_ptr(f) && MEM[f + 0x12u] == (uint8_t)form_type) ? f : 0u;
}

// ---- TESModelTextureSwap texture sets ----
static uint32_t ts_count(uint32_t ts) {
    uint32_t arr = ts ? G32(ts + TS_SWAP_ARR) : 0u;
    uint32_t cnt = ts ? G32(ts + TS_SWAP_CNT) : 0u;
    return (valid_ptr(arr) && cnt <= 256u) ? cnt : 0u;
}
static uint32_t ts_entry(uint32_t ts, int32_t n) {
    if (n < 0 || (uint32_t)n >= ts_count(ts)) return 0;
    return G32(ts + TS_SWAP_ARR) + (uint32_t)n * 12u;
}
static uint32_t arma_model(PapyrusCtx *ctx, int first, int female) {
    uint32_t a = self_of_type(ctx, P4A_FT_ARMA);
    return a ? a + ARMA_MODELS + (first ? 0x38u : 0u) + (female ? 0x1Cu : 0u) : 0u;
}

// BGSHeadPart (form type 0x0C), offsets from the form base (loader 0x54D120, InitItem 0x54D550,
// SetEditorID virtual 0x54CFD0):
//   +0x38 u8 flags (DATA: 1 playable, 2 male, 4 female, 8 extra part, 0x10 solid tint)
//   +0x3C u32 type (PNAM)    +0x40 tArray<BGSHeadPart*> extra parts {ptr, cap, count at +0x48} (HNAM)
//   +0x4C BGSTextureSet* (TNAM)   +0x8C BGSColorForm* (CNAM)   +0x90 BGSListForm* valid races (RNAM)
//   +0x94 BSFixedString part name = editor ID (SetEditorID assigns it via 0xA51210)
// TESDataHandler (constructor 0x43DE50): 135 tArray<T*> {ptr, cap, count} at +0x08 + formType*12.

#define HDPT_FLAGS         0x38u
#define HDPT_TYPE          0x3Cu
#define HDPT_EXTRA_ARR     0x40u
#define HDPT_EXTRA_CNT     0x48u
#define HDPT_VALID_RACES   0x90u
#define HDPT_NAME          0x94u


static uint32_t headpart_self(PapyrusCtx *ctx) { return self_of_type(ctx, P4A_FT_HEADPART); }
// Index of `part` among the extra parts of `hp`, or -1.
static int32_t headpart_extra_index(uint32_t hp, uint32_t part) {
    uint32_t cnt = tarray_count(hp, HDPT_EXTRA_ARR, HDPT_EXTRA_CNT);
    if (!hp || !valid_ptr(part)) return -1;
    for (uint32_t i = 0; i < cnt; i++) {
        if (G32(G32(hp + HDPT_EXTRA_ARR) + i * 4u) == part) return (int32_t)i;
    }
    return -1;
}

// ---- TESModelTextureSwap of a form (Form.*WorldModel*TextureSet*) ----
static uint32_t form_texswap(PapyrusCtx *ctx) {
    uint32_t f = p_self(ctx);
    return valid_ptr(f) ? skse_rtti_cast(ctx->c, f, TESV_RTTI_TESForm, P4A_RTTI_TESMODELTEXTURESWAP) : 0u;
}

// SpellItem (form type 0x16) / ScrollItem (0x17, derives from SpellItem), offsets from the form base
// (ctor 0x409E20, InitItem 0x409EC0, vtable accessors 0x409320..0x409C20):
//   +0x50 BGSEquipType {+4 BGSEquipSlot*} -> equip slot at 0x54
//   +0x6C SPIT block, same order as the record: cost, flags, type, charge time (f32), cast type,
//         delivery, cast duration (f32), range (f32), BGSPerk* half-cost perk at +0x8C
// AlchemyItem (form type 0x2E): ENIT block at +0xA4 {value, flags +0xA8, addiction +0xAC,
//   addiction chance +0xB0, BGSSoundDescriptorForm* use sound +0xB4} (vtable 0x401960 returns +0xA4);
//   flags: 1 manual calc, 2 food, 0x20000 poison (checked against every ALCH in Skyrim.esm).
// BGSEquipSlot (form type 0x78): +0x14 tArray<BGSEquipSlot*> parents {ptr, cap, count at +0x1C}.
// TESLeveledList (ctor 0x4527A0, InitItem 0x453BF0): +4 entries, +8 chance none, +9 flags,
//   +0xA length, +0x10 TESGlobal* chance global (InitItem casts it to TESGlobal; +0xC is not a form).
//   TESLevItem has the list at +0x20, so LeveledItem chance global = form + 0x30.

#define SPEL_EQUIP_SLOT    0x54u
#define SPEL_PERK          0x8Cu
#define ALCH_FLAGS         0xA8u
#define ALCH_USE_SOUND     0xB4u
#define EQUP_PARENT_ARR    0x14u
#define EQUP_PARENT_CNT    0x1Cu
#define LVLI_CHANCE_GLOBAL 0x30u


// BGSConstructibleObject (form type 0x31; ctor 0x491000, loader 0x4912A0, InitItem 0x491630):
//   +0x14 TESContainer MEMBER (vtable 0x107C680; entries ptr +0x18, count +0x1C; it is a member,
//         not a base class, so an RTTI cast to TESContainer does not find it)
//   +0x20 condition list   +0x24 TESBoundObject* created item (CNAM, InitItem 0x455A70)
//   +0x28 BGSKeyword* workbench keyword (BNAM)   +0x2C u16 created item count (NAM1)
// TESContainer entry (0xC bytes): {+0 count s32, +4 TESForm*, +8 extra data} (add-item 0x44F4A0).

#define COBJ_CONTAINER_ARR 0x18u
#define COBJ_CONTAINER_CNT 0x1Cu
#define COBJ_CREATED_ITEM  0x24u
#define COBJ_WORKBENCH_KW  0x28u
#define COBJ_QUANTITY      0x2Cu


// TESAmmo (form type 0x2A; ctor 0x495CB0, InitItem 0x495BE0, vtable IsPlayable 0x495BA0 reads +0x90):
//   DATA block at +0x8C: BGSProjectile* (+0x8C, cast in InitItem), u32 flags (+0x90: 1 ignores weapon
//   resist, 2 non-playable, 4 non-bolt), float damage (+0x94). Arrows carry flag 4 in Dawnguard.esm and
//   bolts do not, so IsBolt is "flag 4 clear".
// TESObjectBOOK (form type 0x1B; ctor 0x4A3190, InitItem 0x4A38C0): +0x94 u8 flags (1 teaches skill,
//   2 cannot be taken, 4 teaches spell, 8 read), +0x98 u32 skill actor value (6..24) or SpellItem*
//   when flag 4 (InitItem 0x4A38F0 clears the skill to -1 when out of range).
// TESSoulGem (form type 0x34; loader override 0x4ABA40): +0x8C u8 current soul size (SOUL),
//   +0x8D u8 gem capacity (SLCP).
// BGSApparatus (form type 0x21): TESQualityForm at +0x88 {+4 u32 quality} (QUAL loader writes +0x8C).
// BGSOutfit (form type 0x7C; ctor 0x493860, InitItem 0x493780): +0x14 tArray<TESForm*> {ptr, cap,
//   count at +0x1C}; InitItem keeps only forms of type 0x1A (armor) or 0x35 (leveled item).

#define AMMO_PROJECTILE    0x8Cu
#define AMMO_FLAGS         0x90u
#define AMMO_DAMAGE        0x94u
#define BOOK_FLAGS         0x94u
#define BOOK_TEACHES       0x98u
#define SLGM_SOUL_SIZE     0x8Cu
#define SLGM_GEM_SIZE      0x8Du
#define APPA_QUALITY       0x8Cu
#define OTFT_PARTS_ARR     0x14u
#define OTFT_PARTS_CNT     0x1Cu


// EnchantmentItem (form type 0x15; ctor 0x405580, InitItem 0x405830): ENIT block +0x50..0x74 in
//   record order; +0x6C EnchantmentItem* base enchantment (cast in 0x405440), +0x70 BGSListForm*
//   worn restrictions (cast in 0x4054A0).
// IngredientItem (form type 0x1E): +0xA8 u16 known-effects bitmask, bit i = effect i (0x4058A0 sets
//   1<<i, 0x405900 scans bits 0..3).
// TESShout (form type 0x77; ctor 0x5490A0, InitItem 0x548D50): three variations at +0x38 + 12*i
//   {+0 TESWordOfPower* (type 0x76), +4 SpellItem*, +8 float recovery time}.
// TESSound (form type 0x0F; ctor 0x549440): +0x20 BGSSoundDescriptorForm* (SDSC).
// BGSTextureSet (form type 0x07; ctor 0x501FD0, loader 0x502160): eight TESTexture components at
//   +0x28 + 8*i (TX00..TX07), each {vtable, BSFixedString path at +4}.

#define ENCH_BASE          0x6Cu
#define ENCH_RESTRICTIONS  0x70u
#define INGR_KNOWN_MASK    0xA8u
#define SHOU_VARIATIONS    0x38u
#define SOUN_DESCRIPTOR    0x20u
#define TXST_PATHS         0x2Cu


static uint32_t shout_slot(PapyrusCtx *ctx, int32_t n, uint32_t field_off) {
    uint32_t sh = self_of_type(ctx, P4A_FT_SHOUT);
    return (sh && n >= 0 && n < 3) ? sh + SHOU_VARIATIONS + (uint32_t)n * 12u + field_off : 0u;
}

// TESProduceForm component {+0 vtable, +4 BGSSoundDescriptorForm* harvest sound (SNAM; resolver
//   0x653BC0 keeps only type 0x80), +8 TESBoundObject* ingredient (PFIG; cast in 0x455A70), +0xC PFPC}.
//   TESFlora (form type 0x27): component at +0x6C. TESObjectTREE (form type 0x26): component at +0x3C.
// TESWeather (form type 0x36; ctor 0x4EEF70, loader 0x4EF080): +0x558 DATA block (19 bytes: wind
//   speed u8 at +0, wind direction u8 at +0x11, wind direction range u8 at +0x12; the old 17-byte
//   record clears bytes +0x569/+0x56A), +0x56C FNAM = 8 floats {dayNear, dayFar, nightNear, nightFar,
//   dayPower, nightPower, dayMax, nightMax}. The engine scales both wind bytes by 1/255 and
//   by 360 / 180 degrees (interpolation at 0x590C35, constants 0x108E930, 0x11B1FD0, 0x11B1F9C).

#define FLORA_PRODUCE      0x6Cu
#define TREE_PRODUCE       0x3Cu
#define WTHR_SUN_GLARE     0x55Cu
#define WTHR_SUN_DAMAGE    0x55Du
#define WTHR_WIND_DIR      0x569u
#define WTHR_WIND_RANGE    0x56Au
#define WTHR_FOG           0x56Cu
#define CLFM_COLOR         0x1Cu


static void produce_get_sound(PapyrusCtx *ctx, uint32_t form, uint32_t comp) {
    r_form(ctx, form ? form_field(form, comp + 4u, P4A_FT_SOUNDDESC) : 0u);
}
static void produce_set_sound(PapyrusCtx *ctx, uint32_t form, uint32_t comp) {
    if (form) form_field_set(ctx, form, comp + 4u, P4A_FT_SOUNDDESC, 0);
}
static void produce_get_ingredient(PapyrusCtx *ctx, uint32_t form, uint32_t comp) {
    uint32_t f = form ? G32(form + comp + 8u) : 0u;
    r_form(ctx, valid_ptr(f) ? f : 0u);
}
static void produce_set_ingredient(PapyrusCtx *ctx, uint32_t form, uint32_t comp) {
    uint32_t f = p_form(ctx, 0);
    if (!form) return;
    if (f == 0u || (valid_ptr(f) && skse_rtti_cast(ctx->c, f, TESV_RTTI_TESForm, P4A_RTTI_TESBOUNDOBJECT))) {
        P32(form + comp + 8u, f);
    }
}

// TESForm flags (+0x08): bit 6 (0x40) = player knows. Evidence: TESForm vtable slot +0x5C (the
//   vanilla Form.PlayerKnows native 0x8FCCF0 jumps through it) is 0x401A30 "(flags >> 6) & 1" in
//   every form class checked (20 of 20), and the engine itself sets it with "or [form+8], 0x40"
//   (0x6A7F95).
// SpellItem/ScrollItem charge time = float at +0x78 (SPIT block +0x6C, record order; the engine's
//   GetChargeTime virtual 0x409AB0 returns this field).
// BGSSoundDescriptorForm (form type 0x80; ctor 0x500650, loader 0x500930): +0x18 BGSStandardSoundDef*
//   (vtable 0x108E46C, created by the CNAM factory 0x5007B0). BGSStandardSoundDef's BNAM block
//   (loader handler 0x5014F0 reads 6 bytes into +0x1C; accessors at vtable 0x108E450 return +4..+8
//   of the embedded component at +0x18): +0x1C s8 frequency shift, +0x1D frequency variance,
//   +0x1E u8 priority, +0x1F u8 decibel variance, +0x20 u16 static attenuation in 1/100 dB
//   (Skyrim.esm: shift -30..50, variance 0..54, dB variance 0..16, attenuation 0..10000).

#define SPEL_CHARGE_TIME   0x78u
#define SNDR_STANDARD_DEF  0x18u
#define SNDR_DEF_FREQ_SHIFT 0x1Cu
#define SNDR_DEF_FREQ_VAR   0x1Du
#define SNDR_DEF_DB_VAR     0x1Fu
#define SNDR_DEF_DB_ATTEN   0x20u

static uint32_t sound_def(PapyrusCtx *ctx) {
    uint32_t sd = self_of_type(ctx, P4A_FT_SOUNDDESC);
    uint32_t def = sd ? G32(sd + SNDR_STANDARD_DEF) : 0u;
    return (valid_ptr(def) && G32(def) == P4A_VTBL_BGSSTANDARDSOUNDDEF) ? def : 0u;
}

// ---- Ammo (3) ----

// Float GetDamage()
static void fn_Ammo_GetDamage(PapyrusCtx *ctx) { r_flt(ctx, f32_field(self_of_type(ctx, P4A_FT_AMMO), AMMO_DAMAGE)); }
// Projectile GetProjectile()
static void fn_Ammo_GetProjectile(PapyrusCtx *ctx) {
    r_form(ctx, form_field(self_of_type(ctx, P4A_FT_AMMO), AMMO_PROJECTILE, P4A_FT_PROJECTILE));
}
// Bool IsBolt()
static void fn_Ammo_IsBolt(PapyrusCtx *ctx) {
    uint32_t a = self_of_type(ctx, P4A_FT_AMMO);
    r_bool(ctx, a ? (G32(a + AMMO_FLAGS) & 0x4u) == 0 : 0);
}

// ---- Apparatus (2) ----

// Int GetQuality()
static void fn_Apparatus_GetQuality(PapyrusCtx *ctx) {
    uint32_t a = self_of_type(ctx, P4A_FT_APPARATUS);
    r_int(ctx, a ? (int32_t)G32(a + APPA_QUALITY) : 0);
}
// None SetQuality(Int quality)
static void fn_Apparatus_SetQuality(PapyrusCtx *ctx) {
    uint32_t a = self_of_type(ctx, P4A_FT_APPARATUS);
    int32_t q = p_int(ctx, 0, -1);
    if (a && q >= 0 && q <= 255) P32(a + APPA_QUALITY, (uint32_t)q);
}

// ---- Armor (9) ----

// String GetIconPath(Bool bFemalePath)
static void fn_Armor_GetIconPath(PapyrusCtx *ctx) {
    str_field_get(ctx, self_of_type(ctx, P4A_FT_ARMOR), ARMO_ICON_PATH + (p_bool(ctx, 0, 0) ? 8u : 0u));
}
// global Int GetMaskForSlot(Int slot)
static void fn_Armor_GetMaskForSlot(PapyrusCtx *ctx) {
    // Biped slots are numbered 30..61 and map to bits 0..31 of the slot mask.
    int32_t slot = p_int(ctx, 0, 0);
    r_int(ctx, (slot >= 30 && slot <= 61) ? (int32_t)(1u << (uint32_t)(slot - 30)) : 0);
}
// String GetMessageIconPath(Bool bFemalePath)
static void fn_Armor_GetMessageIconPath(PapyrusCtx *ctx) {
    str_field_get(ctx, self_of_type(ctx, P4A_FT_ARMOR), ARMO_MSGICON_PATH + (p_bool(ctx, 0, 0) ? 0xCu : 0u));
}
// String GetModelPath(Bool bFemalePath)
static void fn_Armor_GetModelPath(PapyrusCtx *ctx) {
    str_field_get(ctx, self_of_type(ctx, P4A_FT_ARMOR), ARMO_MODEL_PATH + (p_bool(ctx, 0, 0) ? 0x1Cu : 0u));
}
// ArmorAddon GetNthArmorAddon(Int n)
static void fn_Armor_GetNthArmorAddon(PapyrusCtx *ctx) {
    r_form(ctx, tarray_form(self_of_type(ctx, P4A_FT_ARMOR), ARMO_ADDON_ARR, ARMO_ADDON_CNT, p_int(ctx, 0, -1), P4A_FT_ARMA));
}
// Int GetNumArmorAddons()
static void fn_Armor_GetNumArmorAddons(PapyrusCtx *ctx) {
    r_int(ctx, (int32_t)tarray_count(self_of_type(ctx, P4A_FT_ARMOR), ARMO_ADDON_ARR, ARMO_ADDON_CNT));
}
// None SetIconPath(String path, Bool bFemalePath)
static void fn_Armor_SetIconPath(PapyrusCtx *ctx) {
    str_field_set(ctx, self_of_type(ctx, P4A_FT_ARMOR), ARMO_ICON_PATH + (p_bool(ctx, 1, 0) ? 8u : 0u), 0);
}
// None SetMessageIconPath(String path, Bool bFemalePath)
static void fn_Armor_SetMessageIconPath(PapyrusCtx *ctx) {
    str_field_set(ctx, self_of_type(ctx, P4A_FT_ARMOR), ARMO_MSGICON_PATH + (p_bool(ctx, 1, 0) ? 0xCu : 0u), 0);
}
// None SetModelPath(String path, Bool bFemalePath)
static void fn_Armor_SetModelPath(PapyrusCtx *ctx) {
    str_field_set(ctx, self_of_type(ctx, P4A_FT_ARMOR), ARMO_MODEL_PATH + (p_bool(ctx, 1, 0) ? 0x1Cu : 0u), 0);
}

// ---- ArmorAddon (11) ----

// Int AddSlotToMask(Int slotMask)
static void fn_ArmorAddon_AddSlotToMask(PapyrusCtx *ctx) {
    uint32_t a = self_of_type(ctx, P4A_FT_ARMA);
    uint32_t m = (uint32_t)p_int(ctx, 0, 0);
    uint32_t cur = a ? G32(a + ARMA_SLOT_MASK) : 0u;
    if (a) { cur |= m; P32(a + ARMA_SLOT_MASK, cur); }
    r_int(ctx, (int32_t)cur);
}
// TextureSet GetModelNthTextureSet(Int n, Bool first, Bool female)
static void fn_ArmorAddon_GetModelNthTextureSet(PapyrusCtx *ctx) {
    int32_t n = p_int(ctx, 0, -1);
    uint32_t e = ts_entry(arma_model(ctx, p_bool(ctx, 1, 0), p_bool(ctx, 2, 0)), n);
    r_form(ctx, form_field(e, 0u, P4A_FT_TEXTURESET));
}
// Int GetModelNumTextureSets(Bool first, Bool female)
static void fn_ArmorAddon_GetModelNumTextureSets(PapyrusCtx *ctx) {
    r_int(ctx, (int32_t)ts_count(arma_model(ctx, p_bool(ctx, 0, 0), p_bool(ctx, 1, 0))));
}
// String GetModelPath(Bool firstPerson, Bool female)
static void fn_ArmorAddon_GetModelPath(PapyrusCtx *ctx) {
    uint32_t m = arma_model(ctx, p_bool(ctx, 0, 0), p_bool(ctx, 1, 0));
    str_field_get(ctx, m, TS_PATH);
}
// Race GetNthAdditionalRace(Int n)
static void fn_ArmorAddon_GetNthAdditionalRace(PapyrusCtx *ctx) {
    r_form(ctx, tarray_form(self_of_type(ctx, P4A_FT_ARMA), ARMA_RACE_ARR, ARMA_RACE_CNT, p_int(ctx, 0, -1), P4A_FT_RACE));
}
// Int GetNumAdditionalRaces()
static void fn_ArmorAddon_GetNumAdditionalRaces(PapyrusCtx *ctx) {
    r_int(ctx, (int32_t)tarray_count(self_of_type(ctx, P4A_FT_ARMA), ARMA_RACE_ARR, ARMA_RACE_CNT));
}
// Int GetSlotMask()
static void fn_ArmorAddon_GetSlotMask(PapyrusCtx *ctx) {
    uint32_t a = self_of_type(ctx, P4A_FT_ARMA);
    r_int(ctx, a ? (int32_t)G32(a + ARMA_SLOT_MASK) : 0);
}
// Int RemoveSlotFromMask(Int slotMask)
static void fn_ArmorAddon_RemoveSlotFromMask(PapyrusCtx *ctx) {
    uint32_t a = self_of_type(ctx, P4A_FT_ARMA);
    uint32_t m = (uint32_t)p_int(ctx, 0, 0);
    uint32_t cur = a ? G32(a + ARMA_SLOT_MASK) : 0u;
    if (a) { cur &= ~m; P32(a + ARMA_SLOT_MASK, cur); }
    r_int(ctx, (int32_t)cur);
}
// None SetModelNthTextureSet(TextureSet texture, Int n, Bool first, Bool female)
static void fn_ArmorAddon_SetModelNthTextureSet(PapyrusCtx *ctx) {
    int32_t n = p_int(ctx, 1, -1);
    uint32_t e = ts_entry(arma_model(ctx, p_bool(ctx, 2, 0), p_bool(ctx, 3, 0)), n);
    form_field_set(ctx, e, 0u, P4A_FT_TEXTURESET, 0);
}
// None SetModelPath(String path, Bool firstPerson, Bool female)
static void fn_ArmorAddon_SetModelPath(PapyrusCtx *ctx) {
    uint32_t m = arma_model(ctx, p_bool(ctx, 1, 0), p_bool(ctx, 2, 0));
    str_field_set(ctx, m, TS_PATH, 0);
}
// None SetSlotMask(Int slotMask)
static void fn_ArmorAddon_SetSlotMask(PapyrusCtx *ctx) {
    uint32_t a = self_of_type(ctx, P4A_FT_ARMA);
    if (a) P32(a + ARMA_SLOT_MASK, (uint32_t)p_int(ctx, 0, 0));
}

// ---- Art (2) ----

// String GetModelPath()
static void fn_Art_GetModelPath(PapyrusCtx *ctx) { model_get_path(ctx, P4A_FT_ART); }
// None SetModelPath(String path)
static void fn_Art_SetModelPath(PapyrusCtx *ctx) { model_set_path(ctx, P4A_FT_ART); }

// ---- Book (4) ----

// Int GetSkill()
static void fn_Book_GetSkill(PapyrusCtx *ctx) {
    uint32_t bk = self_of_type(ctx, P4A_FT_BOOK);
    int32_t av = (bk && (MEM[bk + BOOK_FLAGS] & 0x1u)) ? (int32_t)G32(bk + BOOK_TEACHES) : -1;
    r_int(ctx, (av >= 6 && av <= 23) ? av : -1);
}
// Spell GetSpell()
static void fn_Book_GetSpell(PapyrusCtx *ctx) {
    uint32_t bk = self_of_type(ctx, P4A_FT_BOOK);
    r_form(ctx, (bk && (MEM[bk + BOOK_FLAGS] & 0x4u)) ? form_field(bk, BOOK_TEACHES, P4A_FT_SPELL) : 0u);
}
// Bool IsRead()
static void fn_Book_IsRead(PapyrusCtx *ctx) {
    uint32_t bk = self_of_type(ctx, P4A_FT_BOOK);
    r_bool(ctx, bk ? (MEM[bk + BOOK_FLAGS] & 0x8u) != 0 : 0);
}
// Bool IsTakeable()
static void fn_Book_IsTakeable(PapyrusCtx *ctx) {
    uint32_t bk = self_of_type(ctx, P4A_FT_BOOK);
    r_bool(ctx, bk ? (MEM[bk + BOOK_FLAGS] & 0x2u) == 0 : 0);
}

// ---- ColorComponent (14) ----

// global Int GetAlpha(Int argb)
static void fn_ColorComponent_GetAlpha(PapyrusCtx *ctx) { r_int(ctx, (int32_t)(((uint32_t)p_int(ctx, 0, 0) >> 24) & 0xFFu)); }
// global Int GetBlue(Int argb)
static void fn_ColorComponent_GetBlue(PapyrusCtx *ctx) { r_int(ctx, (int32_t)((uint32_t)p_int(ctx, 0, 0) & 0xFFu)); }
// global Int GetGreen(Int argb)
static void fn_ColorComponent_GetGreen(PapyrusCtx *ctx) { r_int(ctx, (int32_t)(((uint32_t)p_int(ctx, 0, 0) >> 8) & 0xFFu)); }
// global Float GetHue(Int argb)
static void fn_ColorComponent_GetHue(PapyrusCtx *ctx) {
    float h, s, v;
    cc_to_hsv((uint32_t)p_int(ctx, 0, 0), &h, &s, &v);
    r_flt(ctx, h);
}
// global Int GetRed(Int argb)
static void fn_ColorComponent_GetRed(PapyrusCtx *ctx) { r_int(ctx, (int32_t)(((uint32_t)p_int(ctx, 0, 0) >> 16) & 0xFFu)); }
// global Float GetSaturation(Int argb)
static void fn_ColorComponent_GetSaturation(PapyrusCtx *ctx) {
    float h, s, v;
    cc_to_hsv((uint32_t)p_int(ctx, 0, 0), &h, &s, &v);
    r_flt(ctx, s);
}
// global Float GetValue(Int argb)
static void fn_ColorComponent_GetValue(PapyrusCtx *ctx) {
    float h, s, v;
    cc_to_hsv((uint32_t)p_int(ctx, 0, 0), &h, &s, &v);
    r_flt(ctx, v);
}
// global Int SetAlpha(Int argb, Int a)
static void fn_ColorComponent_SetAlpha(PapyrusCtx *ctx) {
    uint32_t argb = (uint32_t)p_int(ctx, 0, 0);
    r_int(ctx, (int32_t)((argb & 0x00FFFFFFu) | (cc_byte_i(p_int(ctx, 1, 0)) << 24)));
}
// global Int SetBlue(Int argb, Int b)
static void fn_ColorComponent_SetBlue(PapyrusCtx *ctx) {
    uint32_t argb = (uint32_t)p_int(ctx, 0, 0);
    r_int(ctx, (int32_t)((argb & 0xFFFFFF00u) | cc_byte_i(p_int(ctx, 1, 0))));
}
// global Int SetGreen(Int argb, Int g)
static void fn_ColorComponent_SetGreen(PapyrusCtx *ctx) {
    uint32_t argb = (uint32_t)p_int(ctx, 0, 0);
    r_int(ctx, (int32_t)((argb & 0xFFFF00FFu) | (cc_byte_i(p_int(ctx, 1, 0)) << 8)));
}
// global Int SetHue(Int argb, Float h)
static void fn_ColorComponent_SetHue(PapyrusCtx *ctx) {
    uint32_t argb = (uint32_t)p_int(ctx, 0, 0);
    float h, s, v;
    cc_to_hsv(argb, &h, &s, &v);
    r_int(ctx, (int32_t)cc_from_hsv(argb, p_flt(ctx, 1, 0.0f), s, v));
}
// global Int SetRed(Int argb, Int r)
static void fn_ColorComponent_SetRed(PapyrusCtx *ctx) {
    uint32_t argb = (uint32_t)p_int(ctx, 0, 0);
    r_int(ctx, (int32_t)((argb & 0xFF00FFFFu) | (cc_byte_i(p_int(ctx, 1, 0)) << 16)));
}
// global Int SetSaturation(Int argb, Float S)
static void fn_ColorComponent_SetSaturation(PapyrusCtx *ctx) {
    uint32_t argb = (uint32_t)p_int(ctx, 0, 0);
    float h, s, v;
    cc_to_hsv(argb, &h, &s, &v);
    r_int(ctx, (int32_t)cc_from_hsv(argb, h, p_flt(ctx, 1, 0.0f), v));
}
// global Int SetValue(Int argb, Float v)
static void fn_ColorComponent_SetValue(PapyrusCtx *ctx) {
    uint32_t argb = (uint32_t)p_int(ctx, 0, 0);
    float h, s, v;
    cc_to_hsv(argb, &h, &s, &v);
    r_int(ctx, (int32_t)cc_from_hsv(argb, h, s, p_flt(ctx, 1, 0.0f)));
}

// ---- ColorForm (2) ----

// Int GetColor()
static void fn_ColorForm_GetColor(PapyrusCtx *ctx) {
    uint32_t cf = self_of_type(ctx, P4A_FT_COLOR);
    if (!cf) { r_int(ctx, 0); return; }
    uint32_t rgb = ((uint32_t)MEM[cf + CLFM_COLOR] << 16) |
                   ((uint32_t)MEM[cf + CLFM_COLOR + 1u] << 8) |
                   (uint32_t)MEM[cf + CLFM_COLOR + 2u];
    r_int(ctx, (int32_t)rgb);
}
// None SetColor(Int color)
static void fn_ColorForm_SetColor(PapyrusCtx *ctx) {
    uint32_t cf = self_of_type(ctx, P4A_FT_COLOR);
    if (!cf) return;
    uint32_t c = (uint32_t)p_int(ctx, 0, 0);
    MEM[cf + CLFM_COLOR]      = (uint8_t)((c >> 16) & 0xFFu);
    MEM[cf + CLFM_COLOR + 1u] = (uint8_t)((c >> 8) & 0xFFu);
    MEM[cf + CLFM_COLOR + 2u] = (uint8_t)(c & 0xFFu);
}

// ---- ConstructibleObject (11) ----

// Form GetNthIngredient(Int n)
static void fn_ConstructibleObject_GetNthIngredient(PapyrusCtx *ctx) {
    uint32_t e = cobj_entry(ctx, p_int(ctx, 0, -1), NULL);
    uint32_t f = valid_ptr(e) ? G32(e + 0x04u) : 0u;
    r_form(ctx, valid_ptr(f) ? f : 0u);
}
// Int GetNthIngredientQuantity(Int n)
static void fn_ConstructibleObject_GetNthIngredientQuantity(PapyrusCtx *ctx) {
    uint32_t e = cobj_entry(ctx, p_int(ctx, 0, -1), NULL);
    r_int(ctx, e ? (int32_t)G32(e + 0x00u) : 0);
}
// Int GetNumIngredients()
static void fn_ConstructibleObject_GetNumIngredients(PapyrusCtx *ctx) {
    uint32_t cnt = 0;
    cobj_entry(ctx, -1, &cnt);
    r_int(ctx, (int32_t)cnt);
}
// Form GetResult()
static void fn_ConstructibleObject_GetResult(PapyrusCtx *ctx) {
    uint32_t c = self_of_type(ctx, P4A_FT_CONSTRUCTIBLE);
    uint32_t f = c ? G32(c + COBJ_CREATED_ITEM) : 0u;
    r_form(ctx, valid_ptr(f) ? f : 0u);
}
// Int GetResultQuantity()
static void fn_ConstructibleObject_GetResultQuantity(PapyrusCtx *ctx) {
    uint32_t c = self_of_type(ctx, P4A_FT_CONSTRUCTIBLE);
    r_int(ctx, c ? (int32_t)(MEM[c + COBJ_QUANTITY] | ((uint32_t)MEM[c + COBJ_QUANTITY + 1u] << 8)) : 0);
}
// Keyword GetWorkbenchKeyword()
static void fn_ConstructibleObject_GetWorkbenchKeyword(PapyrusCtx *ctx) {
    r_form(ctx, form_field(self_of_type(ctx, P4A_FT_CONSTRUCTIBLE), COBJ_WORKBENCH_KW, P4A_FT_KEYWORD));
}
// None SetNthIngredient(Form required, Int n)
static void fn_ConstructibleObject_SetNthIngredient(PapyrusCtx *ctx) {
    uint32_t form = p_form(ctx, 0);
    uint32_t e = cobj_entry(ctx, p_int(ctx, 1, -1), NULL);
    if (e && valid_ptr(form)) P32(e + 0x04u, form);
}
// None SetNthIngredientQuantity(Int value, Int n)
static void fn_ConstructibleObject_SetNthIngredientQuantity(PapyrusCtx *ctx) {
    int32_t value = p_int(ctx, 0, -1);
    uint32_t e = cobj_entry(ctx, p_int(ctx, 1, -1), NULL);
    if (e && value >= 0) P32(e + 0x00u, (uint32_t)value);
}
// None SetResult(Form result)
static void fn_ConstructibleObject_SetResult(PapyrusCtx *ctx) {
    uint32_t c = self_of_type(ctx, P4A_FT_CONSTRUCTIBLE);
    uint32_t f = p_form(ctx, 0);
    if (c && valid_ptr(f) && skse_rtti_cast(ctx->c, f, TESV_RTTI_TESForm, P4A_RTTI_TESBOUNDOBJECT)) P32(c + COBJ_CREATED_ITEM, f);
}
// None SetResultQuantity(Int quantity)
static void fn_ConstructibleObject_SetResultQuantity(PapyrusCtx *ctx) {
    uint32_t c = self_of_type(ctx, P4A_FT_CONSTRUCTIBLE);
    int32_t v = p_int(ctx, 0, -1);
    if (c && v >= 0 && v <= 65535) {
        MEM[c + COBJ_QUANTITY]      = (uint8_t)(v & 0xFF);
        MEM[c + COBJ_QUANTITY + 1u] = (uint8_t)((v >> 8) & 0xFF);
    }
}
// None SetWorkbenchKeyword(Keyword aKeyword)
static void fn_ConstructibleObject_SetWorkbenchKeyword(PapyrusCtx *ctx) {
    form_field_set(ctx, self_of_type(ctx, P4A_FT_CONSTRUCTIBLE), COBJ_WORKBENCH_KW, P4A_FT_KEYWORD, 0);
}

// ---- Enchantment (3) ----

// enchantment GetBaseEnchantment()
static void fn_Enchantment_GetBaseEnchantment(PapyrusCtx *ctx) {
    r_form(ctx, form_field(self_of_type(ctx, P4A_FT_ENCHANTMENT), ENCH_BASE, P4A_FT_ENCHANTMENT));
}
// FormList GetKeywordRestrictions()
static void fn_Enchantment_GetKeywordRestrictions(PapyrusCtx *ctx) {
    r_form(ctx, form_field(self_of_type(ctx, P4A_FT_ENCHANTMENT), ENCH_RESTRICTIONS, P4A_FT_LIST));
}
// None SetKeywordRestrictions(FormList newKeywordList)
static void fn_Enchantment_SetKeywordRestrictions(PapyrusCtx *ctx) {
    form_field_set(ctx, self_of_type(ctx, P4A_FT_ENCHANTMENT), ENCH_RESTRICTIONS, P4A_FT_LIST, 0);
}

// ---- EquipSlot (2) ----

// equipslot GetNthParent(Int n)
static void fn_EquipSlot_GetNthParent(PapyrusCtx *ctx) {
    r_form(ctx, tarray_form(self_of_type(ctx, P4A_FT_EQUIPSLOT), EQUP_PARENT_ARR, EQUP_PARENT_CNT, p_int(ctx, 0, -1), P4A_FT_EQUIPSLOT));
}
// Int GetNumParents()
static void fn_EquipSlot_GetNumParents(PapyrusCtx *ctx) {
    r_int(ctx, (int32_t)tarray_count(self_of_type(ctx, P4A_FT_EQUIPSLOT), EQUP_PARENT_ARR, EQUP_PARENT_CNT));
}

// ---- Flora (4) ----

// SoundDescriptor GetHarvestSound()
static void fn_Flora_GetHarvestSound(PapyrusCtx *ctx) { produce_get_sound(ctx, self_of_type(ctx, P4A_FT_FLORA), FLORA_PRODUCE); }
// Form GetIngredient()
static void fn_Flora_GetIngredient(PapyrusCtx *ctx) { produce_get_ingredient(ctx, self_of_type(ctx, P4A_FT_FLORA), FLORA_PRODUCE); }
// None SetHarvestSound(SoundDescriptor akSoundDescriptor)
static void fn_Flora_SetHarvestSound(PapyrusCtx *ctx) { produce_set_sound(ctx, self_of_type(ctx, P4A_FT_FLORA), FLORA_PRODUCE); }
// None SetIngredient(Form akIngredient)
static void fn_Flora_SetIngredient(PapyrusCtx *ctx) { produce_set_ingredient(ctx, self_of_type(ctx, P4A_FT_FLORA), FLORA_PRODUCE); }

// ---- Form (7) ----

// TextureSet GetWorldModelNthTextureSet(Int n)
static void fn_Form_GetWorldModelNthTextureSet(PapyrusCtx *ctx) {
    int32_t n = p_int(ctx, 0, -1);
    r_form(ctx, form_field(ts_entry(form_texswap(ctx), n), 0u, P4A_FT_TEXTURESET));
}
// Int GetWorldModelNumTextureSets()
static void fn_Form_GetWorldModelNumTextureSets(PapyrusCtx *ctx) {
    r_int(ctx, (int32_t)ts_count(form_texswap(ctx)));
}
// None RegisterForNiNodeUpdate()
static void fn_Form_RegisterForNiNodeUpdate(PapyrusCtx *ctx) {
    skse_events_reg_ninode_update(skse_ctx_self_handle(ctx));
}
// None SetPlayerKnows(Bool knows)
static void fn_Form_SetPlayerKnows(PapyrusCtx *ctx) {
    uint32_t f = p_self(ctx);
    int knows = p_bool(ctx, 0, 0);
    if (valid_ptr(f)) {
        uint32_t flags = G32(f + 0x08u);
        P32(f + 0x08u, knows ? (flags | 0x40u) : (flags & ~0x40u));
    }
}
// None SetWorldModelNthTextureSet(TextureSet nSet, Int n)
static void fn_Form_SetWorldModelNthTextureSet(PapyrusCtx *ctx) {
    int32_t n = p_int(ctx, 1, -1);
    form_field_set(ctx, ts_entry(form_texswap(ctx), n), 0u, P4A_FT_TEXTURESET, 0);
}
// form TempClone()
static void fn_Form_TempClone(PapyrusCtx *ctx) {
    uint32_t f = p_self(ctx);
    if (!valid_ptr(f)) { r_form(ctx, 0); return; }
    uint32_t args[2] = { 0u, 0u };
    uint32_t dup = skse_call_vtable(ctx->c, f, P4A_VTBL_CREATE_DUPLICATE, 2, args);
    r_form(ctx, valid_ptr(dup) ? dup : 0u);
}
// None UnregisterForNiNodeUpdate()
static void fn_Form_UnregisterForNiNodeUpdate(PapyrusCtx *ctx) {
    skse_events_unreg_ninode_update(skse_ctx_self_handle(ctx));
}

// ---- HeadPart (9) ----

// global headpart GetHeadPart(String name)
static void fn_HeadPart_GetHeadPart(PapyrusCtx *ctx) {
    const char *name = p_str(ctx, 0);
    uint32_t dh = G32(TESV_DATAHANDLER_PTR);
    uint32_t base = valid_ptr(dh) ? dh + 0x08u + P4A_FT_HEADPART * 12u : 0u;
    uint32_t entries = base ? G32(base) : 0u;
    uint32_t cnt = base ? G32(base + 8u) : 0u;
    if (name[0] && valid_ptr(entries) && cnt <= 65536u) {
        for (uint32_t i = 0; i < cnt; i++) {
            uint32_t hp = G32(entries + i * 4u);
            if (!valid_ptr(hp) || MEM[hp + 0x12u] != (uint8_t)P4A_FT_HEADPART) continue;
            uint32_t s = G32(hp + HDPT_NAME);
            if (valid_ptr(s) && strcasecmp(GSTR(s), name) == 0) { r_form(ctx, hp); return; }
        }
    }
    r_form(ctx, 0);
}
// Int GetIndexOfExtraPart(headpart p)
static void fn_HeadPart_GetIndexOfExtraPart(PapyrusCtx *ctx) {
    r_int(ctx, headpart_extra_index(headpart_self(ctx), p_form(ctx, 0)));
}
// headpart GetNthExtraPart(Int n)
static void fn_HeadPart_GetNthExtraPart(PapyrusCtx *ctx) {
    r_form(ctx, tarray_form(headpart_self(ctx), HDPT_EXTRA_ARR, HDPT_EXTRA_CNT, p_int(ctx, 0, -1), P4A_FT_HEADPART));
}
// Int GetNumExtraParts()
static void fn_HeadPart_GetNumExtraParts(PapyrusCtx *ctx) {
    r_int(ctx, (int32_t)tarray_count(headpart_self(ctx), HDPT_EXTRA_ARR, HDPT_EXTRA_CNT));
}
// Int GetType()
static void fn_HeadPart_GetType(PapyrusCtx *ctx) {
    uint32_t hp = headpart_self(ctx);
    r_int(ctx, hp ? (int32_t)G32(hp + HDPT_TYPE) : 0);
}
// FormList GetValidRaces()
static void fn_HeadPart_GetValidRaces(PapyrusCtx *ctx) {
    r_form(ctx, form_field(headpart_self(ctx), HDPT_VALID_RACES, P4A_FT_LIST));
}
// Bool HasExtraPart(headpart p)
static void fn_HeadPart_HasExtraPart(PapyrusCtx *ctx) {
    r_bool(ctx, headpart_extra_index(headpart_self(ctx), p_form(ctx, 0)) >= 0);
}
// Bool IsExtraPart()
static void fn_HeadPart_IsExtraPart(PapyrusCtx *ctx) {
    uint32_t hp = headpart_self(ctx);
    r_bool(ctx, hp ? (MEM[hp + HDPT_FLAGS] & 8u) != 0 : 0);
}
// None SetValidRaces(FormList vRaces)
static void fn_HeadPart_SetValidRaces(PapyrusCtx *ctx) {
    form_field_set(ctx, headpart_self(ctx), HDPT_VALID_RACES, P4A_FT_LIST, 0);
}

// ---- Ingredient (1) ----

// Bool GetIsNthEffectKnown(Int index)
static void fn_Ingredient_GetIsNthEffectKnown(PapyrusCtx *ctx) {
    uint32_t g = self_of_type(ctx, P4A_FT_INGREDIENT);
    int32_t i = p_int(ctx, 0, -1);
    uint32_t mask = g ? (uint32_t)(MEM[g + INGR_KNOWN_MASK] | ((uint32_t)MEM[g + INGR_KNOWN_MASK + 1u] << 8)) : 0u;
    r_bool(ctx, (i >= 0 && i < 4) ? ((mask >> (uint32_t)i) & 1u) != 0 : 0);
}

// ---- LeveledActor (2) ----

// None SetNthCount(Int n, Int count)
static void fn_LeveledActor_SetNthCount(PapyrusCtx *ctx) { leveled_set_u16(ctx, P4A_FT_LEVELED_CHAR, 0x04u); }
// None SetNthLevel(Int n, Int level)
static void fn_LeveledActor_SetNthLevel(PapyrusCtx *ctx) { leveled_set_u16(ctx, P4A_FT_LEVELED_CHAR, 0x06u); }

// ---- LeveledItem (4) ----

// GlobalVariable GetChanceGlobal()
static void fn_LeveledItem_GetChanceGlobal(PapyrusCtx *ctx) {
    r_form(ctx, form_field(self_of_type(ctx, P4A_FT_LEVELED_ITEM), LVLI_CHANCE_GLOBAL, P4A_FT_GLOBAL));
}
// None SetChanceGlobal(GlobalVariable glob)
static void fn_LeveledItem_SetChanceGlobal(PapyrusCtx *ctx) {
    form_field_set(ctx, self_of_type(ctx, P4A_FT_LEVELED_ITEM), LVLI_CHANCE_GLOBAL, P4A_FT_GLOBAL, 0);
}
// None SetNthCount(Int n, Int count)
static void fn_LeveledItem_SetNthCount(PapyrusCtx *ctx) { leveled_set_u16(ctx, P4A_FT_LEVELED_ITEM, 0x04u); }
// None SetNthLevel(Int n, Int level)
static void fn_LeveledItem_SetNthLevel(PapyrusCtx *ctx) { leveled_set_u16(ctx, P4A_FT_LEVELED_ITEM, 0x06u); }

// ---- LeveledSpell (1) ----

// None SetNthLevel(Int n, Int level)
static void fn_LeveledSpell_SetNthLevel(PapyrusCtx *ctx) { leveled_set_u16(ctx, P4A_FT_LEVELED_SPELL, 0x06u); }

// ---- Outfit (2) ----

// Form GetNthPart(Int n)
static void fn_Outfit_GetNthPart(PapyrusCtx *ctx) {
    uint32_t o = self_of_type(ctx, P4A_FT_OUTFIT);
    int32_t n = p_int(ctx, 0, -1);
    uint32_t f = tarray_form(o, OTFT_PARTS_ARR, OTFT_PARTS_CNT, n, P4A_FT_ARMOR);
    if (!f) f = tarray_form(o, OTFT_PARTS_ARR, OTFT_PARTS_CNT, n, P4A_FT_LEVELED_ITEM);
    r_form(ctx, f);
}
// Int GetNumParts()
static void fn_Outfit_GetNumParts(PapyrusCtx *ctx) {
    r_int(ctx, (int32_t)tarray_count(self_of_type(ctx, P4A_FT_OUTFIT), OTFT_PARTS_ARR, OTFT_PARTS_CNT));
}

// ---- Potion (3) ----

// SoundDescriptor GetUseSound()
static void fn_Potion_GetUseSound(PapyrusCtx *ctx) {
    r_form(ctx, form_field(self_of_type(ctx, P4A_FT_POTION), ALCH_USE_SOUND, P4A_FT_SOUNDDESC));
}
// Bool IsFood()
static void fn_Potion_IsFood(PapyrusCtx *ctx) {
    uint32_t a = self_of_type(ctx, P4A_FT_POTION);
    r_bool(ctx, a ? (G32(a + ALCH_FLAGS) & 0x2u) != 0 : 0);
}
// Bool IsPoison()
static void fn_Potion_IsPoison(PapyrusCtx *ctx) {
    uint32_t a = self_of_type(ctx, P4A_FT_POTION);
    r_bool(ctx, a ? (G32(a + ALCH_FLAGS) & 0x20000u) != 0 : 0);
}

// ---- Scroll (4) ----

// Float GetCastTime()
static void fn_Scroll_GetCastTime(PapyrusCtx *ctx) { r_flt(ctx, f32_field(self_of_type(ctx, P4A_FT_SCROLL), SPEL_CHARGE_TIME)); }
// EquipSlot GetEquipType()
static void fn_Scroll_GetEquipType(PapyrusCtx *ctx) {
    r_form(ctx, form_field(self_of_type(ctx, P4A_FT_SCROLL), SPEL_EQUIP_SLOT, P4A_FT_EQUIPSLOT));
}
// Perk GetPerk()
static void fn_Scroll_GetPerk(PapyrusCtx *ctx) {
    r_form(ctx, form_field(self_of_type(ctx, P4A_FT_SCROLL), SPEL_PERK, P4A_FT_PERK));
}
// None SetEquipType(EquipSlot type)
static void fn_Scroll_SetEquipType(PapyrusCtx *ctx) {
    form_field_set(ctx, self_of_type(ctx, P4A_FT_SCROLL), SPEL_EQUIP_SLOT, P4A_FT_EQUIPSLOT, 0);
}

// ---- Shout (6) ----

// Float GetNthRecoveryTime(Int n)
static void fn_Shout_GetNthRecoveryTime(PapyrusCtx *ctx) {
    uint32_t a = shout_slot(ctx, p_int(ctx, 0, -1), 8u);
    r_flt(ctx, a ? f32_field(a, 0u) : 0.0f);
}
// Spell GetNthSpell(Int n)
static void fn_Shout_GetNthSpell(PapyrusCtx *ctx) {
    uint32_t a = shout_slot(ctx, p_int(ctx, 0, -1), 4u);
    r_form(ctx, a ? form_field(a, 0u, P4A_FT_SPELL) : 0u);
}
// WordOfPower GetNthWordOfPower(Int n)
static void fn_Shout_GetNthWordOfPower(PapyrusCtx *ctx) {
    uint32_t a = shout_slot(ctx, p_int(ctx, 0, -1), 0u);
    r_form(ctx, a ? form_field(a, 0u, P4A_FT_WORDOFPOWER) : 0u);
}
// None SetNthRecoveryTime(Int n, Float time)
static void fn_Shout_SetNthRecoveryTime(PapyrusCtx *ctx) {
    uint32_t a = shout_slot(ctx, p_int(ctx, 0, -1), 8u);
    float t = p_flt(ctx, 1, 0.0f);
    uint32_t bits = 0;
    memcpy(&bits, &t, 4);
    if (a) P32(a, bits);
}
// None SetNthSpell(Int n, Spell aSpell)
static void fn_Shout_SetNthSpell(PapyrusCtx *ctx) {
    uint32_t a = shout_slot(ctx, p_int(ctx, 0, -1), 4u);
    if (a) form_field_set(ctx, a, 0u, P4A_FT_SPELL, 1);
}
// None SetNthWordOfPower(Int n, WordOfPower aWoop)
static void fn_Shout_SetNthWordOfPower(PapyrusCtx *ctx) {
    uint32_t a = shout_slot(ctx, p_int(ctx, 0, -1), 0u);
    if (a) form_field_set(ctx, a, 0u, P4A_FT_WORDOFPOWER, 1);
}

// ---- Sound (1) ----

// SoundDescriptor GetDescriptor()
static void fn_Sound_GetDescriptor(PapyrusCtx *ctx) {
    r_form(ctx, form_field(self_of_type(ctx, P4A_FT_SOUND), SOUN_DESCRIPTOR, P4A_FT_SOUNDDESC));
}

// ---- SoundDescriptor (8) ----

// Float GetDecibelAttenuation()
static void fn_SoundDescriptor_GetDecibelAttenuation(PapyrusCtx *ctx) {
    uint32_t d = sound_def(ctx);
    r_flt(ctx, d ? (float)(MEM[d + SNDR_DEF_DB_ATTEN] | ((uint32_t)MEM[d + SNDR_DEF_DB_ATTEN + 1u] << 8)) / 100.0f : 0.0f);
}
// Int GetDecibelVariance()
static void fn_SoundDescriptor_GetDecibelVariance(PapyrusCtx *ctx) {
    uint32_t d = sound_def(ctx);
    r_int(ctx, d ? (int32_t)MEM[d + SNDR_DEF_DB_VAR] : 0);
}
// Int GetFrequencyShift()
static void fn_SoundDescriptor_GetFrequencyShift(PapyrusCtx *ctx) {
    uint32_t d = sound_def(ctx);
    r_int(ctx, d ? (int32_t)(int8_t)MEM[d + SNDR_DEF_FREQ_SHIFT] : 0);
}
// Int GetFrequencyVariance()
static void fn_SoundDescriptor_GetFrequencyVariance(PapyrusCtx *ctx) {
    uint32_t d = sound_def(ctx);
    r_int(ctx, d ? (int32_t)MEM[d + SNDR_DEF_FREQ_VAR] : 0);
}
// None SetDecibelAttenuation(Float dbAttenuation)
static void fn_SoundDescriptor_SetDecibelAttenuation(PapyrusCtx *ctx) {
    uint32_t d = sound_def(ctx);
    float db = p_flt(ctx, 0, -1.0f);
    if (d && db >= 0.0f && db <= 655.35f) {
        uint32_t raw = (uint32_t)(db * 100.0f + 0.5f);
        MEM[d + SNDR_DEF_DB_ATTEN]      = (uint8_t)(raw & 0xFF);
        MEM[d + SNDR_DEF_DB_ATTEN + 1u] = (uint8_t)((raw >> 8) & 0xFF);
    }
}
// None SetDecibelVariance(Int dbVariance)
static void fn_SoundDescriptor_SetDecibelVariance(PapyrusCtx *ctx) {
    uint32_t d = sound_def(ctx);
    int32_t v = p_int(ctx, 0, -1);
    if (d && v >= 0 && v <= 255) MEM[d + SNDR_DEF_DB_VAR] = (uint8_t)v;
}
// None SetFrequencyShift(Int frequencyShift)
static void fn_SoundDescriptor_SetFrequencyShift(PapyrusCtx *ctx) {
    uint32_t d = sound_def(ctx);
    int32_t v = p_int(ctx, 0, 0);
    if (d && v >= -128 && v <= 127) MEM[d + SNDR_DEF_FREQ_SHIFT] = (uint8_t)(int8_t)v;
}
// None SetFrequencyVariance(Int frequencyVariance)
static void fn_SoundDescriptor_SetFrequencyVariance(PapyrusCtx *ctx) {
    uint32_t d = sound_def(ctx);
    int32_t v = p_int(ctx, 0, -1);
    if (d && v >= 0 && v <= 255) MEM[d + SNDR_DEF_FREQ_VAR] = (uint8_t)v;
}

// ---- SoulGem (2) ----

// Int GetGemSize()
static void fn_SoulGem_GetGemSize(PapyrusCtx *ctx) {
    uint32_t g = self_of_type(ctx, P4A_FT_SOULGEM);
    r_int(ctx, g ? (int32_t)MEM[g + SLGM_GEM_SIZE] : 0);
}
// Int GetSoulSize()
static void fn_SoulGem_GetSoulSize(PapyrusCtx *ctx) {
    uint32_t g = self_of_type(ctx, P4A_FT_SOULGEM);
    r_int(ctx, g ? (int32_t)MEM[g + SLGM_SOUL_SIZE] : 0);
}

// ---- Spell (6) ----

static int32_t spell_calc_cost(PapyrusCtx *ctx, uint32_t caster) {
    uint32_t sp = self_of_type(ctx, P4A_FT_SPELL);
    uint32_t mi = sp ? skse_rtti_cast(ctx->c, sp, TESV_RTTI_TESForm, TESV_RTTI_MagicItem) : 0u;
    if (!mi) return 0;
    double cost = 0.0;
    skse_call_thiscall_st0(ctx->c, P4A_TESV_MAGICITEM_CALC_COST, mi, 1, &caster, &cost);
    return (int32_t)cost;
}

// Float GetCastTime()
static void fn_Spell_GetCastTime(PapyrusCtx *ctx) { r_flt(ctx, f32_field(self_of_type(ctx, P4A_FT_SPELL), SPEL_CHARGE_TIME)); }
// Int GetEffectiveMagickaCost(Actor caster)
static void fn_Spell_GetEffectiveMagickaCost(PapyrusCtx *ctx) {
    uint32_t c = p_form(ctx, 0);
    if (!valid_ptr(c) || MEM[c + 0x12u] != 0x3Eu) c = 0u;
    r_int(ctx, spell_calc_cost(ctx, c));
}
// EquipSlot GetEquipType()
static void fn_Spell_GetEquipType(PapyrusCtx *ctx) {
    r_form(ctx, form_field(self_of_type(ctx, P4A_FT_SPELL), SPEL_EQUIP_SLOT, P4A_FT_EQUIPSLOT));
}
// Int GetMagickaCost()
static void fn_Spell_GetMagickaCost(PapyrusCtx *ctx) { r_int(ctx, spell_calc_cost(ctx, 0u)); }
// Perk GetPerk()
static void fn_Spell_GetPerk(PapyrusCtx *ctx) {
    r_form(ctx, form_field(self_of_type(ctx, P4A_FT_SPELL), SPEL_PERK, P4A_FT_PERK));
}
// None SetEquipType(EquipSlot type)
static void fn_Spell_SetEquipType(PapyrusCtx *ctx) {
    form_field_set(ctx, self_of_type(ctx, P4A_FT_SPELL), SPEL_EQUIP_SLOT, P4A_FT_EQUIPSLOT, 0);
}

// ---- TextureSet (3) ----

// String GetNthTexturePath(Int n)
static void fn_TextureSet_GetNthTexturePath(PapyrusCtx *ctx) {
    int32_t n = p_int(ctx, 0, -1);
    uint32_t t = self_of_type(ctx, P4A_FT_TEXTURESET);
    if (t && n >= 0 && n < 8) str_field_get(ctx, t, TXST_PATHS + (uint32_t)n * 8u);
    else r_str(ctx, "");
}
// Int GetNumTexturePaths()
static void fn_TextureSet_GetNumTexturePaths(PapyrusCtx *ctx) {
    r_int(ctx, self_of_type(ctx, P4A_FT_TEXTURESET) ? 8 : 0);
}
// None SetNthTexturePath(Int n, String texturePath)
static void fn_TextureSet_SetNthTexturePath(PapyrusCtx *ctx) {
    int32_t n = p_int(ctx, 0, -1);
    uint32_t t = self_of_type(ctx, P4A_FT_TEXTURESET);
    if (t && n >= 0 && n < 8) str_field_set(ctx, t, TXST_PATHS + (uint32_t)n * 8u, 1);
}

// ---- TreeObject (4) ----

// SoundDescriptor GetHarvestSound()
static void fn_TreeObject_GetHarvestSound(PapyrusCtx *ctx) { produce_get_sound(ctx, self_of_type(ctx, P4A_FT_TREE), TREE_PRODUCE); }
// Form GetIngredient()
static void fn_TreeObject_GetIngredient(PapyrusCtx *ctx) { produce_get_ingredient(ctx, self_of_type(ctx, P4A_FT_TREE), TREE_PRODUCE); }
// None SetHarvestSound(SoundDescriptor akSoundDescriptor)
static void fn_TreeObject_SetHarvestSound(PapyrusCtx *ctx) { produce_set_sound(ctx, self_of_type(ctx, P4A_FT_TREE), TREE_PRODUCE); }
// None SetIngredient(Form akIngredient)
static void fn_TreeObject_SetIngredient(PapyrusCtx *ctx) { produce_set_ingredient(ctx, self_of_type(ctx, P4A_FT_TREE), TREE_PRODUCE); }

// ---- Weapon (23) ----

// Spell GetCritEffect()
static void fn_Weapon_GetCritEffect(PapyrusCtx *ctx) {
    r_form(ctx, form_field(self_of_type(ctx, P4A_FT_WEAPON), WEAP_CRIT_EFFECT, P4A_FT_SPELL));
}
// Bool GetCritEffectOnDeath()
static void fn_Weapon_GetCritEffectOnDeath(PapyrusCtx *ctx) {
    uint32_t w = self_of_type(ctx, P4A_FT_WEAPON);
    r_bool(ctx, w ? (MEM[w + WEAP_CRIT_FLAGS] & 1u) != 0 : 0);
}
// Float GetCritMultiplier()
static void fn_Weapon_GetCritMultiplier(PapyrusCtx *ctx) {
    r_flt(ctx, f32_field(self_of_type(ctx, P4A_FT_WEAPON), WEAP_CRIT_MULT));
}
// Int GetEnchantmentValue()
static void fn_Weapon_GetEnchantmentValue(PapyrusCtx *ctx) {
    uint32_t w = self_of_type(ctx, P4A_FT_WEAPON);
    r_int(ctx, w ? (int32_t)(MEM[w + WEAP_ENCH_AMOUNT] | ((uint32_t)MEM[w + WEAP_ENCH_AMOUNT + 1u] << 8)) : 0);
}
// EquipSlot GetEquipType()
static void fn_Weapon_GetEquipType(PapyrusCtx *ctx) {
    r_form(ctx, form_field(self_of_type(ctx, P4A_FT_WEAPON), WEAP_EQUIP_SLOT, P4A_FT_EQUIPSLOT));
}
// Static GetEquippedModel()
static void fn_Weapon_GetEquippedModel(PapyrusCtx *ctx) {
    r_form(ctx, form_field(self_of_type(ctx, P4A_FT_WEAPON), WEAP_STATIC_MODEL, P4A_FT_STATIC));
}
// String GetIconPath()
static void fn_Weapon_GetIconPath(PapyrusCtx *ctx) { str_field_get(ctx, self_of_type(ctx, P4A_FT_WEAPON), WEAP_ICON_PATH); }
// String GetMessageIconPath()
static void fn_Weapon_GetMessageIconPath(PapyrusCtx *ctx) { str_field_get(ctx, self_of_type(ctx, P4A_FT_WEAPON), WEAP_MSGICON_PATH); }
// String GetModelPath()
static void fn_Weapon_GetModelPath(PapyrusCtx *ctx) { model_get_path(ctx, P4A_FT_WEAPON); }
// String GetResist()
static void fn_Weapon_GetResist(PapyrusCtx *ctx) {
    uint32_t w = self_of_type(ctx, P4A_FT_WEAPON);
    int32_t av = w ? (int32_t)G32(w + WEAP_RESIST_AV) : -1;
    r_str(ctx, (av >= 39 && av <= 45) ? skse_av_name(av) : "");
}
// String GetSkill()
static void fn_Weapon_GetSkill(PapyrusCtx *ctx) {
    uint32_t w = self_of_type(ctx, P4A_FT_WEAPON);
    int32_t av = w ? (int32_t)G32(w + WEAP_SKILL_AV) : -1;
    r_str(ctx, (av >= 6 && av <= 23) ? skse_av_name(av) : "");
}
// weapon GetTemplate()
static void fn_Weapon_GetTemplate(PapyrusCtx *ctx) {
    r_form(ctx, form_field(self_of_type(ctx, P4A_FT_WEAPON), WEAP_TEMPLATE, P4A_FT_WEAPON));
}
// None SetCritEffect(Spell ce)
static void fn_Weapon_SetCritEffect(PapyrusCtx *ctx) {
    form_field_set(ctx, self_of_type(ctx, P4A_FT_WEAPON), WEAP_CRIT_EFFECT, P4A_FT_SPELL, 0);
}
// None SetCritEffectOnDeath(Bool ceod)
static void fn_Weapon_SetCritEffectOnDeath(PapyrusCtx *ctx) {
    uint32_t w = self_of_type(ctx, P4A_FT_WEAPON);
    int on = p_bool(ctx, 0, 0);
    if (w) MEM[w + WEAP_CRIT_FLAGS] = on ? (uint8_t)(MEM[w + WEAP_CRIT_FLAGS] | 1u) : (uint8_t)(MEM[w + WEAP_CRIT_FLAGS] & ~1u);
}
// None SetCritMultiplier(Float crit)
static void fn_Weapon_SetCritMultiplier(PapyrusCtx *ctx) {
    uint32_t w = self_of_type(ctx, P4A_FT_WEAPON);
    float f = p_flt(ctx, 0, 1.0f);
    uint32_t bits = 0;
    memcpy(&bits, &f, 4);
    if (w) P32(w + WEAP_CRIT_MULT, bits);
}
// None SetEnchantmentValue(Int value)
static void fn_Weapon_SetEnchantmentValue(PapyrusCtx *ctx) {
    uint32_t w = self_of_type(ctx, P4A_FT_WEAPON);
    int32_t v = p_int(ctx, 0, -1);
    if (w && v >= 0 && v <= 65535) {
        MEM[w + WEAP_ENCH_AMOUNT]      = (uint8_t)(v & 0xFF);
        MEM[w + WEAP_ENCH_AMOUNT + 1u] = (uint8_t)((v >> 8) & 0xFF);
    }
}
// None SetEquipType(EquipSlot type)
static void fn_Weapon_SetEquipType(PapyrusCtx *ctx) {
    form_field_set(ctx, self_of_type(ctx, P4A_FT_WEAPON), WEAP_EQUIP_SLOT, P4A_FT_EQUIPSLOT, 0);
}
// None SetEquippedModel(Static model)
static void fn_Weapon_SetEquippedModel(PapyrusCtx *ctx) {
    form_field_set(ctx, self_of_type(ctx, P4A_FT_WEAPON), WEAP_STATIC_MODEL, P4A_FT_STATIC, 0);
}
// None SetIconPath(String path)
static void fn_Weapon_SetIconPath(PapyrusCtx *ctx) { str_field_set(ctx, self_of_type(ctx, P4A_FT_WEAPON), WEAP_ICON_PATH, 0); }
// None SetMessageIconPath(String path)
static void fn_Weapon_SetMessageIconPath(PapyrusCtx *ctx) { str_field_set(ctx, self_of_type(ctx, P4A_FT_WEAPON), WEAP_MSGICON_PATH, 0); }
// None SetModelPath(String path)
static void fn_Weapon_SetModelPath(PapyrusCtx *ctx) { model_set_path(ctx, P4A_FT_WEAPON); }
// None SetResist(String resist)
static void fn_Weapon_SetResist(PapyrusCtx *ctx) {
    uint32_t w = self_of_type(ctx, P4A_FT_WEAPON);
    const char *s = p_str(ctx, 0);
    if (!w || !s) return;
    if (!s[0] || strcasecmp(s, "None") == 0) { P32(w + WEAP_RESIST_AV, 0xFFFFFFFFu); return; }
    int32_t av = skse_av_id(s);
    if (av >= 39 && av <= 45) P32(w + WEAP_RESIST_AV, (uint32_t)av);
}
// None SetSkill(String skill)
static void fn_Weapon_SetSkill(PapyrusCtx *ctx) {
    uint32_t w = self_of_type(ctx, P4A_FT_WEAPON);
    const char *s = p_str(ctx, 0);
    if (!w || !s) return;
    if (!s[0] || strcasecmp(s, "None") == 0) { P32(w + WEAP_SKILL_AV, 0xFFFFFFFFu); return; }
    int32_t av = skse_av_id(s);
    if (av >= 6 && av <= 23) P32(w + WEAP_SKILL_AV, (uint32_t)av);
}

// ---- Weather (5) ----

// Float GetFogDistance(Bool day, Int type)
static void fn_Weather_GetFogDistance(PapyrusCtx *ctx) {
    // type: 0 near, 1 far, 2 power, 3 max; the record stores the day value before the night value
    // for near/far and day, night pairs for power and max.
    uint32_t w = self_of_type(ctx, P4A_FT_WEATHER);
    int day = p_bool(ctx, 0, 1);
    int32_t type = p_int(ctx, 1, -1);
    static const uint8_t slot[4][2] = { { 0, 2 }, { 1, 3 }, { 4, 5 }, { 6, 7 } };  // [type][night]
    r_flt(ctx, (w && type >= 0 && type < 4) ? f32_field(w, WTHR_FOG + 4u * slot[type][day ? 0 : 1]) : 0.0f);
}
// Float GetSunDamage()
static void fn_Weather_GetSunDamage(PapyrusCtx *ctx) {
    uint32_t w = self_of_type(ctx, P4A_FT_WEATHER);
    r_flt(ctx, w ? (float)MEM[w + WTHR_SUN_DAMAGE] / 255.0f : 0.0f);
}
// Float GetSunGlare()
static void fn_Weather_GetSunGlare(PapyrusCtx *ctx) {
    uint32_t w = self_of_type(ctx, P4A_FT_WEATHER);
    r_flt(ctx, w ? (float)MEM[w + WTHR_SUN_GLARE] / 255.0f : 0.0f);
}
// Float GetWindDirection()
static void fn_Weather_GetWindDirection(PapyrusCtx *ctx) {
    uint32_t w = self_of_type(ctx, P4A_FT_WEATHER);
    r_flt(ctx, w ? (float)MEM[w + WTHR_WIND_DIR] * (360.0f / 255.0f) : 0.0f);
}
// Float GetWindDirectionRange()
static void fn_Weather_GetWindDirectionRange(PapyrusCtx *ctx) {
    uint32_t w = self_of_type(ctx, P4A_FT_WEATHER);
    r_flt(ctx, w ? (float)MEM[w + WTHR_WIND_RANGE] * (180.0f / 255.0f) : 0.0f);
}
void skse_register_phase4a_papyrus(CPU *c, uint32_t reg) {
    { // ---- Ammo (3) ----
        reg_pfn(c, reg, "Ammo", "GetDamage", 0, SKSE_VM_FLOAT, 0, NULL, fn_Ammo_GetDamage);
        reg_pfn(c, reg, "Ammo", "GetProjectile", 0, SKSE_TYPE_TYPED_MARKER(0x32), 0, NULL, fn_Ammo_GetProjectile);
        reg_pfn(c, reg, "Ammo", "IsBolt", 0, SKSE_VM_BOOL, 0, NULL, fn_Ammo_IsBolt);
    }
    { // ---- Apparatus (2) ----
        uint32_t a_i[] = { SKSE_VM_INT };
        reg_pfn(c, reg, "Apparatus", "GetQuality", 0, SKSE_VM_INT, 0, NULL, fn_Apparatus_GetQuality);
        reg_pfn(c, reg, "Apparatus", "SetQuality", 0, SKSE_VM_NONE, 1, a_i, fn_Apparatus_SetQuality);
    }
    { // ---- Armor (9) ----
        uint32_t a_b[] = { SKSE_VM_BOOL };
        uint32_t a_i[] = { SKSE_VM_INT };
        uint32_t a_s_b[] = { SKSE_VM_STRING, SKSE_VM_BOOL };
        reg_pfn(c, reg, "Armor", "GetIconPath", 0, SKSE_VM_STRING, 1, a_b, fn_Armor_GetIconPath);
        reg_pfn(c, reg, "Armor", "GetMaskForSlot", 1, SKSE_VM_INT, 1, a_i, fn_Armor_GetMaskForSlot);
        reg_pfn(c, reg, "Armor", "GetMessageIconPath", 0, SKSE_VM_STRING, 1, a_b, fn_Armor_GetMessageIconPath);
        reg_pfn(c, reg, "Armor", "GetModelPath", 0, SKSE_VM_STRING, 1, a_b, fn_Armor_GetModelPath);
        reg_pfn(c, reg, "Armor", "GetNthArmorAddon", 0, SKSE_TYPE_TYPED_MARKER(0x66), 1, a_i, fn_Armor_GetNthArmorAddon);
        reg_pfn(c, reg, "Armor", "GetNumArmorAddons", 0, SKSE_VM_INT, 0, NULL, fn_Armor_GetNumArmorAddons);
        reg_pfn(c, reg, "Armor", "SetIconPath", 0, SKSE_VM_NONE, 2, a_s_b, fn_Armor_SetIconPath);
        reg_pfn(c, reg, "Armor", "SetMessageIconPath", 0, SKSE_VM_NONE, 2, a_s_b, fn_Armor_SetMessageIconPath);
        reg_pfn(c, reg, "Armor", "SetModelPath", 0, SKSE_VM_NONE, 2, a_s_b, fn_Armor_SetModelPath);
    }
    { // ---- ArmorAddon (11) ----
        uint32_t a_b_b[] = { SKSE_VM_BOOL, SKSE_VM_BOOL };
        uint32_t a_i[] = { SKSE_VM_INT };
        uint32_t a_i_b_b[] = { SKSE_VM_INT, SKSE_VM_BOOL, SKSE_VM_BOOL };
        uint32_t a_s_b_b[] = { SKSE_VM_STRING, SKSE_VM_BOOL, SKSE_VM_BOOL };
        uint32_t a_t07_i_b_b[] = { SKSE_TYPE_TYPED_MARKER(0x07), SKSE_VM_INT, SKSE_VM_BOOL, SKSE_VM_BOOL };
        reg_pfn(c, reg, "ArmorAddon", "AddSlotToMask", 0, SKSE_VM_INT, 1, a_i, fn_ArmorAddon_AddSlotToMask);
        reg_pfn(c, reg, "ArmorAddon", "GetModelNthTextureSet", 0, SKSE_TYPE_TYPED_MARKER(0x07), 3, a_i_b_b, fn_ArmorAddon_GetModelNthTextureSet);
        reg_pfn(c, reg, "ArmorAddon", "GetModelNumTextureSets", 0, SKSE_VM_INT, 2, a_b_b, fn_ArmorAddon_GetModelNumTextureSets);
        reg_pfn(c, reg, "ArmorAddon", "GetModelPath", 0, SKSE_VM_STRING, 2, a_b_b, fn_ArmorAddon_GetModelPath);
        reg_pfn(c, reg, "ArmorAddon", "GetNthAdditionalRace", 0, SKSE_TYPE_TYPED_MARKER(0x0E), 1, a_i, fn_ArmorAddon_GetNthAdditionalRace);
        reg_pfn(c, reg, "ArmorAddon", "GetNumAdditionalRaces", 0, SKSE_VM_INT, 0, NULL, fn_ArmorAddon_GetNumAdditionalRaces);
        reg_pfn(c, reg, "ArmorAddon", "GetSlotMask", 0, SKSE_VM_INT, 0, NULL, fn_ArmorAddon_GetSlotMask);
        reg_pfn(c, reg, "ArmorAddon", "RemoveSlotFromMask", 0, SKSE_VM_INT, 1, a_i, fn_ArmorAddon_RemoveSlotFromMask);
        reg_pfn(c, reg, "ArmorAddon", "SetModelNthTextureSet", 0, SKSE_VM_NONE, 4, a_t07_i_b_b, fn_ArmorAddon_SetModelNthTextureSet);
        reg_pfn(c, reg, "ArmorAddon", "SetModelPath", 0, SKSE_VM_NONE, 3, a_s_b_b, fn_ArmorAddon_SetModelPath);
        reg_pfn(c, reg, "ArmorAddon", "SetSlotMask", 0, SKSE_VM_NONE, 1, a_i, fn_ArmorAddon_SetSlotMask);
    }
    { // ---- Art (2) ----
        uint32_t a_s[] = { SKSE_VM_STRING };
        reg_pfn(c, reg, "Art", "GetModelPath", 0, SKSE_VM_STRING, 0, NULL, fn_Art_GetModelPath);
        reg_pfn(c, reg, "Art", "SetModelPath", 0, SKSE_VM_NONE, 1, a_s, fn_Art_SetModelPath);
    }
    { // ---- Book (4) ----
        reg_pfn(c, reg, "Book", "GetSkill", 0, SKSE_VM_INT, 0, NULL, fn_Book_GetSkill);
        reg_pfn(c, reg, "Book", "GetSpell", 0, SKSE_TYPE_TYPED_MARKER(0x16), 0, NULL, fn_Book_GetSpell);
        reg_pfn(c, reg, "Book", "IsRead", 0, SKSE_VM_BOOL, 0, NULL, fn_Book_IsRead);
        reg_pfn(c, reg, "Book", "IsTakeable", 0, SKSE_VM_BOOL, 0, NULL, fn_Book_IsTakeable);
    }
    { // ---- ColorComponent (14) ----
        uint32_t a_i[] = { SKSE_VM_INT };
        uint32_t a_i_f[] = { SKSE_VM_INT, SKSE_VM_FLOAT };
        uint32_t a_i_i[] = { SKSE_VM_INT, SKSE_VM_INT };
        reg_pfn(c, reg, "ColorComponent", "GetAlpha", 1, SKSE_VM_INT, 1, a_i, fn_ColorComponent_GetAlpha);
        reg_pfn(c, reg, "ColorComponent", "GetBlue", 1, SKSE_VM_INT, 1, a_i, fn_ColorComponent_GetBlue);
        reg_pfn(c, reg, "ColorComponent", "GetGreen", 1, SKSE_VM_INT, 1, a_i, fn_ColorComponent_GetGreen);
        reg_pfn(c, reg, "ColorComponent", "GetHue", 1, SKSE_VM_FLOAT, 1, a_i, fn_ColorComponent_GetHue);
        reg_pfn(c, reg, "ColorComponent", "GetRed", 1, SKSE_VM_INT, 1, a_i, fn_ColorComponent_GetRed);
        reg_pfn(c, reg, "ColorComponent", "GetSaturation", 1, SKSE_VM_FLOAT, 1, a_i, fn_ColorComponent_GetSaturation);
        reg_pfn(c, reg, "ColorComponent", "GetValue", 1, SKSE_VM_FLOAT, 1, a_i, fn_ColorComponent_GetValue);
        reg_pfn(c, reg, "ColorComponent", "SetAlpha", 1, SKSE_VM_INT, 2, a_i_i, fn_ColorComponent_SetAlpha);
        reg_pfn(c, reg, "ColorComponent", "SetBlue", 1, SKSE_VM_INT, 2, a_i_i, fn_ColorComponent_SetBlue);
        reg_pfn(c, reg, "ColorComponent", "SetGreen", 1, SKSE_VM_INT, 2, a_i_i, fn_ColorComponent_SetGreen);
        reg_pfn(c, reg, "ColorComponent", "SetHue", 1, SKSE_VM_INT, 2, a_i_f, fn_ColorComponent_SetHue);
        reg_pfn(c, reg, "ColorComponent", "SetRed", 1, SKSE_VM_INT, 2, a_i_i, fn_ColorComponent_SetRed);
        reg_pfn(c, reg, "ColorComponent", "SetSaturation", 1, SKSE_VM_INT, 2, a_i_f, fn_ColorComponent_SetSaturation);
        reg_pfn(c, reg, "ColorComponent", "SetValue", 1, SKSE_VM_INT, 2, a_i_f, fn_ColorComponent_SetValue);
    }
    { // ---- ColorForm (2) ----
        uint32_t a_i[] = { SKSE_VM_INT };
        reg_pfn(c, reg, "ColorForm", "GetColor", 0, SKSE_VM_INT, 0, NULL, fn_ColorForm_GetColor);
        reg_pfn(c, reg, "ColorForm", "SetColor", 0, SKSE_VM_NONE, 1, a_i, fn_ColorForm_SetColor);
    }
    { // ---- ConstructibleObject (11) ----
        uint32_t a_F[] = { SKSE_TYPE_FORM_MARKER };
        uint32_t a_F_i[] = { SKSE_TYPE_FORM_MARKER, SKSE_VM_INT };
        uint32_t a_i[] = { SKSE_VM_INT };
        uint32_t a_i_i[] = { SKSE_VM_INT, SKSE_VM_INT };
        uint32_t a_t04[] = { SKSE_TYPE_TYPED_MARKER(0x04) };
        reg_pfn(c, reg, "ConstructibleObject", "GetNthIngredient", 0, SKSE_TYPE_FORM_MARKER, 1, a_i, fn_ConstructibleObject_GetNthIngredient);
        reg_pfn(c, reg, "ConstructibleObject", "GetNthIngredientQuantity", 0, SKSE_VM_INT, 1, a_i, fn_ConstructibleObject_GetNthIngredientQuantity);
        reg_pfn(c, reg, "ConstructibleObject", "GetNumIngredients", 0, SKSE_VM_INT, 0, NULL, fn_ConstructibleObject_GetNumIngredients);
        reg_pfn(c, reg, "ConstructibleObject", "GetResult", 0, SKSE_TYPE_FORM_MARKER, 0, NULL, fn_ConstructibleObject_GetResult);
        reg_pfn(c, reg, "ConstructibleObject", "GetResultQuantity", 0, SKSE_VM_INT, 0, NULL, fn_ConstructibleObject_GetResultQuantity);
        reg_pfn(c, reg, "ConstructibleObject", "GetWorkbenchKeyword", 0, SKSE_TYPE_TYPED_MARKER(0x04), 0, NULL, fn_ConstructibleObject_GetWorkbenchKeyword);
        reg_pfn(c, reg, "ConstructibleObject", "SetNthIngredient", 0, SKSE_VM_NONE, 2, a_F_i, fn_ConstructibleObject_SetNthIngredient);
        reg_pfn(c, reg, "ConstructibleObject", "SetNthIngredientQuantity", 0, SKSE_VM_NONE, 2, a_i_i, fn_ConstructibleObject_SetNthIngredientQuantity);
        reg_pfn(c, reg, "ConstructibleObject", "SetResult", 0, SKSE_VM_NONE, 1, a_F, fn_ConstructibleObject_SetResult);
        reg_pfn(c, reg, "ConstructibleObject", "SetResultQuantity", 0, SKSE_VM_NONE, 1, a_i, fn_ConstructibleObject_SetResultQuantity);
        reg_pfn(c, reg, "ConstructibleObject", "SetWorkbenchKeyword", 0, SKSE_VM_NONE, 1, a_t04, fn_ConstructibleObject_SetWorkbenchKeyword);
    }
    { // ---- Enchantment (3) ----
        uint32_t a_t5b[] = { SKSE_TYPE_TYPED_MARKER(0x5B) };
        reg_pfn(c, reg, "Enchantment", "GetBaseEnchantment", 0, SKSE_TYPE_TYPED_MARKER(0x15), 0, NULL, fn_Enchantment_GetBaseEnchantment);
        reg_pfn(c, reg, "Enchantment", "GetKeywordRestrictions", 0, SKSE_TYPE_TYPED_MARKER(0x5B), 0, NULL, fn_Enchantment_GetKeywordRestrictions);
        reg_pfn(c, reg, "Enchantment", "SetKeywordRestrictions", 0, SKSE_VM_NONE, 1, a_t5b, fn_Enchantment_SetKeywordRestrictions);
    }
    { // ---- EquipSlot (2) ----
        uint32_t a_i[] = { SKSE_VM_INT };
        reg_pfn(c, reg, "EquipSlot", "GetNthParent", 0, SKSE_TYPE_TYPED_MARKER(0x78), 1, a_i, fn_EquipSlot_GetNthParent);
        reg_pfn(c, reg, "EquipSlot", "GetNumParents", 0, SKSE_VM_INT, 0, NULL, fn_EquipSlot_GetNumParents);
    }
    { // ---- Flora (4) ----
        uint32_t a_F[] = { SKSE_TYPE_FORM_MARKER };
        uint32_t a_t80[] = { SKSE_TYPE_TYPED_MARKER(0x80) };
        reg_pfn(c, reg, "Flora", "GetHarvestSound", 0, SKSE_TYPE_TYPED_MARKER(0x80), 0, NULL, fn_Flora_GetHarvestSound);
        reg_pfn(c, reg, "Flora", "GetIngredient", 0, SKSE_TYPE_FORM_MARKER, 0, NULL, fn_Flora_GetIngredient);
        reg_pfn(c, reg, "Flora", "SetHarvestSound", 0, SKSE_VM_NONE, 1, a_t80, fn_Flora_SetHarvestSound);
        reg_pfn(c, reg, "Flora", "SetIngredient", 0, SKSE_VM_NONE, 1, a_F, fn_Flora_SetIngredient);
    }
    { // ---- Form (7) ----
        uint32_t a_b[] = { SKSE_VM_BOOL };
        uint32_t a_i[] = { SKSE_VM_INT };
        uint32_t a_t07_i[] = { SKSE_TYPE_TYPED_MARKER(0x07), SKSE_VM_INT };
        reg_pfn(c, reg, "Form", "GetWorldModelNthTextureSet", 0, SKSE_TYPE_TYPED_MARKER(0x07), 1, a_i, fn_Form_GetWorldModelNthTextureSet);
        reg_pfn(c, reg, "Form", "GetWorldModelNumTextureSets", 0, SKSE_VM_INT, 0, NULL, fn_Form_GetWorldModelNumTextureSets);
        reg_pfn(c, reg, "Form", "RegisterForNiNodeUpdate", 0, SKSE_VM_NONE, 0, NULL, fn_Form_RegisterForNiNodeUpdate);
        reg_pfn(c, reg, "Form", "SetPlayerKnows", 0, SKSE_VM_NONE, 1, a_b, fn_Form_SetPlayerKnows);
        reg_pfn(c, reg, "Form", "SetWorldModelNthTextureSet", 0, SKSE_VM_NONE, 2, a_t07_i, fn_Form_SetWorldModelNthTextureSet);
        reg_pfn(c, reg, "Form", "TempClone", 0, SKSE_TYPE_FORM_MARKER, 0, NULL, fn_Form_TempClone);
        reg_pfn(c, reg, "Form", "UnregisterForNiNodeUpdate", 0, SKSE_VM_NONE, 0, NULL, fn_Form_UnregisterForNiNodeUpdate);
    }
    { // ---- HeadPart (9) ----
        uint32_t a_i[] = { SKSE_VM_INT };
        uint32_t a_s[] = { SKSE_VM_STRING };
        uint32_t a_t0c[] = { SKSE_TYPE_TYPED_MARKER(0x0C) };
        uint32_t a_t5b[] = { SKSE_TYPE_TYPED_MARKER(0x5B) };
        reg_pfn(c, reg, "HeadPart", "GetHeadPart", 1, SKSE_TYPE_TYPED_MARKER(0x0C), 1, a_s, fn_HeadPart_GetHeadPart);
        reg_pfn(c, reg, "HeadPart", "GetIndexOfExtraPart", 0, SKSE_VM_INT, 1, a_t0c, fn_HeadPart_GetIndexOfExtraPart);
        reg_pfn(c, reg, "HeadPart", "GetNthExtraPart", 0, SKSE_TYPE_TYPED_MARKER(0x0C), 1, a_i, fn_HeadPart_GetNthExtraPart);
        reg_pfn(c, reg, "HeadPart", "GetNumExtraParts", 0, SKSE_VM_INT, 0, NULL, fn_HeadPart_GetNumExtraParts);
        reg_pfn(c, reg, "HeadPart", "GetType", 0, SKSE_VM_INT, 0, NULL, fn_HeadPart_GetType);
        reg_pfn(c, reg, "HeadPart", "GetValidRaces", 0, SKSE_TYPE_TYPED_MARKER(0x5B), 0, NULL, fn_HeadPart_GetValidRaces);
        reg_pfn(c, reg, "HeadPart", "HasExtraPart", 0, SKSE_VM_BOOL, 1, a_t0c, fn_HeadPart_HasExtraPart);
        reg_pfn(c, reg, "HeadPart", "IsExtraPart", 0, SKSE_VM_BOOL, 0, NULL, fn_HeadPart_IsExtraPart);
        reg_pfn(c, reg, "HeadPart", "SetValidRaces", 0, SKSE_VM_NONE, 1, a_t5b, fn_HeadPart_SetValidRaces);
    }
    { // ---- Ingredient (1) ----
        uint32_t a_i[] = { SKSE_VM_INT };
        reg_pfn(c, reg, "Ingredient", "GetIsNthEffectKnown", 0, SKSE_VM_BOOL, 1, a_i, fn_Ingredient_GetIsNthEffectKnown);
    }
    { // ---- LeveledActor (2) ----
        uint32_t a_i_i[] = { SKSE_VM_INT, SKSE_VM_INT };
        reg_pfn(c, reg, "LeveledActor", "SetNthCount", 0, SKSE_VM_NONE, 2, a_i_i, fn_LeveledActor_SetNthCount);
        reg_pfn(c, reg, "LeveledActor", "SetNthLevel", 0, SKSE_VM_NONE, 2, a_i_i, fn_LeveledActor_SetNthLevel);
    }
    { // ---- LeveledItem (4) ----
        uint32_t a_i_i[] = { SKSE_VM_INT, SKSE_VM_INT };
        uint32_t a_t09[] = { SKSE_TYPE_TYPED_MARKER(0x09) };
        reg_pfn(c, reg, "LeveledItem", "GetChanceGlobal", 0, SKSE_TYPE_TYPED_MARKER(0x09), 0, NULL, fn_LeveledItem_GetChanceGlobal);
        reg_pfn(c, reg, "LeveledItem", "SetChanceGlobal", 0, SKSE_VM_NONE, 1, a_t09, fn_LeveledItem_SetChanceGlobal);
        reg_pfn(c, reg, "LeveledItem", "SetNthCount", 0, SKSE_VM_NONE, 2, a_i_i, fn_LeveledItem_SetNthCount);
        reg_pfn(c, reg, "LeveledItem", "SetNthLevel", 0, SKSE_VM_NONE, 2, a_i_i, fn_LeveledItem_SetNthLevel);
    }
    { // ---- LeveledSpell (1) ----
        uint32_t a_i_i[] = { SKSE_VM_INT, SKSE_VM_INT };
        reg_pfn(c, reg, "LeveledSpell", "SetNthLevel", 0, SKSE_VM_NONE, 2, a_i_i, fn_LeveledSpell_SetNthLevel);
    }
    { // ---- Outfit (2) ----
        uint32_t a_i[] = { SKSE_VM_INT };
        reg_pfn(c, reg, "Outfit", "GetNthPart", 0, SKSE_TYPE_FORM_MARKER, 1, a_i, fn_Outfit_GetNthPart);
        reg_pfn(c, reg, "Outfit", "GetNumParts", 0, SKSE_VM_INT, 0, NULL, fn_Outfit_GetNumParts);
    }
    { // ---- Potion (3) ----
        reg_pfn(c, reg, "Potion", "GetUseSound", 0, SKSE_TYPE_TYPED_MARKER(0x80), 0, NULL, fn_Potion_GetUseSound);
        reg_pfn(c, reg, "Potion", "IsFood", 0, SKSE_VM_BOOL, 0, NULL, fn_Potion_IsFood);
        reg_pfn(c, reg, "Potion", "IsPoison", 0, SKSE_VM_BOOL, 0, NULL, fn_Potion_IsPoison);
    }
    { // ---- Scroll (4) ----
        uint32_t a_t78[] = { SKSE_TYPE_TYPED_MARKER(0x78) };
        reg_pfn(c, reg, "Scroll", "GetCastTime", 0, SKSE_VM_FLOAT, 0, NULL, fn_Scroll_GetCastTime);
        reg_pfn(c, reg, "Scroll", "GetEquipType", 0, SKSE_TYPE_TYPED_MARKER(0x78), 0, NULL, fn_Scroll_GetEquipType);
        reg_pfn(c, reg, "Scroll", "GetPerk", 0, SKSE_TYPE_TYPED_MARKER(0x5C), 0, NULL, fn_Scroll_GetPerk);
        reg_pfn(c, reg, "Scroll", "SetEquipType", 0, SKSE_VM_NONE, 1, a_t78, fn_Scroll_SetEquipType);
    }
    { // ---- Shout (6) ----
        uint32_t a_i[] = { SKSE_VM_INT };
        uint32_t a_i_f[] = { SKSE_VM_INT, SKSE_VM_FLOAT };
        uint32_t a_i_t16[] = { SKSE_VM_INT, SKSE_TYPE_TYPED_MARKER(0x16) };
        uint32_t a_i_t76[] = { SKSE_VM_INT, SKSE_TYPE_TYPED_MARKER(0x76) };
        reg_pfn(c, reg, "Shout", "GetNthRecoveryTime", 0, SKSE_VM_FLOAT, 1, a_i, fn_Shout_GetNthRecoveryTime);
        reg_pfn(c, reg, "Shout", "GetNthSpell", 0, SKSE_TYPE_TYPED_MARKER(0x16), 1, a_i, fn_Shout_GetNthSpell);
        reg_pfn(c, reg, "Shout", "GetNthWordOfPower", 0, SKSE_TYPE_TYPED_MARKER(0x76), 1, a_i, fn_Shout_GetNthWordOfPower);
        reg_pfn(c, reg, "Shout", "SetNthRecoveryTime", 0, SKSE_VM_NONE, 2, a_i_f, fn_Shout_SetNthRecoveryTime);
        reg_pfn(c, reg, "Shout", "SetNthSpell", 0, SKSE_VM_NONE, 2, a_i_t16, fn_Shout_SetNthSpell);
        reg_pfn(c, reg, "Shout", "SetNthWordOfPower", 0, SKSE_VM_NONE, 2, a_i_t76, fn_Shout_SetNthWordOfPower);
    }
    { // ---- Sound (1) ----
        reg_pfn(c, reg, "Sound", "GetDescriptor", 0, SKSE_TYPE_TYPED_MARKER(0x80), 0, NULL, fn_Sound_GetDescriptor);
    }
    { // ---- SoundDescriptor (8) ----
        uint32_t a_f[] = { SKSE_VM_FLOAT };
        uint32_t a_i[] = { SKSE_VM_INT };
        reg_pfn(c, reg, "SoundDescriptor", "GetDecibelAttenuation", 0, SKSE_VM_FLOAT, 0, NULL, fn_SoundDescriptor_GetDecibelAttenuation);
        reg_pfn(c, reg, "SoundDescriptor", "GetDecibelVariance", 0, SKSE_VM_INT, 0, NULL, fn_SoundDescriptor_GetDecibelVariance);
        reg_pfn(c, reg, "SoundDescriptor", "GetFrequencyShift", 0, SKSE_VM_INT, 0, NULL, fn_SoundDescriptor_GetFrequencyShift);
        reg_pfn(c, reg, "SoundDescriptor", "GetFrequencyVariance", 0, SKSE_VM_INT, 0, NULL, fn_SoundDescriptor_GetFrequencyVariance);
        reg_pfn(c, reg, "SoundDescriptor", "SetDecibelAttenuation", 0, SKSE_VM_NONE, 1, a_f, fn_SoundDescriptor_SetDecibelAttenuation);
        reg_pfn(c, reg, "SoundDescriptor", "SetDecibelVariance", 0, SKSE_VM_NONE, 1, a_i, fn_SoundDescriptor_SetDecibelVariance);
        reg_pfn(c, reg, "SoundDescriptor", "SetFrequencyShift", 0, SKSE_VM_NONE, 1, a_i, fn_SoundDescriptor_SetFrequencyShift);
        reg_pfn(c, reg, "SoundDescriptor", "SetFrequencyVariance", 0, SKSE_VM_NONE, 1, a_i, fn_SoundDescriptor_SetFrequencyVariance);
    }
    { // ---- SoulGem (2) ----
        reg_pfn(c, reg, "SoulGem", "GetGemSize", 0, SKSE_VM_INT, 0, NULL, fn_SoulGem_GetGemSize);
        reg_pfn(c, reg, "SoulGem", "GetSoulSize", 0, SKSE_VM_INT, 0, NULL, fn_SoulGem_GetSoulSize);
    }
    { // ---- Spell (6) ----
        uint32_t a_t3e[] = { SKSE_TYPE_TYPED_MARKER(0x3E) };
        uint32_t a_t78[] = { SKSE_TYPE_TYPED_MARKER(0x78) };
        reg_pfn(c, reg, "Spell", "GetCastTime", 0, SKSE_VM_FLOAT, 0, NULL, fn_Spell_GetCastTime);
        reg_pfn(c, reg, "Spell", "GetEffectiveMagickaCost", 0, SKSE_VM_INT, 1, a_t3e, fn_Spell_GetEffectiveMagickaCost);
        reg_pfn(c, reg, "Spell", "GetEquipType", 0, SKSE_TYPE_TYPED_MARKER(0x78), 0, NULL, fn_Spell_GetEquipType);
        reg_pfn(c, reg, "Spell", "GetMagickaCost", 0, SKSE_VM_INT, 0, NULL, fn_Spell_GetMagickaCost);
        reg_pfn(c, reg, "Spell", "GetPerk", 0, SKSE_TYPE_TYPED_MARKER(0x5C), 0, NULL, fn_Spell_GetPerk);
        reg_pfn(c, reg, "Spell", "SetEquipType", 0, SKSE_VM_NONE, 1, a_t78, fn_Spell_SetEquipType);
    }
    { // ---- TextureSet (3) ----
        uint32_t a_i[] = { SKSE_VM_INT };
        uint32_t a_i_s[] = { SKSE_VM_INT, SKSE_VM_STRING };
        reg_pfn(c, reg, "TextureSet", "GetNthTexturePath", 0, SKSE_VM_STRING, 1, a_i, fn_TextureSet_GetNthTexturePath);
        reg_pfn(c, reg, "TextureSet", "GetNumTexturePaths", 0, SKSE_VM_INT, 0, NULL, fn_TextureSet_GetNumTexturePaths);
        reg_pfn(c, reg, "TextureSet", "SetNthTexturePath", 0, SKSE_VM_NONE, 2, a_i_s, fn_TextureSet_SetNthTexturePath);
    }
    { // ---- TreeObject (4) ----
        uint32_t a_F[] = { SKSE_TYPE_FORM_MARKER };
        uint32_t a_t80[] = { SKSE_TYPE_TYPED_MARKER(0x80) };
        reg_pfn(c, reg, "TreeObject", "GetHarvestSound", 0, SKSE_TYPE_TYPED_MARKER(0x80), 0, NULL, fn_TreeObject_GetHarvestSound);
        reg_pfn(c, reg, "TreeObject", "GetIngredient", 0, SKSE_TYPE_FORM_MARKER, 0, NULL, fn_TreeObject_GetIngredient);
        reg_pfn(c, reg, "TreeObject", "SetHarvestSound", 0, SKSE_VM_NONE, 1, a_t80, fn_TreeObject_SetHarvestSound);
        reg_pfn(c, reg, "TreeObject", "SetIngredient", 0, SKSE_VM_NONE, 1, a_F, fn_TreeObject_SetIngredient);
    }
    { // ---- Weapon (23) ----
        uint32_t a_b[] = { SKSE_VM_BOOL };
        uint32_t a_f[] = { SKSE_VM_FLOAT };
        uint32_t a_i[] = { SKSE_VM_INT };
        uint32_t a_s[] = { SKSE_VM_STRING };
        uint32_t a_t16[] = { SKSE_TYPE_TYPED_MARKER(0x16) };
        uint32_t a_t22[] = { SKSE_TYPE_TYPED_MARKER(0x22) };
        uint32_t a_t78[] = { SKSE_TYPE_TYPED_MARKER(0x78) };
        reg_pfn(c, reg, "Weapon", "GetCritEffect", 0, SKSE_TYPE_TYPED_MARKER(0x16), 0, NULL, fn_Weapon_GetCritEffect);
        reg_pfn(c, reg, "Weapon", "GetCritEffectOnDeath", 0, SKSE_VM_BOOL, 0, NULL, fn_Weapon_GetCritEffectOnDeath);
        reg_pfn(c, reg, "Weapon", "GetCritMultiplier", 0, SKSE_VM_FLOAT, 0, NULL, fn_Weapon_GetCritMultiplier);
        reg_pfn(c, reg, "Weapon", "GetEnchantmentValue", 0, SKSE_VM_INT, 0, NULL, fn_Weapon_GetEnchantmentValue);
        reg_pfn(c, reg, "Weapon", "GetEquipType", 0, SKSE_TYPE_TYPED_MARKER(0x78), 0, NULL, fn_Weapon_GetEquipType);
        reg_pfn(c, reg, "Weapon", "GetEquippedModel", 0, SKSE_TYPE_TYPED_MARKER(0x22), 0, NULL, fn_Weapon_GetEquippedModel);
        reg_pfn(c, reg, "Weapon", "GetIconPath", 0, SKSE_VM_STRING, 0, NULL, fn_Weapon_GetIconPath);
        reg_pfn(c, reg, "Weapon", "GetMessageIconPath", 0, SKSE_VM_STRING, 0, NULL, fn_Weapon_GetMessageIconPath);
        reg_pfn(c, reg, "Weapon", "GetModelPath", 0, SKSE_VM_STRING, 0, NULL, fn_Weapon_GetModelPath);
        reg_pfn(c, reg, "Weapon", "GetResist", 0, SKSE_VM_STRING, 0, NULL, fn_Weapon_GetResist);
        reg_pfn(c, reg, "Weapon", "GetSkill", 0, SKSE_VM_STRING, 0, NULL, fn_Weapon_GetSkill);
        reg_pfn(c, reg, "Weapon", "GetTemplate", 0, SKSE_TYPE_TYPED_MARKER(0x29), 0, NULL, fn_Weapon_GetTemplate);
        reg_pfn(c, reg, "Weapon", "SetCritEffect", 0, SKSE_VM_NONE, 1, a_t16, fn_Weapon_SetCritEffect);
        reg_pfn(c, reg, "Weapon", "SetCritEffectOnDeath", 0, SKSE_VM_NONE, 1, a_b, fn_Weapon_SetCritEffectOnDeath);
        reg_pfn(c, reg, "Weapon", "SetCritMultiplier", 0, SKSE_VM_NONE, 1, a_f, fn_Weapon_SetCritMultiplier);
        reg_pfn(c, reg, "Weapon", "SetEnchantmentValue", 0, SKSE_VM_NONE, 1, a_i, fn_Weapon_SetEnchantmentValue);
        reg_pfn(c, reg, "Weapon", "SetEquipType", 0, SKSE_VM_NONE, 1, a_t78, fn_Weapon_SetEquipType);
        reg_pfn(c, reg, "Weapon", "SetEquippedModel", 0, SKSE_VM_NONE, 1, a_t22, fn_Weapon_SetEquippedModel);
        reg_pfn(c, reg, "Weapon", "SetIconPath", 0, SKSE_VM_NONE, 1, a_s, fn_Weapon_SetIconPath);
        reg_pfn(c, reg, "Weapon", "SetMessageIconPath", 0, SKSE_VM_NONE, 1, a_s, fn_Weapon_SetMessageIconPath);
        reg_pfn(c, reg, "Weapon", "SetModelPath", 0, SKSE_VM_NONE, 1, a_s, fn_Weapon_SetModelPath);
        reg_pfn(c, reg, "Weapon", "SetResist", 0, SKSE_VM_NONE, 1, a_s, fn_Weapon_SetResist);
        reg_pfn(c, reg, "Weapon", "SetSkill", 0, SKSE_VM_NONE, 1, a_s, fn_Weapon_SetSkill);
    }
    { // ---- Weather (5) ----
        uint32_t a_b_i[] = { SKSE_VM_BOOL, SKSE_VM_INT };
        reg_pfn(c, reg, "Weather", "GetFogDistance", 0, SKSE_VM_FLOAT, 2, a_b_i, fn_Weather_GetFogDistance);
        reg_pfn(c, reg, "Weather", "GetSunDamage", 0, SKSE_VM_FLOAT, 0, NULL, fn_Weather_GetSunDamage);
        reg_pfn(c, reg, "Weather", "GetSunGlare", 0, SKSE_VM_FLOAT, 0, NULL, fn_Weather_GetSunGlare);
        reg_pfn(c, reg, "Weather", "GetWindDirection", 0, SKSE_VM_FLOAT, 0, NULL, fn_Weather_GetWindDirection);
        reg_pfn(c, reg, "Weather", "GetWindDirectionRange", 0, SKSE_VM_FLOAT, 0, NULL, fn_Weather_GetWindDirectionRange);
    }
}
