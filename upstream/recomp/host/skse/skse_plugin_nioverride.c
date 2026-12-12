#include "skse_plugin_nioverride.h"
#include "skse_plugins.h"
#include "skse_papyrus.h"
#include "skse_papyrus_internal.h"
#include "skse_scaleform.h"
#include "skse_cosave.h"
#include "skse_events.h"
#include "skse_guest.h"

#include <ctype.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define NIO_PI                3.14159265358979323846
#define NIO_KEY_MAX           0xFFFFu
#define NIO_INDEX_MAX         0xFFu

#define NIO_FT_TEXTURESET     0x07u
#define NIO_FT_ARMOR          0x1Au
#define NIO_FT_WEAPON         0x29u
#define NIO_FT_OBJREF         0x3Du
#define NIO_FT_CHARACTER      0x3Eu
#define NIO_FT_ARMA           0x66u

#define NIO_PARAM_EMISSIVE_COLOR    0u
#define NIO_PARAM_EMISSIVE_MULT     1u
#define NIO_PARAM_GLOSSINESS        2u
#define NIO_PARAM_SPECULAR_STR      3u
#define NIO_PARAM_LIGHTING1         4u
#define NIO_PARAM_LIGHTING2         5u
#define NIO_PARAM_TEXTURESET        6u
#define NIO_PARAM_TINT_COLOR        7u
#define NIO_PARAM_ALPHA             8u
#define NIO_PARAM_TEXTURE           9u
#define NIO_PARAM_CTRL_START        20u
#define NIO_PARAM_CTRL_END          24u
#define NIO_PARAM_XFORM_START       30u
#define NIO_PARAM_XFORM_SCALE       30u
#define NIO_PARAM_XFORM_POS         31u
#define NIO_PARAM_XFORM_ROT         32u
#define NIO_PARAM_XFORM_END         32u
#define NIO_PARAM_NODE_DEST         40u

#define NIO_TYPE_NONE         0u
#define NIO_TYPE_IDENTIFIER   1u
#define NIO_TYPE_STRING       2u
#define NIO_TYPE_INT          3u
#define NIO_TYPE_FLOAT        4u
#define NIO_TYPE_BOOL         5u

// Verified TESV.exe 1.9.32.0.8 RTTI TypeDescriptors for NiExtraData subclasses
#define TESV_RTTI_NiExtraData         0x01241730u
#define TESV_RTTI_NiStringExtraData   0x012C5DDCu
#define TESV_RTTI_NiFloatExtraData    0x012C78DCu
#define TESV_RTTI_NiIntegerExtraData  0x012C789Cu
#define TESV_RTTI_NiBooleanExtraData  0x012C791Cu
#define TESV_RTTI_NiFloatsExtraData   0x012C74DCu
#define TESV_RTTI_NiIntegersExtraData 0x012C7878u
#define TESV_RTTI_NiStringsExtraData  0x012C5B30u

#define NIAV_LOCAL_TRANSFORM          0x20u
#define NIAV_EXTRA_ARR                0x10u
#define NIAV_EXTRA_LEN                0x14u
#define REF_VT_GET_NI_ROOT_NODE       0x1BCu

// ---- Internal Storage Structures ----

typedef enum {
    NIO_OVR_ARMOR = 0,
    NIO_OVR_NODE,
    NIO_OVR_WEAPON,
    NIO_OVR_SKIN,
} NioOverrideDomain;

typedef struct {
    NioOverrideDomain domain;
    SKSEFormRef ref;
    uint8_t     is_female;
    uint8_t     first_person;
    SKSEFormRef armor;
    SKSEFormRef addon;
    SKSEFormRef weapon;
    uint32_t    slot_mask;
    char        node[128];
    uint16_t    key;
    int8_t      index;
    uint8_t     val_type;
    union {
        int32_t     i32;
        uint32_t    u32;
        float       f32;
        uint8_t     b;
    } v;
    char       *str;
    SKSEFormRef tex_set;
} NioOverrideEntry;

typedef struct {
    SKSEFormRef ref;
    uint8_t     first_person;
    uint8_t     is_female;
    char        node[128];
    char        key[128];
    uint8_t     has_pos;
    uint8_t     has_scale;
    uint8_t     has_rot;
    uint8_t     has_dest;
    float       pos[3];
    float       scale;
    float       rot[9]; // row-major 3x3
    char        dest[128];
} NioTransformEntry;

typedef struct {
    uint32_t form_id;
    uint8_t  first_person;
    char     node[128];
    float    pos[3];
    float    scale;
    float    rot[9];
} NioBaseTransform;

typedef struct {
    SKSEFormRef ref;
    char        morph[128];
    char        key[128];
    float       value;
} NioBodyMorphEntry;

typedef struct {
    SKSEFormRef ref;
} NioOverlayEntry;

typedef struct {
    uint32_t    unique_id;
    SKSEFormRef owner;
    SKSEFormRef item;
    uint32_t    weapon_slot;
    uint32_t    slot_mask;
    uint8_t     is_self_obj;
} NioUniqueItem;

typedef struct {
    uint32_t unique_id;
    int32_t  mask_index;
    uint32_t color;
} NioItemDyeEntry;

typedef struct {
    SKSEFormRef form;
    uint32_t    color;
} NioFormDyeEntry;

static pthread_mutex_t g_nio_lock = PTHREAD_MUTEX_INITIALIZER;

static uint32_t g_num_body_overlays       = 3u;
static uint32_t g_num_hand_overlays       = 3u;
static uint32_t g_num_feet_overlays       = 3u;
static uint32_t g_num_face_overlays       = 3u;
static uint32_t g_num_spell_body_overlays = 1u;
static uint32_t g_num_spell_hand_overlays = 1u;
static uint32_t g_num_spell_feet_overlays = 1u;
static uint32_t g_num_spell_face_overlays = 1u;
static int      g_player_only             = 1;
static int      g_tint_cache_enabled      = 0;

static NioOverrideEntry  *g_overrides = NULL;
static size_t             g_override_count = 0, g_override_cap = 0;

static NioTransformEntry *g_transforms = NULL;
static size_t             g_transform_count = 0, g_transform_cap = 0;

static NioBaseTransform  *g_base_xforms = NULL;
static size_t             g_base_xform_count = 0, g_base_xform_cap = 0;

static NioBodyMorphEntry *g_morphs = NULL;
static size_t             g_morph_count = 0, g_morph_cap = 0;

static NioOverlayEntry   *g_overlays = NULL;
static size_t             g_overlay_count = 0, g_overlay_cap = 0;

static NioUniqueItem     *g_unique_items = NULL;
static size_t             g_unique_count = 0, g_unique_cap = 0;
static uint32_t           g_next_unique_id = 1u;

static NioItemDyeEntry   *g_item_dyes = NULL;
static size_t             g_item_dye_count = 0, g_item_dye_cap = 0;

static NioFormDyeEntry   *g_form_dyes = NULL;
static size_t             g_form_dye_count = 0, g_form_dye_cap = 0;

// ---- Small Helpers ----

static char *nio_strdup(const char *s) {
    if (!s) s = "";
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1u);
    if (p) memcpy(p, s, n + 1u);
    return p;
}

static int nio_valid_ptr(uint32_t p) {
    return skse_valid_ptr(p);
}

static float nio_rd_f32(uint32_t addr) {
    uint32_t bits = G32(addr);
    float f = 0.0f;
    memcpy(&f, &bits, 4);
    return f;
}

static void nio_wr_f32(uint32_t addr, float v) {
    uint32_t bits = 0u;
    memcpy(&bits, &v, 4);
    P32(addr, bits);
}

static void nio_rot_identity(float m[9]) {
    memset(m, 0, sizeof(float) * 9u);
    m[0] = 1.0f; m[4] = 1.0f; m[8] = 1.0f;
}

static int nio_is_index_valid(uint32_t key) {
    return (key >= NIO_PARAM_CTRL_START && key <= NIO_PARAM_CTRL_END) ||
           key == NIO_PARAM_TEXTURE ||
           (key >= NIO_PARAM_XFORM_START && key <= NIO_PARAM_XFORM_END);
}

static int8_t nio_norm_index(uint32_t key, uint32_t index) {
    if (!nio_is_index_valid(key)) return (int8_t)(uint8_t)NIO_INDEX_MAX;
    if (index > NIO_INDEX_MAX) return (int8_t)(uint8_t)NIO_INDEX_MAX;
    return (int8_t)(uint8_t)index;
}

// Verified TESNPC::GetSex() @ 0x0055B510 reads (MEM[npc+0x24] & 1).
static int nio_actor_is_female(CPU *c, uint32_t ref_ptr) {
    (void)c;
    if (!nio_valid_ptr(ref_ptr)) return 0;
    uint8_t ft = MEM[ref_ptr + 0x12u];
    uint32_t base = 0u;
    if (ft == NIO_FT_CHARACTER) {
        base = G32(ref_ptr + 0x24u);
    } else if (ft == 0x2Bu) {
        base = ref_ptr;
    }
    if (!nio_valid_ptr(base) || MEM[base + 0x12u] != 0x2Bu) return 0;
    return (MEM[base + 0x24u] & 1u) != 0 ? 1 : 0;
}

static void nio_override_free_fields(NioOverrideEntry *e) {
    free(e->str);
    e->str = NULL;
}

void skse_plugin_nioverride_reset(void) {
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_override_count; i++) nio_override_free_fields(&g_overrides[i]);
    free(g_overrides);     g_overrides = NULL;     g_override_count = g_override_cap = 0;
    free(g_transforms);    g_transforms = NULL;    g_transform_count = g_transform_cap = 0;
    free(g_base_xforms);   g_base_xforms = NULL;   g_base_xform_count = g_base_xform_cap = 0;
    free(g_morphs);        g_morphs = NULL;        g_morph_count = g_morph_cap = 0;
    free(g_overlays);      g_overlays = NULL;      g_overlay_count = g_overlay_cap = 0;
    free(g_unique_items);  g_unique_items = NULL;  g_unique_count = g_unique_cap = 0;
    g_next_unique_id = 1u;
    free(g_item_dyes);     g_item_dyes = NULL;     g_item_dye_count = g_item_dye_cap = 0;
    free(g_form_dyes);     g_form_dyes = NULL;     g_form_dye_count = g_form_dye_cap = 0;
    g_tint_cache_enabled = 0;
    pthread_mutex_unlock(&g_nio_lock);
}

// ---- Math: NiMatrix33 / NiTransform (matching skse_papyrus_p4c.c + RaceMenu NiOverride) ----

static void nio_euler_to_mat(float h_deg, float a_deg, float b_deg, float m[9]) {
    const double d2r = NIO_PI / 180.0;
    float rx = (float)(h_deg * d2r);
    float ry = (float)(a_deg * d2r);
    float rz = (float)(b_deg * d2r);
    float cx = cosf(rx), sx = sinf(rx);
    float cy = cosf(ry), sy = sinf(ry);
    float cz = cosf(rz), sz = sinf(rz);
    m[0] = cy * cz;                  m[1] = -cy * sz;                 m[2] = sy;
    m[3] = sx * sy * cz + cx * sz;   m[4] = -sx * sy * sz + cx * cz;  m[5] = -sx * cy;
    m[6] = -cx * sy * cz + sx * sz;  m[7] = cx * sy * sz + sx * cz;   m[8] = cx * cy;
}

static void nio_mat_to_euler(const float m[9], float out_deg[3]) {
    float r00 = m[0], r01 = m[1], r02 = m[2];
    float r10 = m[3], r11 = m[4], r12 = m[5];
    float r22 = m[8];
    float rx, ry, rz;
    if (r02 < 1.0f) {
        if (r02 > -1.0f) {
            ry = asinf(r02);
            rx = atan2f(-r12, r22);
            rz = atan2f(-r01, r00);
        } else {
            ry = -(float)(NIO_PI * 0.5);
            rx = -atan2f(r10, r11);
            rz = 0.0f;
        }
    } else {
        ry = (float)(NIO_PI * 0.5);
        rx = atan2f(r10, r11);
        rz = 0.0f;
    }
    const float r2d = (float)(180.0 / NIO_PI);
    out_deg[0] = rx * r2d;
    out_deg[1] = ry * r2d;
    out_deg[2] = rz * r2d;
}

static void nio_xform_mul(const float r1[9], const float p1[3], float s1,
                          const float r2[9], const float p2[3], float s2,
                          float rout[9], float pout[3], float *sout) {
    float r[9];
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            r[i * 3 + j] = r1[i * 3 + 0] * r2[0 * 3 + j] +
                           r1[i * 3 + 1] * r2[1 * 3 + j] +
                           r1[i * 3 + 2] * r2[2 * 3 + j];
        }
    }
    float p[3];
    for (int i = 0; i < 3; i++) {
        p[i] = p1[i] + s1 * (r1[i * 3 + 0] * p2[0] + r1[i * 3 + 1] * p2[1] + r1[i * 3 + 2] * p2[2]);
    }
    memcpy(rout, r, sizeof(r));
    memcpy(pout, p, sizeof(p));
    *sout = s1 * s2;
}

// ---- Override Storage Operations ----

static int nio_override_matches(const NioOverrideEntry *e, NioOverrideDomain dom,
                                const SKSEFormRef *ref, uint8_t fem, uint8_t fp,
                                const SKSEFormRef *arm, const SKSEFormRef *add,
                                const SKSEFormRef *weap, uint32_t slot_mask,
                                const char *node, uint16_t key, int8_t index) {
    if (e->domain != dom) return 0;
    if (!skse_formref_equal(&e->ref, ref)) return 0;
    if (e->is_female != fem) return 0;
    if (e->key != key || e->index != index) return 0;
    if (dom == NIO_OVR_ARMOR) {
        return skse_formref_equal(&e->armor, arm) &&
               skse_formref_equal(&e->addon, add) &&
               strcasecmp(e->node, node ? node : "") == 0;
    } else if (dom == NIO_OVR_NODE) {
        return strcasecmp(e->node, node ? node : "") == 0;
    } else if (dom == NIO_OVR_WEAPON) {
        return e->first_person == fp &&
               skse_formref_equal(&e->weapon, weap) &&
               strcasecmp(e->node, node ? node : "") == 0;
    } else { // NIO_OVR_SKIN
        return e->first_person == fp && e->slot_mask == slot_mask;
    }
}

static NioOverrideEntry *nio_find_override_locked(NioOverrideDomain dom,
                                                  const SKSEFormRef *ref, uint8_t fem, uint8_t fp,
                                                  const SKSEFormRef *arm, const SKSEFormRef *add,
                                                  const SKSEFormRef *weap, uint32_t slot_mask,
                                                  const char *node, uint16_t key, int8_t index) {
    for (size_t i = 0; i < g_override_count; i++) {
        if (nio_override_matches(&g_overrides[i], dom, ref, fem, fp, arm, add, weap,
                                 slot_mask, node, key, index)) {
            return &g_overrides[i];
        }
    }
    return NULL;
}

static NioOverrideEntry *nio_upsert_override_locked(NioOverrideDomain dom,
                                                    const SKSEFormRef *ref, uint8_t fem, uint8_t fp,
                                                    const SKSEFormRef *arm, const SKSEFormRef *add,
                                                    const SKSEFormRef *weap, uint32_t slot_mask,
                                                    const char *node, uint16_t key, int8_t index) {
    NioOverrideEntry *e = nio_find_override_locked(dom, ref, fem, fp, arm, add, weap, slot_mask, node, key, index);
    if (e) {
        nio_override_free_fields(e);
        e->val_type = NIO_TYPE_NONE;
        memset(&e->v, 0, sizeof(e->v));
        memset(&e->tex_set, 0, sizeof(e->tex_set));
        return e;
    }
    if (g_override_count == g_override_cap) {
        size_t ncap = g_override_cap ? g_override_cap * 2u : 32u;
        NioOverrideEntry *arr = (NioOverrideEntry *)realloc(g_overrides, ncap * sizeof(*arr));
        if (!arr) return NULL;
        g_overrides = arr;
        g_override_cap = ncap;
    }
    e = &g_overrides[g_override_count++];
    memset(e, 0, sizeof(*e));
    e->domain = dom;
    e->ref = *ref;
    e->is_female = fem;
    e->first_person = fp;
    if (arm) e->armor = *arm;
    if (add) e->addon = *add;
    if (weap) e->weapon = *weap;
    e->slot_mask = slot_mask;
    snprintf(e->node, sizeof(e->node), "%s", node ? node : "");
    e->key = key;
    e->index = index;
    return e;
}

static int nio_pack_override_variant(NioOverrideEntry *e, uint32_t key, uint8_t req_type,
                                     float fval, uint32_t uval, int bval, const char *sval,
                                     uint32_t tset_ptr) {
    if (key > NIO_KEY_MAX) return 0;
    if (req_type == NIO_TYPE_FLOAT) {
        switch (key) {
        case NIO_PARAM_EMISSIVE_MULT: case NIO_PARAM_GLOSSINESS:
        case NIO_PARAM_SPECULAR_STR:  case NIO_PARAM_LIGHTING1:
        case NIO_PARAM_LIGHTING2:     case NIO_PARAM_ALPHA:
        case 20u: case 21u: case 22u: case 23u: case 24u:
        case NIO_PARAM_XFORM_SCALE:   case NIO_PARAM_XFORM_POS:
        case NIO_PARAM_XFORM_ROT:
            e->val_type = NIO_TYPE_FLOAT;
            e->v.f32 = fval;
            return 1;
        default:
            return 0;
        }
    } else if (req_type == NIO_TYPE_INT) {
        switch (key) {
        case NIO_PARAM_EMISSIVE_COLOR:
        case NIO_PARAM_TINT_COLOR:
            e->val_type = NIO_TYPE_INT;
            e->v.u32 = uval;
            return 1;
        default:
            return 0;
        }
    } else if (req_type == NIO_TYPE_BOOL) {
        e->val_type = NIO_TYPE_BOOL;
        e->v.b = bval ? 1u : 0u;
        return 1;
    } else if (req_type == NIO_TYPE_STRING) {
        if (key != NIO_PARAM_TEXTURE && key != NIO_PARAM_NODE_DEST) return 0;
        e->val_type = NIO_TYPE_STRING;
        e->str = nio_strdup(sval ? sval : "");
        return e->str != NULL;
    } else if (req_type == NIO_TYPE_IDENTIFIER) {
        if (key != NIO_PARAM_TEXTURESET) return 0;
        e->val_type = NIO_TYPE_IDENTIFIER;
        e->tex_set = skse_formref_from_ptr(tset_ptr);
        return 1;
    }
    return 0;
}

static float nio_unpack_float(const NioOverrideEntry *e) {
    if (!e) return 0.0f;
    if (e->val_type == NIO_TYPE_FLOAT) return e->v.f32;
    if (e->val_type == NIO_TYPE_INT)   return (float)e->v.i32;
    if (e->val_type == NIO_TYPE_BOOL)  return e->v.b ? 1.0f : 0.0f;
    return 0.0f;
}

static uint32_t nio_unpack_int(const NioOverrideEntry *e) {
    if (!e) return 0u;
    if (e->val_type == NIO_TYPE_INT)   return e->v.u32;
    if (e->val_type == NIO_TYPE_FLOAT) return (uint32_t)(int32_t)e->v.f32;
    if (e->val_type == NIO_TYPE_BOOL)  return e->v.b ? 1u : 0u;
    return 0u;
}

static int nio_unpack_bool(const NioOverrideEntry *e) {
    if (!e) return 0;
    if (e->val_type == NIO_TYPE_BOOL)  return e->v.b != 0;
    if (e->val_type == NIO_TYPE_INT)   return e->v.u32 != 0u;
    if (e->val_type == NIO_TYPE_FLOAT) return e->v.f32 != 0.0f;
    return 0;
}

static const char *nio_unpack_str(const NioOverrideEntry *e) {
    if (!e || e->val_type != NIO_TYPE_STRING || !e->str) return "";
    return e->str;
}

static uint32_t nio_unpack_texset(CPU *c, const NioOverrideEntry *e) {
    if (!e || e->val_type != NIO_TYPE_IDENTIFIER) return 0u;
    uint32_t ptr = skse_formref_resolve_ptr(c, &e->tex_set);
    return (nio_valid_ptr(ptr) && MEM[ptr + 0x12u] == NIO_FT_TEXTURESET) ? ptr : 0u;
}

static void nio_apply_node_variant_live(CPU *c, uint32_t ref_ptr, const char *node_name,
                                        const NioOverrideEntry *e) {
    if (!c || !MEM || !nio_valid_ptr(ref_ptr) || !node_name || !e) return;
    if (e->key == NIO_PARAM_TEXTURESET) {
        uint32_t tset = nio_unpack_texset(c, e);
        if (!tset) return;
        for (int fp = 0; fp <= 1; fp++) {
            uint32_t node = skse_ni_find_node(c, ref_ptr, node_name, fp);
            if (node) skse_ni_apply_texture_set(c, node, tset);
        }
    }
}

// Generic Add / Has / Get helpers across all 4 override domains
static void nio_add_override_common(PapyrusCtx *ctx, NioOverrideDomain dom, uint8_t req_type) {
    uint32_t ref_ptr = skse_ctx_form(ctx, 0);
    if (!nio_valid_ptr(ref_ptr)) return;

    int a = 1;
    uint8_t is_female = skse_ctx_bool(ctx, a++, 0) ? 1u : 0u;
    uint8_t fp = 0u;
    uint32_t arm_ptr = 0u, add_ptr = 0u, weap_ptr = 0u, slot_mask = 0u;
    const char *node = "";

    if (dom == NIO_OVR_ARMOR) {
        arm_ptr = skse_ctx_form(ctx, a++);
        add_ptr = skse_ctx_form(ctx, a++);
        node    = skse_ctx_str(ctx, a++);
        if (!nio_valid_ptr(arm_ptr) || MEM[arm_ptr + 0x12u] != NIO_FT_ARMOR) return;
        if (!nio_valid_ptr(add_ptr) || MEM[add_ptr + 0x12u] != NIO_FT_ARMA) return;
    } else if (dom == NIO_OVR_NODE) {
        node = skse_ctx_str(ctx, a++);
    } else if (dom == NIO_OVR_WEAPON) {
        fp       = skse_ctx_bool(ctx, a++, 0) ? 1u : 0u;
        weap_ptr = skse_ctx_form(ctx, a++);
        node     = skse_ctx_str(ctx, a++);
        if (!nio_valid_ptr(weap_ptr) || MEM[weap_ptr + 0x12u] != NIO_FT_WEAPON) return;
    } else {
        fp        = skse_ctx_bool(ctx, a++, 0) ? 1u : 0u;
        slot_mask = (uint32_t)skse_ctx_int(ctx, a++, 0);
        if (slot_mask == 0u) return;
    }

    int32_t key_i = skse_ctx_int(ctx, a++, -1);
    int32_t idx_i = skse_ctx_int(ctx, a++, -1);
    if (key_i < 0 || (uint32_t)key_i > NIO_KEY_MAX) return;
    uint32_t key = (uint32_t)key_i;
    int8_t idx = nio_norm_index(key, (uint32_t)idx_i);

    float fval = 0.0f;
    uint32_t uval = 0u;
    int bval = 0;
    const char *sval = "";
    uint32_t tset = 0u;
    if (req_type == NIO_TYPE_FLOAT)           fval = skse_ctx_float(ctx, a++, 0.0f);
    else if (req_type == NIO_TYPE_INT)        uval = (uint32_t)skse_ctx_int(ctx, a++, 0);
    else if (req_type == NIO_TYPE_BOOL)       bval = skse_ctx_bool(ctx, a++, 0);
    else if (req_type == NIO_TYPE_STRING)     sval = skse_ctx_str(ctx, a++);
    else if (req_type == NIO_TYPE_IDENTIFIER) tset = skse_ctx_form(ctx, a++);

    int persist = skse_ctx_bool(ctx, a++, 1);

    NioOverrideEntry temp;
    memset(&temp, 0, sizeof(temp));
    if (!nio_pack_override_variant(&temp, key, req_type, fval, uval, bval, sval, tset)) {
        nio_override_free_fields(&temp);
        return;
    }
    temp.key = (uint16_t)key;
    temp.index = idx;

    if (persist) {
        SKSEFormRef r_ref = skse_formref_from_ptr(ref_ptr);
        SKSEFormRef r_arm = skse_formref_from_ptr(arm_ptr);
        SKSEFormRef r_add = skse_formref_from_ptr(add_ptr);
        SKSEFormRef r_wpn = skse_formref_from_ptr(weap_ptr);

        pthread_mutex_lock(&g_nio_lock);
        NioOverrideEntry *slot = nio_upsert_override_locked(
            dom, &r_ref, is_female, fp, &r_arm, &r_add, &r_wpn, slot_mask, node, (uint16_t)key, idx);
        if (slot) {
            slot->val_type = temp.val_type;
            slot->v = temp.v;
            slot->tex_set = temp.tex_set;
            slot->str = temp.str;
            temp.str = NULL;
        }
        pthread_mutex_unlock(&g_nio_lock);
    }

    if (dom == NIO_OVR_NODE && is_female == (uint8_t)nio_actor_is_female(ctx->c, ref_ptr)) {
        nio_apply_node_variant_live(ctx->c, ref_ptr, node, &temp);
    }
    nio_override_free_fields(&temp);
}

