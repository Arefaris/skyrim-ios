#include "skse_plugin_chargen.h"
#include "skse_plugin_nioverride.h"
#include "skse_plugins.h"
#include "skse_papyrus.h"
#include "skse_papyrus_internal.h"
#include "skse_scaleform.h"
#include "skse_cosave.h"
#include "skse_events.h"
#include "skse_guest.h"
#include "mod_vfs.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fnmatch.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

// Verified TESV.exe 1.9.32.0.8 FormTypes & offsets (pinned in skse_papyrus_p4b.c / skse_guest.h)
#define CG_FT_HEADPART         0x0Cu
#define CG_FT_RACE             0x0Eu
#define CG_FT_NPC              0x2Bu
#define CG_FT_CHARACTER        0x3Eu
#define CG_FT_COLORFORM        0x85u

#define CG_NPC_HEADDATA        0x110u
#define CG_NPC_WEIGHT          0x12Cu
#define CG_NPC_HEADPARTS       0x14Cu
#define CG_NPC_NUMHEADPARTS    0x150u
#define CG_NPC_FACEMORPHS      0x15Cu
#define CG_FACEMORPH_COUNT     19
#define CG_FACEPRESET_COUNT    4
#define CG_FACEPRESET_OFF      0x4Cu
#define CG_NPC_SET_FACEMORPH   0x00561180u
#define CG_NPC_SET_FACEPRESET  0x005611E0u
#define CG_HEADPART_TYPE       0x3Cu

#define CG_PRESET_SIGNATURE    0x45534B53u // MACRO_SWAP32('SKSE') as written by RaceMenu
#define CG_PRESET_VERSION      3u
#define CG_PACKED_SKSE_VER     ((1u << 24) | (7u << 16) | (3u << 4))
#define CG_RUNTIME_1_9_32      0x01092000u

#define CG_APPLY_OVERRIDES     (1u << 0)
#define CG_APPLY_BODYMORPHS    (1u << 1)
#define CG_APPLY_TRANSFORMS    (1u << 2)
#define CG_APPLY_SKINOVERRIDES (1u << 3)

typedef struct {
    SKSEFormRef npc;
    uint8_t     has_weight;
    float       weight;
    int32_t     presets[CG_FACEPRESET_COUNT];
    float       morphs[CG_FACEMORPH_COUNT];
} CgAssignedPreset;

typedef struct {
    char  name[64];
    float value;
} CgCustomMorph;

typedef struct {
    SKSEFormRef    npc;
    CgCustomMorph *items;
    size_t         count;
    size_t         cap;
} CgNpcMorphs;

typedef struct {
    double type;
    double radius, radius_min, radius_max, radius_int;
    double strength, strength_min, strength_max, strength_int;
    double falloff, falloff_min, falloff_max, falloff_int;
    double mirror;
} CgSculptBrush;

static pthread_mutex_t g_cg_lock = PTHREAD_MUTEX_INITIALIZER;

static int               g_external_heads_enabled = 0;
static CgAssignedPreset *g_presets = NULL;
static size_t            g_preset_count = 0, g_preset_cap = 0;
static CgNpcMorphs      *g_npc_morphs = NULL;
static size_t            g_npc_morph_count = 0, g_npc_morph_cap = 0;

// Sculpt editor mock state (for Scaleform callbacks when user opens Sculpt tab)
static int    g_sculpt_active = 0;
static int    g_current_brush = 2; // Inflate default
static int    g_undo_index = 0;
static int    g_undo_count = 0;
static double g_mesh_cam_radius = 15.0;
static CgSculptBrush g_brushes[6] = {
    { 0, 1.5, 0.25, 10.0, 0.25, 0.5, 0.05, 1.0, 0.05, 0.5, 0.0, 1.0, 0.05, 1.0 },
    { 1, 1.5, 0.25, 10.0, 0.25, 0.5, 0.05, 1.0, 0.05, 0.5, 0.0, 1.0, 0.05, 1.0 },
    { 2, 1.5, 0.25, 10.0, 0.25, 0.5, 0.05, 1.0, 0.05, 0.5, 0.0, 1.0, 0.05, 1.0 },
    { 3, 1.5, 0.25, 10.0, 0.25, 0.5, 0.05, 1.0, 0.05, 0.5, 0.0, 1.0, 0.05, 1.0 },
    { 4, 1.5, 0.25, 10.0, 0.25, 0.5, 0.05, 1.0, 0.05, 0.5, 0.0, 1.0, 0.05, 1.0 },
    { 5, 1.5, 0.25, 10.0, 0.25, 0.5, 0.05, 1.0, 0.05, 0.5, 0.0, 1.0, 0.05, 1.0 },
};

static int cg_valid_ptr(uint32_t p) {
    return skse_valid_ptr(p);
}

static int cg_is_type(uint32_t form, uint8_t ft) {
    return cg_valid_ptr(form) && MEM[form + 0x12u] == ft;
}

static float cg_rd_f32(uint32_t addr) {
    uint32_t bits = G32(addr);
    float f = 0.0f;
    memcpy(&f, &bits, 4);
    return f;
}

static void cg_wr_f32(uint32_t addr, float v) {
    uint32_t bits = 0u;
    memcpy(&bits, &v, 4);
    P32(addr, bits);
}

void skse_plugin_chargen_reset(void) {
    pthread_mutex_lock(&g_cg_lock);
    free(g_presets);
    g_presets = NULL;
    g_preset_count = g_preset_cap = 0;
    for (size_t i = 0; i < g_npc_morph_count; i++) free(g_npc_morphs[i].items);
    free(g_npc_morphs);
    g_npc_morphs = NULL;
    g_npc_morph_count = g_npc_morph_cap = 0;
    g_sculpt_active = 0;
    g_current_brush = 2;
    g_undo_index = 0;
    g_undo_count = 0;
    g_mesh_cam_radius = 15.0;
    pthread_mutex_unlock(&g_cg_lock);
}

// ---- Path Resolution Helpers ----

// Normalizes an incoming path (which may start with "Data/", "Data\", or already be relative to Data/)
// into a clean Data-relative forward-slash path with no ".." traversal.
static int cg_normalize_data_rel(const char *raw, char *out, size_t out_sz) {
    if (!raw || !raw[0]) return -1;
    char tmp[768];
    if (skse_sanitize_rel_path(raw, tmp, sizeof(tmp)) != 0) return -1;
    const char *p = tmp;
    if (strncasecmp(p, "data/", 5) == 0) p += 5;
    if (!p[0]) return -1;
    if (snprintf(out, out_sz, "%s", p) >= (int)out_sz) return -1;
    return 0;
}

static void cg_make_write_data_path(const char *data_rel, char *out, size_t out_sz) {
    char docs[768];
    skse_host_user_docs_dir(docs, sizeof(docs));
    snprintf(out, out_sz, "%s/My Games/Skyrim/Data/%s", docs, data_rel);
}

static int cg_resolve_read_data_path(const char *data_rel, char *out, size_t out_sz) {
    struct stat st;
    cg_make_write_data_path(data_rel, out, out_sz);
    if (stat(out, &st) == 0 && S_ISREG(st.st_mode)) return 1;

    if (mod_vfs_is_active()) {
        char low[768];
        size_t len = strlen(data_rel);
        if (len < sizeof(low)) {
            for (size_t i = 0; i <= len; i++) {
                low[i] = (char)tolower((unsigned char)data_rel[i]);
            }
            if (mod_vfs_resolve(low, out, out_sz, NULL) &&
                stat(out, &st) == 0 && S_ISREG(st.st_mode)) {
                return 1;
            }
        }
    }

    snprintf(out, out_sz, "%s/Data/%s", skse_host_game_root(), data_rel);
    if (stat(out, &st) == 0 && S_ISREG(st.st_mode)) return 1;
    return 0;
}

static int cg_resolve_or_sanitize_write(const char *raw, char *out, size_t out_sz) {
    char rel[768];
    if (cg_normalize_data_rel(raw, rel, sizeof(rel)) != 0) return -1;
    cg_make_write_data_path(rel, out, out_sz);
    return 0;
}

static int cg_resolve_or_sanitize_read(const char *raw, char *out, size_t out_sz) {
    char rel[768];
    if (cg_normalize_data_rel(raw, rel, sizeof(rel)) != 0) return -1;
    if (cg_resolve_read_data_path(rel, out, out_sz)) return 0;
    // Direct absolute/relative path fallback only when no traversal was detected and caller already passed a readable path
    struct stat st;
    if (strstr(raw, "..") == NULL && stat(raw, &st) == 0 && S_ISREG(st.st_mode)) {
        snprintf(out, out_sz, "%s", raw);
        return 0;
    }
    return -1;
}

static int cg_build_slot_rel(const char *sub, const char *name, const char *ext, char *out, size_t out_sz) {
    char clean[512];
    if (skse_sanitize_rel_path(name, clean, sizeof(clean)) != 0) return -1;
    size_t clen = strlen(clean);
    size_t elen = strlen(ext);
    int has_ext = (clen >= elen && strcasecmp(clean + clen - elen, ext) == 0);
    if (snprintf(out, out_sz, "%s/%s%s", sub, clean, has_ext ? "" : ext) >= (int)out_sz) return -1;
    return 0;
}

