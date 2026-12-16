#pragma once
#include <stdint.h>

// Render/output sizing. On iPad the guest renders at an internal resolution and
// MetalFX (or bilinear) upscales it to the panel's output resolution.
void fnv_display_configure(unsigned native_width, unsigned native_height);
void fnv_display_configure_scaled(unsigned native_width, unsigned native_height,
                                  unsigned scale_pct);
unsigned fnv_display_width(void);
unsigned fnv_display_height(void);
unsigned fnv_output_width(void);
unsigned fnv_output_height(void);

void fnv_display_client(unsigned width, unsigned height);
unsigned fnv_client_width(void);
unsigned fnv_client_height(void);

void fnv_display_set_refresh(int hz);
int fnv_display_refresh(void);
void fnv_display_record_fps(float fps);
float fnv_current_fps(void);

// upscaler: 0 = Bilinear, 1 = MetalFX Spatial.  aa: 0 = Off, 1 = SMAA, 2 = FXAA.
void fnv_graphics_configure(int upscaler, int aa);
int fnv_graphics_upscaler(void);
int fnv_graphics_aa(void);

const char *fnv_display_adapter_description(void);