static int nio_parse_lookup_args(PapyrusCtx *ctx, NioOverrideDomain dom, int is_prop,
                                 uint32_t *out_ref, uint8_t *out_fem, uint8_t *out_fp,
                                 uint32_t *out_arm, uint32_t *out_add, uint32_t *out_wpn,
                                 uint32_t *out_mask, const char **out_node,
                                 uint16_t *out_key, int8_t *out_idx) {
    uint32_t ref_ptr = skse_ctx_form(ctx, 0);
    if (!nio_valid_ptr(ref_ptr)) return 0;

    int a = 1;
    uint8_t fem = 0u, fp = 0u;
    if (is_prop) {
        fp  = skse_ctx_bool(ctx, a++, 0) ? 1u : 0u;
        fem = (uint8_t)nio_actor_is_female(ctx->c, ref_ptr);
    } else {
        fem = skse_ctx_bool(ctx, a++, 0) ? 1u : 0u;
    }

    uint32_t arm = 0u, add = 0u, wpn = 0u, mask = 0u;
    const char *node = "";

    if (dom == NIO_OVR_ARMOR) {
        arm  = skse_ctx_form(ctx, a++);
        add  = skse_ctx_form(ctx, a++);
        node = skse_ctx_str(ctx, a++);
        if (!nio_valid_ptr(arm) || !nio_valid_ptr(add)) return 0;
    } else if (dom == NIO_OVR_NODE) {
        node = skse_ctx_str(ctx, a++);
    } else if (dom == NIO_OVR_WEAPON) {
        if (!is_prop) fp = skse_ctx_bool(ctx, a++, 0) ? 1u : 0u;
        wpn  = skse_ctx_form(ctx, a++);
        node = skse_ctx_str(ctx, a++);
        if (!nio_valid_ptr(wpn)) return 0;
    } else {
        if (!is_prop) fp = skse_ctx_bool(ctx, a++, 0) ? 1u : 0u;
        mask = (uint32_t)skse_ctx_int(ctx, a++, 0);
    }

    int32_t key_i = skse_ctx_int(ctx, a++, -1);
    int32_t idx_i = skse_ctx_int(ctx, a++, -1);
    if (key_i < 0 || (uint32_t)key_i > NIO_KEY_MAX) return 0;

    *out_ref  = ref_ptr;
    *out_fem  = fem;
    *out_fp   = fp;
    *out_arm  = arm;
    *out_add  = add;
    *out_wpn  = wpn;
    *out_mask = mask;
    *out_node = node;
    *out_key  = (uint16_t)key_i;
    *out_idx  = nio_norm_index((uint32_t)key_i, (uint32_t)idx_i);
    return 1;
}

static void nio_has_override_common(PapyrusCtx *ctx, NioOverrideDomain dom) {
    uint32_t ref, arm, add, wpn, mask;
    uint8_t fem, fp;
    const char *node = "";
    uint16_t key = 0;
    int8_t idx = -1;
    if (!nio_parse_lookup_args(ctx, dom, 0, &ref, &fem, &fp, &arm, &add, &wpn, &mask, &node, &key, &idx)) {
        skse_ctx_ret_bool(ctx, 0);
        return;
    }
    SKSEFormRef r_ref = skse_formref_from_ptr(ref);
    SKSEFormRef r_arm = skse_formref_from_ptr(arm);
    SKSEFormRef r_add = skse_formref_from_ptr(add);
    SKSEFormRef r_wpn = skse_formref_from_ptr(wpn);
    pthread_mutex_lock(&g_nio_lock);
    int found = nio_find_override_locked(dom, &r_ref, fem, fp, &r_arm, &r_add, &r_wpn, mask, node, key, idx) != NULL;
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_bool(ctx, found);
}

static void nio_get_override_common(PapyrusCtx *ctx, NioOverrideDomain dom, int is_prop, uint8_t want_type) {
    uint32_t ref, arm, add, wpn, mask;
    uint8_t fem, fp;
    const char *node = "";
    uint16_t key = 0;
    int8_t idx = -1;
    int ok = nio_parse_lookup_args(ctx, dom, is_prop, &ref, &fem, &fp, &arm, &add, &wpn, &mask, &node, &key, &idx);

    NioOverrideEntry copy;
    memset(&copy, 0, sizeof(copy));
    int found = 0;
    if (ok) {
        SKSEFormRef r_ref = skse_formref_from_ptr(ref);
        SKSEFormRef r_arm = skse_formref_from_ptr(arm);
        SKSEFormRef r_add = skse_formref_from_ptr(add);
        SKSEFormRef r_wpn = skse_formref_from_ptr(wpn);
        pthread_mutex_lock(&g_nio_lock);
        NioOverrideEntry *e = nio_find_override_locked(dom, &r_ref, fem, fp, &r_arm, &r_add, &r_wpn, mask, node, key, idx);
        if (e) {
            copy = *e;
            copy.str = e->str ? nio_strdup(e->str) : NULL;
            found = 1;
        }
        pthread_mutex_unlock(&g_nio_lock);
    }

    const NioOverrideEntry *ep = found ? &copy : NULL;
    if (want_type == NIO_TYPE_FLOAT)           skse_ctx_ret_float(ctx, nio_unpack_float(ep));
    else if (want_type == NIO_TYPE_INT)        skse_ctx_ret_int(ctx, (int32_t)nio_unpack_int(ep));
    else if (want_type == NIO_TYPE_BOOL)       skse_ctx_ret_bool(ctx, nio_unpack_bool(ep));
    else if (want_type == NIO_TYPE_STRING)     skse_ctx_ret_str(ctx, nio_unpack_str(ep));
    else if (want_type == NIO_TYPE_IDENTIFIER) skse_ctx_ret_form(ctx, nio_unpack_texset(ctx->c, ep));
    nio_override_free_fields(&copy);
}

static void nio_erase_override_if(NioOverrideDomain dom, int use_ref, const SKSEFormRef *ref,
                                  int use_fem, uint8_t fem, int use_fp, uint8_t fp,
                                  int use_arm, const SKSEFormRef *arm,
                                  int use_add, const SKSEFormRef *add,
                                  int use_wpn, const SKSEFormRef *wpn,
                                  int use_mask, uint32_t mask,
                                  int use_node, const char *node,
                                  int use_ki, uint16_t key, int8_t idx) {
    pthread_mutex_lock(&g_nio_lock);
    size_t w = 0u;
    for (size_t i = 0; i < g_override_count; i++) {
        NioOverrideEntry *e = &g_overrides[i];
        int match = (e->domain == dom);
        if (match && use_ref)  match = skse_formref_equal(&e->ref, ref);
        if (match && use_fem)  match = (e->is_female == fem);
        if (match && use_fp)   match = (e->first_person == fp);
        if (match && use_arm)  match = skse_formref_equal(&e->armor, arm);
        if (match && use_add)  match = skse_formref_equal(&e->addon, add);
        if (match && use_wpn)  match = skse_formref_equal(&e->weapon, wpn);
        if (match && use_mask) match = (e->slot_mask == mask);
        if (match && use_node) match = (strcasecmp(e->node, node ? node : "") == 0);
        if (match && use_ki)   match = (e->key == key && e->index == idx);
        if (match) {
            nio_override_free_fields(e);
        } else {
            if (w != i) g_overrides[w] = *e;
            w++;
        }
    }
    g_override_count = w;
    pthread_mutex_unlock(&g_nio_lock);
}

// ---- Overlay Natives ----

static void fn_NiO_GetNumBodyOverlays(PapyrusCtx *ctx)      { skse_ctx_ret_int(ctx, (int32_t)g_num_body_overlays); }
static void fn_NiO_GetNumHandOverlays(PapyrusCtx *ctx)      { skse_ctx_ret_int(ctx, (int32_t)g_num_hand_overlays); }
static void fn_NiO_GetNumFeetOverlays(PapyrusCtx *ctx)      { skse_ctx_ret_int(ctx, (int32_t)g_num_feet_overlays); }
static void fn_NiO_GetNumFaceOverlays(PapyrusCtx *ctx)      { skse_ctx_ret_int(ctx, (int32_t)g_num_face_overlays); }
static void fn_NiO_GetNumSpellBodyOverlays(PapyrusCtx *ctx) { skse_ctx_ret_int(ctx, (int32_t)g_num_spell_body_overlays); }
static void fn_NiO_GetNumSpellHandOverlays(PapyrusCtx *ctx) { skse_ctx_ret_int(ctx, (int32_t)g_num_spell_hand_overlays); }
static void fn_NiO_GetNumSpellFeetOverlays(PapyrusCtx *ctx) { skse_ctx_ret_int(ctx, (int32_t)g_num_spell_feet_overlays); }
static void fn_NiO_GetNumSpellFaceOverlays(PapyrusCtx *ctx) { skse_ctx_ret_int(ctx, (int32_t)g_num_spell_face_overlays); }

void skse_nioverride_add_overlays_by_id(uint32_t ref_form_id) {
    if (!ref_form_id) return;
    SKSEFormRef r = skse_formref_from_id(ref_form_id);
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_overlay_count; i++) {
        if (skse_formref_equal(&g_overlays[i].ref, &r)) {
            pthread_mutex_unlock(&g_nio_lock);
            return;
        }
    }
    if (g_overlay_count == g_overlay_cap) {
        size_t ncap = g_overlay_cap ? g_overlay_cap * 2u : 16u;
        NioOverlayEntry *arr = (NioOverlayEntry *)realloc(g_overlays, ncap * sizeof(*arr));
        if (!arr) { pthread_mutex_unlock(&g_nio_lock); return; }
        g_overlays = arr;
        g_overlay_cap = ncap;
    }
    g_overlays[g_overlay_count++].ref = r;
    pthread_mutex_unlock(&g_nio_lock);
}

int skse_nioverride_has_overlays_by_id(uint32_t ref_form_id) {
    if (!ref_form_id) return 0;
    SKSEFormRef r = skse_formref_from_id(ref_form_id);
    int found = 0;
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_overlay_count; i++) {
        if (skse_formref_equal(&g_overlays[i].ref, &r)) { found = 1; break; }
    }
    pthread_mutex_unlock(&g_nio_lock);
    return found;
}

static void fn_NiO_AddOverlays(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    if (nio_valid_ptr(ref)) skse_nioverride_add_overlays_by_id(skse_form_id_of(ref));
}

static void fn_NiO_HasOverlays(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    skse_ctx_ret_bool(ctx, nio_valid_ptr(ref) ? skse_nioverride_has_overlays_by_id(skse_form_id_of(ref)) : 0);
}

static void fn_NiO_RemoveOverlays(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    if (!nio_valid_ptr(ref)) return;
    SKSEFormRef r = skse_formref_from_ptr(ref);
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_overlay_count; i++) {
        if (skse_formref_equal(&g_overlays[i].ref, &r)) {
            g_overlays[i] = g_overlays[--g_overlay_count];
            break;
        }
    }
    pthread_mutex_unlock(&g_nio_lock);
}

static void nio_revert_overlay_node_prefix(uint32_t ref, const char *node_exact, const char *prefix) {
    if (!nio_valid_ptr(ref)) return;
    SKSEFormRef r = skse_formref_from_ptr(ref);
    pthread_mutex_lock(&g_nio_lock);
    size_t w = 0u, plen = prefix ? strlen(prefix) : 0u;
    for (size_t i = 0; i < g_override_count; i++) {
        NioOverrideEntry *e = &g_overrides[i];
        int drop = 0;
        if (e->domain == NIO_OVR_NODE && skse_formref_equal(&e->ref, &r)) {
            if (node_exact && node_exact[0]) {
                drop = (strcasecmp(e->node, node_exact) == 0);
            } else if (prefix && prefix[0]) {
                drop = (strncasecmp(e->node, prefix, plen) == 0);
            }
        }
        if (drop) {
            nio_override_free_fields(e);
        } else {
            if (w != i) g_overrides[w] = *e;
            w++;
        }
    }
    g_override_count = w;
    pthread_mutex_unlock(&g_nio_lock);
}

static void fn_NiO_RevertOverlays(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    nio_revert_overlay_node_prefix(ref, NULL, "Body [ovl");
    nio_revert_overlay_node_prefix(ref, NULL, "Hands [ovl");
    nio_revert_overlay_node_prefix(ref, NULL, "Feet [ovl");
    nio_revert_overlay_node_prefix(ref, NULL, "Face [ovl");
}
static void fn_NiO_RevertOverlay(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    const char *node = skse_ctx_str(ctx, 1);
    (void)skse_ctx_int(ctx, 2, 0);
    (void)skse_ctx_int(ctx, 3, 0);
    nio_revert_overlay_node_prefix(ref, node, NULL);
}
static void fn_NiO_RevertHeadOverlays(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    nio_revert_overlay_node_prefix(ref, NULL, "Face [ovl");
}
static void fn_NiO_RevertHeadOverlay(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    const char *node = skse_ctx_str(ctx, 1);
    (void)skse_ctx_int(ctx, 2, 0);
    (void)skse_ctx_int(ctx, 3, 0);
    nio_revert_overlay_node_prefix(ref, node, NULL);
}

// ---- Armor / Node / Weapon / Skin Override Wrappers ----

static void fn_NiO_HasOverride(PapyrusCtx *ctx)            { nio_has_override_common(ctx, NIO_OVR_ARMOR); }
static void fn_NiO_AddOverrideFloat(PapyrusCtx *ctx)       { nio_add_override_common(ctx, NIO_OVR_ARMOR, NIO_TYPE_FLOAT); }
static void fn_NiO_AddOverrideInt(PapyrusCtx *ctx)         { nio_add_override_common(ctx, NIO_OVR_ARMOR, NIO_TYPE_INT); }
static void fn_NiO_AddOverrideBool(PapyrusCtx *ctx)        { nio_add_override_common(ctx, NIO_OVR_ARMOR, NIO_TYPE_BOOL); }
static void fn_NiO_AddOverrideString(PapyrusCtx *ctx)      { nio_add_override_common(ctx, NIO_OVR_ARMOR, NIO_TYPE_STRING); }
static void fn_NiO_AddOverrideTextureSet(PapyrusCtx *ctx)  { nio_add_override_common(ctx, NIO_OVR_ARMOR, NIO_TYPE_IDENTIFIER); }
static void fn_NiO_GetOverrideFloat(PapyrusCtx *ctx)       { nio_get_override_common(ctx, NIO_OVR_ARMOR, 0, NIO_TYPE_FLOAT); }
static void fn_NiO_GetOverrideInt(PapyrusCtx *ctx)         { nio_get_override_common(ctx, NIO_OVR_ARMOR, 0, NIO_TYPE_INT); }
static void fn_NiO_GetOverrideBool(PapyrusCtx *ctx)        { nio_get_override_common(ctx, NIO_OVR_ARMOR, 0, NIO_TYPE_BOOL); }
static void fn_NiO_GetOverrideString(PapyrusCtx *ctx)      { nio_get_override_common(ctx, NIO_OVR_ARMOR, 0, NIO_TYPE_STRING); }
static void fn_NiO_GetOverrideTextureSet(PapyrusCtx *ctx)  { nio_get_override_common(ctx, NIO_OVR_ARMOR, 0, NIO_TYPE_IDENTIFIER); }
static void fn_NiO_GetPropertyFloat(PapyrusCtx *ctx)       { nio_get_override_common(ctx, NIO_OVR_ARMOR, 1, NIO_TYPE_FLOAT); }
static void fn_NiO_GetPropertyInt(PapyrusCtx *ctx)         { nio_get_override_common(ctx, NIO_OVR_ARMOR, 1, NIO_TYPE_INT); }
static void fn_NiO_GetPropertyBool(PapyrusCtx *ctx)        { nio_get_override_common(ctx, NIO_OVR_ARMOR, 1, NIO_TYPE_BOOL); }
static void fn_NiO_GetPropertyString(PapyrusCtx *ctx)      { nio_get_override_common(ctx, NIO_OVR_ARMOR, 1, NIO_TYPE_STRING); }
static void fn_NiO_ApplyOverrides(PapyrusCtx *ctx)         { (void)skse_ctx_form(ctx, 0); }

static void fn_NiO_HasArmorAddonNode(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    int fp = skse_ctx_bool(ctx, 1, 0);
    uint32_t arm = skse_ctx_form(ctx, 2);
    uint32_t add = skse_ctx_form(ctx, 3);
    const char *node = skse_ctx_str(ctx, 4);
    (void)skse_ctx_bool(ctx, 5, 0);
    if (!nio_valid_ptr(ref) || !nio_valid_ptr(arm) || !nio_valid_ptr(add) || !node || !node[0]) {
        skse_ctx_ret_bool(ctx, 0);
        return;
    }
    skse_ctx_ret_bool(ctx, skse_ni_find_node(ctx->c, ref, node, fp) != 0u);
}

static void fn_NiO_HasNodeOverride(PapyrusCtx *ctx)            { nio_has_override_common(ctx, NIO_OVR_NODE); }
static void fn_NiO_AddNodeOverrideFloat(PapyrusCtx *ctx)       { nio_add_override_common(ctx, NIO_OVR_NODE, NIO_TYPE_FLOAT); }
static void fn_NiO_AddNodeOverrideInt(PapyrusCtx *ctx)         { nio_add_override_common(ctx, NIO_OVR_NODE, NIO_TYPE_INT); }
static void fn_NiO_AddNodeOverrideBool(PapyrusCtx *ctx)        { nio_add_override_common(ctx, NIO_OVR_NODE, NIO_TYPE_BOOL); }
static void fn_NiO_AddNodeOverrideString(PapyrusCtx *ctx)      { nio_add_override_common(ctx, NIO_OVR_NODE, NIO_TYPE_STRING); }
static void fn_NiO_AddNodeOverrideTextureSet(PapyrusCtx *ctx)  { nio_add_override_common(ctx, NIO_OVR_NODE, NIO_TYPE_IDENTIFIER); }
static void fn_NiO_GetNodeOverrideFloat(PapyrusCtx *ctx)       { nio_get_override_common(ctx, NIO_OVR_NODE, 0, NIO_TYPE_FLOAT); }
static void fn_NiO_GetNodeOverrideInt(PapyrusCtx *ctx)         { nio_get_override_common(ctx, NIO_OVR_NODE, 0, NIO_TYPE_INT); }
static void fn_NiO_GetNodeOverrideBool(PapyrusCtx *ctx)        { nio_get_override_common(ctx, NIO_OVR_NODE, 0, NIO_TYPE_BOOL); }
static void fn_NiO_GetNodeOverrideString(PapyrusCtx *ctx)      { nio_get_override_common(ctx, NIO_OVR_NODE, 0, NIO_TYPE_STRING); }
static void fn_NiO_GetNodeOverrideTextureSet(PapyrusCtx *ctx)  { nio_get_override_common(ctx, NIO_OVR_NODE, 0, NIO_TYPE_IDENTIFIER); }
static void fn_NiO_GetNodePropertyFloat(PapyrusCtx *ctx)       { nio_get_override_common(ctx, NIO_OVR_NODE, 1, NIO_TYPE_FLOAT); }
static void fn_NiO_GetNodePropertyInt(PapyrusCtx *ctx)         { nio_get_override_common(ctx, NIO_OVR_NODE, 1, NIO_TYPE_INT); }
static void fn_NiO_GetNodePropertyBool(PapyrusCtx *ctx)        { nio_get_override_common(ctx, NIO_OVR_NODE, 1, NIO_TYPE_BOOL); }
static void fn_NiO_GetNodePropertyString(PapyrusCtx *ctx)      { nio_get_override_common(ctx, NIO_OVR_NODE, 1, NIO_TYPE_STRING); }

static void fn_NiO_ApplyNodeOverrides(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    if (!nio_valid_ptr(ref)) return;
    SKSEFormRef r = skse_formref_from_ptr(ref);
    uint8_t fem = (uint8_t)nio_actor_is_female(ctx->c, ref);
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_override_count; i++) {
        if (g_overrides[i].domain == NIO_OVR_NODE &&
            skse_formref_equal(&g_overrides[i].ref, &r) &&
            g_overrides[i].is_female == fem) {
            NioOverrideEntry copy = g_overrides[i];
            copy.str = NULL;
            pthread_mutex_unlock(&g_nio_lock);
            nio_apply_node_variant_live(ctx->c, ref, copy.node, &copy);
            pthread_mutex_lock(&g_nio_lock);
        }
    }
    pthread_mutex_unlock(&g_nio_lock);
}