// ---- Assigned Preset & Custom Morph Maps ----

static void cg_assign_preset_state(uint32_t npc, float weight, const int32_t *presets, const float *morphs) {
    if (!cg_is_type(npc, CG_FT_NPC)) return;
    SKSEFormRef r = skse_formref_from_ptr(npc);
    pthread_mutex_lock(&g_cg_lock);
    CgAssignedPreset *slot = NULL;
    for (size_t i = 0; i < g_preset_count; i++) {
        if (skse_formref_equal(&g_presets[i].npc, &r)) { slot = &g_presets[i]; break; }
    }
    if (!slot) {
        if (g_preset_count == g_preset_cap) {
            size_t ncap = g_preset_cap ? g_preset_cap * 2u : 16u;
            CgAssignedPreset *arr = (CgAssignedPreset *)realloc(g_presets, ncap * sizeof(*arr));
            if (!arr) { pthread_mutex_unlock(&g_cg_lock); return; }
            g_presets = arr;
            g_preset_cap = ncap;
        }
        slot = &g_presets[g_preset_count++];
        memset(slot, 0, sizeof(*slot));
        slot->npc = r;
    }
    slot->has_weight = 1u;
    slot->weight = weight;
    for (int i = 0; i < CG_FACEPRESET_COUNT; i++) slot->presets[i] = presets[i];
    for (int i = 0; i < CG_FACEMORPH_COUNT; i++)  slot->morphs[i]  = morphs[i];
    pthread_mutex_unlock(&g_cg_lock);
}

static int cg_erase_preset_state(uint32_t npc) {
    if (!cg_is_type(npc, CG_FT_NPC)) return 0;
    SKSEFormRef r = skse_formref_from_ptr(npc);
    int erased = 0;
    pthread_mutex_lock(&g_cg_lock);
    for (size_t i = 0; i < g_preset_count; i++) {
        if (skse_formref_equal(&g_presets[i].npc, &r)) {
            g_presets[i] = g_presets[--g_preset_count];
            erased = 1;
            break;
        }
    }
    pthread_mutex_unlock(&g_cg_lock);
    return erased;
}

static CgNpcMorphs *cg_get_npc_morphs_locked(const SKSEFormRef *npc, int create) {
    for (size_t i = 0; i < g_npc_morph_count; i++) {
        if (skse_formref_equal(&g_npc_morphs[i].npc, npc)) return &g_npc_morphs[i];
    }
    if (!create) return NULL;
    if (g_npc_morph_count == g_npc_morph_cap) {
        size_t ncap = g_npc_morph_cap ? g_npc_morph_cap * 2u : 16u;
        CgNpcMorphs *arr = (CgNpcMorphs *)realloc(g_npc_morphs, ncap * sizeof(*arr));
        if (!arr) return NULL;
        g_npc_morphs = arr;
        g_npc_morph_cap = ncap;
    }
    CgNpcMorphs *m = &g_npc_morphs[g_npc_morph_count++];
    memset(m, 0, sizeof(*m));
    m->npc = *npc;
    return m;
}

static void cg_erase_npc_custom_morphs(uint32_t npc) {
    if (!cg_is_type(npc, CG_FT_NPC)) return;
    SKSEFormRef r = skse_formref_from_ptr(npc);
    pthread_mutex_lock(&g_cg_lock);
    for (size_t i = 0; i < g_npc_morph_count; i++) {
        if (skse_formref_equal(&g_npc_morphs[i].npc, &r)) {
            free(g_npc_morphs[i].items);
            g_npc_morphs[i] = g_npc_morphs[--g_npc_morph_count];
            break;
        }
    }
    pthread_mutex_unlock(&g_cg_lock);
}

static void cg_set_npc_custom_morph(uint32_t npc, const char *name, float val) {
    if (!cg_is_type(npc, CG_FT_NPC) || !name || !name[0]) return;
    SKSEFormRef r = skse_formref_from_ptr(npc);
    pthread_mutex_lock(&g_cg_lock);
    CgNpcMorphs *m = cg_get_npc_morphs_locked(&r, 1);
    if (m) {
        for (size_t i = 0; i < m->count; i++) {
            if (strcasecmp(m->items[i].name, name) == 0) {
                m->items[i].value = val;
                pthread_mutex_unlock(&g_cg_lock);
                return;
            }
        }
        if (m->count == m->cap) {
            size_t ncap = m->cap ? m->cap * 2u : 16u;
            CgCustomMorph *arr = (CgCustomMorph *)realloc(m->items, ncap * sizeof(*arr));
            if (arr) { m->items = arr; m->cap = ncap; }
        }
        if (m->count < m->cap) {
            snprintf(m->items[m->count].name, sizeof(m->items[m->count].name), "%s", name);
            m->items[m->count].value = val;
            m->count++;
        }
    }
    pthread_mutex_unlock(&g_cg_lock);
}

// ---- .jslot JSON Preset Engine ----

static uint32_t cg_actor_npc(uint32_t actor_or_npc) {
    if (!cg_valid_ptr(actor_or_npc)) return 0u;
    uint8_t ft = MEM[actor_or_npc + 0x12u];
    if (ft == CG_FT_NPC) return actor_or_npc;
    if (ft == CG_FT_CHARACTER) {
        uint32_t base = G32(actor_or_npc + 0x24u);
        return cg_is_type(base, CG_FT_NPC) ? base : 0u;
    }
    return 0u;
}

static int cg_npc_is_female(uint32_t npc) {
    return cg_is_type(npc, CG_FT_NPC) ? ((MEM[npc + 0x24u] & 1u) != 0) : 0;
}

