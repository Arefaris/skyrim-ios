#pragma once
#include <stddef.h>
#include <stdint.h>
#include "host.h"
#include "skse_json.h"

typedef struct {
    uint32_t form_id;
    uint32_t local_id;
    uint8_t  has_mod;
    char     mod_name[260];
} SKSEFormRef;

SKSEFormRef skse_formref_from_id(uint32_t fid);
SKSEFormRef skse_formref_from_ptr(uint32_t form_ptr);
uint32_t    skse_formref_resolve_id(const SKSEFormRef *r);
uint32_t    skse_formref_resolve_ptr(CPU *c, const SKSEFormRef *r);
int         skse_formref_equal(const SKSEFormRef *a, const SKSEFormRef *b);

// Portable string encodings used by JContainers ("__formData|<mod>|0x<hex>")
// and PapyrusUtil/JsonUtil ("<local_dec>|<mod>").
void skse_formref_encode_jc(const SKSEFormRef *r, char *out, size_t out_sz);
int  skse_formref_decode_jc(const char *s, SKSEFormRef *out);
void skse_formref_encode_pu(const SKSEFormRef *r, char *out, size_t out_sz);
int  skse_formref_decode_pu(const char *s, SKSEFormRef *out);

// Cosave sidecar path (<save_stem>.skse_plugins.json) & lifecycle callbacks
// invoked from shims_files.c (via weak symbols).
int  skse_cosave_sidecar_path(const char *ess_host_path, char *out, size_t out_sz);
void skse_cosave_notify_save(const char *ess_host_path);
void skse_cosave_notify_load(const char *ess_host_path);
void skse_cosave_notify_delete(const char *ess_host_path);
void skse_cosave_notify_copy(const char *src_ess_host_path, const char *dst_ess_host_path);

// Plugin state hooks wired into skse_cosave
SKSEJson *skse_storageutil_export_json(void);
void      skse_storageutil_import_json(const SKSEJson *root);
SKSEJson *skse_jcontainers_export_json(void);
void      skse_jcontainers_import_json(const SKSEJson *root);
SKSEJson *skse_nioverride_export_json(void);
void      skse_nioverride_import_json(const SKSEJson *root);
SKSEJson *skse_chargen_export_json(void);
void      skse_chargen_import_json(const SKSEJson *root);
