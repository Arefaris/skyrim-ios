#pragma once
#include <stdint.h>
#include "host.h"

typedef struct {
    const char *name;
    const char *dll_name;
    int32_t version;
} SKSENativePluginInfo;

void skse_register_native_plugins(CPU *c, uint32_t reg);
int32_t skse_plugin_get_version(const char *name);
void skse_plugins_reset(void);
uint32_t skse_plugin_count(void);
const SKSENativePluginInfo *skse_plugin_at(uint32_t index);

// Individual built-in native SKSE plugins
void skse_register_plugin_consoleutil(CPU *c, uint32_t reg);
void skse_register_plugin_fiss(CPU *c, uint32_t reg);
void skse_register_plugin_mfg(CPU *c, uint32_t reg);

void skse_plugin_fiss_reset(void);