int skse_chargen_save_json_preset(CPU *c, uint32_t actor_ptr, const char *host_path) {
    if (!c || !MEM || !cg_valid_ptr(actor_ptr) || !host_path || !host_path[0]) return -1;
    uint32_t npc = cg_actor_npc(actor_ptr);
    if (!npc) return -1;

    SKSEJson *root = skse_json_object();
    if (!root) return -1;

    // 1. version block
    SKSEJson *ver = skse_json_object();
    skse_json_obj_set(ver, "signature", skse_json_int((int64_t)CG_PRESET_SIGNATURE), 0);
    skse_json_obj_set(ver, "formatVersion", skse_json_int((int64_t)CG_PRESET_VERSION), 0);
    skse_json_obj_set(ver, "skseVersion", skse_json_int((int64_t)CG_PACKED_SKSE_VER), 0);
    skse_json_obj_set(ver, "runtimeVersion", skse_json_int((int64_t)CG_RUNTIME_1_9_32), 0);
    skse_json_obj_set(root, "version", ver, 0);

    // 2. mods & headParts from verified TESNPC +0x14C / +0x150
    SKSEJson *j_mods = skse_json_array();
    SKSEJson *j_parts = skse_json_array();
    uint8_t seen_mods[256];
    memset(seen_mods, 0, sizeof(seen_mods));

    uint32_t hp_arr = G32(npc + CG_NPC_HEADPARTS);
    uint8_t hp_cnt = MEM[npc + CG_NPC_NUMHEADPARTS];
    if (cg_valid_ptr(hp_arr) && hp_cnt > 0u) {
        for (uint32_t i = 0; i < (uint32_t)hp_cnt; i++) {
            uint32_t hp = G32(hp_arr + i * 4u);
            if (!cg_is_type(hp, CG_FT_HEADPART)) continue;
            uint32_t fid = G32(hp + 0x0Cu);
            uint8_t mod_idx = (uint8_t)(fid >> 24);
            const char *mname = (mod_idx < 0xFFu) ? skse_cached_mod_name(mod_idx) : NULL;
            if (mname && mname[0]) {
                if (!seen_mods[mod_idx]) {
                    seen_mods[mod_idx] = 1u;
                    SKSEJson *jm = skse_json_object();
                    skse_json_obj_set(jm, "index", skse_json_int((int64_t)mod_idx), 0);
                    skse_json_obj_set(jm, "name", skse_json_str(mname), 0);
                    skse_json_arr_push(j_mods, jm);
                }
                SKSEJson *jp = skse_json_object();
                skse_json_obj_set(jp, "type", skse_json_int((int64_t)G32(hp + CG_HEADPART_TYPE)), 0);
                skse_json_obj_set(jp, "formId", skse_json_int((int64_t)fid), 0);
                skse_json_arr_push(j_parts, jp);
            }
        }
    }
    skse_json_obj_set(root, "mods", j_mods, 0);
    skse_json_obj_set(root, "headParts", j_parts, 0);

    // 3. actor weight & hairColor
    SKSEJson *j_act = skse_json_object();
    skse_json_obj_set(j_act, "weight", skse_json_float((double)cg_rd_f32(npc + CG_NPC_WEIGHT)), 0);
    uint32_t hd = G32(npc + CG_NPC_HEADDATA);
    uint32_t cf = cg_valid_ptr(hd) ? G32(hd + 0u) : 0u;
    if (cg_is_type(cf, CG_FT_COLORFORM)) {
        uint32_t abgr = G32(cf + 0x1Cu);
        uint32_t rgb = ((abgr & 0xFFu) << 16) | (((abgr >> 8) & 0xFFu) << 8) | ((abgr >> 16) & 0xFFu);
        skse_json_obj_set(j_act, "hairColor", skse_json_int((int64_t)rgb), 0);
    }
    skse_json_obj_set(root, "actor", j_act, 0);

    // 4. tintInfo (player tints when actor is PlayerCharacter)
    SKSEJson *j_tints = skse_json_array();
    uint32_t player = G32(TESV_PLAYER_PTR);
    if (actor_ptr == player) {
        uint32_t tcnt = skse_player_tint_count();
        for (uint32_t i = 0; i < tcnt; i++) {
            uint32_t tm = skse_player_tint_at(i);
            if (!tm) continue;
            uint32_t abgr = G32(tm + 0x04u);
            float alpha = cg_rd_f32(tm + 0x08u);
            uint32_t a = (uint32_t)(alpha * 255.0f + 0.5f);
            if (a > 255u) a = 255u;
            uint32_t argb = (a << 24) | ((abgr & 0xFFu) << 16) | (((abgr >> 8) & 0xFFu) << 8) | ((abgr >> 16) & 0xFFu);
            uint32_t tex = G32(tm + 0x00u);
            uint32_t s = cg_valid_ptr(tex) ? G32(tex + 0x04u) : 0u;
            const char *tpath = cg_valid_ptr(s) ? GSTR(s) : "";
            SKSEJson *jt = skse_json_object();
            skse_json_obj_set(jt, "index", skse_json_int((int64_t)i), 0);
            skse_json_obj_set(jt, "color", skse_json_int((int64_t)argb), 0);
            skse_json_obj_set(jt, "texture", skse_json_str(tpath), 0);
            skse_json_arr_push(j_tints, jt);
        }
    }
    skse_json_obj_set(root, "tintInfo", j_tints, 0);
    skse_json_obj_set(root, "faceTextures", skse_json_array(), 0);

    // 5. morphs.default & morphs.custom
    SKSEJson *j_morphs = skse_json_object();
    SKSEJson *j_def = skse_json_object();
    SKSEJson *j_pre = skse_json_array();
    SKSEJson *j_opt = skse_json_array();
    uint32_t fm = G32(npc + CG_NPC_FACEMORPHS);
    if (cg_valid_ptr(fm)) {
        for (int i = 0; i < CG_FACEPRESET_COUNT; i++) {
            uint32_t pv = G32(fm + CG_FACEPRESET_OFF + (uint32_t)i * 4u);
            skse_json_arr_push(j_pre, skse_json_int((int64_t)(int32_t)pv));
        }
        for (int i = 0; i < CG_FACEMORPH_COUNT; i++) {
            skse_json_arr_push(j_opt, skse_json_float((double)cg_rd_f32(fm + (uint32_t)i * 4u)));
        }
    }
    skse_json_obj_set(j_def, "presets", j_pre, 0);
    skse_json_obj_set(j_def, "morphs", j_opt, 0);
    skse_json_obj_set(j_morphs, "default", j_def, 0);

    SKSEJson *j_cust = skse_json_array();
    SKSEFormRef r_npc = skse_formref_from_ptr(npc);
    pthread_mutex_lock(&g_cg_lock);
    CgNpcMorphs *cm = cg_get_npc_morphs_locked(&r_npc, 0);
    if (cm) {
        for (size_t i = 0; i < cm->count; i++) {
            if (cm->items[i].value == 0.0f) continue;
            SKSEJson *jc = skse_json_object();
            skse_json_obj_set(jc, "name", skse_json_str(cm->items[i].name), 0);
            skse_json_obj_set(jc, "value", skse_json_float((double)cm->items[i].value), 0);
            skse_json_arr_push(j_cust, jc);
        }
    }
    pthread_mutex_unlock(&g_cg_lock);
    skse_json_obj_set(j_morphs, "custom", j_cust, 0);
    skse_json_obj_set(j_morphs, "sculptDivisor", skse_json_int(10000), 0);
    skse_json_obj_set(j_morphs, "sculpt", skse_json_array(), 0);
    skse_json_obj_set(root, "morphs", j_morphs, 0);

    // 6. NiOverride preset sections
    SKSEJson *nio_sec = skse_nioverride_export_actor_preset_json(skse_form_id_of(actor_ptr), cg_npc_is_female(npc));
    if (nio_sec) {
        static const char * const keys[4] = { "transforms", "overrides", "skinOverrides", "bodyMorphs" };
        for (int i = 0; i < 4; i++) {
            const SKSEJson *arr = skse_json_obj_get(nio_sec, keys[i], 0);
            if (arr) skse_json_obj_set(root, keys[i], skse_json_clone(arr), 0);
        }
        skse_json_free(nio_sec);
    }

    int rc = skse_json_save_file(host_path, root, 1);
    skse_json_free(root);
    return rc;
}

SKSEJson *skse_chargen_read_json_preset(const char *host_path) {
    if (!host_path || !host_path[0]) return NULL;
    SKSEJson *root = skse_json_load_file(host_path, NULL, 0u);
    if (!root || skse_json_type(root) != SKSE_JSON_OBJECT) {
        skse_json_free(root);
        return NULL;
    }
    const SKSEJson *ver = skse_json_obj_get(root, "version", 0);
    uint32_t sig = (uint32_t)skse_json_as_int(skse_json_obj_get(ver, "signature", 0), 0);
    uint32_t fmt = (uint32_t)skse_json_as_int(skse_json_obj_get(ver, "formatVersion", 0), 0);
    if (sig != CG_PRESET_SIGNATURE || fmt == 0u) {
        skse_json_free(root);
        return NULL;
    }
    return root;
}

