#pragma once
#include <stdint.h>
#include "host.h"

#define SKSE_MAX_EVENT_ARGS       8
#define SKSE_MAX_UI_CALLBACK_ARGS 128
#define SKSE_MAX_STR_LEN          256

typedef enum {
    SKSE_ARG_NONE = 0,
    SKSE_ARG_BOOL,
    SKSE_ARG_INT,
    SKSE_ARG_FLOAT,
    SKSE_ARG_STRING,
    SKSE_ARG_FORM,
} SKSEEventArgKind;

typedef struct {
    SKSEEventArgKind kind;
    int32_t i32;
    float f32;
    uint32_t form_id;
    uint32_t form_type;  // 0 = Form (default), or explicit FormType id (e.g. 0x3D = ObjectReference)
    char str[SKSE_MAX_STR_LEN];
} SKSEEventArg;

void skse_events_init(void);
void skse_events_reset(void);

// Script registrations
void skse_events_reg_mod_event(uint64_t handle, const char *event_name, const char *callback_name);
void skse_events_unreg_mod_event(uint64_t handle, const char *event_name);
void skse_events_unreg_all_mod_events(uint64_t handle);

void skse_events_reg_menu(uint64_t handle, const char *menu_name);
void skse_events_unreg_menu(uint64_t handle, const char *menu_name);
void skse_events_unreg_all_menus(uint64_t handle);

void skse_events_reg_key(uint64_t handle, uint32_t key_code);
void skse_events_unreg_key(uint64_t handle, uint32_t key_code);
void skse_events_unreg_all_keys(uint64_t handle);

void skse_events_reg_control(uint64_t handle, const char *control_name);
void skse_events_unreg_control(uint64_t handle, const char *control_name);
void skse_events_unreg_all_controls(uint64_t handle);

void skse_events_reg_ninode_update(uint64_t handle);
void skse_events_unreg_ninode_update(uint64_t handle);
void skse_events_dispatch_ninode_update(CPU *c, uint32_t actor_ptr);

// ModEvent / UICallback handle pools
int32_t skse_mod_event_create(const char *event_name);
int     skse_mod_event_push(int32_t handle, const SKSEEventArg *arg);
int     skse_mod_event_send(CPU *c, int32_t handle);
void    skse_mod_event_release(int32_t handle);

int32_t skse_ui_callback_create(const char *menu_name, const char *target_path);
int     skse_ui_callback_push(int32_t handle, const SKSEEventArg *arg);
int     skse_ui_callback_send(CPU *c, int32_t handle);
void    skse_ui_callback_release(int32_t handle);

// Direct dispatch helpers (used by Scaleform skse.SendModEvent, Papyrus SendModEvent, UIMessage hook)
void skse_events_send_mod_event(CPU *c, const char *event_name, const char *str_arg, float num_arg, uint32_t sender_form_id);
void skse_events_dispatch_menu(CPU *c, const char *menu_name, int opening);
void skse_events_dispatch_key(CPU *c, uint32_t dx_key, int down, float hold_sec);

// Thunk + query helpers
void skse_events_fnargs_copy_thunk(CPU *c);
uint32_t skse_events_mod_sub_count(const char *event_name);
uint32_t skse_events_menu_sub_count(const char *menu_name);
uint32_t skse_events_key_sub_count(uint32_t key_code);
