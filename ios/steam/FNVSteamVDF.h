#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t depot_id;
    uint64_t manifest_id;
    uint64_t size_bytes;
    uint64_t download_bytes;
    uint32_t dlc_app_id;
    uint32_t depot_from_app;
    bool shared_install;
    char oslist[32];
    char language[32];
} FNVSteamDepotInfo;

// Parses a PICS PackageInfo binary KeyValues buffer (with its 4-byte leading header)
// and appends every AppID listed under "appids" into `out_appids` (up to `max_appids`).
// Returns the number of AppIDs found.
size_t fnv_vdf_bin_extract_appids(const uint8_t *buf, size_t len, uint32_t *out_appids, size_t max_appids);

// Parses a PICS AppInfo text VDF buffer and extracts depot entries from the "depots"
// section into `out_depots` (up to `max_depots`). Returns the number of depots found.
size_t fnv_vdf_text_parse_depots(const char *text, size_t len, FNVSteamDepotInfo *out_depots, size_t max_depots);

#ifdef __cplusplus
}
#endif
