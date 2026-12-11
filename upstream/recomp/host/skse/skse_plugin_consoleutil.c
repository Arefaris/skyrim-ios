#include "skse_plugins.h"
#include "skse_papyrus.h"
#include "skse_papyrus_internal.h"
#include "skse_guest.h"
#include <stdint.h>
#include <string.h>

// Verified TESV.exe 1.9.32.0.8 guest VAs for ConsoleUtil (v3)
#define TESV_CONSOLE_SELECTED_HANDLE 0x01B3E6ECu
#define TESV_CONSOLE_CONTEXT         0x01B3E6E4u
#define TESV_INVALID_REF_HANDLE      0x01310630u
#define TESV_CREATE_REF_HANDLE       0x0065CC00u  // __cdecl (uint32_t *outHandle, TESObjectREFR *ref)
#define TESV_SCRIPT_CTOR             0x005140C0u  // __thiscall (Script*)
#define TESV_SCRIPT_INIT_ITEM        0x00451D20u  // __thiscall (Script*)
#define TESV_SCRIPT_SET_COMMAND      0x00514420u  // __thiscall (Script*, const char *cmd)
#define TESV_SCRIPT_COMPILE_AND_RUN  0x00515D60u  // __thiscall (Script*, ScriptCompiler*, uint32_t nameType, TESObjectREFR*)
#define TESV_SCRIPT_DTOR             0x005166B0u  // __thiscall (Script*)
#define TESV_CONSOLELOG_PTR          0x01B10B58u  // *(ConsoleLog**)
#define TESV_CONSOLELOG_PRINT        0x00848820u  // __cdecl (ConsoleLog*, const char *fmt, ...)
#define TESV_CONSOLELOG_LASTMSG_OFF  0x01u
#define TESV_CONSOLELOG_LASTMSG_MAX  0x400u

static void console_release_ref(CPU *c, uint32_t ref) {
    if (!c || !MEM || !skse_valid_ptr(ref)) return;
    uint32_t rc = __atomic_sub_fetch((uint32_t *)(void *)(MEM + ref + 0x18u), 1u, __ATOMIC_ACQ_REL);
    if ((rc & 0x3FFu) == 0u) {
        skse_call_vtable(c, ref + 0x14u, 4u, 0, NULL);
    }
}

static uint32_t console_retain_selected_ref(CPU *c) {
    if (!c || !MEM) return 0u;
    uint32_t handle = G32(TESV_CONSOLE_SELECTED_HANDLE);
    uint32_t invalid = G32(TESV_INVALID_REF_HANDLE);
    if (!handle || handle == invalid) return 0u;

    uint32_t tmp = gmalloc(8u);
    if (!tmp) return 0u;
    P32(tmp, handle);
    P32(tmp + 4u, 0u);
    uint32_t args[2] = { tmp, tmp + 4u };
    skse_call_cdecl(c, TESV_LOOKUP_REF_BY_HANDLE, 2, args);
    uint32_t ref = G32(tmp + 4u);
    gfree(tmp);

    if (!skse_valid_ptr(ref)) return 0u;
    uint8_t ft = MEM[ref + 0x12u];
    if (ft < 0x3Du || ft > 0x46u) {
        console_release_ref(c, ref);
        return 0u;
    }
    return ref;
}

static void fn_ConsoleUtil_GetVersion(PapyrusCtx *ctx) {
    skse_ctx_ret_int(ctx, 3);
}

static void fn_ConsoleUtil_GetSelectedReference(PapyrusCtx *ctx) {
    uint32_t ref = console_retain_selected_ref(ctx->c);
    skse_ctx_ret_form(ctx, ref);
    if (ref) console_release_ref(ctx->c, ref);
}

static void fn_ConsoleUtil_SetSelectedReference(PapyrusCtx *ctx) {
    if (!ctx || !ctx->c || !MEM) return;
    uint32_t ref = skse_ctx_form(ctx, 0);
    if (!skse_valid_ptr(ref)) {
        P32(TESV_CONSOLE_SELECTED_HANDLE, G32(TESV_INVALID_REF_HANDLE));
        return;
    }
    uint32_t out_handle = gmalloc(4u);
    if (!out_handle) return;
    P32(out_handle, 0u);
    uint32_t args[2] = { out_handle, ref };
    skse_call_cdecl(ctx->c, TESV_CREATE_REF_HANDLE, 2, args);
    P32(TESV_CONSOLE_SELECTED_HANDLE, G32(out_handle));
    gfree(out_handle);
}