static void fn_NiO_HasWeaponOverride(PapyrusCtx *ctx)            { nio_has_override_common(ctx, NIO_OVR_WEAPON); }
static void fn_NiO_AddWeaponOverrideFloat(PapyrusCtx *ctx)       { nio_add_override_common(ctx, NIO_OVR_WEAPON, NIO_TYPE_FLOAT); }
static void fn_NiO_AddWeaponOverrideInt(PapyrusCtx *ctx)         { nio_add_override_common(ctx, NIO_OVR_WEAPON, NIO_TYPE_INT); }
static void fn_NiO_AddWeaponOverrideBool(PapyrusCtx *ctx)        { nio_add_override_common(ctx, NIO_OVR_WEAPON, NIO_TYPE_BOOL); }
static void fn_NiO_AddWeaponOverrideString(PapyrusCtx *ctx)      { nio_add_override_common(ctx, NIO_OVR_WEAPON, NIO_TYPE_STRING); }
static void fn_NiO_AddWeaponOverrideTextureSet(PapyrusCtx *ctx)  { nio_add_override_common(ctx, NIO_OVR_WEAPON, NIO_TYPE_IDENTIFIER); }
static void fn_NiO_GetWeaponOverrideFloat(PapyrusCtx *ctx)       { nio_get_override_common(ctx, NIO_OVR_WEAPON, 0, NIO_TYPE_FLOAT); }
static void fn_NiO_GetWeaponOverrideInt(PapyrusCtx *ctx)         { nio_get_override_common(ctx, NIO_OVR_WEAPON, 0, NIO_TYPE_INT); }
static void fn_NiO_GetWeaponOverrideBool(PapyrusCtx *ctx)        { nio_get_override_common(ctx, NIO_OVR_WEAPON, 0, NIO_TYPE_BOOL); }
static void fn_NiO_GetWeaponOverrideString(PapyrusCtx *ctx)      { nio_get_override_common(ctx, NIO_OVR_WEAPON, 0, NIO_TYPE_STRING); }
static void fn_NiO_GetWeaponOverrideTextureSet(PapyrusCtx *ctx)  { nio_get_override_common(ctx, NIO_OVR_WEAPON, 0, NIO_TYPE_IDENTIFIER); }
static void fn_NiO_GetWeaponPropertyFloat(PapyrusCtx *ctx)       { nio_get_override_common(ctx, NIO_OVR_WEAPON, 1, NIO_TYPE_FLOAT); }
static void fn_NiO_GetWeaponPropertyInt(PapyrusCtx *ctx)         { nio_get_override_common(ctx, NIO_OVR_WEAPON, 1, NIO_TYPE_INT); }
static void fn_NiO_GetWeaponPropertyBool(PapyrusCtx *ctx)        { nio_get_override_common(ctx, NIO_OVR_WEAPON, 1, NIO_TYPE_BOOL); }
static void fn_NiO_GetWeaponPropertyString(PapyrusCtx *ctx)      { nio_get_override_common(ctx, NIO_OVR_WEAPON, 1, NIO_TYPE_STRING); }
static void fn_NiO_ApplyWeaponOverrides(PapyrusCtx *ctx)         { (void)skse_ctx_form(ctx, 0); }

static void fn_NiO_HasWeaponNode(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    int fp = skse_ctx_bool(ctx, 1, 0);
    uint32_t wpn = skse_ctx_form(ctx, 2);
    const char *node = skse_ctx_str(ctx, 3);
    (void)skse_ctx_bool(ctx, 4, 0);
    if (!nio_valid_ptr(ref) || !nio_valid_ptr(wpn) || !node || !node[0]) {
        skse_ctx_ret_bool(ctx, 0);
        return;
    }
    skse_ctx_ret_bool(ctx, skse_ni_find_node(ctx->c, ref, node, fp) != 0u);
}

static void fn_NiO_HasSkinOverride(PapyrusCtx *ctx)            { nio_has_override_common(ctx, NIO_OVR_SKIN); }
static void fn_NiO_AddSkinOverrideFloat(PapyrusCtx *ctx)       { nio_add_override_common(ctx, NIO_OVR_SKIN, NIO_TYPE_FLOAT); }
static void fn_NiO_AddSkinOverrideInt(PapyrusCtx *ctx)         { nio_add_override_common(ctx, NIO_OVR_SKIN, NIO_TYPE_INT); }
static void fn_NiO_AddSkinOverrideBool(PapyrusCtx *ctx)        { nio_add_override_common(ctx, NIO_OVR_SKIN, NIO_TYPE_BOOL); }
static void fn_NiO_AddSkinOverrideString(PapyrusCtx *ctx)      { nio_add_override_common(ctx, NIO_OVR_SKIN, NIO_TYPE_STRING); }
static void fn_NiO_AddSkinOverrideTextureSet(PapyrusCtx *ctx)  { nio_add_override_common(ctx, NIO_OVR_SKIN, NIO_TYPE_IDENTIFIER); }
static void fn_NiO_GetSkinOverrideFloat(PapyrusCtx *ctx)       { nio_get_override_common(ctx, NIO_OVR_SKIN, 0, NIO_TYPE_FLOAT); }
static void fn_NiO_GetSkinOverrideInt(PapyrusCtx *ctx)         { nio_get_override_common(ctx, NIO_OVR_SKIN, 0, NIO_TYPE_INT); }
static void fn_NiO_GetSkinOverrideBool(PapyrusCtx *ctx)        { nio_get_override_common(ctx, NIO_OVR_SKIN, 0, NIO_TYPE_BOOL); }
static void fn_NiO_GetSkinOverrideString(PapyrusCtx *ctx)      { nio_get_override_common(ctx, NIO_OVR_SKIN, 0, NIO_TYPE_STRING); }
static void fn_NiO_GetSkinOverrideTextureSet(PapyrusCtx *ctx)  { nio_get_override_common(ctx, NIO_OVR_SKIN, 0, NIO_TYPE_IDENTIFIER); }
static void fn_NiO_GetSkinPropertyFloat(PapyrusCtx *ctx)       { nio_get_override_common(ctx, NIO_OVR_SKIN, 1, NIO_TYPE_FLOAT); }
static void fn_NiO_GetSkinPropertyInt(PapyrusCtx *ctx)         { nio_get_override_common(ctx, NIO_OVR_SKIN, 1, NIO_TYPE_INT); }
static void fn_NiO_GetSkinPropertyBool(PapyrusCtx *ctx)        { nio_get_override_common(ctx, NIO_OVR_SKIN, 1, NIO_TYPE_BOOL); }
static void fn_NiO_GetSkinPropertyString(PapyrusCtx *ctx)      { nio_get_override_common(ctx, NIO_OVR_SKIN, 1, NIO_TYPE_STRING); }
static void fn_NiO_ApplySkinOverrides(PapyrusCtx *ctx)         { (void)skse_ctx_form(ctx, 0); }

// ---- Remove Natives ----

static void fn_NiO_RemoveAllOverrides(PapyrusCtx *ctx) {
    (void)ctx;
    nio_erase_override_if(NIO_OVR_ARMOR, 0, NULL, 0, 0, 0, 0, 0, NULL, 0, NULL, 0, NULL, 0, 0, 0, NULL, 0, 0, 0);
}
static void fn_NiO_RemoveAllReferenceOverrides(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    if (!nio_valid_ptr(ref)) return;
    SKSEFormRef r = skse_formref_from_ptr(ref);
    nio_erase_override_if(NIO_OVR_ARMOR, 1, &r, 0, 0, 0, 0, 0, NULL, 0, NULL, 0, NULL, 0, 0, 0, NULL, 0, 0, 0);
}
static void fn_NiO_RemoveAllArmorOverrides(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fem = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint32_t arm = skse_ctx_form(ctx, 2);
    if (!nio_valid_ptr(ref) || !nio_valid_ptr(arm)) return;
    SKSEFormRef r = skse_formref_from_ptr(ref), a = skse_formref_from_ptr(arm);
    nio_erase_override_if(NIO_OVR_ARMOR, 1, &r, 1, fem, 0, 0, 1, &a, 0, NULL, 0, NULL, 0, 0, 0, NULL, 0, 0, 0);
}
static void fn_NiO_RemoveAllArmorAddonOverrides(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fem = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint32_t arm = skse_ctx_form(ctx, 2), add = skse_ctx_form(ctx, 3);
    if (!nio_valid_ptr(ref) || !nio_valid_ptr(arm) || !nio_valid_ptr(add)) return;
    SKSEFormRef r = skse_formref_from_ptr(ref), a = skse_formref_from_ptr(arm), ad = skse_formref_from_ptr(add);
    nio_erase_override_if(NIO_OVR_ARMOR, 1, &r, 1, fem, 0, 0, 1, &a, 1, &ad, 0, NULL, 0, 0, 0, NULL, 0, 0, 0);
}
static void fn_NiO_RemoveAllArmorAddonNodeOverrides(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fem = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint32_t arm = skse_ctx_form(ctx, 2), add = skse_ctx_form(ctx, 3);
    const char *node = skse_ctx_str(ctx, 4);
    if (!nio_valid_ptr(ref) || !nio_valid_ptr(arm) || !nio_valid_ptr(add)) return;
    SKSEFormRef r = skse_formref_from_ptr(ref), a = skse_formref_from_ptr(arm), ad = skse_formref_from_ptr(add);
    nio_erase_override_if(NIO_OVR_ARMOR, 1, &r, 1, fem, 0, 0, 1, &a, 1, &ad, 0, NULL, 0, 0, 1, node, 0, 0, 0);
}
static void fn_NiO_RemoveOverride(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fem = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint32_t arm = skse_ctx_form(ctx, 2), add = skse_ctx_form(ctx, 3);
    const char *node = skse_ctx_str(ctx, 4);
    int32_t ki = skse_ctx_int(ctx, 5, -1), ii = skse_ctx_int(ctx, 6, -1);
    if (!nio_valid_ptr(ref) || !nio_valid_ptr(arm) || !nio_valid_ptr(add) || ki < 0 || (uint32_t)ki > NIO_KEY_MAX) return;
    SKSEFormRef r = skse_formref_from_ptr(ref), a = skse_formref_from_ptr(arm), ad = skse_formref_from_ptr(add);
    nio_erase_override_if(NIO_OVR_ARMOR, 1, &r, 1, fem, 0, 0, 1, &a, 1, &ad, 0, NULL, 0, 0, 1, node,
                          1, (uint16_t)ki, nio_norm_index((uint32_t)ki, (uint32_t)ii));
}

void skse_nioverride_remove_ref_node_overrides_by_id(uint32_t ref_form_id) {
    if (!ref_form_id) return;
    SKSEFormRef r = skse_formref_from_id(ref_form_id);
    nio_erase_override_if(NIO_OVR_NODE, 1, &r, 0, 0, 0, 0, 0, NULL, 0, NULL, 0, NULL, 0, 0, 0, NULL, 0, 0, 0);
}

static void fn_NiO_RemoveAllNodeOverrides(PapyrusCtx *ctx) {
    (void)ctx;
    nio_erase_override_if(NIO_OVR_NODE, 0, NULL, 0, 0, 0, 0, 0, NULL, 0, NULL, 0, NULL, 0, 0, 0, NULL, 0, 0, 0);
}
static void fn_NiO_RemoveAllReferenceNodeOverrides(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    if (!nio_valid_ptr(ref)) return;
    SKSEFormRef r = skse_formref_from_ptr(ref);
    nio_erase_override_if(NIO_OVR_NODE, 1, &r, 0, 0, 0, 0, 0, NULL, 0, NULL, 0, NULL, 0, 0, 0, NULL, 0, 0, 0);
}
static void fn_NiO_RemoveAllNodeNameOverrides(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fem = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    const char *node = skse_ctx_str(ctx, 2);
    if (!nio_valid_ptr(ref)) return;
    SKSEFormRef r = skse_formref_from_ptr(ref);
    nio_erase_override_if(NIO_OVR_NODE, 1, &r, 1, fem, 0, 0, 0, NULL, 0, NULL, 0, NULL, 0, 0, 1, node, 0, 0, 0);
}
static void fn_NiO_RemoveNodeOverride(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fem = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    const char *node = skse_ctx_str(ctx, 2);
    int32_t ki = skse_ctx_int(ctx, 3, -1), ii = skse_ctx_int(ctx, 4, -1);
    if (!nio_valid_ptr(ref) || ki < 0 || (uint32_t)ki > NIO_KEY_MAX) return;
    SKSEFormRef r = skse_formref_from_ptr(ref);
    nio_erase_override_if(NIO_OVR_NODE, 1, &r, 1, fem, 0, 0, 0, NULL, 0, NULL, 0, NULL, 0, 0, 1, node,
                          1, (uint16_t)ki, nio_norm_index((uint32_t)ki, (uint32_t)ii));
}

static void fn_NiO_RemoveAllWeaponBasedOverrides(PapyrusCtx *ctx) {
    (void)ctx;
    nio_erase_override_if(NIO_OVR_WEAPON, 0, NULL, 0, 0, 0, 0, 0, NULL, 0, NULL, 0, NULL, 0, 0, 0, NULL, 0, 0, 0);
}
static void fn_NiO_RemoveAllReferenceWeaponOverrides(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    if (!nio_valid_ptr(ref)) return;
    SKSEFormRef r = skse_formref_from_ptr(ref);
    nio_erase_override_if(NIO_OVR_WEAPON, 1, &r, 0, 0, 0, 0, 0, NULL, 0, NULL, 0, NULL, 0, 0, 0, NULL, 0, 0, 0);
}
static void fn_NiO_RemoveAllWeaponOverrides(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fem = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fp  = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    uint32_t wpn = skse_ctx_form(ctx, 3);
    if (!nio_valid_ptr(ref) || !nio_valid_ptr(wpn)) return;
    SKSEFormRef r = skse_formref_from_ptr(ref), w = skse_formref_from_ptr(wpn);
    nio_erase_override_if(NIO_OVR_WEAPON, 1, &r, 1, fem, 1, fp, 0, NULL, 0, NULL, 1, &w, 0, 0, 0, NULL, 0, 0, 0);
}
static void fn_NiO_RemoveAllWeaponNodeOverrides(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fem = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fp  = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    uint32_t wpn = skse_ctx_form(ctx, 3);
    const char *node = skse_ctx_str(ctx, 4);
    if (!nio_valid_ptr(ref) || !nio_valid_ptr(wpn)) return;
    SKSEFormRef r = skse_formref_from_ptr(ref), w = skse_formref_from_ptr(wpn);
    nio_erase_override_if(NIO_OVR_WEAPON, 1, &r, 1, fem, 1, fp, 0, NULL, 0, NULL, 1, &w, 0, 0, 1, node, 0, 0, 0);
}
static void fn_NiO_RemoveWeaponOverride(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fem = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fp  = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    uint32_t wpn = skse_ctx_form(ctx, 3);
    const char *node = skse_ctx_str(ctx, 4);
    int32_t ki = skse_ctx_int(ctx, 5, -1), ii = skse_ctx_int(ctx, 6, -1);
    if (!nio_valid_ptr(ref) || !nio_valid_ptr(wpn) || ki < 0 || (uint32_t)ki > NIO_KEY_MAX) return;
    SKSEFormRef r = skse_formref_from_ptr(ref), w = skse_formref_from_ptr(wpn);
    nio_erase_override_if(NIO_OVR_WEAPON, 1, &r, 1, fem, 1, fp, 0, NULL, 0, NULL, 1, &w, 0, 0, 1, node,
                          1, (uint16_t)ki, nio_norm_index((uint32_t)ki, (uint32_t)ii));
}

static void fn_NiO_RemoveAllSkinBasedOverrides(PapyrusCtx *ctx) {
    (void)ctx;
    nio_erase_override_if(NIO_OVR_SKIN, 0, NULL, 0, 0, 0, 0, 0, NULL, 0, NULL, 0, NULL, 0, 0, 0, NULL, 0, 0, 0);
}
static void fn_NiO_RemoveAllReferenceSkinOverrides(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    if (!nio_valid_ptr(ref)) return;
    SKSEFormRef r = skse_formref_from_ptr(ref);
    nio_erase_override_if(NIO_OVR_SKIN, 1, &r, 0, 0, 0, 0, 0, NULL, 0, NULL, 0, NULL, 0, 0, 0, NULL, 0, 0, 0);
}
static void fn_NiO_RemoveAllSkinOverrides(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fem = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fp  = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    uint32_t mask = (uint32_t)skse_ctx_int(ctx, 3, 0);
    if (!nio_valid_ptr(ref)) return;
    SKSEFormRef r = skse_formref_from_ptr(ref);
    nio_erase_override_if(NIO_OVR_SKIN, 1, &r, 1, fem, 1, fp, 0, NULL, 0, NULL, 0, NULL, 1, mask, 0, NULL, 0, 0, 0);
}
static void fn_NiO_RemoveSkinOverride(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fem = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fp  = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    uint32_t mask = (uint32_t)skse_ctx_int(ctx, 3, 0);
    int32_t ki = skse_ctx_int(ctx, 4, -1), ii = skse_ctx_int(ctx, 5, -1);
    if (!nio_valid_ptr(ref) || ki < 0 || (uint32_t)ki > NIO_KEY_MAX) return;
    SKSEFormRef r = skse_formref_from_ptr(ref);
    nio_erase_override_if(NIO_OVR_SKIN, 1, &r, 1, fem, 1, fp, 0, NULL, 0, NULL, 0, NULL, 1, mask, 0, NULL,
                          1, (uint16_t)ki, nio_norm_index((uint32_t)ki, (uint32_t)ii));
}

// ---- BodyMorph Natives ----

static void fn_NiO_HasBodyMorph(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    const char *mname = skse_ctx_str(ctx, 1);
    const char *kname = skse_ctx_str(ctx, 2);
    if (!nio_valid_ptr(ref)) { skse_ctx_ret_bool(ctx, 0); return; }
    SKSEFormRef r = skse_formref_from_ptr(ref);
    int found = 0;
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_morph_count; i++) {
        if (skse_formref_equal(&g_morphs[i].ref, &r) &&
            strcasecmp(g_morphs[i].morph, mname) == 0 &&
            strcasecmp(g_morphs[i].key, kname) == 0) {
            found = 1;
            break;
        }
    }
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_bool(ctx, found);
}

static void fn_NiO_SetBodyMorph(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    const char *mname = skse_ctx_str(ctx, 1);
    const char *kname = skse_ctx_str(ctx, 2);
    float val = skse_ctx_float(ctx, 3, 0.0f);
    if (!nio_valid_ptr(ref)) return;
    SKSEFormRef r = skse_formref_from_ptr(ref);
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_morph_count; i++) {
        if (skse_formref_equal(&g_morphs[i].ref, &r) &&
            strcasecmp(g_morphs[i].morph, mname) == 0 &&
            strcasecmp(g_morphs[i].key, kname) == 0) {
            g_morphs[i].value = val;
            pthread_mutex_unlock(&g_nio_lock);
            return;
        }
    }
    if (g_morph_count == g_morph_cap) {
        size_t ncap = g_morph_cap ? g_morph_cap * 2u : 32u;
        NioBodyMorphEntry *arr = (NioBodyMorphEntry *)realloc(g_morphs, ncap * sizeof(*arr));
        if (!arr) { pthread_mutex_unlock(&g_nio_lock); return; }
        g_morphs = arr;
        g_morph_cap = ncap;
    }
    NioBodyMorphEntry *e = &g_morphs[g_morph_count++];
    e->ref = r;
    snprintf(e->morph, sizeof(e->morph), "%s", mname ? mname : "");
    snprintf(e->key, sizeof(e->key), "%s", kname ? kname : "");
    e->value = val;
    pthread_mutex_unlock(&g_nio_lock);
}

static void fn_NiO_GetBodyMorph(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    const char *mname = skse_ctx_str(ctx, 1);
    const char *kname = skse_ctx_str(ctx, 2);
    if (!nio_valid_ptr(ref)) { skse_ctx_ret_float(ctx, 0.0f); return; }
    SKSEFormRef r = skse_formref_from_ptr(ref);
    float val = 0.0f;
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_morph_count; i++) {
        if (skse_formref_equal(&g_morphs[i].ref, &r) &&
            strcasecmp(g_morphs[i].morph, mname) == 0 &&
            strcasecmp(g_morphs[i].key, kname) == 0) {
            val = g_morphs[i].value;
            break;
        }
    }
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_float(ctx, val);
}

static void fn_NiO_ClearBodyMorph(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    const char *mname = skse_ctx_str(ctx, 1);
    const char *kname = skse_ctx_str(ctx, 2);
    if (!nio_valid_ptr(ref)) return;
    SKSEFormRef r = skse_formref_from_ptr(ref);
    pthread_mutex_lock(&g_nio_lock);
    size_t w = 0u;
    for (size_t i = 0; i < g_morph_count; i++) {
        if (skse_formref_equal(&g_morphs[i].ref, &r) &&
            strcasecmp(g_morphs[i].morph, mname) == 0 &&
            strcasecmp(g_morphs[i].key, kname) == 0) {
            continue;
        }
        g_morphs[w++] = g_morphs[i];
    }
    g_morph_count = w;
    pthread_mutex_unlock(&g_nio_lock);
}

static void fn_NiO_HasBodyMorphKey(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    const char *kname = skse_ctx_str(ctx, 1);
    if (!nio_valid_ptr(ref)) { skse_ctx_ret_bool(ctx, 0); return; }
    SKSEFormRef r = skse_formref_from_ptr(ref);
    int found = 0;
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_morph_count; i++) {
        if (skse_formref_equal(&g_morphs[i].ref, &r) && strcasecmp(g_morphs[i].key, kname) == 0) {
            found = 1;
            break;
        }
    }
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_bool(ctx, found);
}

static void fn_NiO_ClearBodyMorphKeys(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    const char *kname = skse_ctx_str(ctx, 1);
    if (!nio_valid_ptr(ref)) return;
    SKSEFormRef r = skse_formref_from_ptr(ref);
    pthread_mutex_lock(&g_nio_lock);
    size_t w = 0u;
    for (size_t i = 0; i < g_morph_count; i++) {
        if (skse_formref_equal(&g_morphs[i].ref, &r) && strcasecmp(g_morphs[i].key, kname) == 0) continue;
        g_morphs[w++] = g_morphs[i];
    }
    g_morph_count = w;
    pthread_mutex_unlock(&g_nio_lock);
}

static void fn_NiO_HasBodyMorphName(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    const char *mname = skse_ctx_str(ctx, 1);
    if (!nio_valid_ptr(ref)) { skse_ctx_ret_bool(ctx, 0); return; }
    SKSEFormRef r = skse_formref_from_ptr(ref);
    int found = 0;
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_morph_count; i++) {
        if (skse_formref_equal(&g_morphs[i].ref, &r) && strcasecmp(g_morphs[i].morph, mname) == 0) {
            found = 1;
            break;
        }
    }
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_bool(ctx, found);
}

static void fn_NiO_ClearBodyMorphNames(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    const char *mname = skse_ctx_str(ctx, 1);
    if (!nio_valid_ptr(ref)) return;
    SKSEFormRef r = skse_formref_from_ptr(ref);
    pthread_mutex_lock(&g_nio_lock);
    size_t w = 0u;
    for (size_t i = 0; i < g_morph_count; i++) {
        if (skse_formref_equal(&g_morphs[i].ref, &r) && strcasecmp(g_morphs[i].morph, mname) == 0) continue;
        g_morphs[w++] = g_morphs[i];
    }
    g_morph_count = w;
    pthread_mutex_unlock(&g_nio_lock);
}

void skse_nioverride_clear_morphs_by_id(uint32_t ref_form_id) {
    if (!ref_form_id) return;
    SKSEFormRef r = skse_formref_from_id(ref_form_id);
    pthread_mutex_lock(&g_nio_lock);
    size_t w = 0u;
    for (size_t i = 0; i < g_morph_count; i++) {
        if (skse_formref_equal(&g_morphs[i].ref, &r)) continue;
        g_morphs[w++] = g_morphs[i];
    }
    g_morph_count = w;
    pthread_mutex_unlock(&g_nio_lock);
}

static void fn_NiO_ClearMorphs(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    if (nio_valid_ptr(ref)) skse_nioverride_clear_morphs_by_id(skse_form_id_of(ref));
}

static void fn_NiO_UpdateModelWeight(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    if (nio_valid_ptr(ref)) skse_events_dispatch_ninode_update(ctx->c, ref);
}