int skse_chargen_load_json_preset(CPU *c, uint32_t actor_ptr, uint32_t hair_color_ptr,
                                  const char *host_path, uint32_t apply_flags) {
    if (!c || !MEM || !cg_valid_ptr(actor_ptr)) return -1;
    uint32_t npc = cg_actor_npc(actor_ptr);
    if (!npc) return -1;

    SKSEJson *root = skse_chargen_read_json_preset(host_path);
    if (!root) return -1;

    // 1. actor weight & hairColor
    const SKSEJson *act = skse_json_obj_get(root, "actor", 0);
    float weight = cg_rd_f32(npc + CG_NPC_WEIGHT);
    if (act && skse_json_type(act) == SKSE_JSON_OBJECT) {
        const SKSEJson *jw = skse_json_obj_get(act, "weight", 0);
        if (jw) {
            weight = (float)skse_json_as_float(jw, (double)weight);
            cg_wr_f32(npc + CG_NPC_WEIGHT, weight);
        }
        const SKSEJson *jhc = skse_json_obj_get(act, "hairColor", 0);
        if (jhc && cg_is_type(hair_color_ptr, CG_FT_COLORFORM)) {
            uint32_t rgb = (uint32_t)skse_json_as_int(jhc, 0);
            uint8_t r = (uint8_t)((rgb >> 16) & 0xFFu);
            uint8_t g = (uint8_t)((rgb >> 8) & 0xFFu);
            uint8_t b = (uint8_t)(rgb & 0xFFu);
            uint32_t prev = G32(hair_color_ptr + 0x1Cu);
            P32(hair_color_ptr + 0x1Cu, (prev & 0xFF000000u) | ((uint32_t)b << 16) | ((uint32_t)g << 8) | r);
            uint32_t hd = G32(npc + CG_NPC_HEADDATA);
            if (!cg_valid_ptr(hd)) {
                hd = skse_form_alloc(c, 8u);
                if (cg_valid_ptr(hd)) {
                    P32(hd + 0u, 0u);
                    P32(hd + 4u, 0u);
                    P32(npc + CG_NPC_HEADDATA, hd);
                }
            }
            if (cg_valid_ptr(hd)) P32(hd + 0u, hair_color_ptr);
        }
    }

    // 2. morphs.default presets + morphs (using verified TESNPC setters)
    int32_t presets[CG_FACEPRESET_COUNT] = { -1, -1, -1, -1 };
    float   morphs[CG_FACEMORPH_COUNT];
    memset(morphs, 0, sizeof(morphs));

    const SKSEJson *jmorphs = skse_json_obj_get(root, "morphs", 0);
    const SKSEJson *jdef = skse_json_obj_get(jmorphs, "default", 0);
    const SKSEJson *jpre = skse_json_obj_get(jdef, "presets", 0);
    size_t npres = skse_json_arr_len(jpre);
    if (npres > CG_FACEPRESET_COUNT) npres = CG_FACEPRESET_COUNT;
    for (size_t i = 0; i < npres; i++) {
        int32_t val = (int32_t)skse_json_as_int(skse_json_arr_get(jpre, i), -1);
        if (val == 255) val = -1;
        presets[i] = val;
        uint32_t pargs[2] = { (uint32_t)i, (uint32_t)val };
        skse_call_thiscall(c, CG_NPC_SET_FACEPRESET, npc, 2, pargs);
    }

    const SKSEJson *jopt = skse_json_obj_get(jdef, "morphs", 0);
    size_t nopt = skse_json_arr_len(jopt);
    if (nopt > CG_FACEMORPH_COUNT) nopt = CG_FACEMORPH_COUNT;
    for (size_t i = 0; i < nopt; i++) {
        float val = (float)skse_json_as_float(skse_json_arr_get(jopt, i), 0.0);
        morphs[i] = val;
        uint32_t fbits = 0u;
        memcpy(&fbits, &val, 4);
        uint32_t margs[2] = { (uint32_t)i, fbits };
        skse_call_thiscall(c, CG_NPC_SET_FACEMORPH, npc, 2, margs);
    }

    // 3. morphs.custom
    cg_erase_npc_custom_morphs(npc);
    const SKSEJson *jcust = skse_json_obj_get(jmorphs, "custom", 0);
    for (size_t i = 0; i < skse_json_arr_len(jcust); i++) {
        const SKSEJson *jc = skse_json_arr_get(jcust, i);
        const char *nm = skse_json_as_str(skse_json_obj_get(jc, "name", 0), "");
        float val = (float)skse_json_as_float(skse_json_obj_get(jc, "value", 0), 0.0);
        cg_set_npc_custom_morph(npc, nm, val);
    }

    // 4. player tintInfo
    uint32_t player = G32(TESV_PLAYER_PTR);
    if (actor_ptr == player) {
        const SKSEJson *jtints = skse_json_obj_get(root, "tintInfo", 0);
        uint32_t tcnt = skse_player_tint_count();
        for (size_t i = 0; i < skse_json_arr_len(jtints); i++) {
            const SKSEJson *jt = skse_json_arr_get(jtints, i);
            uint32_t idx = (uint32_t)skse_json_as_int(skse_json_obj_get(jt, "index", 0), -1);
            if (idx >= tcnt) continue;
            uint32_t tm = skse_player_tint_at(idx);
            if (!tm) continue;
            uint32_t argb = (uint32_t)skse_json_as_int(skse_json_obj_get(jt, "color", 0), 0);
            uint8_t a = (uint8_t)((argb >> 24) & 0xFFu);
            uint8_t r = (uint8_t)((argb >> 16) & 0xFFu);
            uint8_t g = (uint8_t)((argb >> 8) & 0xFFu);
            uint8_t b = (uint8_t)(argb & 0xFFu);
            P32(tm + 0x04u, ((uint32_t)a << 24) | ((uint32_t)b << 16) | ((uint32_t)g << 8) | r);
            cg_wr_f32(tm + 0x08u, (float)a / 255.0f);
            const char *texp = skse_json_as_str(skse_json_obj_get(jt, "texture", 0), "");
            if (a > 0u && texp && texp[0]) {
                uint32_t tex = G32(tm + 0x00u);
                if (cg_valid_ptr(tex)) {
                    if (G32(tex + 0x04u)) skse_fixed_string_release(c, tex + 0x04u);
                    skse_fixed_string_init(c, tex + 0x04u, texp);
                }
            }
        }
    }

    // 5. Assign preset record + apply NiOverride sections
    cg_assign_preset_state(npc, weight, presets, morphs);
    skse_nioverride_apply_actor_preset_json(c, actor_ptr, cg_npc_is_female(npc), root, apply_flags);
    skse_events_dispatch_ninode_update(c, actor_ptr);

    skse_json_free(root);
    return 0;
}

// ---- Papyrus Natives (13 on "CharGen") ----

static void fn_CG_SaveCharacter(PapyrusCtx *ctx) {
    const char *name = skse_ctx_str(ctx, 0);
    uint32_t player = G32(TESV_PLAYER_PTR);
    char rel[768], wpath[1400];
    if (!cg_valid_ptr(player)) return;
    if (cg_build_slot_rel("SKSE/Plugins/CharGen/Exported", name, ".jslot", rel, sizeof(rel)) != 0) return;
    cg_make_write_data_path(rel, wpath, sizeof(wpath));
    skse_chargen_save_json_preset(ctx->c, player, wpath);
}

static void fn_CG_LoadCharacterEx(PapyrusCtx *ctx) {
    uint32_t actor = skse_ctx_form(ctx, 0);
    uint32_t race  = skse_ctx_form(ctx, 1);
    const char *name = skse_ctx_str(ctx, 2);
    uint32_t flags = (uint32_t)skse_ctx_int(ctx, 3, -1);
    if (!cg_valid_ptr(actor) || !cg_is_type(race, CG_FT_RACE)) {
        skse_ctx_ret_bool(ctx, 0);
        return;
    }
    char rel[768], rpath[1400];
    if (cg_build_slot_rel("SKSE/Plugins/CharGen/Exported", name, ".jslot", rel, sizeof(rel)) != 0 ||
        !cg_resolve_read_data_path(rel, rpath, sizeof(rpath))) {
        skse_ctx_ret_bool(ctx, 0);
        return;
    }
    skse_ctx_ret_bool(ctx, skse_chargen_load_json_preset(ctx->c, actor, 0u, rpath, flags) == 0);
}

static void fn_CG_DeleteCharacter(PapyrusCtx *ctx) {
    const char *name = skse_ctx_str(ctx, 0);
    static const struct { const char *sub; const char *ext; } exts[4] = {
        { "SKSE/Plugins/CharGen/Exported", ".slot"  },
        { "SKSE/Plugins/CharGen/Exported", ".jslot" },
        { "Textures/CharGen/Exported",     ".dds"   },
        { "Meshes/CharGen/Exported",       ".nif"   },
    };
    for (int i = 0; i < 4; i++) {
        char rel[768], wpath[1400];
        if (cg_build_slot_rel(exts[i].sub, name, exts[i].ext, rel, sizeof(rel)) == 0) {
            cg_make_write_data_path(rel, wpath, sizeof(wpath));
            unlink(wpath);
        }
    }
}

static void fn_CG_DeleteFaceGenData(PapyrusCtx *ctx) {
    uint32_t npc = skse_ctx_form(ctx, 0);
    if (!cg_is_type(npc, CG_FT_NPC)) {
        skse_ctx_ret_int(ctx, -1);
        return;
    }
    uint32_t fid = G32(npc + 0x0Cu);
    uint8_t midx = (uint8_t)(fid >> 24);
    uint32_t local = fid & 0x00FFFFFFu;
    const char *mname = (midx < 0xFFu) ? skse_cached_mod_name(midx) : NULL;
    if (!mname || !mname[0]) {
        skse_ctx_ret_int(ctx, 0);
        return;
    }
    int32_t ret = 0;
    char rel[768], wpath[1400];
    if (snprintf(rel, sizeof(rel), "Meshes/Actors/Character/FaceGenData/FaceGeom/%s/%08X.nif",
                 mname, local) < (int)sizeof(rel)) {
        cg_make_write_data_path(rel, wpath, sizeof(wpath));
        if (unlink(wpath) == 0) ret |= 1;
    }
    if (snprintf(rel, sizeof(rel), "Textures/Actors/Character/FaceGenData/FaceTint/%s/%08X.dds",
                 mname, local) < (int)sizeof(rel)) {
        cg_make_write_data_path(rel, wpath, sizeof(wpath));
        if (unlink(wpath) == 0) ret |= 2;
    }
    skse_ctx_ret_int(ctx, ret);
}

static void fn_CG_SaveExternalCharacter(PapyrusCtx *ctx) {
    fn_CG_SaveCharacter(ctx);
}

static void fn_CG_LoadExternalCharacterEx(PapyrusCtx *ctx) {
    uint32_t actor = skse_ctx_form(ctx, 0);
    if (cg_valid_ptr(actor)) {
        cg_erase_preset_state(cg_actor_npc(actor));
    }
    fn_CG_LoadCharacterEx(ctx);
}

static void fn_CG_ClearPreset(PapyrusCtx *ctx) {
    uint32_t npc = skse_ctx_form(ctx, 0);
    skse_ctx_ret_bool(ctx, cg_erase_preset_state(npc));
}

static void fn_CG_ClearPresets(PapyrusCtx *ctx) {
    (void)ctx;
    pthread_mutex_lock(&g_cg_lock);
    g_preset_count = 0u;
    pthread_mutex_unlock(&g_cg_lock);
}

static void fn_CG_IsExternalEnabled(PapyrusCtx *ctx) {
    skse_ctx_ret_bool(ctx, g_external_heads_enabled);
}

static void fn_CG_ExportHead(PapyrusCtx *ctx) {
    (void)skse_ctx_str(ctx, 0);
}

static void fn_CG_ExportSlot(PapyrusCtx *ctx) {
    fn_CG_SaveCharacter(ctx);
}

