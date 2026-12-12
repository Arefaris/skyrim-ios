#include "skse_cosave.h"
#include "skse_papyrus_internal.h"
#include "skse_plugins.h"
#include "skse_guest.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

SKSEFormRef skse_formref_from_id(uint32_t fid) {
    SKSEFormRef r;
    memset(&r, 0, sizeof(r));
    if (fid == 0u) return r;
    r.form_id = fid;
    uint8_t mod_idx = (uint8_t)(fid >> 24);
    if (mod_idx < 0xFFu) {
        const char *m = skse_cached_mod_name(mod_idx);
        r.local_id = fid & 0x00FFFFFFu;
        if (m && m[0]) {
            r.has_mod = 1u;
            snprintf(r.mod_name, sizeof(r.mod_name), "%s", m);
        }
    } else {
        r.local_id = fid;
    }
    return r;
}

SKSEFormRef skse_formref_from_ptr(uint32_t form_ptr) {
    return skse_formref_from_id(skse_form_id_of(form_ptr));
}

uint32_t skse_formref_resolve_id(const SKSEFormRef *r) {
    if (!r || r->form_id == 0u) return 0u;
    if (r->has_mod && r->mod_name[0]) {
        int idx = skse_cached_mod_index(r->mod_name);
        if (idx >= 0 && idx < 255) {
            return ((uint32_t)idx << 24) | (r->local_id & 0x00FFFFFFu);
        }
        // Only fall back to cached form_id if mod cache hasn't been populated at all.
        if (skse_cached_mod_name(0) != NULL) return 0u;
    }
    return r->form_id;
}

uint32_t skse_formref_resolve_ptr(CPU *c, const SKSEFormRef *r) {
    if (!c || !MEM || !r) return 0u;
    uint32_t fid = skse_formref_resolve_id(r);
    if (!fid) return 0u;
    return skse_lookup_form_by_id(c, fid);
}

int skse_formref_equal(const SKSEFormRef *a, const SKSEFormRef *b) {
    if (!a || !b) return 0;
    uint32_t fa = skse_formref_resolve_id(a);
    uint32_t fb = skse_formref_resolve_id(b);
    if (fa != 0u || fb != 0u) return fa == fb;
    if (a->has_mod && b->has_mod) {
        return a->local_id == b->local_id && strcasecmp(a->mod_name, b->mod_name) == 0;
    }
    return a->form_id == b->form_id;
}

void skse_formref_encode_jc(const SKSEFormRef *r, char *out, size_t out_sz) {
    if (!out || out_sz == 0u) return;
    if (!r || r->form_id == 0u) { out[0] = '\0'; return; }
    if (r->has_mod && r->mod_name[0]) {
        snprintf(out, out_sz, "__formData|%s|0x%x", r->mod_name, (unsigned)r->local_id);
    } else {
        snprintf(out, out_sz, "__formData||0x%x", (unsigned)r->form_id);
    }
}

int skse_formref_decode_jc(const char *s, SKSEFormRef *out) {
    if (!s || !out) return 0;
    if (strncmp(s, "__formData|", 11) != 0) return 0;
    const char *p = s + 11;
    const char *bar = strchr(p, '|');
    if (!bar) return 0;
    memset(out, 0, sizeof(*out));
    size_t mlen = (size_t)(bar - p);
    if (mlen > 0u) {
        if (mlen >= sizeof(out->mod_name)) mlen = sizeof(out->mod_name) - 1u;
        memcpy(out->mod_name, p, mlen);
        out->mod_name[mlen] = '\0';
        out->has_mod = 1u;
    }
    unsigned long lid = strtoul(bar + 1, NULL, 0);
    if (out->has_mod) {
        out->local_id = (uint32_t)lid & 0x00FFFFFFu;
        int idx = skse_cached_mod_index(out->mod_name);
        out->form_id = (idx >= 0 && idx < 255)
                     ? (((uint32_t)idx << 24) | out->local_id)
                     : (0xFE000000u | out->local_id);
    } else {
        out->local_id = (uint32_t)lid;
        out->form_id = (uint32_t)lid;
    }
    return out->form_id != 0u;
}

void skse_formref_encode_pu(const SKSEFormRef *r, char *out, size_t out_sz) {
    if (!out || out_sz == 0u) return;
    if (!r || r->form_id == 0u) { out[0] = '\0'; return; }
    if (r->has_mod && r->mod_name[0]) {
        snprintf(out, out_sz, "%u|%s", (unsigned)r->local_id, r->mod_name);
    } else {
        snprintf(out, out_sz, "%u|", (unsigned)r->form_id);
    }
}

