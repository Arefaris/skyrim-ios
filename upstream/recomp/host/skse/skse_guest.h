#pragma once
#include <stdint.h>
#include <stddef.h>
#include "host.h"

// Clean-room SKSE 1.7.3 runtime constants and verified TESV.exe 1.9.32.0.8 addresses.
#define SKSE_VERSION_MAJOR       1
#define SKSE_VERSION_MINOR       7
#define SKSE_VERSION_BETA        3
#define SKSE_VERSION_RELEASE_IDX 48

// Thunk virtual addresses inside 0xFEE10000 .. 0xFEE7FFFF (routed via rt_skse_call)
#define SKSE_THUNK_PAPYRUS_RUN       0xFEE10000u
#define SKSE_THUNK_FNARGS_DTOR       0xFEE10004u
#define SKSE_THUNK_FNARGS_COPY       0xFEE10008u
#define SKSE_THUNK_CUSTOMMENU_CREATE 0xFEE1000Cu
#define SKSE_RET_THUNK               0xFEE1FFF0u

#define SKSE_THUNK_GFX_CALL        0xFEE20000u
#define SKSE_THUNK_GFX_DTOR        0xFEE2F000u

// Verified TESV.exe 1.9.32.0.8 guest addresses
#define TESV_FORMHEAP_SINGLETON    0x01B418B0u
#define TESV_FORMHEAP_ALLOC        0x00A48D60u  // __thiscall (size, align=0, aligned=0) RET 0xc
#define TESV_FORMHEAP_FREE         0x00A487B0u  // __thiscall (ptr, aligned=0) RET 0x8

#define TESV_BSFIXEDSTRING_CTOR    0x0043BA00u  // __thiscall (const char*) RET 0x4
#define TESV_BSFIXEDSTRING_RELEASE 0x00A511B0u  // __thiscall () RET 0

#define TESV_SKYRIMVM_PTR          0x012E568Cu  // *(SkyrimVM**)
#define TESV_SKYRIMVM_REG_OFF      0x100u       // VMClassRegistry*

#define TESV_PLAYER_PTR            0x01B2E8E4u  // *(PlayerCharacter**)
#define TESV_DATAHANDLER_PTR       0x012E2CB8u  // *(TESDataHandler**)
// *(ActorValueList**): 164 ActorValueInfo* slots at +0x04 + 4*avId. The engine reads
// it this way at 0x529331: mov ecx,[0x12e2bdc]; mov ecx,[ecx+edx*4+4].
#define TESV_ACTORVALUELIST_PTR    0x012E2BDCu
#define TESV_MENUMANAGER_PTR       0x012E3548u  // *(MenuManager**)
#define TESV_UIMESSAGEQUEUE_PTR    0x012E35E4u  // *(UIMessageQueue**)
#define TESV_INPUTMANAGER_PTR      0x012E7458u  // *(InputManager**)
#define TESV_PLAYERCAMERA_PTR      0x012E7288u  // *(PlayerCamera**)
#define TESV_MAGICFAVORITES_PTR    0x01B2E39Cu  // *(MagicFavorites**)
#define TESV_CREATEDOBJMGR_PTR     0x012E3300u  // *(BGSCreatedObjectManager**)
#define TESV_SCALEFORMMGR_PTR      0x01B2E9B0u  // *(BSScaleformManager**)
#define TESV_GHEAP_PTR             0x01B40E3Cu  // *(GMemoryHeap**)
#define TESV_INISETTINGCOLL_PTR    0x01B97F14u  // *(INISettingCollection**)
#define TESV_INIPREFCOLL_PTR       0x01B8FAF8u  // *(INIPrefSettingCollection**)
#define TESV_INICOLL_LIST_OFF      0x10Cu       // BSSimpleList<Setting*> { item (+0), next (+4) }

#define TESV_LOOKUP_FORM_BY_ID     0x00451A30u  // __cdecl (uint32_t formID)
#define TESV_LOOKUP_REF_BY_HANDLE  0x004951F0u  // __cdecl (uint32_t *handle, NiPointer *out)
#define TESV_LOOKUP_MOD_BY_NAME    0x0043BD10u  // __thiscall TESDataHandler (const char*) RET 0x4
#define TESV_FORM_GOLD_VALUE       0x00457DA0u  // __cdecl (TESForm*)
#define TESV_MENUMANAGER_IS_OPEN   0x00A5CE90u  // __thiscall (BSFixedString *name) RET 0x4
#define TESV_MENUMANAGER_REGISTER  0x00A5D2A0u  // __thiscall (const char *name, IMenu* (__cdecl *)(void)) RET 0x8
#define TESV_MENUTABLE_FIND        0x00A5E1D0u  // __thiscall MenuTable (void*, BSFixedString*, void*, IMenu**)
#define TESV_UIMESSAGE_ADD         0x00431B00u  // __thiscall (BSFixedString*, uint32_t type, void* data) RET 0xc
#define TESV_IMENU_CTOR            0x00A64B70u  // __thiscall (IMenu*) RET 0
#define TESV_SCALEFORM_LOADMOVIE   0x00A60C80u  // __thiscall (IMenu*, GFxMovieView**, const char *swf, uint32_t scaleMode, float alpha) RET 0x14
#define TESV_ALLOW_TEXT_INPUT      0x00A66B40u  // __thiscall InputManager (bool allow) RET 0x4

