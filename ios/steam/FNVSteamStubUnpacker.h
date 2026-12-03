#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Returns true if the file at `path` is a valid PE32 executable containing a `.bind` section
// (indicating SteamStub DRM wrapping).
bool fnv_steamstub_has_bind_section(const char *path);

// Unpacks a SteamStub Variant 2.1 (32-bit x86) protected PE executable from `src_path`
// and writes the unpacked PE executable to `dst_path` (atomically via a temporary file).
// Returns true on success; on failure writes a concise reason to `err_buf`.
bool fnv_steamstub_unpack_file(const char *src_path, const char *dst_path,
                               char *err_buf, size_t err_cap);

#ifdef __cplusplus
}
#endif