static void fn_CG_LoadCharacterPresetEx(PapyrusCtx *ctx) {
    uint32_t actor = skse_ctx_form(ctx, 0);
    const char *name = skse_ctx_str(ctx, 1);
    uint32_t hc = skse_ctx_form(ctx, 2);
    uint32_t flags = (uint32_t)skse_ctx_int(ctx, 3, -1);
    if (!cg_valid_ptr(actor)) {
        skse_ctx_ret_bool(ctx, 0);
        return;
    }
    char rel[768], rpath[1400];
    if (cg_build_slot_rel("SKSE/Plugins/CharGen/Presets", name, ".jslot", rel, sizeof(rel)) != 0 ||
        !cg_resolve_read_data_path(rel, rpath, sizeof(rpath))) {
        skse_ctx_ret_bool(ctx, 0);
        return;
    }
    skse_ctx_ret_bool(ctx, skse_chargen_load_json_preset(ctx->c, actor, hc, rpath, flags) == 0);
}

static void fn_CG_SaveCharacterPreset(PapyrusCtx *ctx) {
    uint32_t actor = skse_ctx_form(ctx, 0);
    const char *name = skse_ctx_str(ctx, 1);
    if (!cg_valid_ptr(actor)) actor = G32(TESV_PLAYER_PTR);
    if (!cg_valid_ptr(actor)) return;
    char rel[768], wpath[1400];
    if (cg_build_slot_rel("SKSE/Plugins/CharGen/Presets", name, ".jslot", rel, sizeof(rel)) != 0) return;
    cg_make_write_data_path(rel, wpath, sizeof(wpath));
    skse_chargen_save_json_preset(ctx->c, actor, wpath);
}

// ---- Scaleform Plugin ("CharGen", all 37 callbacks) ----

static void gfx_cg_save_preset(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    uint32_t argc = G32(params + 0x14u);
    uint32_t args = G32(params + 0x10u);
    int err = 1;
    if (argc >= 1 && args) {
        const char *path = skse_gfx_val_string(args + 0u);
        int is_json = (argc >= 2) ? skse_gfx_val_bool(args + 16u) : 1;
        uint32_t player = G32(TESV_PLAYER_PTR);
        char wpath[1400];
        if (is_json && cg_valid_ptr(player) &&
            cg_resolve_or_sanitize_write(path, wpath, sizeof(wpath)) == 0) {
            err = (skse_chargen_save_json_preset(c, player, wpath) != 0);
        }
    }
    if (ret) skse_gfx_set_bool(c, ret, err);
}

static void gfx_cg_load_preset(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    uint32_t movie = G32(params + 0x04u);
    uint32_t argc = G32(params + 0x14u);
    uint32_t args = G32(params + 0x10u);
    int err = 1;
    if (argc >= 2 && args && movie) {
        const char *path = skse_gfx_val_string(args + 0u);
        uint32_t out_obj = args + 16u;
        int is_json = (argc >= 3) ? skse_gfx_val_bool(args + 32u) : 1;
        uint32_t player = G32(TESV_PLAYER_PTR);
        char rpath[1400];
        if (is_json && cg_valid_ptr(player) &&
            cg_resolve_or_sanitize_read(path, rpath, sizeof(rpath)) == 0) {
            SKSEJson *j = skse_chargen_read_json_preset(rpath);
            if (j) {
                if (skse_chargen_load_json_preset(c, player, 0u, rpath, 0xFFFFFFFFu) == 0) {
                    err = 0;
                    const SKSEJson *act = skse_json_obj_get(j, "actor", 0);
                    double hair = (double)skse_json_as_int(skse_json_obj_get(act, "hairColor", 0), 0);
                    skse_gfx_set_member_number(c, out_obj, "hairColor", hair);

                    uint32_t mem = gmalloc(32u);
                    if (mem) {
                        uint32_t tarr = mem + 0u, tobj = mem + 16u;
                        skse_gfx_create_array(c, movie, tarr);
                        const SKSEJson *jtints = skse_json_obj_get(j, "tintInfo", 0);
                        for (size_t i = 0; i < skse_json_arr_len(jtints); i++) {
                            const SKSEJson *jt = skse_json_arr_get(jtints, i);
                            skse_gfx_create_object(c, movie, tobj);
                            skse_gfx_set_member_number(c, tobj, "color", (double)skse_json_as_int(skse_json_obj_get(jt, "color", 0), 0));
                            skse_gfx_set_member_number(c, tobj, "index", (double)skse_json_as_int(skse_json_obj_get(jt, "index", 0), 0));
                            skse_gfx_set_member_string(c, movie, tobj, "texture", skse_json_as_str(skse_json_obj_get(jt, "texture", 0), ""));
                            skse_gfx_push_back(c, tarr, tobj);
                            skse_gfx_release_val(c, tobj);
                        }
                        skse_gfx_set_member(c, out_obj, "tints", tarr);
                        skse_gfx_release_val(c, tarr);
                        gfree(mem);
                    }
                }
                skse_json_free(j);
            }
        }
    }
    if (ret) skse_gfx_set_bool(c, ret, err);
}

static void gfx_cg_read_preset(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    uint32_t movie = G32(params + 0x04u);
    uint32_t argc = G32(params + 0x14u);
    uint32_t args = G32(params + 0x10u);
    int err = 1;
    if (argc >= 2 && args && movie) {
        const char *path = skse_gfx_val_string(args + 0u);
        uint32_t out_obj = args + 16u;
        int is_json = (argc >= 3) ? skse_gfx_val_bool(args + 32u) : 1;
        char rpath[1400];
        if (is_json && cg_resolve_or_sanitize_read(path, rpath, sizeof(rpath)) == 0) {
            SKSEJson *j = skse_chargen_read_json_preset(rpath);
            if (j) {
                err = 0;
                uint32_t mem = gmalloc(48u);
                if (mem) {
                    uint32_t arr = mem + 0u, sub = mem + 16u;

                    // mods
                    skse_gfx_create_array(c, movie, arr);
                    const SKSEJson *jm = skse_json_obj_get(j, "mods", 0);
                    for (size_t i = 0; i < skse_json_arr_len(jm); i++) {
                        const char *mname = skse_json_as_str(skse_json_obj_get(skse_json_arr_get(jm, i), "name", 0), "");
                        skse_gfx_create_object(c, movie, sub);
                        skse_gfx_set_member_string(c, movie, sub, "name", mname);
                        skse_gfx_set_member_number(c, sub, "loadedIndex", (double)skse_cached_mod_index(mname));
                        skse_gfx_push_back(c, arr, sub);
                        skse_gfx_release_val(c, sub);
                    }
                    skse_gfx_set_member(c, out_obj, "mods", arr);
                    skse_gfx_release_val(c, arr);

                    // weight & hair objects
                    const SKSEJson *act = skse_json_obj_get(j, "actor", 0);
                    skse_gfx_create_object(c, movie, sub);
                    skse_gfx_set_member_number(c, sub, "value", skse_json_as_float(skse_json_obj_get(act, "weight", 0), 0.0));
                    skse_gfx_set_member(c, out_obj, "weight", sub);
                    skse_gfx_release_val(c, sub);

                    skse_gfx_create_object(c, movie, sub);
                    skse_gfx_set_member_number(c, sub, "value", (double)skse_json_as_int(skse_json_obj_get(act, "hairColor", 0), 0));
                    skse_gfx_set_member(c, out_obj, "hair", sub);
                    skse_gfx_release_val(c, sub);

                    // tints
                    skse_gfx_create_array(c, movie, arr);
                    const SKSEJson *jtints = skse_json_obj_get(j, "tintInfo", 0);
                    for (size_t i = 0; i < skse_json_arr_len(jtints); i++) {
                        const SKSEJson *jt = skse_json_arr_get(jtints, i);
                        skse_gfx_create_object(c, movie, sub);
                        skse_gfx_set_member_number(c, sub, "color", (double)skse_json_as_int(skse_json_obj_get(jt, "color", 0), 0));
                        skse_gfx_set_member_number(c, sub, "index", (double)skse_json_as_int(skse_json_obj_get(jt, "index", 0), 0));
                        skse_gfx_set_member_string(c, movie, sub, "texture", skse_json_as_str(skse_json_obj_get(jt, "texture", 0), ""));
                        skse_gfx_push_back(c, arr, sub);
                        skse_gfx_release_val(c, sub);
                    }
                    skse_gfx_set_member(c, out_obj, "tints", arr);
                    skse_gfx_release_val(c, arr);

                    // morphs
                    skse_gfx_create_array(c, movie, arr);
                    const SKSEJson *jdef = skse_json_obj_get(skse_json_obj_get(j, "morphs", 0), "default", 0);
                    const SKSEJson *jpre = skse_json_obj_get(jdef, "presets", 0);
                    for (size_t i = 0; i < skse_json_arr_len(jpre); i++) {
                        skse_gfx_create_object(c, movie, sub);
                        skse_gfx_set_member_number(c, sub, "value", (double)skse_json_as_int(skse_json_arr_get(jpre, i), -1));
                        skse_gfx_set_member_number(c, sub, "type", 0.0);
                        skse_gfx_set_member_number(c, sub, "index", (double)i);
                        skse_gfx_push_back(c, arr, sub);
                        skse_gfx_release_val(c, sub);
                    }
                    const SKSEJson *jopt = skse_json_obj_get(jdef, "morphs", 0);
                    for (size_t i = 0; i < skse_json_arr_len(jopt); i++) {
                        skse_gfx_create_object(c, movie, sub);
                        skse_gfx_set_member_number(c, sub, "value", skse_json_as_float(skse_json_arr_get(jopt, i), 0.0));
                        skse_gfx_set_member_number(c, sub, "type", 1.0);
                        skse_gfx_set_member_number(c, sub, "index", (double)i);
                        skse_gfx_push_back(c, arr, sub);
                        skse_gfx_release_val(c, sub);
                    }
                    skse_gfx_set_member(c, out_obj, "morphs", arr);
                    skse_gfx_release_val(c, arr);

                    gfree(mem);
                }
                skse_json_free(j);
            }
        }
    }
    if (ret) skse_gfx_set_bool(c, ret, err);
}