#define TESV_NATIVE_FN0_VTBL       0x010F0D1Cu  // NativeFunction0<Static, bool>
#define TESV_NATIVE_FN_CTOR        0x00C46C00u  // __thiscall (fnName, className, isStatic, numParams) RET 0x10
#define TESV_NATIVE_FN_HASCALLBACK 0x0090B480u  // [ECX+0x2c] != 0
#define TESV_FRAME_PAGE_OFFSET     0x00C3A620u  // __thiscall (frame) RET 0x4
#define TESV_FRAME_GET_ARG         0x00C3AC40u  // __thiscall (frame, idx, pageOff) RET 0xc
#define TESV_VMVALUE_ASSIGN        0x00C329E0u  // __thiscall (VMValue *src) RET 0x4
#define TESV_VMVALUE_DESTROY       0x00C328E0u  // __thiscall () RET 0
#define TESV_VMVALUE_SETIDENT      0x00C32BF0u  // __thiscall (VMIdentifier **pObj) RET 0x4
#define TESV_VMIDENT_DECREF        0x00C30720u  // __thiscall VMIdentifier () -> refcount
#define TESV_VMIDENT_DTOR          0x00C30E90u  // __thiscall VMIdentifier ()
#define TESV_OBJBIND_BINDOBJECT    0x00C2BCD0u  // __thiscall ObjectBindPolicy (VMIdentifier **obj_slot, uint64_t handle) RET 0xc
#define TESV_VMUNPACK_FORM         0x008D90E0u  // __cdecl (VMValue*, VMClassRegistry*)
#define TESV_VMUNPACK_ALIAS        0x008E8010u  // __cdecl (VMValue*, VMClassRegistry*)
#define TESV_VMUNPACK_REFALIAS     0x008EC340u  // __cdecl (VMValue*, VMClassRegistry*)
#define TESV_VMPACK_FORM           0x008C31B0u  // EAX=registry, __cdecl (VMValue *out, TESForm *form)
#define TESV_VMPACK_ALIAS          0x00917010u  // EAX=registry, __cdecl (VMValue *out, BGSBaseAlias *alias)
#define TESV_VMPACK_REFALIAS       0x008CE300u  // EAX=registry, __cdecl (VMValue *out, BGSRefAlias *alias)
#define TESV_VMGET_FORM_TYPEINFO   0x008C1B40u  // __cdecl (VMTypeInfo **out, VMClassRegistry*)
#define TESV_BSSCRA_RESIZE_VMVAL   0x008C2A70u  // __thiscall BSScrapArray<VMValue> (uint32_t count) RET 0x4

#define TESV_GFX_MOVIE_INVOKE      0x009261B0u  // __thiscall GFxMovieView (method, args, numArgs) RET 0xc
#define TESV_GFX_SET_MEMBER        0x00920D20u  // __thiscall ObjectInterface (data, name, val, isDisp) RET 0x10
#define TESV_GFX_GET_MEMBER        0x00923960u  // __thiscall ObjectInterface (data, name, outVal, isDisp) RET 0x10
#define TESV_GFX_HAS_MEMBER        0x00920DE0u  // __thiscall ObjectInterface (data, name, isDisp) RET 0xc
#define TESV_GFX_GET_ARRAY_SIZE    0x00920E80u  // __thiscall ObjectInterface (data) RET 0x4
#define TESV_GFX_SET_ELEMENT       0x00920EA0u  // __thiscall ObjectInterface (data, idx, val) RET 0xc
#define TESV_GFX_PUSH_BACK         0x00920EF0u  // __thiscall ObjectInterface (data, val) RET 0x8
#define TESV_GFX_GET_ELEMENT       0x00923AD0u  // __thiscall ObjectInterface (data, idx, outVal) RET 0xc
#define TESV_GFX_INVOKE            0x00922ED0u  // __thiscall ObjectInterface (data, res, name, args, n, isDisp) RET 0x18
#define TESV_GFX_OBJECT_RELEASE    0x00922660u  // __thiscall ObjectInterface (val, data) RET 0x8

