#pragma once
#include <stdint.h>
#include "host.h"
#include "skse_json.h"

// Native NiOverride (RaceMenu nioverride.dll v6) registration, Scaleform, and cosave/preset APIs.
void skse_register_plugin_nioverride(CPU *c, uint32_t reg);
void skse_plugin_nioverride_reset(void);
void skse_nioverride_register_scaleform(void);

// Cosave (.skse_plugins.json) serialization
SKSEJson *skse_nioverride_export_json(void);
void      skse_nioverride_import_json(const SKSEJson *root);

// CharGen .jslot preset interoperability
SKSEJson *skse_nioverride_export_actor_preset_json(uint32_t actor_form_id, int is_female);
void      skse_nioverride_apply_actor_preset_json(CPU *c, uint32_t actor_ptr, int is_female,
                                                  const SKSEJson *root, uint32_t apply_flags);

// Helpers shared with CharGen
void skse_nioverride_remove_ref_node_overrides_by_id(uint32_t ref_form_id);
void skse_nioverride_remove_ref_transforms_by_id(uint32_t ref_form_id);
void skse_nioverride_clear_morphs_by_id(uint32_t ref_form_id);
int  skse_nioverride_has_overlays_by_id(uint32_t ref_form_id);
void skse_nioverride_add_overlays_by_id(uint32_t ref_form_id);