void skse_console_execute(CPU *c, const char *cmd) {
    if (!c || !MEM || !cmd || !cmd[0]) return;

    size_t cmd_len = strlen(cmd);
    uint32_t script = gmalloc(0x50u);
    uint32_t compiler = gmalloc(0x40u);
    uint32_t cmd_buf = gmalloc((uint32_t)(cmd_len + 1u));
    if (!script || !compiler || !cmd_buf) {
        if (script) gfree(script);
        if (compiler) gfree(compiler);
        if (cmd_buf) gfree(cmd_buf);
        return;
    }
    memset(MEM + script, 0, 0x50u);
    memset(MEM + compiler, 0, 0x40u);
    memcpy(MEM + cmd_buf, cmd, cmd_len + 1u);

    skse_call_thiscall(c, TESV_SCRIPT_CTOR, script, 0, NULL);
    skse_call_thiscall(c, TESV_SCRIPT_INIT_ITEM, script, 0, NULL);
    skse_call_thiscall(c, TESV_SCRIPT_SET_COMMAND, script, 1, &cmd_buf);
    P32(script + 0x3Cu, G32(TESV_CONSOLE_CONTEXT));

    uint32_t target_ref = console_retain_selected_ref(c);
    uint32_t run_args[3] = { compiler, 1u, target_ref };
    skse_call_thiscall(c, TESV_SCRIPT_COMPILE_AND_RUN, script, 3, run_args);
    if (target_ref) console_release_ref(c, target_ref);

    skse_call_thiscall(c, TESV_SCRIPT_DTOR, script, 0, NULL);
    gfree(cmd_buf);
    gfree(compiler);
    gfree(script);
}

static void fn_ConsoleUtil_ExecuteCommand(PapyrusCtx *ctx) {
    if (!ctx || !ctx->c || !MEM) return;
    skse_console_execute(ctx->c, skse_ctx_str(ctx, 0));
}

static void fn_ConsoleUtil_ReadMessage(PapyrusCtx *ctx) {
    if (!ctx || !MEM) {
        if (ctx) skse_ctx_ret_str(ctx, "");
        return;
    }
    uint32_t log = G32(TESV_CONSOLELOG_PTR);
    if (!skse_valid_ptr(log)) {
        skse_ctx_ret_str(ctx, "");
        return;
    }
    char buf[TESV_CONSOLELOG_LASTMSG_MAX];
    const char *src = (const char *)(MEM + log + TESV_CONSOLELOG_LASTMSG_OFF);
    size_t n = 0;
    while (n < sizeof(buf) - 1u && src[n] != '\0') {
        buf[n] = src[n];
        n++;
    }
    buf[n] = '\0';
    skse_ctx_ret_str(ctx, buf);
}

void skse_console_print(CPU *c, const char *msg) {
    if (!c || !MEM) return;
    if (!msg) msg = "";
    uint32_t log = G32(TESV_CONSOLELOG_PTR);
    if (!skse_valid_ptr(log)) return;

    size_t msg_len = strlen(msg);
    uint32_t fmt_buf = gmalloc(4u);
    uint32_t msg_buf = gmalloc((uint32_t)(msg_len + 1u));
    if (!fmt_buf || !msg_buf) {
        if (fmt_buf) gfree(fmt_buf);
        if (msg_buf) gfree(msg_buf);
        return;
    }
    memcpy(MEM + fmt_buf, "%s", 3u);
    memcpy(MEM + msg_buf, msg, msg_len + 1u);

    uint32_t args[3] = { log, fmt_buf, msg_buf };
    skse_call_cdecl(c, TESV_CONSOLELOG_PRINT, 3, args);
    gfree(msg_buf);
    gfree(fmt_buf);
}

static void fn_ConsoleUtil_PrintMessage(PapyrusCtx *ctx) {
    if (!ctx || !ctx->c || !MEM) return;
    skse_console_print(ctx->c, skse_ctx_str(ctx, 0));
}

void skse_register_plugin_consoleutil(CPU *c, uint32_t reg) {
    static const uint32_t a_s[1]   = { SKSE_VM_STRING };
    static const uint32_t a_ref[1] = { SKSE_TYPE_TYPED_MARKER(0x3Du) };

    skse_reg_papyrus_fn(c, reg, "ConsoleUtil", "GetVersion",           1, SKSE_VM_INT,                  0, NULL,  fn_ConsoleUtil_GetVersion);
    skse_reg_papyrus_fn(c, reg, "ConsoleUtil", "ExecuteCommand",       1, SKSE_VM_NONE,                 1, a_s,   fn_ConsoleUtil_ExecuteCommand);
    skse_reg_papyrus_fn(c, reg, "ConsoleUtil", "GetSelectedReference", 1, SKSE_TYPE_TYPED_MARKER(0x3Du),0, NULL,  fn_ConsoleUtil_GetSelectedReference);
    skse_reg_papyrus_fn(c, reg, "ConsoleUtil", "SetSelectedReference", 1, SKSE_VM_NONE,                 1, a_ref, fn_ConsoleUtil_SetSelectedReference);
    skse_reg_papyrus_fn(c, reg, "ConsoleUtil", "ReadMessage",          1, SKSE_VM_STRING,               0, NULL,  fn_ConsoleUtil_ReadMessage);
    skse_reg_papyrus_fn(c, reg, "ConsoleUtil", "PrintMessage",         1, SKSE_VM_NONE,                 1, a_s,   fn_ConsoleUtil_PrintMessage);
}