static void fn_NiO_GetMorphNames(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    if (!nio_valid_ptr(ref)) { skse_ctx_ret_str_arr(ctx, NULL, 0); return; }
    SKSEFormRef r = skse_formref_from_ptr(ref);
    const char *names[512];
    uint32_t n = 0u;
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_morph_count && n < 512u; i++) {
        if (!skse_formref_equal(&g_morphs[i].ref, &r)) continue;
        int seen = 0;
        for (uint32_t j = 0; j < n; j++) {
            if (strcasecmp(names[j], g_morphs[i].morph) == 0) { seen = 1; break; }
        }
        if (!seen) names[n++] = g_morphs[i].morph;
    }
    char *dups[512];
    for (uint32_t i = 0; i < n; i++) dups[i] = nio_strdup(names[i]);
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_str_arr(ctx, (const char *const *)dups, n);
    for (uint32_t i = 0; i < n; i++) free(dups[i]);
}

static void fn_NiO_GetMorphKeys(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    const char *mname = skse_ctx_str(ctx, 1);
    if (!nio_valid_ptr(ref)) { skse_ctx_ret_str_arr(ctx, NULL, 0); return; }
    SKSEFormRef r = skse_formref_from_ptr(ref);
    const char *keys[512];
    uint32_t n = 0u;
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_morph_count && n < 512u; i++) {
        if (!skse_formref_equal(&g_morphs[i].ref, &r) ||
            strcasecmp(g_morphs[i].morph, mname) != 0) continue;
        int seen = 0;
        for (uint32_t j = 0; j < n; j++) {
            if (strcasecmp(keys[j], g_morphs[i].key) == 0) { seen = 1; break; }
        }
        if (!seen) keys[n++] = g_morphs[i].key;
    }
    char *dups[512];
    for (uint32_t i = 0; i < n; i++) dups[i] = nio_strdup(keys[i]);
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_str_arr(ctx, (const char *const *)dups, n);
    for (uint32_t i = 0; i < n; i++) free(dups[i]);
}

static void fn_NiO_GetMorphedReferences(PapyrusCtx *ctx) {
    uint32_t forms[512];
    uint32_t n = 0u;
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_morph_count && n < 512u; i++) {
        uint32_t ptr = skse_formref_resolve_ptr(ctx->c, &g_morphs[i].ref);
        if (!nio_valid_ptr(ptr)) continue;
        int seen = 0;
        for (uint32_t j = 0; j < n; j++) {
            if (forms[j] == ptr) { seen = 1; break; }
        }
        if (!seen) forms[n++] = ptr;
    }
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_form_arr(ctx, NIO_FT_OBJREF, forms, n);
}

static void fn_NiO_ForEachMorphedReference(PapyrusCtx *ctx) {
    const char *ev_name = skse_ctx_str(ctx, 0);
    uint32_t recv = skse_ctx_form(ctx, 1);
    if (!ev_name || !ev_name[0] || !nio_valid_ptr(recv)) return;

    uint32_t fids[512];
    uint32_t n = 0u;
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_morph_count && n < 512u; i++) {
        uint32_t fid = skse_formref_resolve_id(&g_morphs[i].ref);
        if (!fid) continue;
        int seen = 0;
        for (uint32_t j = 0; j < n; j++) {
            if (fids[j] == fid) { seen = 1; break; }
        }
        if (!seen) fids[n++] = fid;
    }
    pthread_mutex_unlock(&g_nio_lock);

    for (uint32_t i = 0; i < n; i++) {
        SKSEEventArg arg;
        memset(&arg, 0, sizeof(arg));
        arg.kind = SKSE_ARG_FORM;
        arg.form_id = fids[i];
        arg.form_type = NIO_FT_OBJREF;
        skse_events_queue_receiver_event(ctx->c, recv, ev_name, 1, &arg);
    }
}

// ---- Unique Item / Dye / TintCache Natives ----

static void fn_NiO_GetItemUniqueID(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint32_t wslot = (uint32_t)skse_ctx_int(ctx, 1, 0);
    uint32_t smask = (uint32_t)skse_ctx_int(ctx, 2, 0);
    int make_unique = skse_ctx_bool(ctx, 3, 0);
    if (!nio_valid_ptr(ref)) { skse_ctx_ret_int(ctx, 0); return; }

    uint32_t item = 0u;
    if (smask) {
        item = skse_actor_get_worn_form(ctx->c, ref, smask);
    }
    if (!nio_valid_ptr(item)) item = ref;

    SKSEFormRef r_owner = skse_formref_from_ptr(ref);
    SKSEFormRef r_item  = skse_formref_from_ptr(item);

    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_unique_count; i++) {
        const NioUniqueItem *u = &g_unique_items[i];
        if (!u->is_self_obj &&
            skse_formref_equal(&u->owner, &r_owner) &&
            u->weapon_slot == wslot &&
            u->slot_mask == smask) {
            uint32_t uid = u->unique_id;
            pthread_mutex_unlock(&g_nio_lock);
            skse_ctx_ret_int(ctx, (int32_t)uid);
            return;
        }
    }
    if (!make_unique) {
        pthread_mutex_unlock(&g_nio_lock);
        skse_ctx_ret_int(ctx, 0);
        return;
    }
    if (g_unique_count == g_unique_cap) {
        size_t ncap = g_unique_cap ? g_unique_cap * 2u : 16u;
        NioUniqueItem *arr = (NioUniqueItem *)realloc(g_unique_items, ncap * sizeof(*arr));
        if (!arr) { pthread_mutex_unlock(&g_nio_lock); skse_ctx_ret_int(ctx, 0); return; }
        g_unique_items = arr;
        g_unique_cap = ncap;
    }
    uint32_t uid = g_next_unique_id++;
    NioUniqueItem *nu = &g_unique_items[g_unique_count++];
    nu->unique_id = uid;
    nu->owner = r_owner;
    nu->item = r_item;
    nu->weapon_slot = wslot;
    nu->slot_mask = smask;
    nu->is_self_obj = 0u;
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_int(ctx, (int32_t)uid);
}

static void fn_NiO_GetObjectUniqueID(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    int make_unique = skse_ctx_bool(ctx, 1, 0);
    if (!nio_valid_ptr(ref) || MEM[ref + 0x12u] == NIO_FT_CHARACTER) {
        skse_ctx_ret_int(ctx, 0);
        return;
    }
    SKSEFormRef r_obj = skse_formref_from_ptr(ref);
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_unique_count; i++) {
        const NioUniqueItem *u = &g_unique_items[i];
        if (u->is_self_obj && skse_formref_equal(&u->item, &r_obj)) {
            uint32_t uid = u->unique_id;
            pthread_mutex_unlock(&g_nio_lock);
            skse_ctx_ret_int(ctx, (int32_t)uid);
            return;
        }
    }
    if (!make_unique) {
        pthread_mutex_unlock(&g_nio_lock);
        skse_ctx_ret_int(ctx, 0);
        return;
    }
    if (g_unique_count == g_unique_cap) {
        size_t ncap = g_unique_cap ? g_unique_cap * 2u : 16u;
        NioUniqueItem *arr = (NioUniqueItem *)realloc(g_unique_items, ncap * sizeof(*arr));
        if (!arr) { pthread_mutex_unlock(&g_nio_lock); skse_ctx_ret_int(ctx, 0); return; }
        g_unique_items = arr;
        g_unique_cap = ncap;
    }
    uint32_t uid = g_next_unique_id++;
    NioUniqueItem *nu = &g_unique_items[g_unique_count++];
    nu->unique_id = uid;
    memset(&nu->owner, 0, sizeof(nu->owner));
    nu->item = r_obj;
    nu->weapon_slot = 0u;
    nu->slot_mask = 0u;
    nu->is_self_obj = 1u;
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_int(ctx, (int32_t)uid);
}

static void fn_NiO_GetFormFromUniqueID(PapyrusCtx *ctx) {
    uint32_t uid = (uint32_t)skse_ctx_int(ctx, 0, 0);
    uint32_t ptr = 0u;
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_unique_count; i++) {
        if (g_unique_items[i].unique_id == uid) {
            ptr = skse_formref_resolve_ptr(ctx->c, &g_unique_items[i].item);
            break;
        }
    }
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_form(ctx, ptr);
}

static void fn_NiO_GetOwnerOfUniqueID(PapyrusCtx *ctx) {
    uint32_t uid = (uint32_t)skse_ctx_int(ctx, 0, 0);
    uint32_t ptr = 0u;
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_unique_count; i++) {
        if (g_unique_items[i].unique_id == uid) {
            ptr = skse_formref_resolve_ptr(ctx->c, &g_unique_items[i].owner);
            break;
        }
    }
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_form(ctx, ptr);
}

static void nio_set_item_dye(uint32_t uid, int32_t mask_idx, uint32_t color) {
    if (!uid) return;
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_item_dye_count; i++) {
        if (g_item_dyes[i].unique_id == uid && g_item_dyes[i].mask_index == mask_idx) {
            g_item_dyes[i].color = color;
            pthread_mutex_unlock(&g_nio_lock);
            return;
        }
    }
    if (g_item_dye_count == g_item_dye_cap) {
        size_t ncap = g_item_dye_cap ? g_item_dye_cap * 2u : 16u;
        NioItemDyeEntry *arr = (NioItemDyeEntry *)realloc(g_item_dyes, ncap * sizeof(*arr));
        if (!arr) { pthread_mutex_unlock(&g_nio_lock); return; }
        g_item_dyes = arr;
        g_item_dye_cap = ncap;
    }
    g_item_dyes[g_item_dye_count].unique_id = uid;
    g_item_dyes[g_item_dye_count].mask_index = mask_idx;
    g_item_dyes[g_item_dye_count].color = color;
    g_item_dye_count++;
    pthread_mutex_unlock(&g_nio_lock);
}

static void fn_NiO_SetItemDyeColor(PapyrusCtx *ctx) {
    nio_set_item_dye((uint32_t)skse_ctx_int(ctx, 0, 0),
                     skse_ctx_int(ctx, 1, 0),
                     (uint32_t)skse_ctx_int(ctx, 2, 0));
}

static void fn_NiO_GetItemDyeColor(PapyrusCtx *ctx) {
    uint32_t uid = (uint32_t)skse_ctx_int(ctx, 0, 0);
    int32_t mask_idx = skse_ctx_int(ctx, 1, 0);
    uint32_t col = 0u;
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_item_dye_count; i++) {
        if (g_item_dyes[i].unique_id == uid && g_item_dyes[i].mask_index == mask_idx) {
            col = g_item_dyes[i].color;
            break;
        }
    }
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_int(ctx, (int32_t)col);
}

static void nio_clear_item_dye(uint32_t uid, int32_t mask_idx) {
    pthread_mutex_lock(&g_nio_lock);
    size_t w = 0u;
    for (size_t i = 0; i < g_item_dye_count; i++) {
        if (g_item_dyes[i].unique_id == uid && g_item_dyes[i].mask_index == mask_idx) continue;
        g_item_dyes[w++] = g_item_dyes[i];
    }
    g_item_dye_count = w;
    pthread_mutex_unlock(&g_nio_lock);
}

static void fn_NiO_ClearItemDyeColor(PapyrusCtx *ctx) {
    nio_clear_item_dye((uint32_t)skse_ctx_int(ctx, 0, 0), skse_ctx_int(ctx, 1, 0));
}

static void fn_NiO_UpdateItemDyeColor(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    (void)skse_ctx_int(ctx, 1, 0);
    if (nio_valid_ptr(ref)) skse_events_dispatch_ninode_update(ctx->c, ref);
}

static void fn_NiO_EnableTintTextureCache(PapyrusCtx *ctx)  { (void)ctx; g_tint_cache_enabled = 1; }
static void fn_NiO_ReleaseTintTextureCache(PapyrusCtx *ctx) { (void)ctx; g_tint_cache_enabled = 0; }

static void fn_NiO_IsFormDye(PapyrusCtx *ctx) {
    uint32_t form = skse_ctx_form(ctx, 0);
    if (!nio_valid_ptr(form)) { skse_ctx_ret_bool(ctx, 0); return; }
    SKSEFormRef r = skse_formref_from_ptr(form);
    int found = 0;
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_form_dye_count; i++) {
        if (skse_formref_equal(&g_form_dyes[i].form, &r)) { found = 1; break; }
    }
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_bool(ctx, found);
}

static void fn_NiO_GetFormDyeColor(PapyrusCtx *ctx) {
    uint32_t form = skse_ctx_form(ctx, 0);
    if (!nio_valid_ptr(form)) { skse_ctx_ret_int(ctx, 0); return; }
    SKSEFormRef r = skse_formref_from_ptr(form);
    uint32_t col = 0u;
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_form_dye_count; i++) {
        if (skse_formref_equal(&g_form_dyes[i].form, &r)) { col = g_form_dyes[i].color; break; }
    }
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_int(ctx, (int32_t)col);
}

static void fn_NiO_RegisterFormDyeColor(PapyrusCtx *ctx) {
    uint32_t form = skse_ctx_form(ctx, 0);
    uint32_t col = (uint32_t)skse_ctx_int(ctx, 1, 0);
    if (!nio_valid_ptr(form)) return;
    SKSEFormRef r = skse_formref_from_ptr(form);
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_form_dye_count; i++) {
        if (skse_formref_equal(&g_form_dyes[i].form, &r)) {
            g_form_dyes[i].color = col;
            pthread_mutex_unlock(&g_nio_lock);
            return;
        }
    }
    if (g_form_dye_count == g_form_dye_cap) {
        size_t ncap = g_form_dye_cap ? g_form_dye_cap * 2u : 16u;
        NioFormDyeEntry *arr = (NioFormDyeEntry *)realloc(g_form_dyes, ncap * sizeof(*arr));
        if (!arr) { pthread_mutex_unlock(&g_nio_lock); return; }
        g_form_dyes = arr;
        g_form_dye_cap = ncap;
    }
    g_form_dyes[g_form_dye_count].form = r;
    g_form_dyes[g_form_dye_count].color = col;
    g_form_dye_count++;
    pthread_mutex_unlock(&g_nio_lock);
}

static void fn_NiO_UnregisterFormDyeColor(PapyrusCtx *ctx) {
    uint32_t form = skse_ctx_form(ctx, 0);
    if (!nio_valid_ptr(form)) return;
    SKSEFormRef r = skse_formref_from_ptr(form);
    pthread_mutex_lock(&g_nio_lock);
    size_t w = 0u;
    for (size_t i = 0; i < g_form_dye_count; i++) {
        if (skse_formref_equal(&g_form_dyes[i].form, &r)) continue;
        g_form_dyes[w++] = g_form_dyes[i];
    }
    g_form_dye_count = w;
    pthread_mutex_unlock(&g_nio_lock);
}

// ---- Node Transform Storage + Live 3D Application ----

static NioTransformEntry *nio_find_xform_locked(const SKSEFormRef *ref, uint8_t fp, uint8_t fem,
                                                const char *node, const char *key) {
    for (size_t i = 0; i < g_transform_count; i++) {
        NioTransformEntry *t = &g_transforms[i];
        if (t->first_person == fp && t->is_female == fem &&
            skse_formref_equal(&t->ref, ref) &&
            strcasecmp(t->node, node) == 0 &&
            strcasecmp(t->key, key) == 0) {
            return t;
        }
    }
    return NULL;
}

static NioTransformEntry *nio_upsert_xform_locked(const SKSEFormRef *ref, uint8_t fp, uint8_t fem,
                                                  const char *node, const char *key) {
    NioTransformEntry *t = nio_find_xform_locked(ref, fp, fem, node, key);
    if (t) return t;
    if (g_transform_count == g_transform_cap) {
        size_t ncap = g_transform_cap ? g_transform_cap * 2u : 32u;
        NioTransformEntry *arr = (NioTransformEntry *)realloc(g_transforms, ncap * sizeof(*arr));
        if (!arr) return NULL;
        g_transforms = arr;
        g_transform_cap = ncap;
    }
    t = &g_transforms[g_transform_count++];
    memset(t, 0, sizeof(*t));
    t->ref = *ref;
    t->first_person = fp;
    t->is_female = fem;
    snprintf(t->node, sizeof(t->node), "%s", node);
    snprintf(t->key, sizeof(t->key), "%s", key);
    t->scale = 1.0f;
    nio_rot_identity(t->rot);
    return t;
}

static void nio_prune_empty_xform_locked(NioTransformEntry *t) {
    if (!t || t->has_pos || t->has_scale || t->has_rot || t->has_dest) return;
    size_t idx = (size_t)(t - g_transforms);
    if (idx < g_transform_count) {
        g_transforms[idx] = g_transforms[--g_transform_count];
    }
}

static void nio_snapshot_base_xform_locked(uint32_t form_id, uint8_t fp, const char *node_name,
                                           uint32_t ni_node, NioBaseTransform *out_base) {
    for (size_t i = 0; i < g_base_xform_count; i++) {
        if (g_base_xforms[i].form_id == form_id &&
            g_base_xforms[i].first_person == fp &&
            strcasecmp(g_base_xforms[i].node, node_name) == 0) {
            if (out_base) *out_base = g_base_xforms[i];
            return;
        }
    }
    NioBaseTransform b;
    memset(&b, 0, sizeof(b));
    b.form_id = form_id;
    b.first_person = fp;
    snprintf(b.node, sizeof(b.node), "%s", node_name ? node_name : "");
    if (nio_valid_ptr(ni_node)) {
        for (int i = 0; i < 9; i++) b.rot[i] = nio_rd_f32(ni_node + NIAV_LOCAL_TRANSFORM + (uint32_t)i * 4u);
        for (int i = 0; i < 3; i++) b.pos[i] = nio_rd_f32(ni_node + NIAV_LOCAL_TRANSFORM + 0x24u + (uint32_t)i * 4u);
        b.scale = nio_rd_f32(ni_node + NIAV_LOCAL_TRANSFORM + 0x30u);
    } else {
        nio_rot_identity(b.rot);
        b.scale = 1.0f;
    }
    if (nio_valid_ptr(ni_node)) {
        if (g_base_xform_count == g_base_xform_cap) {
            size_t ncap = g_base_xform_cap ? g_base_xform_cap * 2u : 32u;
            NioBaseTransform *arr = (NioBaseTransform *)realloc(g_base_xforms, ncap * sizeof(*arr));
            if (arr) { g_base_xforms = arr; g_base_xform_cap = ncap; }
        }
        if (g_base_xform_count < g_base_xform_cap) g_base_xforms[g_base_xform_count++] = b;
    }
    if (out_base) *out_base = b;
}

static void nio_apply_node_xform_live(CPU *c, uint32_t ref, uint8_t fp, uint8_t fem,
                                      const char *node_name, int force_reset) {
    if (!c || !MEM || !nio_valid_ptr(ref) || !node_name || !node_name[0]) return;
    uint32_t ni_node = skse_ni_find_node(c, ref, node_name, fp ? 1 : 0);
    if (!ni_node) return;

    uint32_t fid = skse_form_id_of(ref);
    SKSEFormRef r = skse_formref_from_ptr(ref);

    float comb_r[9], comb_p[3] = { 0.0f, 0.0f, 0.0f }, comb_s = 1.0f;
    nio_rot_identity(comb_r);

    pthread_mutex_lock(&g_nio_lock);
    NioBaseTransform base;
    nio_snapshot_base_xform_locked(fid, fp, node_name, ni_node, &base);
    if (!force_reset) {
        for (size_t i = 0; i < g_transform_count; i++) {
            const NioTransformEntry *t = &g_transforms[i];
            if (t->first_person == fp && t->is_female == fem &&
                skse_formref_equal(&t->ref, &r) &&
                strcasecmp(t->node, node_name) == 0) {
                float lr[9], lp[3] = { 0.0f, 0.0f, 0.0f }, ls = 1.0f;
                nio_rot_identity(lr);
                if (t->has_pos)   memcpy(lp, t->pos, sizeof(lp));
                if (t->has_scale) ls = t->scale;
                if (t->has_rot)   memcpy(lr, t->rot, sizeof(lr));
                nio_xform_mul(lr, lp, ls, comb_r, comb_p, comb_s, comb_r, comb_p, &comb_s);
            }
        }
    }
    pthread_mutex_unlock(&g_nio_lock);

    float final_r[9], final_p[3], final_s = 1.0f;
    nio_xform_mul(base.rot, base.pos, base.scale, comb_r, comb_p, comb_s, final_r, final_p, &final_s);
    for (int i = 0; i < 9; i++) nio_wr_f32(ni_node + NIAV_LOCAL_TRANSFORM + (uint32_t)i * 4u, final_r[i]);
    for (int i = 0; i < 3; i++) nio_wr_f32(ni_node + NIAV_LOCAL_TRANSFORM + 0x24u + (uint32_t)i * 4u, final_p[i]);
    nio_wr_f32(ni_node + NIAV_LOCAL_TRANSFORM + 0x30u, final_s);
    skse_ni_update_node(c, ni_node);
}

static void fn_NiO_HasNodeTransformPosition(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fp = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fem = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    const char *node = skse_ctx_str(ctx, 3);
    const char *key = skse_ctx_str(ctx, 4);
    if (!nio_valid_ptr(ref)) { skse_ctx_ret_bool(ctx, 0); return; }
    SKSEFormRef r = skse_formref_from_ptr(ref);
    pthread_mutex_lock(&g_nio_lock);
    NioTransformEntry *t = nio_find_xform_locked(&r, fp, fem, node, key);
    int res = (t && t->has_pos) ? 1 : 0;
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_bool(ctx, res);
}

static void fn_NiO_AddNodeTransformPosition(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fp = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fem = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    const char *node = skse_ctx_str(ctx, 3);
    const char *key = skse_ctx_str(ctx, 4);
    uint32_t len = 0u, arr = skse_ctx_arr(ctx, 5, &len);
    if (!nio_valid_ptr(ref) || !key || !key[0] || !arr || len != 3u) return;
    SKSEFormRef r = skse_formref_from_ptr(ref);
    float pos[3] = {
        skse_arr_float(arr, 0, 0.0f),
        skse_arr_float(arr, 1, 0.0f),
        skse_arr_float(arr, 2, 0.0f),
    };
    pthread_mutex_lock(&g_nio_lock);
    NioTransformEntry *t = nio_upsert_xform_locked(&r, fp, fem, node, key);
    if (t) {
        t->has_pos = 1u;
        memcpy(t->pos, pos, sizeof(pos));
    }
    pthread_mutex_unlock(&g_nio_lock);
}

static void fn_NiO_GetNodeTransformPosition(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fp = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fem = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    const char *node = skse_ctx_str(ctx, 3);
    const char *key = skse_ctx_str(ctx, 4);
    if (!nio_valid_ptr(ref)) { skse_ctx_ret_flt_arr(ctx, NULL, 0); return; }
    float out[3] = { 0.0f, 0.0f, 0.0f };
    if (!key || !key[0]) {
        uint32_t ni = skse_ni_find_node(ctx->c, ref, node, fp ? 1 : 0);
        pthread_mutex_lock(&g_nio_lock);
        NioBaseTransform b;
        nio_snapshot_base_xform_locked(skse_form_id_of(ref), fp, node, ni, &b);
        memcpy(out, b.pos, sizeof(out));
        pthread_mutex_unlock(&g_nio_lock);
    } else {
        SKSEFormRef r = skse_formref_from_ptr(ref);
        pthread_mutex_lock(&g_nio_lock);
        NioTransformEntry *t = nio_find_xform_locked(&r, fp, fem, node, key);
        if (t && t->has_pos) memcpy(out, t->pos, sizeof(out));
        pthread_mutex_unlock(&g_nio_lock);
    }
    skse_ctx_ret_flt_arr(ctx, out, 3u);
}