static void gfx_cg_get_mod_name(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    uint32_t movie = G32(params + 0x04u);
    uint32_t argc = G32(params + 0x14u);
    uint32_t args = G32(params + 0x10u);
    if (!ret || !movie) return;
    if (argc < 1 || !args) { skse_gfx_set_string(c, movie, ret, ""); return; }
    int32_t idx = (int32_t)skse_gfx_val_number(args + 0u);
    const char *nm = (idx >= 0 && idx < 255) ? skse_cached_mod_name((uint8_t)idx) : NULL;
    skse_gfx_set_string(c, movie, ret, nm ? nm : "");
}

static uint32_t cg_player_root(CPU *c) {
    uint32_t player = G32(TESV_PLAYER_PTR);
    if (!cg_valid_ptr(player)) return 0u;
    uint32_t zero = 0u;
    uint32_t root = skse_call_vtable(c, player, 0x1BCu, 1, &zero);
    return cg_valid_ptr(root) ? root : 0u;
}

static void gfx_cg_get_player_pos(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    uint32_t movie = G32(params + 0x04u);
    uint32_t root = cg_player_root(c);
    if (!ret || !movie || !root) return;
    skse_gfx_create_object(c, movie, ret);
    skse_gfx_set_member_number(c, ret, "x", (double)cg_rd_f32(root + 0x20u + 0x24u));
    skse_gfx_set_member_number(c, ret, "y", (double)cg_rd_f32(root + 0x20u + 0x28u));
    skse_gfx_set_member_number(c, ret, "z", (double)cg_rd_f32(root + 0x20u + 0x2Cu));
}

static void gfx_cg_get_player_rot(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    uint32_t movie = G32(params + 0x04u);
    uint32_t root = cg_player_root(c);
    if (!ret || !movie) return;
    skse_gfx_create_array(c, movie, ret);
    if (!root) return;
    uint32_t tmp = gmalloc(16u);
    if (!tmp) return;
    for (int i = 0; i < 9; i++) {
        memset(MEM + tmp, 0, 16u);
        skse_gfx_set_number(c, tmp, (double)cg_rd_f32(root + 0x20u + (uint32_t)i * 4u));
        skse_gfx_push_back(c, ret, tmp);
        skse_gfx_release_val(c, tmp);
    }
    gfree(tmp);
}

static void gfx_cg_set_player_rot(CPU *c, uint32_t params) {
    uint32_t argc = G32(params + 0x14u);
    uint32_t args = G32(params + 0x10u);
    uint32_t root = cg_player_root(c);
    if (!root || argc < 1 || !args) return;
    uint32_t arr = args + 0u;
    uint32_t sz = skse_gfx_get_array_size(c, arr);
    if (sz != 9u) return;
    uint32_t tmp = gmalloc(16u);
    if (!tmp) return;
    for (uint32_t i = 0; i < 9u; i++) {
        memset(MEM + tmp, 0, 16u);
        if (!skse_gfx_get_element(c, arr, i, tmp)) break;
        cg_wr_f32(root + 0x20u + i * 4u, (float)skse_gfx_val_number(tmp));
        skse_gfx_release_val(c, tmp);
    }
    gfree(tmp);
    skse_ni_update_node(c, root);
}

static void gfx_cg_reload_sliders(CPU *c, uint32_t params) {
    (void)params;
    uint32_t player = G32(TESV_PLAYER_PTR);
    if (cg_valid_ptr(player)) skse_events_dispatch_ninode_update(c, player);
}

static void gfx_cg_get_slider_data(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    if (ret) skse_gfx_set_null(c, ret);
}

