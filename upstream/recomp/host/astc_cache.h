#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*FNVAstcProgressFn)(uint32_t files_done, uint32_t files_total, const char *current_name, void *ctx);

// Returns 1 if <game_root>/Data contains at least one .bsa archive, 0 otherwise.
int astc_cache_has_bsa_textures(const char *game_root);

// Returns 1 if <game_root>/UserDocuments/textures_astc.cache exists, passes header validation,
// and matches the current Data/*.bsa fingerprint.
int astc_cache_is_ready(const char *game_root);

// Builds <game_root>/UserDocuments/textures_astc.cache from all DDS textures in Data/*.bsa
// and loose Data/Textures/**/*.dds files. Writes atomically via a .tmp file.
// Returns 1 on success, 0 on cancellation or error (filling err_buf when non-NULL).
int astc_cache_build(const char *game_root,
                     volatile int *cancel_flag,
                     FNVAstcProgressFn progress_cb,
                     void *ctx,
                     char *err_buf,
                     size_t err_cap);

// Opens <game_root>/UserDocuments/textures_astc.cache for runtime lookups and loads the
// index table into memory. Safe to call when no cache exists (returns 0).
int astc_cache_open(const char *game_root);
void astc_cache_close(void);

// Looks up a mip level by its BC format (1..5), dimensions, and raw BC bytes (row pitch `pitch`).
// Writes `((w+3)/4)*((h+3)/4)*16` ASTC bytes into `dst` and returns 1 on hit, 0 on miss.
int astc_cache_lookup(int bc, const uint8_t *src, uint32_t pitch, uint32_t w, uint32_t h, uint8_t *dst, size_t dst_size);

void astc_cache_stats(uint64_t *hits, uint64_t *misses);

#ifdef __cplusplus
}
#endif