#define TESV_SLANGUAGE_PTR         0x0123E424u  // sLanguage.data (char *)
#define TESV_BSFIXEDSTRINGW_CTOR   0x00A51800u  // __cdecl (&out, const uint16_t *wstr, 0)
#define TESV_BSFIXEDSTRINGW_REL    0x00A51360u  // __thiscall () RET 0
#define TESV_TRANSLATION_INSERT    0x00A661F0u  // __thiscall translator+0x10 (&key, &val) RET 0x8
#define TESV_BSRES_STREAM_CTOR     0x00AC6790u  // __thiscall (path, 0, 0) RET 0xc
#define TESV_BSRES_STREAM_VTBL0    0x0110E16Cu
#define TESV_BSRES_STREAM_VTBL20   0x0110E158u
#define TESV_PARSE_TRANSLATION     0x00A64F50u  // __thiscall translator (buf) RET 0x4
#define TESV_FORMLIST_GETAT        0x004FAD60u  // __thiscall BGSListForm (uint32_t idx) RET 0x4
#define TESV_FORMLIST_ADDFORM      0x004FB380u  // __thiscall BGSListForm (TESForm *form) cdecl/thiscall
#define TESV_RTDYNAMICCAST         0x00F51DAEu  // __cdecl (ptr, 0, from_rtti, to_rtti, 0)
#define TESV_GAMESETTINGCOLL_PTR   0x012E7164u  // *(GameSettingCollection**) (NiTMap at +0x10C)
#define TESV_FORM_TO_KEYWORDFORM   0x0044B2D0u  // __cdecl (TESForm*) -> BGSKeywordForm*
#define TESV_OBJREF_GETDISPLAYNAME 0x004DE820u  // __thiscall (TESObjectREFR*) -> const char*
#define TESV_QUEST_GETALIAS        0x0056B6F0u  // __thiscall (TESQuest*, uint32_t id) -> BGSBaseAlias*

// Verified MSVC RTTI TypeDescriptor addresses (TESV.exe 1.9.32.0.8)
#define TESV_RTTI_TESForm          0x0123B000u
#define TESV_RTTI_TESWeightForm    0x0123B1A4u
#define TESV_RTTI_TESValueForm     0x0123BB58u
#define TESV_RTTI_TESFullName      0x0123B0D8u
#define TESV_RTTI_BGSKeywordForm   0x0123B0F4u
#define TESV_RTTI_TESContainer     0x0123F178u
#define TESV_RTTI_TESSpellList     0x0123F0C4u
#define TESV_RTTI_TESEnchantableForm 0x0123BABCu
#define TESV_RTTI_TESBipedModelForm 0x0123DEECu
// TESBipedModelForm is the male/female MODEL block (ARMO+0x60); the slot mask and
// armor type live in BGSBipedObjectForm instead (ARMO+0xE0, ARMA+0x1C).
#define TESV_RTTI_BGSBipedObjectForm 0x0123ED40u
#define TESV_RTTI_MagicItem        0x0123B088u
#define TESV_RTTI_TESLeveledList   0x0123F13Cu
#define TESV_RTTI_TESModel         0x0123B138u
#define TESV_RTTI_TESAttackDamageForm 0x0123F194u
#define TESV_RTTI_TESObjectARMO    0x0123EFE8u
#define TESV_RTTI_TESObjectWEAP    0x0123EAFCu
#define TESV_RTTI_TESRace          0x0123FBA0u
#define TESV_RTTI_TESNPC           0x0123EA40u
#define TESV_RTTI_Actor            0x0123EA2Cu
#define TESV_RTTI_TESObjectREFR    0x0123D0BCu
#define TESV_RTTI_TESQuest         0x0123D12Cu
#define TESV_RTTI_TESObjectCELL    0x0123D880u
#define TESV_RTTI_EffectSetting    0x0123B6F0u
#define TESV_RTTI_BGSKeyword       0x0123D1B4u

// Papyrus VMValue types
enum {
    SKSE_VM_NONE       = 0,
    SKSE_VM_IDENT      = 1,
    SKSE_VM_STRING     = 2,
    SKSE_VM_INT        = 3,
    SKSE_VM_FLOAT      = 4,
    SKSE_VM_BOOL       = 5,
    SKSE_VM_VAR_ARR    = 11,
    SKSE_VM_STRING_ARR = 12,
    SKSE_VM_INT_ARR    = 13,
    SKSE_VM_FLOAT_ARR  = 14,
    SKSE_VM_BOOL_ARR   = 15,
};

