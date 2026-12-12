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
void skse_register_plugin_papyrusutil(CPU *c, uint32_t reg);
void skse_register_plugin_storageutil(CPU *c, uint32_t reg);
void skse_register_plugin_jsonutil(CPU *c, uint32_t reg);
void skse_register_plugin_miscutil(CPU *c, uint32_t reg);
void skse_register_plugin_jcontainers(CPU *c, uint32_t reg);
void skse_register_plugin_nioverride(CPU *c, uint32_t reg);
void skse_register_plugin_chargen(CPU *c, uint32_t reg);
void skse_register_native_plugin_scaleform(void);

void skse_plugin_fiss_reset(void);
void skse_plugin_actorutil_reset(void);
void skse_plugin_storageutil_reset(void);
void skse_plugin_jsonutil_reset(void);
void skse_plugin_miscutil_reset(void);
void skse_plugin_jcontainers_reset(void);
void skse_plugin_nioverride_reset(void);
void skse_plugin_chargen_reset(void);

// Console helpers exported by ConsoleUtil (for MiscUtil etc.)
void skse_console_print(CPU *c, const char *msg);
void skse_console_execute(CPU *c, const char *cmd);
