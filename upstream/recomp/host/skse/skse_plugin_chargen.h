#pragma once
#include <stdint.h>
#include "host.h"
#include "skse_json.h"

// Native CharGen (RaceMenu chargen.dll v6) registration, Scaleform, .jslot presets, and cosave APIs.
void skse_register_plugin_chargen(CPU *c, uint32_t reg);
void skse_plugin_chargen_reset(void);
void skse_chargen_register_scaleform(void);

// Direct preset save/load helpers (return 0 on success, -1 on error)
int  skse_chargen_save_json_preset(CPU *c, uint32_t actor_ptr, const char *host_path);
int  skse_chargen_load_json_preset(CPU *c, uint32_t actor_ptr, uint32_t hair_color_ptr,
                                   const char *host_path, uint32_t apply_flags);
SKSEJson *skse_chargen_read_json_preset(const char *host_path);

// Cosave (.skse_plugins.json) serialization
SKSEJson *skse_chargen_export_json(void);
void      skse_chargen_import_json(const SKSEJson *root);