// Scaleform GFxValue types
enum {
    SKSE_GFX_UNDEFINED = 0,
    SKSE_GFX_NULL      = 1,
    SKSE_GFX_BOOL      = 2,
    SKSE_GFX_NUMBER    = 3,
    SKSE_GFX_STRING    = 4,
    SKSE_GFX_STRINGW   = 5,
    SKSE_GFX_OBJECT    = 6,
    SKSE_GFX_ARRAY     = 7,
    SKSE_GFX_DISPLAY   = 8,
    SKSE_GFX_MANAGED   = 0x40,
};

// Safe guest execution helpers (preserve caller CPU registers)
uint32_t skse_call_raw(CPU *c, uint32_t fn_va, int has_ecx, uint32_t ecx_val,
                       int has_eax, uint32_t eax_val, int nargs, const uint32_t *args,
                       double *out_st0, uint32_t *out_edx);
uint32_t skse_call_cdecl(CPU *c, uint32_t fn_va, int nargs, const uint32_t *args);
uint32_t skse_call_thiscall(CPU *c, uint32_t fn_va, uint32_t this_ptr, int nargs, const uint32_t *args);
uint32_t skse_call_thiscall_eax(CPU *c, uint32_t fn_va, uint32_t this_ptr, uint32_t eax_arg, int nargs, const uint32_t *args);
uint32_t skse_call_vtable(CPU *c, uint32_t obj_ptr, uint32_t vtbl_off, int nargs, const uint32_t *args);
uint32_t skse_call_thiscall_st0(CPU *c, uint32_t fn_va, uint32_t this_ptr, int nargs,
                                const uint32_t *args, double *out_st0);
uint32_t skse_call_vtable_st0(CPU *c, uint32_t obj_ptr, uint32_t vtbl_off, int nargs,
                              const uint32_t *args, double *out_st0);
double   skse_read_st0(CPU *c);

// Guest memory & VM helpers
uint32_t skse_form_alloc(CPU *c, uint32_t size);
void     skse_form_free(CPU *c, uint32_t ptr);
uint32_t skse_guest_cstr(const char *s);
void     skse_fixed_string_init(CPU *c, uint32_t fs_ptr, const char *s);
void     skse_fixed_string_release(CPU *c, uint32_t fs_ptr);

uint32_t skse_get_registry(void);
uint32_t skse_lookup_form_by_id(CPU *c, uint32_t form_id);
uint32_t skse_unpack_form(CPU *c, uint32_t vm_val_ptr, uint32_t registry);
uint32_t skse_unpack_alias(CPU *c, uint32_t vm_val_ptr, uint32_t registry);
void     skse_pack_form(CPU *c, uint32_t registry, uint32_t out_vm_val_ptr, uint32_t form_ptr);
void     skse_pack_form_typed(CPU *c, uint32_t registry, uint32_t out_vm_val_ptr, uint32_t form_ptr, uint32_t form_type);
void     skse_pack_alias(CPU *c, uint32_t registry, uint32_t out_vm_val_ptr, uint32_t alias_ptr);
void     skse_pack_refalias(CPU *c, uint32_t registry, uint32_t out_vm_val_ptr, uint32_t alias_ptr);
uint32_t skse_get_form_type_info(CPU *c, uint32_t registry, uint32_t form_type);
uint32_t skse_get_class_type_info(CPU *c, uint32_t registry, const char *class_name);
uint32_t skse_vm_create_array(CPU *c, uint32_t elem_type, uint32_t len);
void     skse_vm_value_assign(CPU *c, uint32_t dst_vm_val, uint32_t src_vm_val);
void     skse_vm_value_destroy(CPU *c, uint32_t vm_val);
const char *skse_form_get_name(uint32_t form_ptr);
uint32_t skse_rtti_cast(CPU *c, uint32_t ptr, uint32_t from_rtti, uint32_t to_rtti);

// Shared Menu/GFx lookup
uint32_t skse_get_movie_view(CPU *c, const char *menu_name);
int      skse_is_menu_open(CPU *c, const char *menu_name);

// Subsystem entry points & reset
void skse_core_init(void);
void skse_core_reset(void);
void skse_process_deferred_tasks(CPU *c);
void rt_skse_call(CPU *c, uint32_t a);
void skse_hook_register_papyrus(CPU *c);
void skse_hook_scaleform_load_movie(CPU *c);
void skse_hook_scaleform_translator(CPU *c);
void skse_hook_papyrus_error(CPU *c);
void skse_hook_ui_message(CPU *c);