static void gfx_cg_get_cam_rot(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    uint32_t movie = G32(params + 0x04u);
    if (!ret || !movie) return;
    skse_gfx_create_array(c, movie, ret);
    uint32_t tmp = gmalloc(16u);
    if (!tmp) return;
    static const double ident[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    for (int i = 0; i < 9; i++) {
        memset(MEM + tmp, 0, 16u);
        skse_gfx_set_number(c, tmp, ident[i]);
        skse_gfx_push_back(c, ret, tmp);
        skse_gfx_release_val(c, tmp);
    }
    gfree(tmp);
}

static void gfx_cg_get_cam_pos(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    uint32_t movie = G32(params + 0x04u);
    if (!ret || !movie) return;
    skse_gfx_create_object(c, movie, ret);
    skse_gfx_set_member_number(c, ret, "x", 0.0);
    skse_gfx_set_member_number(c, ret, "y", 0.0);
    skse_gfx_set_member_number(c, ret, "z", 0.0);
}

static void gfx_cg_get_external_files(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    uint32_t movie = G32(params + 0x04u);
    uint32_t argc = G32(params + 0x14u);
    uint32_t args = G32(params + 0x10u);
    if (!ret || !movie) return;
    skse_gfx_create_array(c, movie, ret);
    if (argc < 2 || !args) return;

    const char *raw_dir = skse_gfx_val_string(args + 0u);
    char rel[768];
    if (cg_normalize_data_rel(raw_dir, rel, sizeof(rel)) != 0) return;

    uint32_t pat_arr = args + 16u;
    uint32_t npat = skse_gfx_get_array_size(c, pat_arr);
    if (npat > 32u) npat = 32u;
    char patterns[32][64];
    uint32_t actual_pat = 0u;
    uint32_t tmp = gmalloc(16u);
    if (!tmp) return;
    for (uint32_t i = 0; i < npat; i++) {
        memset(MEM + tmp, 0, 16u);
        if (skse_gfx_get_element(c, pat_arr, i, tmp)) {
            snprintf(patterns[actual_pat], sizeof(patterns[actual_pat]), "%s", skse_gfx_val_string(tmp));
            actual_pat++;
            skse_gfx_release_val(c, tmp);
        }
    }

    char host_dir[1400];
    cg_make_write_data_path(rel, host_dir, sizeof(host_dir));
    DIR *d = opendir(host_dir);
    if (!d) {
        snprintf(host_dir, sizeof(host_dir), "%s/Data/%s", skse_host_game_root(), rel);
        d = opendir(host_dir);
    }
    if (d) {
        struct dirent *de;
        uint32_t fobj = gmalloc(16u);
        while (fobj && (de = readdir(d)) != NULL) {
            if (de->d_name[0] == '.') continue;
            char full[1600];
            snprintf(full, sizeof(full), "%s/%s", host_dir, de->d_name);
            struct stat st;
            if (stat(full, &st) != 0) continue;
            int is_dir = S_ISDIR(st.st_mode);
            int match = is_dir ? 1 : 0;
            if (!is_dir) {
                for (uint32_t p = 0; p < actual_pat; p++) {
                    if (fnmatch(patterns[p], de->d_name, FNM_CASEFOLD) == 0) { match = 1; break; }
                }
            }
            if (!match) continue;
            memset(MEM + fobj, 0, 16u);
            skse_gfx_create_object(c, movie, fobj);
            skse_gfx_set_member_string(c, movie, fobj, "path", full);
            skse_gfx_set_member_string(c, movie, fobj, "name", de->d_name);
            skse_gfx_set_member_number(c, fobj, "size", (double)st.st_size);
            skse_gfx_set_member_bool(c, fobj, "directory", is_dir);
            skse_gfx_push_back(c, ret, fobj);
            skse_gfx_release_val(c, fobj);
        }
        if (fobj) gfree(fobj);
        closedir(d);
    }
    gfree(tmp);
}

// Sculpt & mesh callbacks (stateful safe implementations for RaceMenu UI)
static void gfx_cg_import_head(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u), movie = G32(params + 0x04u);
    if (ret && movie) skse_gfx_create_array(c, movie, ret);
}
static void gfx_cg_noop(CPU *c, uint32_t params) { (void)c; (void)params; }
static void gfx_cg_ret_false(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    if (ret) skse_gfx_set_bool(c, ret, 0);
}
static void gfx_cg_ret_true(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    if (ret) skse_gfx_set_bool(c, ret, 1);
}
static void gfx_cg_create_morph_editor(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u), movie = G32(params + 0x04u);
    g_sculpt_active = 1;
    if (ret && movie) {
        skse_gfx_create_object(c, movie, ret);
        skse_gfx_set_member_number(c, ret, "width", 1024.0);
        skse_gfx_set_member_number(c, ret, "height", 1024.0);
    }
}
static void gfx_cg_release_morph_editor(CPU *c, uint32_t params) {
    (void)c; (void)params;
    g_sculpt_active = 0;
}
static void gfx_cg_get_current_brush(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    if (ret) skse_gfx_set_number(c, ret, (double)g_current_brush);
}
static void gfx_cg_set_current_brush(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u), argc = G32(params + 0x14u), args = G32(params + 0x10u);
    int ok = 0;
    if (argc >= 1 && args) {
        int b = (int)skse_gfx_val_number(args + 0u);
        if (b >= 0 && b < 6) { g_current_brush = b; ok = 1; }
    }
    if (ret) skse_gfx_set_bool(c, ret, ok);
}
static void gfx_cg_get_brushes(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u), movie = G32(params + 0x04u);
    if (!ret || !movie) return;
    skse_gfx_create_array(c, movie, ret);
    uint32_t obj = gmalloc(16u);
    if (!obj) return;
    for (int i = 0; i < 6; i++) {
        const CgSculptBrush *b = &g_brushes[i];
        memset(MEM + obj, 0, 16u);
        skse_gfx_create_object(c, movie, obj);
        skse_gfx_set_member_number(c, obj, "type", b->type);
        skse_gfx_set_member_number(c, obj, "radius", b->radius);
        skse_gfx_set_member_number(c, obj, "radiusMin", b->radius_min);
        skse_gfx_set_member_number(c, obj, "radiusMax", b->radius_max);
        skse_gfx_set_member_number(c, obj, "radiusInterval", b->radius_int);
        skse_gfx_set_member_number(c, obj, "strength", b->strength);
        skse_gfx_set_member_number(c, obj, "strengthMin", b->strength_min);
        skse_gfx_set_member_number(c, obj, "strengthMax", b->strength_max);
        skse_gfx_set_member_number(c, obj, "strengthInterval", b->strength_int);
        skse_gfx_set_member_number(c, obj, "falloff", b->falloff);
        skse_gfx_set_member_number(c, obj, "falloffMin", b->falloff_min);
        skse_gfx_set_member_number(c, obj, "falloffMax", b->falloff_max);
        skse_gfx_set_member_number(c, obj, "falloffInterval", b->falloff_int);
        skse_gfx_set_member_number(c, obj, "mirror", b->mirror);
        skse_gfx_push_back(c, ret, obj);
        skse_gfx_release_val(c, obj);
    }
    gfree(obj);
}
static void gfx_cg_set_brush_data(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u), argc = G32(params + 0x14u), args = G32(params + 0x10u);
    int ok = 0;
    if (argc >= 2 && args) {
        int b = (int)skse_gfx_val_number(args + 0u);
        if (b >= 0 && b < 6) {
            uint32_t tmp = gmalloc(16u);
            if (tmp) {
                uint32_t obj = args + 16u;
                if (skse_gfx_get_member(c, obj, "radius", tmp))   { g_brushes[b].radius = skse_gfx_val_number(tmp); skse_gfx_release_val(c, tmp); }
                if (skse_gfx_get_member(c, obj, "strength", tmp)) { g_brushes[b].strength = skse_gfx_val_number(tmp); skse_gfx_release_val(c, tmp); }
                if (skse_gfx_get_member(c, obj, "falloff", tmp))  { g_brushes[b].falloff = skse_gfx_val_number(tmp); skse_gfx_release_val(c, tmp); }
                if (skse_gfx_get_member(c, obj, "mirror", tmp))   { g_brushes[b].mirror = skse_gfx_val_number(tmp); skse_gfx_release_val(c, tmp); }
                gfree(tmp);
            }
            ok = 1;
        }
    }
    if (ret) skse_gfx_set_bool(c, ret, ok);
}
static void gfx_cg_get_meshes(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u), movie = G32(params + 0x04u);
    if (ret && movie) skse_gfx_create_array(c, movie, ret);
}
static void gfx_cg_undo(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    if (g_undo_index > 0) g_undo_index--;
    if (ret) skse_gfx_set_number(c, ret, (double)g_undo_index);
}
static void gfx_cg_redo(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    if (g_undo_index < g_undo_count) g_undo_index++;
    if (ret) skse_gfx_set_number(c, ret, (double)g_undo_index);
}
static void gfx_cg_goto_action(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u), argc = G32(params + 0x14u), args = G32(params + 0x10u);
    if (argc >= 1 && args) {
        int idx = (int)skse_gfx_val_number(args + 0u);
        if (idx >= 0 && idx <= g_undo_count) g_undo_index = idx;
    }
    if (ret) skse_gfx_set_number(c, ret, (double)g_undo_index);
}
static void gfx_cg_get_action_limit(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    if (ret) skse_gfx_set_number(c, ret, 50.0);
}
static void gfx_cg_get_cam_radius(CPU *c, uint32_t params) {
    uint32_t ret = G32(params + 0x00u);
    if (ret) skse_gfx_set_number(c, ret, g_mesh_cam_radius);
}
static void gfx_cg_set_cam_radius(CPU *c, uint32_t params) {
    (void)c;
    uint32_t argc = G32(params + 0x14u), args = G32(params + 0x10u);
    if (argc >= 1 && args) g_mesh_cam_radius = skse_gfx_val_number(args + 0u);
}

static void init_chargen_scaleform(CPU *c, uint32_t movie, uint32_t plugin_obj) {
    static const struct { const char *name; SKSEGFxFn fn; } fns[37] = {
        { "ImportHead",           gfx_cg_import_head },
        { "ExportHead",           gfx_cg_noop },
        { "SavePreset",           gfx_cg_save_preset },
        { "LoadPreset",           gfx_cg_load_preset },
        { "ReadPreset",           gfx_cg_read_preset },
        { "ReloadSliders",        gfx_cg_reload_sliders },
        { "GetSliderData",        gfx_cg_get_slider_data },
        { "GetModName",           gfx_cg_get_mod_name },
        { "GetPlayerPosition",    gfx_cg_get_player_pos },
        { "GetPlayerRotation",    gfx_cg_get_player_rot },
        { "SetPlayerRotation",    gfx_cg_set_player_rot },
        { "GetRaceSexCameraRot",  gfx_cg_get_cam_rot },
        { "GetRaceSexCameraPos",  gfx_cg_get_cam_pos },
        { "SetRaceSexCameraPos",  gfx_cg_noop },
        { "CreateMorphEditor",    gfx_cg_create_morph_editor },
        { "ReleaseMorphEditor",   gfx_cg_release_morph_editor },
        { "LoadImportedHead",     gfx_cg_noop },
        { "ReleaseImportedHead",  gfx_cg_noop },
        { "BeginRotateMesh",      gfx_cg_noop },
        { "DoRotateMesh",         gfx_cg_noop },
        { "EndRotateMesh",        gfx_cg_noop },
        { "BeginPanMesh",         gfx_cg_noop },
        { "DoPanMesh",            gfx_cg_noop },
        { "EndPanMesh",           gfx_cg_noop },
        { "BeginPaintMesh",       gfx_cg_ret_false },
        { "DoPaintMesh",          gfx_cg_noop },
        { "EndPaintMesh",         gfx_cg_noop },
        { "GetCurrentBrush",      gfx_cg_get_current_brush },
        { "SetCurrentBrush",      gfx_cg_set_current_brush },
        { "GetBrushes",           gfx_cg_get_brushes },
        { "SetBrushData",         gfx_cg_set_brush_data },
        { "GetMeshes",            gfx_cg_get_meshes },
        { "SetMeshData",          gfx_cg_ret_true },
        { "UndoAction",           gfx_cg_undo },
        { "RedoAction",           gfx_cg_redo },
        { "GoToAction",           gfx_cg_goto_action },
        { "GetActionLimit",       gfx_cg_get_action_limit },
    };
    for (int i = 0; i < 37; i++) {
        skse_scaleform_bind_fn(c, movie, plugin_obj, fns[i].name, fns[i].fn);
    }
    // Additional 3 functions in chargen/main.cpp RegisterScaleform (total 40? Wait: 37 in chargen + 3 more!)
    skse_scaleform_bind_fn(c, movie, plugin_obj, "ClearSculptData", gfx_cg_noop);
    skse_scaleform_bind_fn(c, movie, plugin_obj, "GetMeshCameraRadius", gfx_cg_get_cam_radius);
    skse_scaleform_bind_fn(c, movie, plugin_obj, "SetMeshCameraRadius", gfx_cg_set_cam_radius);
    skse_scaleform_bind_fn(c, movie, plugin_obj, "GetExternalFiles", gfx_cg_get_external_files);
}