static void fn_NiO_RemoveNodeTransformPosition(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fp = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fem = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    const char *node = skse_ctx_str(ctx, 3);
    const char *key = skse_ctx_str(ctx, 4);
    if (!nio_valid_ptr(ref)) { skse_ctx_ret_bool(ctx, 0); return; }
    SKSEFormRef r = skse_formref_from_ptr(ref);
    int removed = 0;
    pthread_mutex_lock(&g_nio_lock);
    NioTransformEntry *t = nio_find_xform_locked(&r, fp, fem, node, key);
    if (t && t->has_pos) {
        t->has_pos = 0u;
        memset(t->pos, 0, sizeof(t->pos));
        nio_prune_empty_xform_locked(t);
        removed = 1;
    }
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_bool(ctx, removed);
}

static void fn_NiO_HasNodeTransformScale(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fp = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fem = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    const char *node = skse_ctx_str(ctx, 3);
    const char *key = skse_ctx_str(ctx, 4);
    if (!nio_valid_ptr(ref)) { skse_ctx_ret_bool(ctx, 0); return; }
    SKSEFormRef r = skse_formref_from_ptr(ref);
    pthread_mutex_lock(&g_nio_lock);
    NioTransformEntry *t = nio_find_xform_locked(&r, fp, fem, node, key);
    int res = (t && t->has_scale) ? 1 : 0;
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_bool(ctx, res);
}

static void fn_NiO_AddNodeTransformScale(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fp = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fem = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    const char *node = skse_ctx_str(ctx, 3);
    const char *key = skse_ctx_str(ctx, 4);
    float s = skse_ctx_float(ctx, 5, 1.0f);
    if (!nio_valid_ptr(ref) || !key || !key[0]) return;
    SKSEFormRef r = skse_formref_from_ptr(ref);
    pthread_mutex_lock(&g_nio_lock);
    NioTransformEntry *t = nio_upsert_xform_locked(&r, fp, fem, node, key);
    if (t) {
        t->has_scale = 1u;
        t->scale = s;
    }
    pthread_mutex_unlock(&g_nio_lock);
}

static void fn_NiO_GetNodeTransformScale(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fp = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fem = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    const char *node = skse_ctx_str(ctx, 3);
    const char *key = skse_ctx_str(ctx, 4);
    if (!nio_valid_ptr(ref)) { skse_ctx_ret_float(ctx, 0.0f); return; }
    float out = 1.0f;
    if (!key || !key[0]) {
        uint32_t ni = skse_ni_find_node(ctx->c, ref, node, fp ? 1 : 0);
        pthread_mutex_lock(&g_nio_lock);
        NioBaseTransform b;
        nio_snapshot_base_xform_locked(skse_form_id_of(ref), fp, node, ni, &b);
        out = b.scale;
        pthread_mutex_unlock(&g_nio_lock);
    } else {
        SKSEFormRef r = skse_formref_from_ptr(ref);
        pthread_mutex_lock(&g_nio_lock);
        NioTransformEntry *t = nio_find_xform_locked(&r, fp, fem, node, key);
        if (t && t->has_scale) out = t->scale;
        pthread_mutex_unlock(&g_nio_lock);
    }
    skse_ctx_ret_float(ctx, out);
}

static void fn_NiO_RemoveNodeTransformScale(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fp = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fem = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    const char *node = skse_ctx_str(ctx, 3);
    const char *key = skse_ctx_str(ctx, 4);
    if (!nio_valid_ptr(ref)) { skse_ctx_ret_bool(ctx, 0); return; }
    SKSEFormRef r = skse_formref_from_ptr(ref);
    int removed = 0;
    pthread_mutex_lock(&g_nio_lock);
    NioTransformEntry *t = nio_find_xform_locked(&r, fp, fem, node, key);
    if (t && t->has_scale) {
        t->has_scale = 0u;
        t->scale = 1.0f;
        nio_prune_empty_xform_locked(t);
        removed = 1;
    }
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_bool(ctx, removed);
}

static void fn_NiO_HasNodeTransformRotation(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fp = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fem = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    const char *node = skse_ctx_str(ctx, 3);
    const char *key = skse_ctx_str(ctx, 4);
    if (!nio_valid_ptr(ref)) { skse_ctx_ret_bool(ctx, 0); return; }
    SKSEFormRef r = skse_formref_from_ptr(ref);
    pthread_mutex_lock(&g_nio_lock);
    NioTransformEntry *t = nio_find_xform_locked(&r, fp, fem, node, key);
    int res = (t && t->has_rot) ? 1 : 0;
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_bool(ctx, res);
}

static void fn_NiO_AddNodeTransformRotation(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fp = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fem = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    const char *node = skse_ctx_str(ctx, 3);
    const char *key = skse_ctx_str(ctx, 4);
    uint32_t len = 0u, arr = skse_ctx_arr(ctx, 5, &len);
    if (!nio_valid_ptr(ref) || !key || !key[0] || !arr || (len != 3u && len != 9u)) return;
    float rot[9];
    if (len == 3u) {
        nio_euler_to_mat(skse_arr_float(arr, 0, 0.0f),
                         skse_arr_float(arr, 1, 0.0f),
                         skse_arr_float(arr, 2, 0.0f), rot);
    } else {
        for (uint32_t i = 0; i < 9u; i++) rot[i] = skse_arr_float(arr, i, 0.0f);
    }
    SKSEFormRef r = skse_formref_from_ptr(ref);
    pthread_mutex_lock(&g_nio_lock);
    NioTransformEntry *t = nio_upsert_xform_locked(&r, fp, fem, node, key);
    if (t) {
        t->has_rot = 1u;
        memcpy(t->rot, rot, sizeof(rot));
    }
    pthread_mutex_unlock(&g_nio_lock);
}

static void fn_NiO_GetNodeTransformRotation(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fp = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fem = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    const char *node = skse_ctx_str(ctx, 3);
    const char *key = skse_ctx_str(ctx, 4);
    int32_t type = skse_ctx_int(ctx, 5, 0);
    if (!nio_valid_ptr(ref) || (type != 0 && type != 1)) {
        skse_ctx_ret_flt_arr(ctx, NULL, 0);
        return;
    }
    float rot[9];
    nio_rot_identity(rot);
    if (!key || !key[0]) {
        uint32_t ni = skse_ni_find_node(ctx->c, ref, node, fp ? 1 : 0);
        pthread_mutex_lock(&g_nio_lock);
        NioBaseTransform b;
        nio_snapshot_base_xform_locked(skse_form_id_of(ref), fp, node, ni, &b);
        memcpy(rot, b.rot, sizeof(rot));
        pthread_mutex_unlock(&g_nio_lock);
    } else {
        SKSEFormRef r = skse_formref_from_ptr(ref);
        pthread_mutex_lock(&g_nio_lock);
        NioTransformEntry *t = nio_find_xform_locked(&r, fp, fem, node, key);
        if (t && t->has_rot) memcpy(rot, t->rot, sizeof(rot));
        pthread_mutex_unlock(&g_nio_lock);
    }
    if (type == 0) {
        float deg[3];
        nio_mat_to_euler(rot, deg);
        skse_ctx_ret_flt_arr(ctx, deg, 3u);
    } else {
        skse_ctx_ret_flt_arr(ctx, rot, 9u);
    }
}

static void fn_NiO_RemoveNodeTransformRotation(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fp = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fem = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    const char *node = skse_ctx_str(ctx, 3);
    const char *key = skse_ctx_str(ctx, 4);
    if (!nio_valid_ptr(ref)) { skse_ctx_ret_bool(ctx, 0); return; }
    SKSEFormRef r = skse_formref_from_ptr(ref);
    int removed = 0;
    pthread_mutex_lock(&g_nio_lock);
    NioTransformEntry *t = nio_find_xform_locked(&r, fp, fem, node, key);
    if (t && t->has_rot) {
        t->has_rot = 0u;
        nio_rot_identity(t->rot);
        nio_prune_empty_xform_locked(t);
        removed = 1;
    }
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_bool(ctx, removed);
}

static void fn_NiO_UpdateNodeTransform(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fp = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fem = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    const char *node = skse_ctx_str(ctx, 3);
    if (!nio_valid_ptr(ref)) return;
    if ((uint8_t)nio_actor_is_female(ctx->c, ref) != fem) return;
    nio_apply_node_xform_live(ctx->c, ref, fp, fem, node, 0);
}

static void fn_NiO_UpdateAllReferenceTransforms(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    if (!nio_valid_ptr(ref)) return;
    uint32_t fid = skse_form_id_of(ref);
    SKSEFormRef r = skse_formref_from_ptr(ref);
    uint8_t fem = (uint8_t)nio_actor_is_female(ctx->c, ref);

    typedef struct { uint8_t fp; char node[128]; } PendingNode;
    PendingNode list[256];
    uint32_t n = 0u;
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_transform_count && n < 256u; i++) {
        const NioTransformEntry *t = &g_transforms[i];
        if (!skse_formref_equal(&t->ref, &r) || t->is_female != fem) continue;
        int seen = 0;
        for (uint32_t j = 0; j < n; j++) {
            if (list[j].fp == t->first_person && strcasecmp(list[j].node, t->node) == 0) {
                seen = 1; break;
            }
        }
        if (!seen) {
            list[n].fp = t->first_person;
            snprintf(list[n].node, sizeof(list[n].node), "%s", t->node);
            n++;
        }
    }
    for (size_t i = 0; i < g_base_xform_count && n < 256u; i++) {
        const NioBaseTransform *b = &g_base_xforms[i];
        if (b->form_id != fid) continue;
        int seen = 0;
        for (uint32_t j = 0; j < n; j++) {
            if (list[j].fp == b->first_person && strcasecmp(list[j].node, b->node) == 0) {
                seen = 1; break;
            }
        }
        if (!seen) {
            list[n].fp = b->first_person;
            snprintf(list[n].node, sizeof(list[n].node), "%s", b->node);
            n++;
        }
    }
    pthread_mutex_unlock(&g_nio_lock);

    for (uint32_t i = 0; i < n; i++) {
        nio_apply_node_xform_live(ctx->c, ref, list[i].fp, fem, list[i].node, 0);
    }
}

void skse_nioverride_remove_ref_transforms_by_id(uint32_t ref_form_id) {
    if (!ref_form_id) return;
    SKSEFormRef r = skse_formref_from_id(ref_form_id);
    pthread_mutex_lock(&g_nio_lock);
    size_t w = 0u;
    for (size_t i = 0; i < g_transform_count; i++) {
        if (skse_formref_equal(&g_transforms[i].ref, &r)) continue;
        g_transforms[w++] = g_transforms[i];
    }
    g_transform_count = w;
    pthread_mutex_unlock(&g_nio_lock);
}

static void fn_NiO_RemoveAllReferenceTransforms(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    if (!nio_valid_ptr(ref)) return;
    uint32_t fid = skse_form_id_of(ref);

    NioBaseTransform restore[256];
    uint32_t rc = 0u;
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_base_xform_count && rc < 256u; i++) {
        if (g_base_xforms[i].form_id == fid) restore[rc++] = g_base_xforms[i];
    }
    pthread_mutex_unlock(&g_nio_lock);

    skse_nioverride_remove_ref_transforms_by_id(fid);
    for (uint32_t i = 0; i < rc; i++) {
        nio_apply_node_xform_live(ctx->c, ref, restore[i].first_person, 0, restore[i].node, 1);
    }
}

static void fn_NiO_RemoveAllTransforms(PapyrusCtx *ctx) {
    NioBaseTransform restore[512];
    uint32_t rc = 0u;
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_base_xform_count && rc < 512u; i++) {
        restore[rc++] = g_base_xforms[i];
    }
    g_transform_count = 0u;
    pthread_mutex_unlock(&g_nio_lock);

    for (uint32_t i = 0; i < rc; i++) {
        uint32_t ref = skse_lookup_form_by_id(ctx->c, restore[i].form_id);
        if (nio_valid_ptr(ref)) {
            nio_apply_node_xform_live(ctx->c, ref, restore[i].first_person, 0, restore[i].node, 1);
        }
    }
}

static void fn_NiO_GetInverseTransform(PapyrusCtx *ctx) {
    uint32_t plen = 0u, rlen = 0u;
    uint32_t parr = skse_ctx_arr(ctx, 0, &plen);
    uint32_t rarr = skse_ctx_arr(ctx, 1, &rlen);
    float s = skse_ctx_float(ctx, 2, 1.0f);

    float r[9];
    nio_rot_identity(r);
    if (rarr && rlen == 9u) {
        for (uint32_t i = 0; i < 9u; i++) r[i] = skse_arr_float(rarr, i, 0.0f);
    } else if (rarr && rlen == 3u) {
        nio_euler_to_mat(skse_arr_float(rarr, 0, 0.0f),
                         skse_arr_float(rarr, 1, 0.0f),
                         skse_arr_float(rarr, 2, 0.0f), r);
    }

    float pos[3] = { 0.0f, 0.0f, 0.0f };
    if (parr && plen == 3u) {
        for (uint32_t i = 0; i < 3u; i++) pos[i] = skse_arr_float(parr, i, 0.0f);
    }

    float inv_s = (s != 0.0f) ? (1.0f / s) : 0.0f;
    float inv_r[9] = {
        r[0], r[3], r[6],
        r[1], r[4], r[7],
        r[2], r[5], r[8],
    };
    float inv_p[3];
    for (int i = 0; i < 3; i++) {
        inv_p[i] = -inv_s * (inv_r[i * 3 + 0] * pos[0] +
                             inv_r[i * 3 + 1] * pos[1] +
                             inv_r[i * 3 + 2] * pos[2]);
    }

    if (parr && plen == 3u) {
        for (uint32_t i = 0; i < 3u; i++) skse_arr_set_float(ctx, parr, i, inv_p[i]);
    }
    if (rarr && rlen == 9u) {
        for (uint32_t i = 0; i < 9u; i++) skse_arr_set_float(ctx, rarr, i, inv_r[i]);
    } else if (rarr && rlen == 3u) {
        float deg[3];
        nio_mat_to_euler(inv_r, deg);
        for (uint32_t i = 0; i < 3u; i++) skse_arr_set_float(ctx, rarr, i, deg[i]);
    }
    skse_ctx_ret_float(ctx, inv_s);
}

static void fn_NiO_SetNodeDestination(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fp = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fem = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    const char *node = skse_ctx_str(ctx, 3);
    const char *dest = skse_ctx_str(ctx, 4);
    if (!nio_valid_ptr(ref)) return;
    SKSEFormRef r = skse_formref_from_ptr(ref);
    pthread_mutex_lock(&g_nio_lock);
    NioTransformEntry *t = nio_upsert_xform_locked(&r, fp, fem, node, "NodeDestination");
    if (t) {
        t->has_dest = 1u;
        snprintf(t->dest, sizeof(t->dest), "%s", dest ? dest : "");
    }
    pthread_mutex_unlock(&g_nio_lock);
}

static void fn_NiO_GetNodeDestination(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fp = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fem = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    const char *node = skse_ctx_str(ctx, 3);
    if (!nio_valid_ptr(ref)) { skse_ctx_ret_str(ctx, ""); return; }
    SKSEFormRef r = skse_formref_from_ptr(ref);
    char out[128] = "";
    pthread_mutex_lock(&g_nio_lock);
    NioTransformEntry *t = nio_find_xform_locked(&r, fp, fem, node, "NodeDestination");
    if (t && t->has_dest) snprintf(out, sizeof(out), "%s", t->dest);
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_str(ctx, out);
}

static void fn_NiO_RemoveNodeDestination(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fp = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fem = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    const char *node = skse_ctx_str(ctx, 3);
    if (!nio_valid_ptr(ref)) { skse_ctx_ret_bool(ctx, 0); return; }
    SKSEFormRef r = skse_formref_from_ptr(ref);
    int removed = 0;
    pthread_mutex_lock(&g_nio_lock);
    NioTransformEntry *t = nio_find_xform_locked(&r, fp, fem, node, "NodeDestination");
    if (t && t->has_dest) {
        t->has_dest = 0u;
        t->dest[0] = '\0';
        nio_prune_empty_xform_locked(t);
        removed = 1;
    }
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_bool(ctx, removed);
}

static void fn_NiO_GetNodeTransformNames(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fp = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fem = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    if (!nio_valid_ptr(ref)) { skse_ctx_ret_str_arr(ctx, NULL, 0); return; }
    SKSEFormRef r = skse_formref_from_ptr(ref);
    const char *nodes[512];
    uint32_t n = 0u;
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_transform_count && n < 512u; i++) {
        const NioTransformEntry *t = &g_transforms[i];
        if (t->first_person != fp || t->is_female != fem || !skse_formref_equal(&t->ref, &r)) continue;
        int seen = 0;
        for (uint32_t j = 0; j < n; j++) {
            if (strcasecmp(nodes[j], t->node) == 0) { seen = 1; break; }
        }
        if (!seen) nodes[n++] = t->node;
    }
    char *dups[512];
    for (uint32_t i = 0; i < n; i++) dups[i] = nio_strdup(nodes[i]);
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_str_arr(ctx, (const char *const *)dups, n);
    for (uint32_t i = 0; i < n; i++) free(dups[i]);
}

static void fn_NiO_GetNodeTransformKeys(PapyrusCtx *ctx) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    uint8_t fp = skse_ctx_bool(ctx, 1, 0) ? 1u : 0u;
    uint8_t fem = skse_ctx_bool(ctx, 2, 0) ? 1u : 0u;
    const char *node = skse_ctx_str(ctx, 3);
    if (!nio_valid_ptr(ref)) { skse_ctx_ret_str_arr(ctx, NULL, 0); return; }
    SKSEFormRef r = skse_formref_from_ptr(ref);
    const char *keys[512];
    uint32_t n = 0u;
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_transform_count && n < 512u; i++) {
        const NioTransformEntry *t = &g_transforms[i];
        if (t->first_person != fp || t->is_female != fem ||
            !skse_formref_equal(&t->ref, &r) || strcasecmp(t->node, node) != 0) continue;
        keys[n++] = t->key;
    }
    char *dups[512];
    for (uint32_t i = 0; i < n; i++) dups[i] = nio_strdup(keys[i]);
    pthread_mutex_unlock(&g_nio_lock);
    skse_ctx_ret_str_arr(ctx, (const char *const *)dups, n);
    for (uint32_t i = 0; i < n; i++) free(dups[i]);
}

// ---- NiExtraData Readers (verified NiAVObject +0x10/+0x14, NiExtraData +0x08/+0x0C/+0x10) ----

static uint32_t nio_find_extra_data(CPU *c, uint32_t ni_node, const char *data_name, uint32_t target_rtti) {
    if (!c || !MEM || !nio_valid_ptr(ni_node) || !data_name || !data_name[0]) return 0u;
    uint32_t arr = G32(ni_node + NIAV_EXTRA_ARR);
    uint16_t len = (uint16_t)(MEM[ni_node + NIAV_EXTRA_LEN] | ((uint16_t)MEM[ni_node + NIAV_EXTRA_LEN + 1u] << 8));
    if (!nio_valid_ptr(arr) || len == 0u || len > 512u) return 0u;
    for (uint16_t i = 0; i < len; i++) {
        uint32_t ed = G32(arr + (uint32_t)i * 4u);
        if (!nio_valid_ptr(ed)) continue;
        uint32_t nm = G32(ed + 0x08u);
        if (!nio_valid_ptr(nm) || strcasecmp(GSTR(nm), data_name) != 0) continue;
        uint32_t casted = skse_rtti_cast(c, ed, TESV_RTTI_NiExtraData, target_rtti);
        if (nio_valid_ptr(casted)) return casted;
    }
    return 0u;
}

static uint32_t nio_extra_lookup(PapyrusCtx *ctx, uint32_t rtti) {
    uint32_t ref = skse_ctx_form(ctx, 0);
    int fp = skse_ctx_bool(ctx, 1, 0);
    const char *node_name = skse_ctx_str(ctx, 2);
    const char *data_name = skse_ctx_str(ctx, 3);
    if (!nio_valid_ptr(ref)) return 0u;
    uint32_t node = skse_ni_find_node(ctx->c, ref, node_name, fp);
    return node ? nio_find_extra_data(ctx->c, node, data_name, rtti) : 0u;
}

static void fn_NiO_GetBooleanExtraData(PapyrusCtx *ctx) {
    uint32_t ed = nio_extra_lookup(ctx, TESV_RTTI_NiBooleanExtraData);
    skse_ctx_ret_bool(ctx, ed ? (MEM[ed + 0x0Cu] != 0) : 0);
}
static void fn_NiO_GetIntegerExtraData(PapyrusCtx *ctx) {
    uint32_t ed = nio_extra_lookup(ctx, TESV_RTTI_NiIntegerExtraData);
    skse_ctx_ret_int(ctx, ed ? (int32_t)G32(ed + 0x0Cu) : 0);
}
static void fn_NiO_GetIntegersExtraData(PapyrusCtx *ctx) {
    uint32_t ed = nio_extra_lookup(ctx, TESV_RTTI_NiIntegersExtraData);
    uint32_t sz = ed ? G32(ed + 0x0Cu) : 0u;
    uint32_t ptr = ed ? G32(ed + 0x10u) : 0u;
    if (!ed || !nio_valid_ptr(ptr) || sz == 0u || sz > 2048u) {
        skse_ctx_ret_int_arr(ctx, NULL, 0);
        return;
    }
    int32_t vals[2048];
    for (uint32_t i = 0; i < sz; i++) vals[i] = (int32_t)G32(ptr + i * 4u);
    skse_ctx_ret_int_arr(ctx, vals, sz);
}
static void fn_NiO_GetFloatExtraData(PapyrusCtx *ctx) {
    uint32_t ed = nio_extra_lookup(ctx, TESV_RTTI_NiFloatExtraData);
    skse_ctx_ret_float(ctx, ed ? nio_rd_f32(ed + 0x0Cu) : 0.0f);
}
static void fn_NiO_GetFloatsExtraData(PapyrusCtx *ctx) {
    uint32_t ed = nio_extra_lookup(ctx, TESV_RTTI_NiFloatsExtraData);
    uint32_t sz = ed ? G32(ed + 0x0Cu) : 0u;
    uint32_t ptr = ed ? G32(ed + 0x10u) : 0u;
    if (!ed || !nio_valid_ptr(ptr) || sz == 0u || sz > 2048u) {
        skse_ctx_ret_flt_arr(ctx, NULL, 0);
        return;
    }
    float vals[2048];
    for (uint32_t i = 0; i < sz; i++) vals[i] = nio_rd_f32(ptr + i * 4u);
    skse_ctx_ret_flt_arr(ctx, vals, sz);
}
static void fn_NiO_GetStringExtraData(PapyrusCtx *ctx) {
    uint32_t ed = nio_extra_lookup(ctx, TESV_RTTI_NiStringExtraData);
    uint32_t s = ed ? G32(ed + 0x0Cu) : 0u;
    skse_ctx_ret_str(ctx, nio_valid_ptr(s) ? GSTR(s) : "");
}
static void fn_NiO_GetStringsExtraData(PapyrusCtx *ctx) {
    uint32_t ed = nio_extra_lookup(ctx, TESV_RTTI_NiStringsExtraData);
    uint32_t sz = ed ? G32(ed + 0x0Cu) : 0u;
    uint32_t ptr = ed ? G32(ed + 0x10u) : 0u;
    if (!ed || !nio_valid_ptr(ptr) || sz == 0u || sz > 1024u) {
        skse_ctx_ret_str_arr(ctx, NULL, 0);
        return;
    }
    const char *vals[1024];
    for (uint32_t i = 0; i < sz; i++) {
        uint32_t s = G32(ptr + i * 4u);
        vals[i] = nio_valid_ptr(s) ? GSTR(s) : "";
    }
    skse_ctx_ret_str_arr(ctx, vals, sz);
}

