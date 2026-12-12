#pragma once
#include <stdint.h>
#include "host.h"
#include "skse_events.h"

typedef void (*SKSEGFxFn)(CPU *c, uint32_t params_ptr);
typedef void (*SKSEScaleformPluginInitFn)(CPU *c, uint32_t movie, uint32_t plugin_obj);

void skse_scaleform_reset(void);
void skse_scaleform_call_thunk(CPU *c);

// Plugin namespace registration under _global.skse.plugins.<name>
void skse_scaleform_register_plugin(const char *name, SKSEScaleformPluginInitFn init_fn);
int  skse_scaleform_bind_fn(CPU *c, uint32_t movie, uint32_t target_obj, const char *fn_name, SKSEGFxFn fn);
int  skse_scaleform_plugin_count(void);

// GFx helpers used by both Scaleform callbacks and Papyrus UI / UICallback
int  skse_gfx_get_var(CPU *c, uint32_t movie, const char *path, uint32_t out_gfx_val);
int  skse_gfx_set_var(CPU *c, uint32_t movie, const char *path, uint32_t gfx_val);
int  skse_gfx_invoke_args(CPU *c, uint32_t movie, const char *path, uint32_t args_arr, uint32_t nargs);
void skse_gfx_release_val(CPU *c, uint32_t gfx_val);

void skse_gfx_create_object(CPU *c, uint32_t movie, uint32_t out_val);
void skse_gfx_create_array(CPU *c, uint32_t movie, uint32_t out_val);
void skse_gfx_set_null(CPU *c, uint32_t gfx_val);
void skse_gfx_set_bool(CPU *c, uint32_t gfx_val, int b);
void skse_gfx_set_number(CPU *c, uint32_t gfx_val, double num);
void skse_gfx_set_string(CPU *c, uint32_t movie, uint32_t gfx_val, const char *s);
int  skse_gfx_set_member(CPU *c, uint32_t obj_val, const char *name, uint32_t member_val);
int  skse_gfx_get_member(CPU *c, uint32_t obj_val, const char *name, uint32_t out_val);
int  skse_gfx_has_member(CPU *c, uint32_t obj_val, const char *name);
void skse_gfx_set_member_number(CPU *c, uint32_t obj_val, const char *k, double v);
void skse_gfx_set_member_bool(CPU *c, uint32_t obj_val, const char *k, int b);
void skse_gfx_set_member_string(CPU *c, uint32_t movie, uint32_t obj_val, const char *k, const char *s);
int  skse_gfx_push_back(CPU *c, uint32_t arr_val, uint32_t elem_val);
uint32_t skse_gfx_get_array_size(CPU *c, uint32_t arr_val);
int  skse_gfx_get_element(CPU *c, uint32_t arr_val, uint32_t idx, uint32_t out_val);
const char *skse_gfx_val_string(uint32_t gfx_val);
double skse_gfx_val_number(uint32_t gfx_val);
int  skse_gfx_val_bool(uint32_t gfx_val);

int  skse_scaleform_invoke_from_events(CPU *c, const char *menu_name, const char *target,
                                       int argc, const SKSEEventArg *args);

// Persistent UI column/sort index table (for StoreIndices / LoadIndices unit testing too)
void skse_store_indices(const char *key, const double *vals, int count);
int  skse_load_indices(const char *key, double *out_vals, int max_count);
int  skse_load_translation_file_host(CPU *c, uint32_t translator, const char *host_path);