int skse_formref_decode_pu(const char *s, SKSEFormRef *out) {
    if (!s || !s[0] || !out) return 0;
    if (strncmp(s, "__formData|", 11) == 0) return skse_formref_decode_jc(s, out);
    const char *bar = strchr(s, '|');
    if (!bar) return 0;
    memset(out, 0, sizeof(*out));
    char *endp = NULL;
    unsigned long lid = strtoul(s, &endp, 0);
    if (endp == s) return 0;
    const char *m = bar + 1;
    if (m[0]) {
        out->has_mod = 1u;
        snprintf(out->mod_name, sizeof(out->mod_name), "%s", m);
        out->local_id = (uint32_t)lid & 0x00FFFFFFu;
        int idx = skse_cached_mod_index(out->mod_name);
        out->form_id = (idx >= 0 && idx < 255)
                     ? (((uint32_t)idx << 24) | out->local_id)
                     : (0xFE000000u | out->local_id);
    } else {
        out->local_id = (uint32_t)lid;
        out->form_id = (uint32_t)lid;
    }
    return out->form_id != 0u;
}

int skse_cosave_sidecar_path(const char *ess_host_path, char *out, size_t out_sz) {
    if (!ess_host_path || !ess_host_path[0] || !out || out_sz == 0u) return -1;
    size_t len = strlen(ess_host_path);
    if (len < 4u || strcasecmp(ess_host_path + len - 4u, ".ess") != 0) return -1;
    size_t stem = len - 4u;
    if (snprintf(out, out_sz, "%.*s.skse_plugins.json", (int)stem, ess_host_path) >= (int)out_sz) {
        return -1;
    }
    return 0;
}

void skse_cosave_notify_save(const char *ess_host_path) {
    char sidecar[1200];
    if (skse_cosave_sidecar_path(ess_host_path, sidecar, sizeof(sidecar)) != 0) return;

    SKSEJson *root = skse_json_object();
    if (!root) return;
    skse_json_obj_set(root, "version", skse_json_int(1), 0);

    SKSEJson *su = skse_storageutil_export_json();
    if (su) skse_json_obj_set(root, "storageUtil", su, 0);

    SKSEJson *jc = skse_jcontainers_export_json();
    if (jc) skse_json_obj_set(root, "jcontainers", jc, 0);

    SKSEJson *nio = skse_nioverride_export_json();
    if (nio) skse_json_obj_set(root, "nioverride", nio, 0);

    SKSEJson *cg = skse_chargen_export_json();
    if (cg) skse_json_obj_set(root, "chargen", cg, 0);

    if (skse_json_save_file(sidecar, root, 1) == 0) {
        fprintf(stderr, "[skse-cosave] saved %s\n", sidecar);
    }
    skse_json_free(root);
}

void skse_cosave_notify_load(const char *ess_host_path) {
    char sidecar[1200];
    if (skse_cosave_sidecar_path(ess_host_path, sidecar, sizeof(sidecar)) != 0) return;

    skse_plugin_storageutil_reset();
    skse_plugin_jcontainers_reset();
    skse_plugin_actorutil_reset();
    skse_plugin_nioverride_reset();
    skse_plugin_chargen_reset();

    SKSEJson *root = skse_json_load_file(sidecar, NULL, 0u);
    if (!root) {
        fprintf(stderr, "[skse-cosave] reset plugin state for clean save %s\n", ess_host_path);
        return;
    }
    if (skse_json_type(root) == SKSE_JSON_OBJECT) {
        SKSEJson *su = skse_json_obj_get(root, "storageUtil", 0);
        if (su) skse_storageutil_import_json(su);
        SKSEJson *jc = skse_json_obj_get(root, "jcontainers", 0);
        if (jc) skse_jcontainers_import_json(jc);
        SKSEJson *nio = skse_json_obj_get(root, "nioverride", 0);
        if (nio) skse_nioverride_import_json(nio);
        SKSEJson *cg = skse_json_obj_get(root, "chargen", 0);
        if (cg) skse_chargen_import_json(cg);
        fprintf(stderr, "[skse-cosave] loaded %s\n", sidecar);
    }
    skse_json_free(root);
}

void skse_cosave_notify_delete(const char *ess_host_path) {
    char sidecar[1200];
    if (skse_cosave_sidecar_path(ess_host_path, sidecar, sizeof(sidecar)) != 0) return;
    unlink(sidecar);
}

void skse_cosave_notify_copy(const char *src_ess_host_path, const char *dst_ess_host_path) {
    char src_sc[1200], dst_sc[1200];
    if (skse_cosave_sidecar_path(src_ess_host_path, src_sc, sizeof(src_sc)) != 0) return;
    if (skse_cosave_sidecar_path(dst_ess_host_path, dst_sc, sizeof(dst_sc)) != 0) return;
    size_t len = 0u;
    char *txt = skse_host_read_file_text(src_sc, &len);
    if (!txt) return;
    skse_host_write_file_atomic(dst_sc, txt, len);
    free(txt);
}