void skse_chargen_register_scaleform(void) {
    skse_scaleform_register_plugin("CharGen", init_chargen_scaleform);
}

// ---- Cosave Serialization (.skse_plugins.json) ----

SKSEJson *skse_chargen_export_json(void) {
    SKSEJson *root = skse_json_object();
    if (!root) return NULL;
    pthread_mutex_lock(&g_cg_lock);

    SKSEJson *jp = skse_json_array();
    for (size_t i = 0; i < g_preset_count; i++) {
        const CgAssignedPreset *p = &g_presets[i];
        char buf[320];
        skse_formref_encode_pu(&p->npc, buf, sizeof(buf));
        SKSEJson *o = skse_json_object();
        skse_json_obj_set(o, "npc", skse_json_str(buf), 0);
        skse_json_obj_set(o, "weight", skse_json_float((double)p->weight), 0);
        SKSEJson *pa = skse_json_array();
        for (int k = 0; k < CG_FACEPRESET_COUNT; k++) skse_json_arr_push(pa, skse_json_int((int64_t)p->presets[k]));
        skse_json_obj_set(o, "presets", pa, 0);
        SKSEJson *ma = skse_json_array();
        for (int k = 0; k < CG_FACEMORPH_COUNT; k++) skse_json_arr_push(ma, skse_json_float((double)p->morphs[k]));
        skse_json_obj_set(o, "morphs", ma, 0);
        skse_json_arr_push(jp, o);
    }
    skse_json_obj_set(root, "presets", jp, 0);

    SKSEJson *jm = skse_json_array();
    for (size_t i = 0; i < g_npc_morph_count; i++) {
        const CgNpcMorphs *m = &g_npc_morphs[i];
        char buf[320];
        skse_formref_encode_pu(&m->npc, buf, sizeof(buf));
        SKSEJson *o = skse_json_object();
        skse_json_obj_set(o, "npc", skse_json_str(buf), 0);
        SKSEJson *items = skse_json_array();
        for (size_t k = 0; k < m->count; k++) {
            SKSEJson *kv = skse_json_object();
            skse_json_obj_set(kv, "name", skse_json_str(m->items[k].name), 0);
            skse_json_obj_set(kv, "value", skse_json_float((double)m->items[k].value), 0);
            skse_json_arr_push(items, kv);
        }
        skse_json_obj_set(o, "morphs", items, 0);
        skse_json_arr_push(jm, o);
    }
    skse_json_obj_set(root, "customMorphs", jm, 0);

    pthread_mutex_unlock(&g_cg_lock);
    return root;
}

void skse_chargen_import_json(const SKSEJson *root) {
    if (!root || skse_json_type(root) != SKSE_JSON_OBJECT) return;
    skse_plugin_chargen_reset();
    pthread_mutex_lock(&g_cg_lock);

    const SKSEJson *jp = skse_json_obj_get(root, "presets", 0);
    for (size_t i = 0; i < skse_json_arr_len(jp); i++) {
        const SKSEJson *o = skse_json_arr_get(jp, i);
        SKSEFormRef r = {0};
        if (!skse_formref_decode_pu(skse_json_as_str(skse_json_obj_get(o, "npc", 0), ""), &r)) continue;
        if (g_preset_count == g_preset_cap) {
            size_t ncap = g_preset_cap ? g_preset_cap * 2u : 16u;
            CgAssignedPreset *arr = (CgAssignedPreset *)realloc(g_presets, ncap * sizeof(*arr));
            if (!arr) break;
            g_presets = arr;
            g_preset_cap = ncap;
        }
        CgAssignedPreset *p = &g_presets[g_preset_count++];
        memset(p, 0, sizeof(*p));
        p->npc = r;
        p->has_weight = 1u;
        p->weight = (float)skse_json_as_float(skse_json_obj_get(o, "weight", 0), 0.0);
        const SKSEJson *pa = skse_json_obj_get(o, "presets", 0);
        for (int k = 0; k < CG_FACEPRESET_COUNT && (size_t)k < skse_json_arr_len(pa); k++) {
            p->presets[k] = (int32_t)skse_json_as_int(skse_json_arr_get(pa, (size_t)k), -1);
        }
        const SKSEJson *ma = skse_json_obj_get(o, "morphs", 0);
        for (int k = 0; k < CG_FACEMORPH_COUNT && (size_t)k < skse_json_arr_len(ma); k++) {
            p->morphs[k] = (float)skse_json_as_float(skse_json_arr_get(ma, (size_t)k), 0.0);
        }
    }

    const SKSEJson *jm = skse_json_obj_get(root, "customMorphs", 0);
    for (size_t i = 0; i < skse_json_arr_len(jm); i++) {
        const SKSEJson *o = skse_json_arr_get(jm, i);
        SKSEFormRef r = {0};
        if (!skse_formref_decode_pu(skse_json_as_str(skse_json_obj_get(o, "npc", 0), ""), &r)) continue;
        CgNpcMorphs *m = cg_get_npc_morphs_locked(&r, 1);
        if (!m) continue;
        const SKSEJson *items = skse_json_obj_get(o, "morphs", 0);
        for (size_t k = 0; k < skse_json_arr_len(items); k++) {
            const SKSEJson *kv = skse_json_arr_get(items, k);
            if (m->count == m->cap) {
                size_t ncap = m->cap ? m->cap * 2u : 16u;
                CgCustomMorph *arr = (CgCustomMorph *)realloc(m->items, ncap * sizeof(*arr));
                if (!arr) break;
                m->items = arr;
                m->cap = ncap;
            }
            snprintf(m->items[m->count].name, sizeof(m->items[m->count].name), "%s",
                     skse_json_as_str(skse_json_obj_get(kv, "name", 0), ""));
            m->items[m->count].value = (float)skse_json_as_float(skse_json_obj_get(kv, "value", 0), 0.0);
            m->count++;
        }
    }

    pthread_mutex_unlock(&g_cg_lock);
}

// ---- Papyrus Registration (All 13 Native Static Functions on "CharGen") ----

void skse_register_plugin_chargen(CPU *c, uint32_t reg) {
    const uint32_t T_ACTOR = SKSE_TYPE_TYPED_MARKER(CG_FT_CHARACTER);
    const uint32_t T_RACE  = SKSE_TYPE_TYPED_MARKER(CG_FT_RACE);
    const uint32_t T_NPC   = SKSE_TYPE_TYPED_MARKER(CG_FT_NPC);
    const uint32_t T_COLOR = SKSE_TYPE_TYPED_MARKER(CG_FT_COLORFORM);

    const char *cls = "CharGen";
    #define REG(nm, ret, na, at, fn) skse_reg_papyrus_fn(c, reg, cls, nm, 1, ret, na, at, fn)

    uint32_t a_s[]     = { SKSE_VM_STRING };
    uint32_t a_npc[]   = { T_NPC };
    uint32_t a_as[]    = { T_ACTOR, SKSE_VM_STRING };
    uint32_t a_ars_i[] = { T_ACTOR, T_RACE, SKSE_VM_STRING, SKSE_VM_INT };
    uint32_t a_asc_i[] = { T_ACTOR, SKSE_VM_STRING, T_COLOR, SKSE_VM_INT };

    REG("SaveCharacter",           SKSE_VM_NONE, 1, a_s,     fn_CG_SaveCharacter);
    REG("LoadCharacterEx",         SKSE_VM_BOOL, 4, a_ars_i, fn_CG_LoadCharacterEx);
    REG("DeleteCharacter",         SKSE_VM_NONE, 1, a_s,     fn_CG_DeleteCharacter);
    REG("DeleteFaceGenData",       SKSE_VM_INT,  1, a_npc,   fn_CG_DeleteFaceGenData);
    REG("SaveExternalCharacter",   SKSE_VM_NONE, 1, a_s,     fn_CG_SaveExternalCharacter);
    REG("LoadExternalCharacterEx", SKSE_VM_BOOL, 4, a_ars_i, fn_CG_LoadExternalCharacterEx);
    REG("ClearPreset",             SKSE_VM_BOOL, 1, a_npc,   fn_CG_ClearPreset);
    REG("ClearPresets",            SKSE_VM_NONE, 0, NULL,    fn_CG_ClearPresets);
    REG("IsExternalEnabled",       SKSE_VM_BOOL, 0, NULL,    fn_CG_IsExternalEnabled);
    REG("ExportHead",              SKSE_VM_NONE, 1, a_s,     fn_CG_ExportHead);
    REG("ExportSlot",              SKSE_VM_NONE, 1, a_s,     fn_CG_ExportSlot);
    REG("LoadCharacterPresetEx",   SKSE_VM_BOOL, 4, a_asc_i, fn_CG_LoadCharacterPresetEx);
    REG("SaveCharacterPreset",     SKSE_VM_NONE, 2, a_as,    fn_CG_SaveCharacterPreset);

    #undef REG
}