// ---- Scaleform Plugin ("NiOverride") ----

static void gfx_nio_get_dye_items(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    uint32_t movie = G32(params + 0x04u);
    if (!ret || !movie) return;
    skse_gfx_create_array(c, movie, ret);
    uint32_t elem = gmalloc(16u);
    if (!elem) return;
    pthread_mutex_lock(&g_nio_lock);
    for (size_t i = 0; i < g_form_dye_count; i++) {
        uint32_t form = skse_formref_resolve_ptr(c, &g_form_dyes[i].form);
        if (!nio_valid_ptr(form)) continue;
        memset(MEM + elem, 0, 16u);
        skse_gfx_create_object(c, movie, elem);
        skse_gfx_set_member_number(c, elem, "formId", (double)skse_form_id_of(form));
        skse_gfx_set_member_number(c, elem, "color", (double)g_form_dyes[i].color);
        const char *nm = skse_form_get_name(form);
        skse_gfx_set_member_string(c, movie, elem, "name", nm ? nm : "");
        skse_gfx_push_back(c, ret, elem);
        skse_gfx_release_val(c, elem);
    }
    pthread_mutex_unlock(&g_nio_lock);
    gfree(elem);
}

static void gfx_nio_get_dyeable_items(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    uint32_t movie = G32(params + 0x04u);
    if (!ret || !movie) return;
    skse_gfx_create_array(c, movie, ret);
}

static void gfx_nio_set_item_dye_color(CPU *c, uint32_t params) {
    uint32_t argc = G32(params + 0x14u);
    uint32_t args = G32(params + 0x10u);
    if (argc < 3 || !args) return;
    uint32_t form_id = (uint32_t)skse_gfx_val_number(args + 0u);
    uint32_t obj = args + 16u;
    int32_t mask_idx = (int32_t)skse_gfx_val_number(args + 32u);
    int clear = (argc < 4) || ((G32(args + 48u + 4u) & 0x8fu) <= SKSE_GFX_NULL);
    uint32_t color = clear ? 0u : (uint32_t)skse_gfx_val_number(args + 48u);

    uint32_t actor = form_id ? skse_lookup_form_by_id(c, form_id) : 0u;
    if (!nio_valid_ptr(actor)) return;

    uint32_t tmp = gmalloc(16u);
    uint32_t wslot = 0u, smask = 0u;
    if (tmp) {
        if (skse_gfx_get_member(c, obj, "weaponSlot", tmp)) {
            wslot = (uint32_t)skse_gfx_val_number(tmp);
            skse_gfx_release_val(c, tmp);
        }
        if (skse_gfx_get_member(c, obj, "slotMask", tmp)) {
            smask = (uint32_t)skse_gfx_val_number(tmp);
            skse_gfx_release_val(c, tmp);
        }
        gfree(tmp);
    }

    uint32_t item = smask ? skse_actor_get_worn_form(c, actor, smask) : actor;
    if (!nio_valid_ptr(item)) item = actor;
    SKSEFormRef r_own = skse_formref_from_ptr(actor);
    SKSEFormRef r_itm = skse_formref_from_ptr(item);

    pthread_mutex_lock(&g_nio_lock);
    uint32_t uid = 0u;
    for (size_t i = 0; i < g_unique_count; i++) {
        if (!g_unique_items[i].is_self_obj &&
            skse_formref_equal(&g_unique_items[i].owner, &r_own) &&
            g_unique_items[i].weapon_slot == wslot &&
            g_unique_items[i].slot_mask == smask) {
            uid = g_unique_items[i].unique_id;
            break;
        }
    }
    if (!uid) {
        if (g_unique_count == g_unique_cap) {
            size_t ncap = g_unique_cap ? g_unique_cap * 2u : 16u;
            NioUniqueItem *arr = (NioUniqueItem *)realloc(g_unique_items, ncap * sizeof(*arr));
            if (arr) { g_unique_items = arr; g_unique_cap = ncap; }
        }
        if (g_unique_count < g_unique_cap) {
            uid = g_next_unique_id++;
            NioUniqueItem *nu = &g_unique_items[g_unique_count++];
            nu->unique_id = uid;
            nu->owner = r_own;
            nu->item = r_itm;
            nu->weapon_slot = wslot;
            nu->slot_mask = smask;
            nu->is_self_obj = 0u;
        }
    }
    pthread_mutex_unlock(&g_nio_lock);
    if (uid) {
        if (clear) nio_clear_item_dye(uid, mask_idx);
        else       nio_set_item_dye(uid, mask_idx, color);
        skse_events_dispatch_ninode_update(c, actor);
    }
}

static void init_nioverride_scaleform(CPU *c, uint32_t movie, uint32_t plugin_obj) {
    struct { const char *name; uint32_t n; uint32_t sp; } groups[4] = {
        { "body", g_num_body_overlays, g_num_spell_body_overlays },
        { "hand", g_num_hand_overlays, g_num_spell_hand_overlays },
        { "feet", g_num_feet_overlays, g_num_spell_feet_overlays },
        { "face", g_num_face_overlays, g_num_spell_face_overlays },
    };
    uint32_t sub = gmalloc(16u);
    if (sub) {
        for (int i = 0; i < 4; i++) {
            memset(MEM + sub, 0, 16u);
            skse_gfx_create_object(c, movie, sub);
            skse_gfx_set_member_number(c, sub, "iNumOverlays", (double)groups[i].n);
            skse_gfx_set_member_number(c, sub, "iSpellOverlays", (double)groups[i].sp);
            skse_gfx_set_member(c, plugin_obj, groups[i].name, sub);
            skse_gfx_release_val(c, sub);
        }
        gfree(sub);
    }
    skse_gfx_set_member_bool(c, plugin_obj, "bPlayerOnly", g_player_only);
    skse_scaleform_bind_fn(c, movie, plugin_obj, "GetDyeItems", gfx_nio_get_dye_items);
    skse_scaleform_bind_fn(c, movie, plugin_obj, "GetDyeableItems", gfx_nio_get_dyeable_items);
    skse_scaleform_bind_fn(c, movie, plugin_obj, "SetItemDyeColor", gfx_nio_set_item_dye_color);
}

void skse_nioverride_register_scaleform(void) {
    skse_scaleform_register_plugin("NiOverride", init_nioverride_scaleform);
}

// ---- JSON Serialization (Cosave & CharGen .jslot Preset Interop) ----

static SKSEJson *nio_formref_to_json(const SKSEFormRef *r) {
    char buf[320];
    skse_formref_encode_pu(r, buf, sizeof(buf));
    return skse_json_str(buf);
}

static int nio_json_to_formref(const SKSEJson *j, SKSEFormRef *out) {
    const char *s = skse_json_as_str(j, "");
    return skse_formref_decode_pu(s, out);
}

static SKSEJson *nio_variant_to_json(const NioOverrideEntry *e) {
    SKSEJson *jv = skse_json_object();
    skse_json_obj_set(jv, "key", skse_json_int((int64_t)e->key), 0);
    skse_json_obj_set(jv, "type", skse_json_int((int64_t)e->val_type), 0);
    skse_json_obj_set(jv, "index", skse_json_int((int64_t)e->index), 0);
    if (e->val_type == NIO_TYPE_BOOL)        skse_json_obj_set(jv, "data", skse_json_bool(e->v.b != 0), 0);
    else if (e->val_type == NIO_TYPE_INT)    skse_json_obj_set(jv, "data", skse_json_int((int64_t)e->v.i32), 0);
    else if (e->val_type == NIO_TYPE_FLOAT)  skse_json_obj_set(jv, "data", skse_json_float((double)e->v.f32), 0);
    else if (e->val_type == NIO_TYPE_STRING) skse_json_obj_set(jv, "data", skse_json_str(e->str ? e->str : ""), 0);
    else if (e->val_type == NIO_TYPE_IDENTIFIER) skse_json_obj_set(jv, "data", nio_formref_to_json(&e->tex_set), 0);
    return jv;
}

static void nio_json_to_variant(const SKSEJson *jv, NioOverrideEntry *e) {
    e->key = (uint16_t)skse_json_as_int(skse_json_obj_get(jv, "key", 0), 0);
    e->val_type = (uint8_t)skse_json_as_int(skse_json_obj_get(jv, "type", 0), 0);
    e->index = (int8_t)skse_json_as_int(skse_json_obj_get(jv, "index", 0), -1);
    const SKSEJson *d = skse_json_obj_get(jv, "data", 0);
    if (e->val_type == NIO_TYPE_BOOL)        e->v.b = skse_json_as_bool(d, 0) ? 1u : 0u;
    else if (e->val_type == NIO_TYPE_INT)    e->v.i32 = (int32_t)skse_json_as_int(d, 0);
    else if (e->val_type == NIO_TYPE_FLOAT)  e->v.f32 = (float)skse_json_as_float(d, 0.0);
    else if (e->val_type == NIO_TYPE_STRING) e->str = nio_strdup(skse_json_as_str(d, ""));
    else if (e->val_type == NIO_TYPE_IDENTIFIER) nio_json_to_formref(d, &e->tex_set);
}

SKSEJson *skse_nioverride_export_json(void) {
    SKSEJson *root = skse_json_object();
    if (!root) return NULL;

    pthread_mutex_lock(&g_nio_lock);

    SKSEJson *ovrs = skse_json_array();
    for (size_t i = 0; i < g_override_count; i++) {
        const NioOverrideEntry *e = &g_overrides[i];
        SKSEJson *je = nio_variant_to_json(e);
        skse_json_obj_set(je, "domain", skse_json_int((int64_t)e->domain), 0);
        skse_json_obj_set(je, "ref", nio_formref_to_json(&e->ref), 0);
        skse_json_obj_set(je, "isFemale", skse_json_bool(e->is_female != 0), 0);
        skse_json_obj_set(je, "firstPerson", skse_json_bool(e->first_person != 0), 0);
        if (e->domain == NIO_OVR_ARMOR) {
            skse_json_obj_set(je, "armor", nio_formref_to_json(&e->armor), 0);
            skse_json_obj_set(je, "addon", nio_formref_to_json(&e->addon), 0);
        } else if (e->domain == NIO_OVR_WEAPON) {
            skse_json_obj_set(je, "weapon", nio_formref_to_json(&e->weapon), 0);
        } else if (e->domain == NIO_OVR_SKIN) {
            skse_json_obj_set(je, "slotMask", skse_json_int((int64_t)e->slot_mask), 0);
        }
        if (e->node[0]) skse_json_obj_set(je, "node", skse_json_str(e->node), 0);
        skse_json_arr_push(ovrs, je);
    }
    skse_json_obj_set(root, "overrides", ovrs, 0);

    SKSEJson *xfms = skse_json_array();
    for (size_t i = 0; i < g_transform_count; i++) {
        const NioTransformEntry *t = &g_transforms[i];
        SKSEJson *jt = skse_json_object();
        skse_json_obj_set(jt, "ref", nio_formref_to_json(&t->ref), 0);
        skse_json_obj_set(jt, "firstPerson", skse_json_bool(t->first_person != 0), 0);
        skse_json_obj_set(jt, "isFemale", skse_json_bool(t->is_female != 0), 0);
        skse_json_obj_set(jt, "node", skse_json_str(t->node), 0);
        skse_json_obj_set(jt, "key", skse_json_str(t->key), 0);
        if (t->has_pos) {
            SKSEJson *pa = skse_json_array();
            for (int k = 0; k < 3; k++) skse_json_arr_push(pa, skse_json_float((double)t->pos[k]));
            skse_json_obj_set(jt, "pos", pa, 0);
        }
        if (t->has_scale) skse_json_obj_set(jt, "scale", skse_json_float((double)t->scale), 0);
        if (t->has_rot) {
            SKSEJson *ra = skse_json_array();
            for (int k = 0; k < 9; k++) skse_json_arr_push(ra, skse_json_float((double)t->rot[k]));
            skse_json_obj_set(jt, "rot", ra, 0);
        }
        if (t->has_dest) skse_json_obj_set(jt, "dest", skse_json_str(t->dest), 0);
        skse_json_arr_push(xfms, jt);
    }
    skse_json_obj_set(root, "transforms", xfms, 0);

    SKSEJson *mrps = skse_json_array();
    for (size_t i = 0; i < g_morph_count; i++) {
        SKSEJson *jm = skse_json_object();
        skse_json_obj_set(jm, "ref", nio_formref_to_json(&g_morphs[i].ref), 0);
        skse_json_obj_set(jm, "morph", skse_json_str(g_morphs[i].morph), 0);
        skse_json_obj_set(jm, "key", skse_json_str(g_morphs[i].key), 0);
        skse_json_obj_set(jm, "value", skse_json_float((double)g_morphs[i].value), 0);
        skse_json_arr_push(mrps, jm);
    }
    skse_json_obj_set(root, "bodyMorphs", mrps, 0);

    SKSEJson *ovls = skse_json_array();
    for (size_t i = 0; i < g_overlay_count; i++) {
        skse_json_arr_push(ovls, nio_formref_to_json(&g_overlays[i].ref));
    }
    skse_json_obj_set(root, "overlays", ovls, 0);

    SKSEJson *uis = skse_json_array();
    for (size_t i = 0; i < g_unique_count; i++) {
        const NioUniqueItem *u = &g_unique_items[i];
        SKSEJson *ju = skse_json_object();
        skse_json_obj_set(ju, "uid", skse_json_int((int64_t)u->unique_id), 0);
        skse_json_obj_set(ju, "owner", nio_formref_to_json(&u->owner), 0);
        skse_json_obj_set(ju, "item", nio_formref_to_json(&u->item), 0);
        skse_json_obj_set(ju, "weaponSlot", skse_json_int((int64_t)u->weapon_slot), 0);
        skse_json_obj_set(ju, "slotMask", skse_json_int((int64_t)u->slot_mask), 0);
        skse_json_obj_set(ju, "selfObj", skse_json_bool(u->is_self_obj != 0), 0);
        skse_json_arr_push(uis, ju);
    }
    skse_json_obj_set(root, "uniqueItems", uis, 0);

    SKSEJson *idyes = skse_json_array();
    for (size_t i = 0; i < g_item_dye_count; i++) {
        SKSEJson *jd = skse_json_object();
        skse_json_obj_set(jd, "uid", skse_json_int((int64_t)g_item_dyes[i].unique_id), 0);
        skse_json_obj_set(jd, "mask", skse_json_int((int64_t)g_item_dyes[i].mask_index), 0);
        skse_json_obj_set(jd, "color", skse_json_int((int64_t)g_item_dyes[i].color), 0);
        skse_json_arr_push(idyes, jd);
    }
    skse_json_obj_set(root, "itemDyes", idyes, 0);

    SKSEJson *fdyes = skse_json_array();
    for (size_t i = 0; i < g_form_dye_count; i++) {
        SKSEJson *jd = skse_json_object();
        skse_json_obj_set(jd, "form", nio_formref_to_json(&g_form_dyes[i].form), 0);
        skse_json_obj_set(jd, "color", skse_json_int((int64_t)g_form_dyes[i].color), 0);
        skse_json_arr_push(fdyes, jd);
    }
    skse_json_obj_set(root, "formDyes", fdyes, 0);

    pthread_mutex_unlock(&g_nio_lock);
    return root;
}

void skse_nioverride_import_json(const SKSEJson *root) {
    if (!root || skse_json_type(root) != SKSE_JSON_OBJECT) return;
    skse_plugin_nioverride_reset();

    pthread_mutex_lock(&g_nio_lock);

    const SKSEJson *ovrs = skse_json_obj_get(root, "overrides", 0);
    for (size_t i = 0; i < skse_json_arr_len(ovrs); i++) {
        const SKSEJson *je = skse_json_arr_get(ovrs, i);
        SKSEFormRef r_ref = {0}, r_arm = {0}, r_add = {0}, r_wpn = {0};
        if (!nio_json_to_formref(skse_json_obj_get(je, "ref", 0), &r_ref)) continue;
        nio_json_to_formref(skse_json_obj_get(je, "armor", 0), &r_arm);
        nio_json_to_formref(skse_json_obj_get(je, "addon", 0), &r_add);
        nio_json_to_formref(skse_json_obj_get(je, "weapon", 0), &r_wpn);
        NioOverrideEntry tmp;
        memset(&tmp, 0, sizeof(tmp));
        nio_json_to_variant(je, &tmp);
        NioOverrideEntry *slot = nio_upsert_override_locked(
            (NioOverrideDomain)skse_json_as_int(skse_json_obj_get(je, "domain", 0), 0),
            &r_ref,
            skse_json_as_bool(skse_json_obj_get(je, "isFemale", 0), 0) ? 1u : 0u,
            skse_json_as_bool(skse_json_obj_get(je, "firstPerson", 0), 0) ? 1u : 0u,
            &r_arm, &r_add, &r_wpn,
            (uint32_t)skse_json_as_int(skse_json_obj_get(je, "slotMask", 0), 0),
            skse_json_as_str(skse_json_obj_get(je, "node", 0), ""),
            tmp.key, tmp.index);
        if (slot) {
            slot->val_type = tmp.val_type;
            slot->v = tmp.v;
            slot->tex_set = tmp.tex_set;
            slot->str = tmp.str;
            tmp.str = NULL;
        }
        nio_override_free_fields(&tmp);
    }

    const SKSEJson *xfms = skse_json_obj_get(root, "transforms", 0);
    for (size_t i = 0; i < skse_json_arr_len(xfms); i++) {
        const SKSEJson *jt = skse_json_arr_get(xfms, i);
        SKSEFormRef r_ref = {0};
        if (!nio_json_to_formref(skse_json_obj_get(jt, "ref", 0), &r_ref)) continue;
        NioTransformEntry *t = nio_upsert_xform_locked(
            &r_ref,
            skse_json_as_bool(skse_json_obj_get(jt, "firstPerson", 0), 0) ? 1u : 0u,
            skse_json_as_bool(skse_json_obj_get(jt, "isFemale", 0), 0) ? 1u : 0u,
            skse_json_as_str(skse_json_obj_get(jt, "node", 0), ""),
            skse_json_as_str(skse_json_obj_get(jt, "key", 0), ""));
        if (!t) continue;
        const SKSEJson *pa = skse_json_obj_get(jt, "pos", 0);
        if (pa && skse_json_arr_len(pa) == 3u) {
            t->has_pos = 1u;
            for (int k = 0; k < 3; k++) t->pos[k] = (float)skse_json_as_float(skse_json_arr_get(pa, (size_t)k), 0.0);
        }
        const SKSEJson *sc = skse_json_obj_get(jt, "scale", 0);
        if (sc && skse_json_type(sc) != SKSE_JSON_NULL) {
            t->has_scale = 1u;
            t->scale = (float)skse_json_as_float(sc, 1.0);
        }
        const SKSEJson *ra = skse_json_obj_get(jt, "rot", 0);
        if (ra && skse_json_arr_len(ra) == 9u) {
            t->has_rot = 1u;
            for (int k = 0; k < 9; k++) t->rot[k] = (float)skse_json_as_float(skse_json_arr_get(ra, (size_t)k), 0.0);
        }
        const SKSEJson *dst = skse_json_obj_get(jt, "dest", 0);
        if (dst && skse_json_type(dst) == SKSE_JSON_STRING) {
            t->has_dest = 1u;
            snprintf(t->dest, sizeof(t->dest), "%s", skse_json_as_str(dst, ""));
        }
    }

    const SKSEJson *mrps = skse_json_obj_get(root, "bodyMorphs", 0);
    for (size_t i = 0; i < skse_json_arr_len(mrps); i++) {
        const SKSEJson *jm = skse_json_arr_get(mrps, i);
        SKSEFormRef r_ref = {0};
        if (!nio_json_to_formref(skse_json_obj_get(jm, "ref", 0), &r_ref)) continue;
        if (g_morph_count == g_morph_cap) {
            size_t ncap = g_morph_cap ? g_morph_cap * 2u : 32u;
            NioBodyMorphEntry *arr = (NioBodyMorphEntry *)realloc(g_morphs, ncap * sizeof(*arr));
            if (!arr) break;
            g_morphs = arr;
            g_morph_cap = ncap;
        }
        NioBodyMorphEntry *e = &g_morphs[g_morph_count++];
        e->ref = r_ref;
        snprintf(e->morph, sizeof(e->morph), "%s", skse_json_as_str(skse_json_obj_get(jm, "morph", 0), ""));
        snprintf(e->key, sizeof(e->key), "%s", skse_json_as_str(skse_json_obj_get(jm, "key", 0), ""));
        e->value = (float)skse_json_as_float(skse_json_obj_get(jm, "value", 0), 0.0);
    }

    const SKSEJson *ovls = skse_json_obj_get(root, "overlays", 0);
    for (size_t i = 0; i < skse_json_arr_len(ovls); i++) {
        SKSEFormRef r_ref = {0};
        if (!nio_json_to_formref(skse_json_arr_get(ovls, i), &r_ref)) continue;
        if (g_overlay_count == g_overlay_cap) {
            size_t ncap = g_overlay_cap ? g_overlay_cap * 2u : 16u;
            NioOverlayEntry *arr = (NioOverlayEntry *)realloc(g_overlays, ncap * sizeof(*arr));
            if (!arr) break;
            g_overlays = arr;
            g_overlay_cap = ncap;
        }
        g_overlays[g_overlay_count++].ref = r_ref;
    }

    const SKSEJson *uis = skse_json_obj_get(root, "uniqueItems", 0);
    for (size_t i = 0; i < skse_json_arr_len(uis); i++) {
        const SKSEJson *ju = skse_json_arr_get(uis, i);
        if (g_unique_count == g_unique_cap) {
            size_t ncap = g_unique_cap ? g_unique_cap * 2u : 16u;
            NioUniqueItem *arr = (NioUniqueItem *)realloc(g_unique_items, ncap * sizeof(*arr));
            if (!arr) break;
            g_unique_items = arr;
            g_unique_cap = ncap;
        }
        NioUniqueItem *u = &g_unique_items[g_unique_count++];
        memset(u, 0, sizeof(*u));
        u->unique_id = (uint32_t)skse_json_as_int(skse_json_obj_get(ju, "uid", 0), 0);
        nio_json_to_formref(skse_json_obj_get(ju, "owner", 0), &u->owner);
        nio_json_to_formref(skse_json_obj_get(ju, "item", 0), &u->item);
        u->weapon_slot = (uint32_t)skse_json_as_int(skse_json_obj_get(ju, "weaponSlot", 0), 0);
        u->slot_mask = (uint32_t)skse_json_as_int(skse_json_obj_get(ju, "slotMask", 0), 0);
        u->is_self_obj = skse_json_as_bool(skse_json_obj_get(ju, "selfObj", 0), 0) ? 1u : 0u;
        if (u->unique_id >= g_next_unique_id) g_next_unique_id = u->unique_id + 1u;
    }

    const SKSEJson *idyes = skse_json_obj_get(root, "itemDyes", 0);
    for (size_t i = 0; i < skse_json_arr_len(idyes); i++) {
        const SKSEJson *jd = skse_json_arr_get(idyes, i);
        if (g_item_dye_count == g_item_dye_cap) {
            size_t ncap = g_item_dye_cap ? g_item_dye_cap * 2u : 16u;
            NioItemDyeEntry *arr = (NioItemDyeEntry *)realloc(g_item_dyes, ncap * sizeof(*arr));
            if (!arr) break;
            g_item_dyes = arr;
            g_item_dye_cap = ncap;
        }
        g_item_dyes[g_item_dye_count].unique_id = (uint32_t)skse_json_as_int(skse_json_obj_get(jd, "uid", 0), 0);
        g_item_dyes[g_item_dye_count].mask_index = (int32_t)skse_json_as_int(skse_json_obj_get(jd, "mask", 0), 0);
        g_item_dyes[g_item_dye_count].color = (uint32_t)skse_json_as_int(skse_json_obj_get(jd, "color", 0), 0);
        g_item_dye_count++;
    }

    const SKSEJson *fdyes = skse_json_obj_get(root, "formDyes", 0);
    for (size_t i = 0; i < skse_json_arr_len(fdyes); i++) {
        const SKSEJson *jd = skse_json_arr_get(fdyes, i);
        SKSEFormRef r_f = {0};
        if (!nio_json_to_formref(skse_json_obj_get(jd, "form", 0), &r_f)) continue;
        if (g_form_dye_count == g_form_dye_cap) {
            size_t ncap = g_form_dye_cap ? g_form_dye_cap * 2u : 16u;
            NioFormDyeEntry *arr = (NioFormDyeEntry *)realloc(g_form_dyes, ncap * sizeof(*arr));
            if (!arr) break;
            g_form_dyes = arr;
            g_form_dye_cap = ncap;
        }
        g_form_dyes[g_form_dye_count].form = r_f;
        g_form_dyes[g_form_dye_count].color = (uint32_t)skse_json_as_int(skse_json_obj_get(jd, "color", 0), 0);
        g_form_dye_count++;
    }

    pthread_mutex_unlock(&g_nio_lock);
}

