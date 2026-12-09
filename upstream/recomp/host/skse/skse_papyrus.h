#pragma once
#include <stdint.h>
#include "host.h"

void skse_papyrus_reset(void);
void skse_papyrus_run_thunk(CPU *c);
void skse_custom_menu_create_thunk(CPU *c);
uint32_t skse_papyrus_registered_count(void);
