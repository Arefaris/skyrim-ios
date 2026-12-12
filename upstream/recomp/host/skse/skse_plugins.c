#include "skse_plugins.h"
#include "skse_plugin_nioverride.h"
#include "skse_plugin_chargen.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

typedef struct {
    SKSENativePluginInfo info;
    const char *alias1;
    const char *alias2;
} PluginRegEntry;

static const PluginRegEntry kNativePlugins[] = {
    { { "ConsoleUtil",    "ConsoleUtil.dll",    3  }, "ConsoleUtilSSE", NULL },
    { { "FISS",           "FISS.dll",           1  }, "fisses",         NULL },
    { { "mfgconsole",     "mfgConsoleFunc.dll", 1  }, "mfgConsoleFunc", "MfgFix" },
    { { "PapyrusUtil",    "PapyrusUtil.dll",    33 }, "StorageUtil",    "StorageUtil.dll" },
    { { "JContainers",    "JContainers.dll",    3  }, "JC",             "JContainers64" },
    { { "nioverride",     "nioverride.dll",     6  }, "NiOverride",     "skee" },
    { { "chargen",        "chargen.dll",        6  }, "CharGen",        "skee.dll" },
};

static const uint32_t kNativePluginCount = (uint32_t)(sizeof(kNativePlugins) / sizeof(kNativePlugins[0]));

int32_t skse_plugin_get_version(const char *name) {
    if (!name || !name[0]) return -1;
    for (uint32_t i = 0; i < kNativePluginCount; i++) {
        const PluginRegEntry *e = &kNativePlugins[i];
        if ((e->info.name && strcasecmp(name, e->info.name) == 0) ||
            (e->info.dll_name && strcasecmp(name, e->info.dll_name) == 0) ||
            (e->alias1 && strcasecmp(name, e->alias1) == 0) ||
            (e->alias2 && strcasecmp(name, e->alias2) == 0)) {
            return e->info.version;
        }
    }
    return -1;
}

uint32_t skse_plugin_count(void) {
    return kNativePluginCount;
}

const SKSENativePluginInfo *skse_plugin_at(uint32_t index) {
    if (index >= kNativePluginCount) return NULL;
    return &kNativePlugins[index].info;
}

void skse_register_native_plugins(CPU *c, uint32_t reg) {
    skse_register_plugin_consoleutil(c, reg);
    skse_register_plugin_fiss(c, reg);
    skse_register_plugin_mfg(c, reg);
    skse_register_plugin_papyrusutil(c, reg);
    skse_register_plugin_storageutil(c, reg);
    skse_register_plugin_jsonutil(c, reg);
    skse_register_plugin_miscutil(c, reg);
    skse_register_plugin_jcontainers(c, reg);
    skse_register_plugin_nioverride(c, reg);
    skse_register_plugin_chargen(c, reg);
    fprintf(stderr, "[skse-plugins] registered %u native plugins (ConsoleUtil v3, FISS v1.21, MfgConsoleFunc v1.1, PapyrusUtil v3.3, JContainers v3.3, nioverride v6, chargen v6)\n",
            kNativePluginCount);
}

void skse_register_native_plugin_scaleform(void) {
    skse_nioverride_register_scaleform();
    skse_chargen_register_scaleform();
}

void skse_plugins_reset(void) {
    skse_plugin_fiss_reset();
    skse_plugin_actorutil_reset();
    skse_plugin_storageutil_reset();
    skse_plugin_jsonutil_reset();
    skse_plugin_miscutil_reset();
    skse_plugin_jcontainers_reset();
    skse_plugin_nioverride_reset();
    skse_plugin_chargen_reset();
}