// Export RaceMenu .jslot-compatible transforms, overrides, skinOverrides, bodyMorphs for one actor.
SKSEJson *skse_nioverride_export_actor_preset_json(uint32_t actor_form_id, int is_female) {
    SKSEJson *res = skse_json_object();
    if (!res) return NULL;
    SKSEFormRef r = skse_formref_from_id(actor_form_id);
    uint8_t fem = is_female ? 1u : 0u;

    pthread_mutex_lock(&g_nio_lock);

    // transforms[] matching RaceMenu MorphHandler::SaveJsonPreset schema
    SKSEJson *j_xforms = skse_json_array();
    for (uint8_t fp = 0; fp <= 1u; fp++) {
        for (size_t i = 0; i < g_transform_count; i++) {
            const NioTransformEntry *t = &g_transforms[i];
            if (t->first_person != fp || t->is_female != fem ||
                !skse_formref_equal(&t->ref, &r) ||
                strcasecmp(t->key, "internal") == 0) continue;

            // Find or create { firstPerson, node, keys: [...] }
            SKSEJson *tnode = NULL;
            for (size_t j = 0; j < skse_json_arr_len(j_xforms); j++) {
                SKSEJson *cand = skse_json_arr_get(j_xforms, j);
                if (skse_json_as_bool(skse_json_obj_get(cand, "firstPerson", 0), 0) == (fp != 0) &&
                    strcasecmp(skse_json_as_str(skse_json_obj_get(cand, "node", 0), ""), t->node) == 0) {
                    tnode = cand;
                    break;
                }
            }
            if (!tnode) {
                tnode = skse_json_object();
                skse_json_obj_set(tnode, "firstPerson", skse_json_bool(fp != 0), 0);
                skse_json_obj_set(tnode, "node", skse_json_str(t->node), 0);
                skse_json_obj_set(tnode, "keys", skse_json_array(), 0);
                skse_json_arr_push(j_xforms, tnode);
            }

            SKSEJson *tkey = skse_json_object();
            skse_json_obj_set(tkey, "name", skse_json_str(t->key), 0);
            SKSEJson *vals = skse_json_array();
            if (t->has_pos) {
                for (int k = 0; k < 3; k++) {
                    SKSEJson *v = skse_json_object();
                    skse_json_obj_set(v, "key", skse_json_int(NIO_PARAM_XFORM_POS), 0);
                    skse_json_obj_set(v, "type", skse_json_int(NIO_TYPE_FLOAT), 0);
                    skse_json_obj_set(v, "index", skse_json_int(k), 0);
                    skse_json_obj_set(v, "data", skse_json_float((double)t->pos[k]), 0);
                    skse_json_arr_push(vals, v);
                }
            }
            if (t->has_scale) {
                SKSEJson *v = skse_json_object();
                skse_json_obj_set(v, "key", skse_json_int(NIO_PARAM_XFORM_SCALE), 0);
                skse_json_obj_set(v, "type", skse_json_int(NIO_TYPE_FLOAT), 0);
                skse_json_obj_set(v, "index", skse_json_int(0), 0);
                skse_json_obj_set(v, "data", skse_json_float((double)t->scale), 0);
                skse_json_arr_push(vals, v);
            }
            if (t->has_rot) {
                for (int k = 0; k < 9; k++) {
                    SKSEJson *v = skse_json_object();
                    skse_json_obj_set(v, "key", skse_json_int(NIO_PARAM_XFORM_ROT), 0);
                    skse_json_obj_set(v, "type", skse_json_int(NIO_TYPE_FLOAT), 0);
                    skse_json_obj_set(v, "index", skse_json_int(k), 0);
                    skse_json_obj_set(v, "data", skse_json_float((double)t->rot[k]), 0);
                    skse_json_arr_push(vals, v);
                }
            }
            if (t->has_dest) {
                SKSEJson *v = skse_json_object();
                skse_json_obj_set(v, "key", skse_json_int(NIO_PARAM_NODE_DEST), 0);
                skse_json_obj_set(v, "type", skse_json_int(NIO_TYPE_STRING), 0);
                skse_json_obj_set(v, "index", skse_json_int(-1), 0);
                skse_json_obj_set(v, "data", skse_json_str(t->dest), 0);
                skse_json_arr_push(vals, v);
            }
            skse_json_obj_set(tkey, "values", vals, 0);
            skse_json_arr_push(skse_json_obj_get(tnode, "keys", 0), tkey);
        }
    }
    skse_json_obj_set(res, "transforms", j_xforms, 0);

    // overrides[] (node overrides for this actor & sex)
    SKSEJson *j_ovrs = skse_json_array();
    for (size_t i = 0; i < g_override_count; i++) {
        const NioOverrideEntry *e = &g_overrides[i];
        if (e->domain != NIO_OVR_NODE || e->is_female != fem || !skse_formref_equal(&e->ref, &r)) continue;
        SKSEJson *onode = NULL;
        for (size_t j = 0; j < skse_json_arr_len(j_ovrs); j++) {
            SKSEJson *cand = skse_json_arr_get(j_ovrs, j);
            if (strcasecmp(skse_json_as_str(skse_json_obj_get(cand, "node", 0), ""), e->node) == 0) {
                onode = cand;
                break;
            }
        }
        if (!onode) {
            onode = skse_json_object();
            skse_json_obj_set(onode, "node", skse_json_str(e->node), 0);
            skse_json_obj_set(onode, "values", skse_json_array(), 0);
            skse_json_arr_push(j_ovrs, onode);
        }
        skse_json_arr_push(skse_json_obj_get(onode, "values", 0), nio_variant_to_json(e));
    }
    skse_json_obj_set(res, "overrides", j_ovrs, 0);

    // skinOverrides[]
    SKSEJson *j_skins = skse_json_array();
    for (size_t i = 0; i < g_override_count; i++) {
        const NioOverrideEntry *e = &g_overrides[i];
        if (e->domain != NIO_OVR_SKIN || e->is_female != fem || !skse_formref_equal(&e->ref, &r)) continue;
        SKSEJson *snode = NULL;
        for (size_t j = 0; j < skse_json_arr_len(j_skins); j++) {
            SKSEJson *cand = skse_json_arr_get(j_skins, j);
            if (skse_json_as_bool(skse_json_obj_get(cand, "firstPerson", 0), 0) == (e->first_person != 0) &&
                (uint32_t)skse_json_as_int(skse_json_obj_get(cand, "slotMask", 0), 0) == e->slot_mask) {
                snode = cand;
                break;
            }
        }
        if (!snode) {
            snode = skse_json_object();
            skse_json_obj_set(snode, "firstPerson", skse_json_bool(e->first_person != 0), 0);
            skse_json_obj_set(snode, "slotMask", skse_json_int((int64_t)e->slot_mask), 0);
            skse_json_obj_set(snode, "values", skse_json_array(), 0);
            skse_json_arr_push(j_skins, snode);
        }
        skse_json_arr_push(skse_json_obj_get(snode, "values", 0), nio_variant_to_json(e));
    }
    skse_json_obj_set(res, "skinOverrides", j_skins, 0);

    // bodyMorphs[]
    SKSEJson *j_bms = skse_json_array();
    for (size_t i = 0; i < g_morph_count; i++) {
        const NioBodyMorphEntry *m = &g_morphs[i];
        if (!skse_formref_equal(&m->ref, &r)) continue;
        SKSEJson *bm = NULL;
        for (size_t j = 0; j < skse_json_arr_len(j_bms); j++) {
            SKSEJson *cand = skse_json_arr_get(j_bms, j);
            if (strcasecmp(skse_json_as_str(skse_json_obj_get(cand, "name", 0), ""), m->morph) == 0) {
                bm = cand;
                break;
            }
        }
        if (!bm) {
            bm = skse_json_object();
            skse_json_obj_set(bm, "name", skse_json_str(m->morph), 0);
            skse_json_obj_set(bm, "keys", skse_json_array(), 0);
            skse_json_arr_push(j_bms, bm);
        }
        SKSEJson *jk = skse_json_object();
        skse_json_obj_set(jk, "key", skse_json_str(m->key), 0);
        skse_json_obj_set(jk, "value", skse_json_float((double)m->value), 0);
        skse_json_arr_push(skse_json_obj_get(bm, "keys", 0), jk);
    }
    skse_json_obj_set(res, "bodyMorphs", j_bms, 0);

    pthread_mutex_unlock(&g_nio_lock);
    return res;
}

void skse_nioverride_apply_actor_preset_json(CPU *c, uint32_t actor_ptr, int is_female,
                                             const SKSEJson *root, uint32_t apply_flags) {
    if (!nio_valid_ptr(actor_ptr) || !root) return;
    uint32_t fid = skse_form_id_of(actor_ptr);
    SKSEFormRef r = skse_formref_from_ptr(actor_ptr);
    uint8_t fem = is_female ? 1u : 0u;

    // kPresetApplyOverrides = 1, kPresetApplyBodyMorphs = 2, kPresetApplyTransforms = 4, kPresetApplySkinOverrides = 8
    if (apply_flags & 1u) {
        skse_nioverride_remove_ref_node_overrides_by_id(fid);
        const SKSEJson *ovrs = skse_json_obj_get(root, "overrides", 0);
        if (skse_json_arr_len(ovrs) > 0u && !skse_nioverride_has_overlays_by_id(fid)) {
            skse_nioverride_add_overlays_by_id(fid);
        }
        pthread_mutex_lock(&g_nio_lock);
        for (size_t i = 0; i < skse_json_arr_len(ovrs); i++) {
            const SKSEJson *onode = skse_json_arr_get(ovrs, i);
            const char *node = skse_json_as_str(skse_json_obj_get(onode, "node", 0), "");
            const SKSEJson *vals = skse_json_obj_get(onode, "values", 0);
            for (size_t j = 0; j < skse_json_arr_len(vals); j++) {
                NioOverrideEntry tmp;
                memset(&tmp, 0, sizeof(tmp));
                nio_json_to_variant(skse_json_arr_get(vals, j), &tmp);
                NioOverrideEntry *slot = nio_upsert_override_locked(
                    NIO_OVR_NODE, &r, fem, 0u, NULL, NULL, NULL, 0u, node, tmp.key, tmp.index);
                if (slot) {
                    slot->val_type = tmp.val_type;
                    slot->v = tmp.v;
                    slot->tex_set = tmp.tex_set;
                    slot->str = tmp.str;
                    tmp.str = NULL;
                }
                nio_override_free_fields(&tmp);
            }
        }
        pthread_mutex_unlock(&g_nio_lock);
    }

    if (apply_flags & 8u) {
        nio_erase_override_if(NIO_OVR_SKIN, 1, &r, 0, 0, 0, 0, 0, NULL, 0, NULL, 0, NULL, 0, 0, 0, NULL, 0, 0, 0);
        const SKSEJson *skins = skse_json_obj_get(root, "skinOverrides", 0);
        pthread_mutex_lock(&g_nio_lock);
        for (size_t i = 0; i < skse_json_arr_len(skins); i++) {
            const SKSEJson *sn = skse_json_arr_get(skins, i);
            uint8_t fp = skse_json_as_bool(skse_json_obj_get(sn, "firstPerson", 0), 0) ? 1u : 0u;
            uint32_t mask = (uint32_t)skse_json_as_int(skse_json_obj_get(sn, "slotMask", 0), 0);
            const SKSEJson *vals = skse_json_obj_get(sn, "values", 0);
            for (size_t j = 0; j < skse_json_arr_len(vals); j++) {
                NioOverrideEntry tmp;
                memset(&tmp, 0, sizeof(tmp));
                nio_json_to_variant(skse_json_arr_get(vals, j), &tmp);
                NioOverrideEntry *slot = nio_upsert_override_locked(
                    NIO_OVR_SKIN, &r, fem, fp, NULL, NULL, NULL, mask, "", tmp.key, tmp.index);
                if (slot) {
                    slot->val_type = tmp.val_type;
                    slot->v = tmp.v;
                    slot->tex_set = tmp.tex_set;
                    slot->str = tmp.str;
                    tmp.str = NULL;
                }
                nio_override_free_fields(&tmp);
            }
        }
        pthread_mutex_unlock(&g_nio_lock);
    }

    if (apply_flags & 4u) {
        skse_nioverride_remove_ref_transforms_by_id(fid);
        const SKSEJson *xforms = skse_json_obj_get(root, "transforms", 0);
        pthread_mutex_lock(&g_nio_lock);
        for (size_t i = 0; i < skse_json_arr_len(xforms); i++) {
            const SKSEJson *tn = skse_json_arr_get(xforms, i);
            uint8_t fp = skse_json_as_bool(skse_json_obj_get(tn, "firstPerson", 0), 0) ? 1u : 0u;
            const char *node = skse_json_as_str(skse_json_obj_get(tn, "node", 0), "");
            const SKSEJson *keys = skse_json_obj_get(tn, "keys", 0);
            for (size_t k = 0; k < skse_json_arr_len(keys); k++) {
                const SKSEJson *tk = skse_json_arr_get(keys, k);
                const char *kname = skse_json_as_str(skse_json_obj_get(tk, "name", 0), "");
                if (!kname[0]) continue;
                NioTransformEntry *t = nio_upsert_xform_locked(&r, fp, fem, node, kname);
                if (!t) continue;
                const SKSEJson *vals = skse_json_obj_get(tk, "values", 0);
                for (size_t v = 0; v < skse_json_arr_len(vals); v++) {
                    const SKSEJson *jv = skse_json_arr_get(vals, v);
                    uint16_t vk = (uint16_t)skse_json_as_int(skse_json_obj_get(jv, "key", 0), 0);
                    int32_t vi = (int32_t)skse_json_as_int(skse_json_obj_get(jv, "index", 0), -1);
                    const SKSEJson *d = skse_json_obj_get(jv, "data", 0);
                    if (vk == NIO_PARAM_XFORM_POS && vi >= 0 && vi < 3) {
                        t->has_pos = 1u;
                        t->pos[vi] = (float)skse_json_as_float(d, 0.0);
                    } else if (vk == NIO_PARAM_XFORM_SCALE) {
                        t->has_scale = 1u;
                        t->scale = (float)skse_json_as_float(d, 1.0);
                    } else if (vk == NIO_PARAM_XFORM_ROT && vi >= 0 && vi < 9) {
                        t->has_rot = 1u;
                        t->rot[vi] = (float)skse_json_as_float(d, 0.0);
                    } else if (vk == NIO_PARAM_NODE_DEST) {
                        t->has_dest = 1u;
                        snprintf(t->dest, sizeof(t->dest), "%s", skse_json_as_str(d, ""));
                    }
                }
            }
        }
        pthread_mutex_unlock(&g_nio_lock);
        // Apply updated live transforms if any loaded nodes match
        for (size_t i = 0; i < skse_json_arr_len(xforms); i++) {
            const SKSEJson *tn = skse_json_arr_get(xforms, i);
            uint8_t fp = skse_json_as_bool(skse_json_obj_get(tn, "firstPerson", 0), 0) ? 1u : 0u;
            const char *node = skse_json_as_str(skse_json_obj_get(tn, "node", 0), "");
            nio_apply_node_xform_live(c, actor_ptr, fp, fem, node, 0);
        }
    }

    if (apply_flags & 2u) {
        skse_nioverride_clear_morphs_by_id(fid);
        const SKSEJson *bms = skse_json_obj_get(root, "bodyMorphs", 0);
        pthread_mutex_lock(&g_nio_lock);
        for (size_t i = 0; i < skse_json_arr_len(bms); i++) {
            const SKSEJson *bm = skse_json_arr_get(bms, i);
            const char *mname = skse_json_as_str(skse_json_obj_get(bm, "name", 0), "");
            const SKSEJson *keys = skse_json_obj_get(bm, "keys", 0);
            for (size_t k = 0; k < skse_json_arr_len(keys); k++) {
                const SKSEJson *jk = skse_json_arr_get(keys, k);
                if (g_morph_count == g_morph_cap) {
                    size_t ncap = g_morph_cap ? g_morph_cap * 2u : 32u;
                    NioBodyMorphEntry *arr = (NioBodyMorphEntry *)realloc(g_morphs, ncap * sizeof(*arr));
                    if (!arr) break;
                    g_morphs = arr;
                    g_morph_cap = ncap;
                }
                NioBodyMorphEntry *e = &g_morphs[g_morph_count++];
                e->ref = r;
                snprintf(e->morph, sizeof(e->morph), "%s", mname);
                snprintf(e->key, sizeof(e->key), "%s", skse_json_as_str(skse_json_obj_get(jk, "key", 0), ""));
                e->value = (float)skse_json_as_float(skse_json_obj_get(jk, "value", 0), 0.0);
            }
        }
        pthread_mutex_unlock(&g_nio_lock);
        if (c) skse_events_dispatch_ninode_update(c, actor_ptr);
    }
}

// ---- Papyrus Registration (All 157 Native Static Functions on "NiOverride") ----

void skse_register_plugin_nioverride(CPU *c, uint32_t reg) {
    const uint32_t T_REF   = SKSE_TYPE_TYPED_MARKER(NIO_FT_OBJREF);
    const uint32_t T_REF_A = SKSE_TYPE_TYPED_ARR_MARKER(NIO_FT_OBJREF);
    const uint32_t T_ARM   = SKSE_TYPE_TYPED_MARKER(NIO_FT_ARMOR);
    const uint32_t T_ADD   = SKSE_TYPE_TYPED_MARKER(NIO_FT_ARMA);
    const uint32_t T_WPN   = SKSE_TYPE_TYPED_MARKER(NIO_FT_WEAPON);
    const uint32_t T_TSET  = SKSE_TYPE_TYPED_MARKER(NIO_FT_TEXTURESET);
    const uint32_t T_FORM  = SKSE_TYPE_FORM_MARKER;

    const char *cls = "NiOverride";
    #define REG(nm, ret, na, at, fn) skse_reg_papyrus_fn(c, reg, cls, nm, 1, ret, na, at, fn)

    // Overlay counts (8)
    REG("GetNumBodyOverlays",      SKSE_VM_INT, 0, NULL, fn_NiO_GetNumBodyOverlays);
    REG("GetNumHandOverlays",      SKSE_VM_INT, 0, NULL, fn_NiO_GetNumHandOverlays);
    REG("GetNumFeetOverlays",      SKSE_VM_INT, 0, NULL, fn_NiO_GetNumFeetOverlays);
    REG("GetNumFaceOverlays",      SKSE_VM_INT, 0, NULL, fn_NiO_GetNumFaceOverlays);
    REG("GetNumSpellBodyOverlays", SKSE_VM_INT, 0, NULL, fn_NiO_GetNumSpellBodyOverlays);
    REG("GetNumSpellHandOverlays", SKSE_VM_INT, 0, NULL, fn_NiO_GetNumSpellHandOverlays);
    REG("GetNumSpellFeetOverlays", SKSE_VM_INT, 0, NULL, fn_NiO_GetNumSpellFeetOverlays);
    REG("GetNumSpellFaceOverlays", SKSE_VM_INT, 0, NULL, fn_NiO_GetNumSpellFaceOverlays);

    // Overlays (7)
    {
        uint32_t a1[] = { T_REF };
        uint32_t a4[] = { T_REF, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT };
        REG("AddOverlays",        SKSE_VM_NONE, 1, a1, fn_NiO_AddOverlays);
        REG("HasOverlays",        SKSE_VM_BOOL, 1, a1, fn_NiO_HasOverlays);
        REG("RemoveOverlays",     SKSE_VM_NONE, 1, a1, fn_NiO_RemoveOverlays);
        REG("RevertOverlays",     SKSE_VM_NONE, 1, a1, fn_NiO_RevertOverlays);
        REG("RevertOverlay",      SKSE_VM_NONE, 4, a4, fn_NiO_RevertOverlay);
        REG("RevertHeadOverlays", SKSE_VM_NONE, 1, a1, fn_NiO_RevertHeadOverlays);
        REG("RevertHeadOverlay",  SKSE_VM_NONE, 4, a4, fn_NiO_RevertHeadOverlay);
    }

    // Armor overrides (17)
    {
        uint32_t a1[] = { T_REF };
        uint32_t a6[] = { T_REF, SKSE_VM_BOOL, T_ARM, T_ADD, SKSE_VM_STRING, SKSE_VM_BOOL };
        uint32_t a7[] = { T_REF, SKSE_VM_BOOL, T_ARM, T_ADD, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT };
        uint32_t a9f[] = { T_REF, SKSE_VM_BOOL, T_ARM, T_ADD, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_FLOAT, SKSE_VM_BOOL };
        uint32_t a9i[] = { T_REF, SKSE_VM_BOOL, T_ARM, T_ADD, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_INT,   SKSE_VM_BOOL };
        uint32_t a9b[] = { T_REF, SKSE_VM_BOOL, T_ARM, T_ADD, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_BOOL,  SKSE_VM_BOOL };
        uint32_t a9s[] = { T_REF, SKSE_VM_BOOL, T_ARM, T_ADD, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_STRING,SKSE_VM_BOOL };
        uint32_t a9t[] = { T_REF, SKSE_VM_BOOL, T_ARM, T_ADD, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT, T_TSET,        SKSE_VM_BOOL };
        REG("HasOverride",           SKSE_VM_BOOL,   7, a7,  fn_NiO_HasOverride);
        REG("AddOverrideFloat",      SKSE_VM_NONE,   9, a9f, fn_NiO_AddOverrideFloat);
        REG("AddOverrideInt",        SKSE_VM_NONE,   9, a9i, fn_NiO_AddOverrideInt);
        REG("AddOverrideBool",       SKSE_VM_NONE,   9, a9b, fn_NiO_AddOverrideBool);
        REG("AddOverrideString",     SKSE_VM_NONE,   9, a9s, fn_NiO_AddOverrideString);
        REG("AddOverrideTextureSet", SKSE_VM_NONE,   9, a9t, fn_NiO_AddOverrideTextureSet);
        REG("ApplyOverrides",        SKSE_VM_NONE,   1, a1,  fn_NiO_ApplyOverrides);
        REG("HasArmorAddonNode",     SKSE_VM_BOOL,   6, a6,  fn_NiO_HasArmorAddonNode);
        REG("GetOverrideFloat",      SKSE_VM_FLOAT,  7, a7,  fn_NiO_GetOverrideFloat);
        REG("GetOverrideInt",        SKSE_VM_INT,    7, a7,  fn_NiO_GetOverrideInt);
        REG("GetOverrideBool",       SKSE_VM_BOOL,   7, a7,  fn_NiO_GetOverrideBool);
        REG("GetOverrideString",     SKSE_VM_STRING, 7, a7,  fn_NiO_GetOverrideString);
        REG("GetOverrideTextureSet", T_TSET,         7, a7,  fn_NiO_GetOverrideTextureSet);
        REG("GetPropertyFloat",      SKSE_VM_FLOAT,  7, a7,  fn_NiO_GetPropertyFloat);
        REG("GetPropertyInt",        SKSE_VM_INT,    7, a7,  fn_NiO_GetPropertyInt);
        REG("GetPropertyBool",       SKSE_VM_BOOL,   7, a7,  fn_NiO_GetPropertyBool);
        REG("GetPropertyString",     SKSE_VM_STRING, 7, a7,  fn_NiO_GetPropertyString);
    }

    // Node overrides (16)
    {
        uint32_t a1[] = { T_REF };
        uint32_t a5[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT };
        uint32_t a7f[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_FLOAT, SKSE_VM_BOOL };
        uint32_t a7i[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_INT,   SKSE_VM_BOOL };
        uint32_t a7b[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_BOOL,  SKSE_VM_BOOL };
        uint32_t a7s[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_STRING,SKSE_VM_BOOL };
        uint32_t a7t[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT, T_TSET,        SKSE_VM_BOOL };
        REG("HasNodeOverride",           SKSE_VM_BOOL,   5, a5,  fn_NiO_HasNodeOverride);
        REG("AddNodeOverrideFloat",      SKSE_VM_NONE,   7, a7f, fn_NiO_AddNodeOverrideFloat);
        REG("AddNodeOverrideInt",        SKSE_VM_NONE,   7, a7i, fn_NiO_AddNodeOverrideInt);
        REG("AddNodeOverrideBool",       SKSE_VM_NONE,   7, a7b, fn_NiO_AddNodeOverrideBool);
        REG("AddNodeOverrideString",     SKSE_VM_NONE,   7, a7s, fn_NiO_AddNodeOverrideString);
        REG("AddNodeOverrideTextureSet", SKSE_VM_NONE,   7, a7t, fn_NiO_AddNodeOverrideTextureSet);
        REG("ApplyNodeOverrides",        SKSE_VM_NONE,   1, a1,  fn_NiO_ApplyNodeOverrides);
        REG("GetNodeOverrideFloat",      SKSE_VM_FLOAT,  5, a5,  fn_NiO_GetNodeOverrideFloat);
        REG("GetNodeOverrideInt",        SKSE_VM_INT,    5, a5,  fn_NiO_GetNodeOverrideInt);
        REG("GetNodeOverrideBool",       SKSE_VM_BOOL,   5, a5,  fn_NiO_GetNodeOverrideBool);
        REG("GetNodeOverrideString",     SKSE_VM_STRING, 5, a5,  fn_NiO_GetNodeOverrideString);
        REG("GetNodeOverrideTextureSet", T_TSET,         5, a5,  fn_NiO_GetNodeOverrideTextureSet);
        REG("GetNodePropertyFloat",      SKSE_VM_FLOAT,  5, a5,  fn_NiO_GetNodePropertyFloat);
        REG("GetNodePropertyInt",        SKSE_VM_INT,    5, a5,  fn_NiO_GetNodePropertyInt);
        REG("GetNodePropertyBool",       SKSE_VM_BOOL,   5, a5,  fn_NiO_GetNodePropertyBool);
        REG("GetNodePropertyString",     SKSE_VM_STRING, 5, a5,  fn_NiO_GetNodePropertyString);
    }

    // Weapon overrides (17)
    {
        uint32_t a1[] = { T_REF };
        uint32_t a5[] = { T_REF, SKSE_VM_BOOL, T_WPN, SKSE_VM_STRING, SKSE_VM_BOOL };
        uint32_t a6[] = { T_REF, SKSE_VM_BOOL, T_WPN, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT };
        uint32_t a7[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, T_WPN, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT };
        uint32_t a9f[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, T_WPN, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_FLOAT, SKSE_VM_BOOL };
        uint32_t a9i[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, T_WPN, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_INT,   SKSE_VM_BOOL };
        uint32_t a9b[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, T_WPN, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_BOOL,  SKSE_VM_BOOL };
        uint32_t a9s[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, T_WPN, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_STRING,SKSE_VM_BOOL };
        uint32_t a9t[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, T_WPN, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT, T_TSET,        SKSE_VM_BOOL };
        REG("HasWeaponOverride",           SKSE_VM_BOOL,   7, a7,  fn_NiO_HasWeaponOverride);
        REG("AddWeaponOverrideFloat",      SKSE_VM_NONE,   9, a9f, fn_NiO_AddWeaponOverrideFloat);
        REG("AddWeaponOverrideInt",        SKSE_VM_NONE,   9, a9i, fn_NiO_AddWeaponOverrideInt);
        REG("AddWeaponOverrideBool",       SKSE_VM_NONE,   9, a9b, fn_NiO_AddWeaponOverrideBool);
        REG("AddWeaponOverrideString",     SKSE_VM_NONE,   9, a9s, fn_NiO_AddWeaponOverrideString);
        REG("AddWeaponOverrideTextureSet", SKSE_VM_NONE,   9, a9t, fn_NiO_AddWeaponOverrideTextureSet);
        REG("ApplyWeaponOverrides",        SKSE_VM_NONE,   1, a1,  fn_NiO_ApplyWeaponOverrides);
        REG("HasWeaponNode",               SKSE_VM_BOOL,   5, a5,  fn_NiO_HasWeaponNode);
        REG("GetWeaponOverrideFloat",      SKSE_VM_FLOAT,  7, a7,  fn_NiO_GetWeaponOverrideFloat);
        REG("GetWeaponOverrideInt",        SKSE_VM_INT,    7, a7,  fn_NiO_GetWeaponOverrideInt);
        REG("GetWeaponOverrideBool",       SKSE_VM_BOOL,   7, a7,  fn_NiO_GetWeaponOverrideBool);
        REG("GetWeaponOverrideString",     SKSE_VM_STRING, 7, a7,  fn_NiO_GetWeaponOverrideString);
        REG("GetWeaponOverrideTextureSet", T_TSET,         7, a7,  fn_NiO_GetWeaponOverrideTextureSet);
        REG("GetWeaponPropertyFloat",      SKSE_VM_FLOAT,  6, a6,  fn_NiO_GetWeaponPropertyFloat);
        REG("GetWeaponPropertyInt",        SKSE_VM_INT,    6, a6,  fn_NiO_GetWeaponPropertyInt);
        REG("GetWeaponPropertyBool",       SKSE_VM_BOOL,   6, a6,  fn_NiO_GetWeaponPropertyBool);
        REG("GetWeaponPropertyString",     SKSE_VM_STRING, 6, a6,  fn_NiO_GetWeaponPropertyString);
    }

    // Skin overrides (16)
    {
        uint32_t a1[] = { T_REF };
        uint32_t a5[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_INT };
        uint32_t a6[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_INT };
        uint32_t a8f[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_FLOAT, SKSE_VM_BOOL };
        uint32_t a8i[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_INT,   SKSE_VM_BOOL };
        uint32_t a8b[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_BOOL,  SKSE_VM_BOOL };
        uint32_t a8s[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_STRING,SKSE_VM_BOOL };
        uint32_t a8t[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_INT, T_TSET,        SKSE_VM_BOOL };
        REG("HasSkinOverride",           SKSE_VM_BOOL,   6, a6,  fn_NiO_HasSkinOverride);
        REG("AddSkinOverrideFloat",      SKSE_VM_NONE,   8, a8f, fn_NiO_AddSkinOverrideFloat);
        REG("AddSkinOverrideInt",        SKSE_VM_NONE,   8, a8i, fn_NiO_AddSkinOverrideInt);
        REG("AddSkinOverrideBool",       SKSE_VM_NONE,   8, a8b, fn_NiO_AddSkinOverrideBool);
        REG("AddSkinOverrideString",     SKSE_VM_NONE,   8, a8s, fn_NiO_AddSkinOverrideString);
        REG("AddSkinOverrideTextureSet", SKSE_VM_NONE,   8, a8t, fn_NiO_AddSkinOverrideTextureSet);
        REG("ApplySkinOverrides",        SKSE_VM_NONE,   1, a1,  fn_NiO_ApplySkinOverrides);
        REG("GetSkinOverrideFloat",      SKSE_VM_FLOAT,  6, a6,  fn_NiO_GetSkinOverrideFloat);
        REG("GetSkinOverrideInt",        SKSE_VM_INT,    6, a6,  fn_NiO_GetSkinOverrideInt);
        REG("GetSkinOverrideBool",       SKSE_VM_BOOL,   6, a6,  fn_NiO_GetSkinOverrideBool);
        REG("GetSkinOverrideString",     SKSE_VM_STRING, 6, a6,  fn_NiO_GetSkinOverrideString);
        REG("GetSkinOverrideTextureSet", T_TSET,         6, a6,  fn_NiO_GetSkinOverrideTextureSet);
        REG("GetSkinPropertyFloat",      SKSE_VM_FLOAT,  5, a5,  fn_NiO_GetSkinPropertyFloat);
        REG("GetSkinPropertyInt",        SKSE_VM_INT,    5, a5,  fn_NiO_GetSkinPropertyInt);
        REG("GetSkinPropertyBool",       SKSE_VM_BOOL,   5, a5,  fn_NiO_GetSkinPropertyBool);
        REG("GetSkinPropertyString",     SKSE_VM_STRING, 5, a5,  fn_NiO_GetSkinPropertyString);
    }

    // Remove functions (19)
    {
        uint32_t a1[]  = { T_REF };
        uint32_t aa3[] = { T_REF, SKSE_VM_BOOL, T_ARM };
        uint32_t aa4[] = { T_REF, SKSE_VM_BOOL, T_ARM, T_ADD };
        uint32_t aa5[] = { T_REF, SKSE_VM_BOOL, T_ARM, T_ADD, SKSE_VM_STRING };
        uint32_t aa7[] = { T_REF, SKSE_VM_BOOL, T_ARM, T_ADD, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT };
        REG("RemoveAllOverrides",               SKSE_VM_NONE, 0, NULL, fn_NiO_RemoveAllOverrides);
        REG("RemoveAllReferenceOverrides",      SKSE_VM_NONE, 1, a1,   fn_NiO_RemoveAllReferenceOverrides);
        REG("RemoveAllArmorOverrides",          SKSE_VM_NONE, 3, aa3,  fn_NiO_RemoveAllArmorOverrides);
        REG("RemoveAllArmorAddonOverrides",     SKSE_VM_NONE, 4, aa4,  fn_NiO_RemoveAllArmorAddonOverrides);
        REG("RemoveAllArmorAddonNodeOverrides", SKSE_VM_NONE, 5, aa5,  fn_NiO_RemoveAllArmorAddonNodeOverrides);
        REG("RemoveOverride",                   SKSE_VM_NONE, 7, aa7,  fn_NiO_RemoveOverride);

        uint32_t an3[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_STRING };
        uint32_t an5[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT };
        REG("RemoveAllNodeOverrides",          SKSE_VM_NONE, 0, NULL, fn_NiO_RemoveAllNodeOverrides);
        REG("RemoveAllReferenceNodeOverrides", SKSE_VM_NONE, 1, a1,   fn_NiO_RemoveAllReferenceNodeOverrides);
        REG("RemoveAllNodeNameOverrides",      SKSE_VM_NONE, 3, an3,  fn_NiO_RemoveAllNodeNameOverrides);
        REG("RemoveNodeOverride",              SKSE_VM_NONE, 5, an5,  fn_NiO_RemoveNodeOverride);

        uint32_t aw4[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, T_WPN };
        uint32_t aw5[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, T_WPN, SKSE_VM_STRING };
        uint32_t aw7[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, T_WPN, SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT };
        REG("RemoveAllWeaponBasedOverrides",     SKSE_VM_NONE, 0, NULL, fn_NiO_RemoveAllWeaponBasedOverrides);
        REG("RemoveAllReferenceWeaponOverrides", SKSE_VM_NONE, 1, a1,   fn_NiO_RemoveAllReferenceWeaponOverrides);
        REG("RemoveAllWeaponOverrides",          SKSE_VM_NONE, 4, aw4,  fn_NiO_RemoveAllWeaponOverrides);
        REG("RemoveAllWeaponNodeOverrides",      SKSE_VM_NONE, 5, aw5,  fn_NiO_RemoveAllWeaponNodeOverrides);
        REG("RemoveWeaponOverride",              SKSE_VM_NONE, 7, aw7,  fn_NiO_RemoveWeaponOverride);

        uint32_t as4[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, SKSE_VM_INT };
        uint32_t as6[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_INT };
        REG("RemoveAllSkinBasedOverrides",     SKSE_VM_NONE, 0, NULL, fn_NiO_RemoveAllSkinBasedOverrides);
        REG("RemoveAllReferenceSkinOverrides", SKSE_VM_NONE, 1, a1,   fn_NiO_RemoveAllReferenceSkinOverrides);
        REG("RemoveAllSkinOverrides",          SKSE_VM_NONE, 4, as4,  fn_NiO_RemoveAllSkinOverrides);
        REG("RemoveSkinOverride",              SKSE_VM_NONE, 6, as6,  fn_NiO_RemoveSkinOverride);
    }

    // BodyMorphs (14)
    {
        uint32_t a1[]  = { T_REF };
        uint32_t a2[]  = { T_REF, SKSE_VM_STRING };
        uint32_t a3[]  = { T_REF, SKSE_VM_STRING, SKSE_VM_STRING };
        uint32_t a4[]  = { T_REF, SKSE_VM_STRING, SKSE_VM_STRING, SKSE_VM_FLOAT };
        uint32_t aev[] = { SKSE_VM_STRING, T_FORM };
        REG("HasBodyMorph",           SKSE_VM_BOOL,       3, a3,   fn_NiO_HasBodyMorph);
        REG("SetBodyMorph",           SKSE_VM_NONE,       4, a4,   fn_NiO_SetBodyMorph);
        REG("GetBodyMorph",           SKSE_VM_FLOAT,      3, a3,   fn_NiO_GetBodyMorph);
        REG("ClearBodyMorph",         SKSE_VM_NONE,       3, a3,   fn_NiO_ClearBodyMorph);
        REG("HasBodyMorphKey",        SKSE_VM_BOOL,       2, a2,   fn_NiO_HasBodyMorphKey);
        REG("ClearBodyMorphKeys",     SKSE_VM_NONE,       2, a2,   fn_NiO_ClearBodyMorphKeys);
        REG("HasBodyMorphName",       SKSE_VM_BOOL,       2, a2,   fn_NiO_HasBodyMorphName);
        REG("ClearBodyMorphNames",    SKSE_VM_NONE,       2, a2,   fn_NiO_ClearBodyMorphNames);
        REG("ClearMorphs",            SKSE_VM_NONE,       1, a1,   fn_NiO_ClearMorphs);
        REG("UpdateModelWeight",      SKSE_VM_NONE,       1, a1,   fn_NiO_UpdateModelWeight);
        REG("GetMorphNames",          SKSE_VM_STRING_ARR, 1, a1,   fn_NiO_GetMorphNames);
        REG("GetMorphKeys",           SKSE_VM_STRING_ARR, 2, a2,   fn_NiO_GetMorphKeys);
        REG("GetMorphedReferences",   T_REF_A,            0, NULL, fn_NiO_GetMorphedReferences);
        REG("ForEachMorphedReference",SKSE_VM_NONE,       2, aev,  fn_NiO_ForEachMorphedReference);
    }

    // Unique Items & Dyeing & TintCache (14)
    {
        uint32_t au4[] = { T_REF, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_BOOL };
        uint32_t ao2[] = { T_REF, SKSE_VM_BOOL };
        uint32_t ai1[] = { SKSE_VM_INT };
        uint32_t ad3[] = { SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_INT };
        uint32_t ad2[] = { SKSE_VM_INT, SKSE_VM_INT };
        uint32_t au2[] = { T_REF, SKSE_VM_INT };
        uint32_t af1[] = { T_FORM };
        uint32_t af2[] = { T_FORM, SKSE_VM_INT };
        REG("GetItemUniqueID",         SKSE_VM_INT,  4, au4,  fn_NiO_GetItemUniqueID);
        REG("GetObjectUniqueID",       SKSE_VM_INT,  2, ao2,  fn_NiO_GetObjectUniqueID);
        REG("GetFormFromUniqueID",     T_FORM,       1, ai1,  fn_NiO_GetFormFromUniqueID);
        REG("GetOwnerOfUniqueID",      T_FORM,       1, ai1,  fn_NiO_GetOwnerOfUniqueID);
        REG("SetItemDyeColor",         SKSE_VM_NONE, 3, ad3,  fn_NiO_SetItemDyeColor);
        REG("GetItemDyeColor",         SKSE_VM_INT,  2, ad2,  fn_NiO_GetItemDyeColor);
        REG("ClearItemDyeColor",       SKSE_VM_NONE, 2, ad2,  fn_NiO_ClearItemDyeColor);
        REG("UpdateItemDyeColor",      SKSE_VM_NONE, 2, au2,  fn_NiO_UpdateItemDyeColor);
        REG("EnableTintTextureCache",  SKSE_VM_NONE, 0, NULL, fn_NiO_EnableTintTextureCache);
        REG("ReleaseTintTextureCache", SKSE_VM_NONE, 0, NULL, fn_NiO_ReleaseTintTextureCache);
        REG("IsFormDye",               SKSE_VM_BOOL, 1, af1,  fn_NiO_IsFormDye);
        REG("GetFormDyeColor",         SKSE_VM_INT,  1, af1,  fn_NiO_GetFormDyeColor);
        REG("RegisterFormDyeColor",    SKSE_VM_NONE, 2, af2,  fn_NiO_RegisterFormDyeColor);
        REG("UnregisterFormDyeColor",  SKSE_VM_NONE, 1, af1,  fn_NiO_UnregisterFormDyeColor);
    }

    // Node Transforms (22)
    {
        uint32_t a1[]  = { T_REF };
        uint32_t a3[]  = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL };
        uint32_t a4[]  = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, SKSE_VM_STRING };
        uint32_t a5[]  = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, SKSE_VM_STRING, SKSE_VM_STRING };
        uint32_t a6f[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, SKSE_VM_STRING, SKSE_VM_STRING, SKSE_VM_FLOAT };
        uint32_t a6a[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, SKSE_VM_STRING, SKSE_VM_STRING, SKSE_VM_FLOAT_ARR };
        uint32_t a6i[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_BOOL, SKSE_VM_STRING, SKSE_VM_STRING, SKSE_VM_INT };
        uint32_t ainv[] = { SKSE_VM_FLOAT_ARR, SKSE_VM_FLOAT_ARR, SKSE_VM_FLOAT };
        REG("HasNodeTransformPosition",     SKSE_VM_BOOL,       5, a5,   fn_NiO_HasNodeTransformPosition);
        REG("AddNodeTransformPosition",     SKSE_VM_NONE,       6, a6a,  fn_NiO_AddNodeTransformPosition);
        REG("GetNodeTransformPosition",     SKSE_VM_FLOAT_ARR,  5, a5,   fn_NiO_GetNodeTransformPosition);
        REG("RemoveNodeTransformPosition",  SKSE_VM_BOOL,       5, a5,   fn_NiO_RemoveNodeTransformPosition);
        REG("HasNodeTransformScale",        SKSE_VM_BOOL,       5, a5,   fn_NiO_HasNodeTransformScale);
        REG("AddNodeTransformScale",        SKSE_VM_NONE,       6, a6f,  fn_NiO_AddNodeTransformScale);
        REG("GetNodeTransformScale",        SKSE_VM_FLOAT,      5, a5,   fn_NiO_GetNodeTransformScale);
        REG("RemoveNodeTransformScale",     SKSE_VM_BOOL,       5, a5,   fn_NiO_RemoveNodeTransformScale);
        REG("HasNodeTransformRotation",     SKSE_VM_BOOL,       5, a5,   fn_NiO_HasNodeTransformRotation);
        REG("AddNodeTransformRotation",     SKSE_VM_NONE,       6, a6a,  fn_NiO_AddNodeTransformRotation);
        REG("GetNodeTransformRotation",     SKSE_VM_FLOAT_ARR,  6, a6i,  fn_NiO_GetNodeTransformRotation);
        REG("RemoveNodeTransformRotation",  SKSE_VM_BOOL,       5, a5,   fn_NiO_RemoveNodeTransformRotation);
        REG("UpdateAllReferenceTransforms", SKSE_VM_NONE,       1, a1,   fn_NiO_UpdateAllReferenceTransforms);
        REG("UpdateNodeTransform",          SKSE_VM_NONE,       4, a4,   fn_NiO_UpdateNodeTransform);
        REG("RemoveAllReferenceTransforms", SKSE_VM_NONE,       1, a1,   fn_NiO_RemoveAllReferenceTransforms);
        REG("RemoveAllTransforms",          SKSE_VM_NONE,       0, NULL, fn_NiO_RemoveAllTransforms);
        REG("GetInverseTransform",          SKSE_VM_FLOAT,      3, ainv, fn_NiO_GetInverseTransform);
        REG("SetNodeDestination",           SKSE_VM_NONE,       5, a5,   fn_NiO_SetNodeDestination);
        REG("RemoveNodeDestination",        SKSE_VM_BOOL,       4, a4,   fn_NiO_RemoveNodeDestination);
        REG("GetNodeDestination",           SKSE_VM_STRING,     4, a4,   fn_NiO_GetNodeDestination);
        REG("GetNodeTransformNames",        SKSE_VM_STRING_ARR, 3, a3,   fn_NiO_GetNodeTransformNames);
        REG("GetNodeTransformKeys",         SKSE_VM_STRING_ARR, 4, a4,   fn_NiO_GetNodeTransformKeys);
    }

    // Extra Data (7)
    {
        uint32_t ae4[] = { T_REF, SKSE_VM_BOOL, SKSE_VM_STRING, SKSE_VM_STRING };
        REG("GetBooleanExtraData",  SKSE_VM_BOOL,       4, ae4, fn_NiO_GetBooleanExtraData);
        REG("GetIntegerExtraData",  SKSE_VM_INT,        4, ae4, fn_NiO_GetIntegerExtraData);
        REG("GetIntegersExtraData", SKSE_VM_INT_ARR,    4, ae4, fn_NiO_GetIntegersExtraData);
        REG("GetFloatExtraData",    SKSE_VM_FLOAT,      4, ae4, fn_NiO_GetFloatExtraData);
        REG("GetFloatsExtraData",   SKSE_VM_FLOAT_ARR,  4, ae4, fn_NiO_GetFloatsExtraData);
        REG("GetStringExtraData",   SKSE_VM_STRING,     4, ae4, fn_NiO_GetStringExtraData);
        REG("GetStringsExtraData",  SKSE_VM_STRING_ARR, 4, ae4, fn_NiO_GetStringsExtraData);
    }

    #undef REG
}
