// SKSE 1.7.3 Papyrus natives, phase 4B: actors, references, quests & game globals.
//
// Every function below is declared native by the SKSE 1.7.3 scripts shipped in
// Data/Scripts, so the Papyrus linker needs a binding with the exact signature or
// the whole script fails to load. Signatures here were generated from the shipped
// .pex files and must not be edited; only the bodies are hand-written.
//
// A body marked TODO(phase4) is a safe neutral stub: it returns 0 / false / "" /
// an empty array of the right element type. Never guess a struct offset to replace
// one - a wrong offset reads or writes arbitrary guest memory. Leave the stub.

#include "skse_papyrus_internal.h"
#include "skse_guest.h"
#include "skse_events.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define reg_pfn  skse_reg_papyrus_fn
#define p_int    skse_ctx_int
#define p_flt    skse_ctx_float
#define p_bool   skse_ctx_bool
#define p_str    skse_ctx_str
#define p_form   skse_ctx_form
#define p_self   skse_ctx_self_form
#define r_bool   skse_ctx_ret_bool
#define r_int    skse_ctx_ret_int
#define r_flt    skse_ctx_ret_float
#define r_str    skse_ctx_ret_str
#define r_form   skse_ctx_ret_form
#define r_arr    skse_ctx_ret_array

#define valid_ptr skse_valid_ptr


// =============================================================================
// Layouts and addresses pinned by disassembling TESV.exe 1.9.32.0.8 (the steamless
// image in symbols/skyrim/metadata.json, sha256 d97eb0cc...5e605). Nothing here is
// recalled from SKSE headers: every field below was read out of the binary using
//   * the MSVC RTTI complete-object-locator offsets of each class (sub-object bases),
//   * the form constructor (stores the formType byte at +0x12 and field defaults),
//   * the record loader (vtable +0x18, copies subrecords straight into the object),
//   * InitItem (vtable +0x4C, turns loaded FormIDs into RTTI-checked pointers).
// These constants are meant to migrate into skse_guest.h; they live here only so that
// the phase 4C agent, which shares that header, is not disturbed.
//
// ---- TESNPC (ActorBase), RTTI .?AVTESNPC@@ 0x0123EA40, vtable 0x010A5964 ----
//   ctor 0x00563390 (mov byte [esi+0x12], 0x2B); loader 0x00565180; InitItem 0x005689A0
//   COL sub-object bases: TESActorBaseData +0x20, TESContainer +0x58, TESSpellList +0x64,
//   TESAIForm +0x6C, TESFullName +0x84, ActorValueOwner +0x8C, BGSDestructibleObjectForm
//   +0x90, BGSSkinForm +0x98, BGSKeywordForm +0xA0, BGSAttackDataForm +0xAC,
//   BGSPerkRankArray +0xB4, TESRaceForm +0xC0, BGSOverridePackCollection +0xC8.
//   +0x40 BGSVoiceType*   TESActorBaseData+0x20: InitItem 0x0044DF50 casts it to
//                         BGSVoiceType (0x0044E08B); loader tag VTCK stores [esi+0x40].
//   +0x44 TESForm*        TESActorBaseData+0x24, the TPLT template: loader tag TPLT stores
//                         [esi+0x44]; InitItem resolves it with a plain form lookup
//                         (0x0044E0F1), so it can be a TESNPC or a leveled character.
//   +0x9C TESObjectARMO*  BGSSkinForm+4: BGSSkinForm::InitItem 0x0044CD80 casts [this+4] to
//                         TESObjectARMO (0x0044CDC7).
//   +0x10C TESClass*      InitItem RTTI cast (0x00568B05); loader tag CNAM stores it.
//   +0x110 HeadData*      {+0 BGSColorForm* hair colour, +4 BGSTextureSet* head texture}:
//                         loader tags HCLF / FTST allocate 8 zeroed bytes and store the
//                         FormID at +0 / +4; InitItem helpers 0x0054CDE0 (BGSColorForm)
//                         and 0x00493FF0 (BGSTextureSet) cast them.
//   +0x118 TESCombatStyle* vtable +0x154 returns it, +0x158 stores it (0x00560AF0/B00);
//                         InitItem RTTI cast (0x00568BAA).
//   +0x128 float height, +0x12C float weight (loader tags NAM6 / NAM7).
//   +0x138 TESObjectARMO* far skin: loader tag ANAM stores [esi+0x138]; InitItem RTTI cast
//                         to TESObjectARMO (0x00568AB8).
//   +0x13C / +0x140 BGSOutfit* default / sleeping outfit (loader tags DOFT / SOFT; InitItem
//                         checks formType 0x7C).
//   +0x14C BGSHeadPart**, +0x150 uint8 count: InitItem RTTI-casts each element to BGSHeadPart
//                         (0x00568C5D) and compacts the array.
//   +0x15C FaceMorphs*    {float option[19] @+0, uint32 presets[4] @+0x4C}, 0x5C bytes; the
//                         shared immutable default is the static 0x01B11128 (ctor 0x00560150
//                         fills options with FLT_MAX and presets with -1). The engine
//                         setters TESNPC::SetFaceMorph(index, bits) 0x00561180 and
//                         SetFacePreset(index, value) 0x005611E0 (thiscall, RET 8) swap the
//                         default for a fresh 0x5C-byte object before writing.
//   (NB: the phase 3 getters in skse_papyrus_forms.c read skin at +0x100, combat style at
//   +0x104 and outfits at +0x138/+0x13C; the disassembly says +0x9C, +0x118, +0x13C/+0x140.)
//
// ---- BGSHeadPart, RTTI .?AVBGSHeadPart@@ 0x01256A98 ----
//   ctor 0x0054CF20 (formType 0x0C); loader 0x0054D120: tag PNAM stores the part type
//   (uint32) at +0x3C.
//
// ---- TESRace, RTTI .?AVTESRace@@ 0x0123FBA0, vtable 0x010A62B4 ----
//   ctor 0x0057A670 (formType 0x0E); loader 0x005786B0; InitItem 0x0057ABD0.
//   COL sub-object bases: TESFullName +0x14, TESDescription +0x1C, TESSpellList +0x28,
//   BGSSkinForm +0x30, BGSBipedObjectForm +0x38, BGSKeywordForm +0x44, BGSAttackDataForm +0x50.
//   +0x34  TESObjectARMO*  BGSSkinForm+4 (see TESNPC +0x9C above).
//   +0x18C / +0x190 BGSVoiceType*  male / female default voice: loader tag VTCK stores the
//                         first FormID at +0x18C and the second at +0x190 (0x00578C16/1C);
//                         InitItem RTTI casts both (0x0057AC39 / 0x0057AC86).
//   +0xA0  uint32 raceFlags: loader tag DATA copies 0xA4 bytes into [esi+0x80]; the vtable
//                         +0x64 IsPlayable thunk 0x0057A8D0 is `mov eax,[ecx+0xA0]; and eax,1`.
//   (NB: phase 3 reads skin at +0xE0, voices at +0xD4/+0xD8 and the playable bit at +0x38,
//   which is the BGSBipedObjectForm vtable pointer; the disassembly says +0x34, +0x18C/+0x190
//   and +0xA0.)
// =============================================================================
#define P4B_FT_NPC            0x2Bu
#define P4B_FT_RACE           0x0Eu
#define P4B_FT_ARMOR          0x1Au
#define P4B_FT_CLASS          0x0Au
#define P4B_FT_COMBATSTYLE    0x50u
#define P4B_FT_VOICETYPE      0x62u
#define P4B_FT_HEADPART       0x0Cu
#define P4B_FT_TEXTURESET     0x07u
#define P4B_FT_COLORFORM      0x85u
#define P4B_FT_FORMLIST       0x5Bu

#define P4B_NPC_VOICETYPE     0x040u
#define P4B_NPC_TEMPLATE      0x044u
#define P4B_NPC_SKIN          0x09Cu
#define P4B_NPC_CLASS         0x10Cu
#define P4B_NPC_HEADDATA      0x110u
#define P4B_NPC_COMBATSTYLE   0x118u
#define P4B_NPC_FARSKIN       0x138u
#define P4B_NPC_HEADPARTS     0x14Cu
#define P4B_NPC_NUMHEADPARTS  0x150u
#define P4B_NPC_FACEMORPHS    0x15Cu
#define P4B_FACEMORPH_COUNT   19
#define P4B_FACEPRESET_COUNT  4
#define P4B_FACEPRESET_OFF    0x4Cu
#define P4B_NPC_SET_FACEMORPH  0x00561180u  // __thiscall (uint32 index, uint32 float_bits) RET 8
#define P4B_NPC_SET_FACEPRESET 0x005611E0u  // __thiscall (uint32 index, uint32 value) RET 8
#define P4B_HEADPART_TYPE     0x3Cu

#define P4B_RACE_SKIN         0x034u
#define P4B_RACE_VOICE_MALE   0x18Cu
#define P4B_RACE_VOICE_FEMALE 0x190u
#define P4B_RACE_FLAGS        0x0A0u


// ---- TESDataHandler form arrays (singleton pointer at 0x012E2CB8 = TESV_DATAHANDLER_PTR) ----
//   ctor 0x0043DE50 runs a 135-iteration loop (ebx = 0x86 .. 0) constructing a 12-byte
//   tArray {entries, capacity, count} at dh+8 + 12*i, one per FormType 0..134.
//
// ---- TESQuest, RTTI .?AVTESQuest@@ 0x0123D12C, vtable 0x010A5FEC ----
//   ctor 0x005735C0 (formType 0x4D). The vtable +0xC8 GetEditorID override 0x00573770 is
//   `mov eax,[ecx+0x13C]; test eax,eax; jne ..; mov eax,0x010D1068` (empty string), and +0xCC
//   SetEditorID 0x0056C780 stores the new string into [this+0x13C]: the quest ID is the
//   char* (BSFixedString payload) at +0x13C.
//
// ---- BGSPerk, RTTI .?AVBGSPerk@@ 0x0123B958, vtable 0x010A37CC ----
//   ctor 0x005502B0 (formType 0x5C); loader 0x00550650; InitItem 0x005503A0.
//   +0x3C tArray<BGSPerkEntry*> {entries +0x3C, capacity +0x40, count +0x44}: InitItem calls
//         0x00550110 on it, which walks [this]..[this+4*[this+8]] calling vtable +0x18 of
//         every element. The loader's PRKE branch (0x00550850) builds each entry with the
//         factory 0x0054FC00(type) and appends it with 0x00550530.
//   +0x48 BGSPerk* next perk: loader NNAM stores the FormID, InitItem helper 0x00404180
//         (RTTI cast to BGSPerk 0x0123B958) resolves it.
// ---- BGSPerkEntry family (factory 0x0054FC00; PRKE = {type, rank, priority}) ----
//   every entry: +0 vtable, +4 uint8 rank, +5 uint8 priority (loader 0x005508BB..C4).
//   QuestPerkEntry   vtable 0x010A368C (type 0): +8 TESQuest* (InitItem 0x0054F690 RTTI cast
//                    0x0054F6D7), +0xC uint16 stage (loader 0x0054FD5A..67).
//   AbilityPerkEntry vtable 0x010A36C0 (type 1): +8 SpellItem* (InitItem 0x0054F710 RTTI
//                    cast 0x0054F757).
//   EntryPointPerkEntry vtable 0x010A36F4 (type 2): +8/+9/+0xA entry point / function /
//                    condition tab count (loader DATA 0x0054F81F), +0xC function data*,
//                    +0x10 condition array.
//   function data (factory 0x0054C2E0, jump table 0x0054C3F0): 1 OneValue 0x010A2C84
//                    {+4 float}, 2 TwoValue 0x010A2BD0 {+4,+8 float}, 3 LeveledList
//                    0x010A2BF4 {+4 TESLevItem*, InitItem 0x0054BC40 RTTI cast}, 4
//                    ActivateChoice 0x010A2C60, 5 SpellItem 0x010A2C18 {+4 SpellItem*},
//                    6 BooleanGraphVariable 0x010A2CA8, 7 Text 0x010A2C3C {+4 BSFixedString,
//                    ctor 0x0054B670 builds it from the shared empty string}.
#define P4B_FT_QUEST            0x4Du
#define P4B_FT_PERK             0x5Cu
#define P4B_FT_SPELL            0x16u
#define P4B_FT_LEVITEM          0x35u
#define P4B_QUEST_ID            0x13Cu
#define P4B_PERK_ENTRIES        0x3Cu
#define P4B_PERK_NUMENTRIES     0x44u
#define P4B_PERK_NEXT           0x48u
#define P4B_PERKENTRY_RANK      0x04u
#define P4B_PERKENTRY_PRIORITY  0x05u
#define P4B_PERKENTRY_VT_QUEST      0x010A368Cu
#define P4B_PERKENTRY_VT_ABILITY    0x010A36C0u
#define P4B_PERKENTRY_VT_ENTRYPOINT 0x010A36F4u
#define P4B_PERKFUNC_VT_ONEVALUE    0x010A2C84u
#define P4B_PERKFUNC_VT_TWOVALUE    0x010A2BD0u
#define P4B_PERKFUNC_VT_LEVELED     0x010A2BF4u
#define P4B_PERKFUNC_VT_SPELL       0x010A2C18u
#define P4B_PERKFUNC_VT_TEXT        0x010A2C3Cu


// ---- TESObjectREFR extra data, inventory entries and equipped items (TESV.exe 1.9.32.0.8) ----
//   +0x48 BaseExtraList {+0 BSExtraData* head, +4 presence bitmap}: 0x00476800 (the helper
//         behind Actor.IsEquipped) does `add ecx,0x48` then 0x0040C090.
//   BaseExtraList::GetByType 0x0040A8A0 (__thiscall, uint8 type, RET 4): walks the node list
//         comparing vtable +4 GetType() with the type, under the engine's extra-data lock.
//   BSExtraData: +0 vtable, +4 next. GetType() constants (vtable +4 thunks): ContainerChanges
//         0x15 (vtbl 0x01079D4C), Worn 0x16 (0x010791C8), WornLeft 0x17 (0x010791D8), Health
//         0x25 (0x010791F8), Charge 0x28 (0x01079228), Poison 0x3E (0x01079308), AliasInstance
//         Array 0x88 (0x01079AB8), TextDisplayData 0x99 (0x01079528), Enchantment 0x9B
//         (0x01079318).
//   ExtraContainerChanges +8 = Data* (0x0040C090: GetByType(0x15) -> [ext+8]). Data: +0 ->
//         head node of the inventory entry list; node = {item +0, next +4} (the same
//         BSSimpleList shape as the INI list). InventoryEntryData: +0 TESForm*, +4 -> head node
//         of that entry's BaseExtraList* list, +8 count delta (0x00477B20 FindEntry,
//         0x00477C10 which scans the lists with the IsWorn tests 0x0040C400 / 0x0040C460).
//   ExtraHealth +8 float (0x0040C130, absent = -1.0), ExtraCharge +8 float (0x0040C1D0),
//         ExtraEnchantment +8 EnchantmentItem*, +0xC uint16 max charge (0x0040E240 / 0x0040E260),
//         ExtraPoison +8 AlchemyItem*, +0xC count (0x0040F700, IsEqual 0x00420F40).
//   vanilla ObjectReference.GetItemHealthPercent (impl 0x00902D50 -> 0x004EA050) returns the
//         ExtraHealth float only when it is above 1.0, otherwise 1.0.
//   TESEnchantableForm (TESObjectARMO +0x30, TESObjectWEAP +0x4C): +4 EnchantmentItem*
//         (InitItem 0x0044FF00 RTTI cast), +0x0A uint16 amount (the copy 0x0044FEB0 moves
//         [+4] and the word at [+0xA]; confirmed by the ARMO and WEAP loaders).
//   BGSBipedObjectForm (TESObjectARMO +0xE0): +4 slot mask, +8 weight class (loader 0x004A22B0
//         BOD2 -> [ebp+0xE4], BODT -> [ebp+0xE4]/[ebp+0xE8]).
//   Actor +0x88 ActorProcessManager*; process +0x68 left-hand TESForm*, +0x6C right-hand
//         (0x006572F0 / 0x00494EA0, used by the vanilla GetEquippedItemType impl 0x008DB550);
//         Actor +0x118[4] selected spells (vanilla GetEquippedSpell impl 0x008DB500) and
//         Actor +0x128 equipped voice object, Shout formType 0x77 (0x006E8A60).
#define P4B_EXTRALIST_GETBYTYPE  0x0040A8A0u
#define P4B_EXTRALIST_ADD        0x0040A790u  // __thiscall BaseExtraList::Add(BSExtraData*) RET 4
#define P4B_REF_EXTRALIST        0x48u
#define P4B_EXTRA_CONTAINER      0x15u
#define P4B_EXTRA_WORN           0x16u
#define P4B_EXTRA_WORNLEFT       0x17u
#define P4B_EXTRA_HEALTH         0x25u
#define P4B_EXTRA_CHARGE         0x28u
#define P4B_EXTRA_POISON         0x3Eu
#define P4B_EXTRA_HOTKEY         0x4Au
#define P4B_EXTRA_ALIASARRAY     0x88u
#define P4B_EXTRA_TEXTDISPLAY    0x99u
#define P4B_EXTRA_ENCHANTMENT    0x9Bu
#define P4B_EXTRA_UNIQUEID       0x9Fu
#define P4B_TES_TEXTDISPLAY_VTBL 0x01079528u
#define P4B_FORMHEAP_PTR         0x01B418B0u  // static FormHeap instance (not a pointer)
#define P4B_FORMHEAP_ALLOC       0x00A48D60u  // __thiscall (size, align=0, unk=0) RET 0xC
#define P4B_DEFAULT_OBJ_TABLE    0x01245C60u  // 346 entries x 0x10 {name_va, form_type, key4cc, unk}
#define P4B_DEFAULT_OBJ_COUNT    0x15Au
#define P4B_DEFAULT_OBJ_MGR      0x012E2500u  // static BGSDefaultObjectManager (+0x14 objs, +0x57C init)
#define P4B_CONSOLE_PICKED_HANDLE 0x01B3E6ECu // Console::g_pickedRefHandle
#define P4B_CROSSHAIR_PICK_PTR   0x01B115D8u  // CrosshairPickData* (+0x04 handle, +0x0C fallback)
#define P4B_SAVELOAD_MGR_PTR     0x01B2E3A8u  // BGSSaveLoadManager*
#define P4B_SAVEGAME_FN          0x006814D0u  // __thiscall (cstr, -1, flags) RET 0xC
#define P4B_LOADGAME_FN          0x006821C0u  // __thiscall (cstr, -1, flags, unk=1) RET 0x10
#define P4B_MAGICFAVORITES_PTR   0x01B2E39Cu  // MagicFavorites*
#define P4B_MF_GETHOTKEY         0x00872680u  // __thiscall (int8 hotkey) RET 4
#define P4B_MF_CLEARHOTKEY       0x008726A0u  // __thiscall (int8 hotkey) RET 4
#define P4B_EQUIPMGR_PTR         0x012E5FACu  // ActorEquipManager*
#define P4B_EQUIP_ITEM           0x006EF3E0u  // __thiscall 9 args RET 0x24
#define P4B_UNEQUIP_ITEM         0x006EE560u  // __thiscall 10 args RET 0x28
#define P4B_ACTOR_RESET_AI       0x006BE790u  // __thiscall (0, 1) RET 8
#define P4B_PROC_GET_FURN        0x006F4C60u  // __thiscall (uint32 *outHandle) RET 4
#define P4B_ACTOR_VT_FACEGEN     0x18Cu       // Actor::GetFaceGenAnimationData()
#define P4B_REF_ISOFFLIMITS      0x004DA760u  // __thiscall () -> bool
#define P4B_REF_VT_RESETINV      0x228u       // TESObjectREFR::ResetInventory(bool)
#define P4B_REF_VT_DISABLE       0x224u       // TESObjectREFR::Disable()
#define P4B_REF_GETWORLDSPACE    0x004D5EB0u  // __thiscall () -> TESWorldSpace*
#define P4B_DH_CREATE_REF_AT_LOC 0x0043F870u  // __thiscall 11 args RET 0x2C
#define P4B_FT_ENCHANTMENT       0x15u
#define P4B_FT_SCROLL            0x17u
#define P4B_FT_INGR              0x1Eu
#define P4B_FT_MISC              0x20u
#define P4B_FT_WEAPON            0x29u
#define P4B_FT_AMMO              0x2Au
#define P4B_FT_BOOK              0x1Bu
#define P4B_FT_KEYM              0x2Du
#define P4B_FT_POTION            0x2Eu
#define P4B_ARMOR_SLOTMASK       0xE4u
#define P4B_ACTOR_PROCESS        0x88u
#define P4B_PROC_LEFT            0x68u
#define P4B_PROC_RIGHT           0x6Cu
#define P4B_ACTOR_VOICE          0x128u
#define P4B_FT_CHARACTER         0x3Eu


// ---- Actor state, factions, player level, misc stats, dialogue target (TESV.exe 1.9.32.0.8) ----
//   Actor +0x7C flags: Actor::EnableAI 0x006AA690 (vanilla EnableAI impl 0x008DAEE0) sets bit 0x2
//         for true and clears it for false, so the bit is "AI enabled".
//   Actor vtable +0x294 is Actor::DrawSheatheWeapon(bool draw): the vanilla DrawWeapon impl
//         0x008DAE40 is `mov eax,[ecx]; push 1; call [eax+0x294]`; 0x006B2050 has a draw branch
//         and a sheathe branch (arg == 0).
//   Factions: vanilla GetFactionRank impl 0x008DB5D0 -> Actor::GetFactionRank 0x006A90C0 asks
//         the actor's BaseExtraList (+0x48) for ExtraFactionChanges (type 0x5B, 0x0040E180) and
//         falls back to TESActorBaseData::GetFactionRank 0x0044D6C0. Both walk a tArray of
//         8-byte {TESFaction*, int8 rank}: ExtraFactionChanges entries at +0xC, count at +0x14
//         (0x00423D20); TESActorBaseData (TESNPC +0x20) entries at +0x2C, count at +0x34, i.e.
//         TESNPC +0x4C / +0x54.
//   Player level: vanilla GetLevel impl 0x008DAF60 -> Actor::GetLevel 0x006A7320 (`[actor+0x24]
//         +0x20` = TESActorBaseData) -> 0x0044D4D0, which returns the uint16 at TESActorBaseData
//         +0xC (TESNPC +0x2C) unless the PC-level-mult flag (bit 7 of +4) is set.
//   Misc stats: vanilla IncrementStat impl 0x008F09F0 -> 0x00487E80 and QueryStat impl
//         0x008F0AD0 -> 0x00487F40 scan a static table: enabled byte 0x012E6C30, entry array
//         pointer 0x012E6C34, count 0x012E6C3C, 0x14-byte entries {BSFixedString data ptr +0
//         (compared by pointer, i.e. interned), int32 value +8}.
//   Dialogue target: vanilla Actor.IsInDialogueWithPlayer impl 0x00908B20 compares the speaker
//         handle at [MenuTopicManager +0x38] (singleton pointer 0x013105D8, set right after the
//         ctor call at 0x0069D498) with the actor's handle.
//   Ref handle -> TESObjectREFR*: 0x004951F0, cdecl (uint32 *handle, NiPointer *out), returns
//         bool. The result carries a counted reference (refcount dword at ref+0x18, low 10 bits);
//         the engine's own cleanup (0x0049526D) is InterlockedDecrement(ref+0x18) and, when
//         (new & 0x3FF) == 0, a call through vtable +4 of ref+0x14.
//   PlayerCharacter vtable +0x448 / +0x44C are the last-ridden-horse setter / getter on the handle
//         at player +0x5AC (0x0074E710 / 0x0074E720); the vanilla GetPlayersLastRiddenHorse impl
//         0x008F4740 feeds that handle to 0x004951F0.
#define P4B_ACTOR_FLAGS2        0x7Cu
#define P4B_ACTOR_FLAG_AI       0x2u
#define P4B_ACTOR_VT_DRAWSHEATHE 0x294u
#define P4B_ACTOR_BASE          0x24u
#define P4B_EXTRA_FACTIONCHANGES 0x5Bu
#define P4B_EXFAC_ENTRIES       0x0Cu
#define P4B_EXFAC_COUNT         0x14u
#define P4B_NPC_FACTIONS        0x4Cu
#define P4B_NPC_NUMFACTIONS     0x54u
#define P4B_FT_FACTION          0x0Bu
#define P4B_NPC_LEVEL           0x2Cu
#define P4B_MISCSTAT_ENABLED    0x012E6C30u
#define P4B_MISCSTAT_ENTRIES    0x012E6C34u
#define P4B_MISCSTAT_COUNT      0x012E6C3Cu
#define P4B_MISCSTAT_STRIDE     0x14u
#define P4B_MENUTOPICMGR_PTR    0x013105D8u
#define P4B_MENUTOPIC_SPEAKER   0x38u
#define P4B_LOOKUP_REFR_BY_HANDLE 0x004951F0u
#define P4B_REF_REFCOUNT        0x18u
#define P4B_REF_HANDLEOBJ       0x14u


// ---- Alias (BGSBaseAlias), TESV.exe 1.9.32.0.8 ----
//   RTTI .?AVBGSBaseAlias@@ 0x01256BEC, vtable 0x010A32B4 (BGSRefAlias: 0x01256F78 / 0x010A3A74).
//   ctor 0x0054DFC0: +4 BSFixedString name (built with 0x00A511C0), +8 owning quest (ctor arg),
//   +0xC alias ID (ctor arg); TESQuest::GetAlias 0x0056B6F0 scans [quest+0x30] (count [quest+0x38])
//   comparing [alias+0xC] with the requested ID.
//   VM handle type ids: 0x88 = BGSBaseAlias (Alias), 0x89 = BGSRefAlias (ReferenceAlias).
//   Alias VMValue -> BGSBaseAlias*: 0x008E8010, cdecl (VMValue *v, VMClassRegistry *reg), returns
//   the pointer in EAX or 0. It has the shape of TESV_VMUNPACK_FORM: handle from the VMValue
//   (0x00C322E0 / 0x00C307C0), policy = *(0x01BA7008), IsValid = policy vtable +8 (lo, hi), then
//   Resolve = policy vtable +0x20 (typeId 0x88, lo, hi). ReferenceAlias: 0x008EC340 (type 0x89).
//   (Packing, reported to the lead and deliberately not used here: BGSBaseAlias* -> VMValue is
//   0x00917010, EAX = registry, cdecl (VMValue *out, BGSBaseAlias *alias), the sibling of
//   TESV_VMPACK_FORM 0x008C31B0; it asks the registry for the type info of id 0x88 with
//   0x00915F20 and creates the handle through registry vtable +0xB0 -> policy vtable +0x10
//   (typeId 0x88, ptr) -> u64 handle in EDX:EAX. Used by the vanilla Quest.GetAlias impl 0x009152C0.)
#define P4B_ALIAS_UNPACK        0x008E8010u
#define P4B_ALIAS_NAME          0x04u
#define P4B_ALIAS_ID            0x0Cu

// ---- BaseExtraList setters the engine itself uses (all __thiscall, ecx = BaseExtraList*) ----
//   0x0040C780 SetExtraCharge(float charge) RET 4: GetByType(0x28); updates [ext+8] or builds a
//         0xC-byte ExtraCharge (vtbl 0x01079228) and adds it with BaseExtraList::Add 0x0040A790.
//   0x0040FC10 SetExtraHealth(float health) RET 4: GetByType(0x25); the "absent" value is
//         [0x01077A14] = -1.0f: -1.0 removes an existing ExtraHealth (0x0040BB00), another value
//         updates it or creates a 0xC-byte ExtraHealth (vtbl 0x010791F8).
//   0x00413220 SetExtraEnchantment(EnchantmentItem*, uint16 maxCharge, uint8 flag) RET 0xC: null
//         enchantment removes the extra (0x0040BC10); otherwise updates [ext+8], word [ext+0xC],
//         byte [ext+0xE] or builds a 0x10-byte ExtraEnchantment (vtbl 0x01079318). The extra-copy
//         code at 0x0041DC48 passes the existing [ext+0xE] through as the flag.
#define P4B_EXTRALIST_SETCHARGE      0x0040C780u
#define P4B_EXTRALIST_SETHEALTH      0x0040FC10u
#define P4B_EXTRALIST_SETENCHANTMENT 0x00413220u

// ---- ActiveMagicEffect (ActiveEffect), TESV.exe 1.9.32.0.8 ----
//   RTTI .?AVActiveEffect@@ 0x01270928, primary vtable 0x010C8B9C, ctor 0x00655A10 (+0x30 item,
//   +0x34 Effect*, +0x38 target, +0x54 flags).
//   VMValue -> ActiveEffect*: 0x008D8F10, cdecl (VMValue *v, VMClassRegistry *reg), returns the
//   pointer in EAX or 0; the same shape as TESV_VMUNPACK_FORM with handle type id 0x8B (it is the
//   unpack the vanilla GetCasterActor / GetTargetActor / Dispel wrappers use, Run 0x008DA360).
//   +0x48 float elapsed: the update path 0x00656F60 does `fadd [esi+0x48]` (elapsed += dt).
//   +0x4C float duration: the expiry test 0x00655670 compares it with +0x48 (skipping effects whose
//         EffectSetting has the no-duration flag, bit 9 of [effect->setting+0x38]).
//   +0x50 float magnitude: 0x00654D80 returns [this+0x50] when bit 9 of [this+0x54] is set and
//         otherwise derives it from the effect; the sign handling at 0x00655016 works on it.
#define P4B_AME_UNPACK    0x008D8F10u
#define P4B_AME_ELAPSED   0x48u
#define P4B_AME_DURATION  0x4Cu
#define P4B_AME_MAGNITUDE 0x50u

// ---- Player last ridden horse (TESV.exe 1.9.32.0.8) ----
//   PlayerCharacter vtable (0x010D201C) +0x448 / +0x44C are the setter / getter of the handle at
//   player +0x5AC: 0x0074E710 `mov eax,[esp+4]; mov [ecx+0x5AC],eax; ret 4` and 0x0074E720
//   (the vanilla GetPlayersLastRiddenHorse impl 0x008F4740 calls +0x44C and resolves the handle
//   with 0x004951F0).
//   TESObjectREFR -> ref handle: 0x006BD6C0, __thiscall (ecx = ref, uint32 *out) RET 4, returns
//   `out`; writes the null handle ([0x01310630]) when the ref's refcount bits (ref+0x18 & 0x3FF)
//   are zero, otherwise builds the handle with 0x0065CC00. Used by the vanilla
//   IsInDialogueWithPlayer impl 0x00908B20 and by the console PickRefByID command 0x005357D0
//   (which then posts the handle to the Console menu through 0x00848680).
#define P4B_REF_TO_HANDLE      0x006BD6C0u
#define P4B_NULL_REF_HANDLE    0x01310630u  // the engine's null handle value
#define P4B_PLAYER_VT_SETHORSE 0x448u

// ---- Shared helpers (every one of them is used by an implemented function below) ----

// True when `form` is a readable form whose formType byte (+0x12, the same byte
// skse_papyrus_forms.c checks everywhere) equals `form_type`.
static int form_is_type(uint32_t form, uint8_t form_type) {
    return valid_ptr(form) && MEM[form + 0x12u] == form_type;
}

// Base-form container entries of the ObjectReference `self`. Same walk as
// objref_container() in skse_papyrus_forms.c (ref+0x24 base form -> TESContainer
// -> entries at +0x04, count at +0x08, each entry {count, form}); it is static
// there, so it is repeated here rather than exported.
static uint32_t objref_base_container(PapyrusCtx *ctx, uint32_t *out_cnt, uint32_t *out_arr) {
    if (out_cnt) *out_cnt = 0;
    if (out_arr) *out_arr = 0;
    uint32_t ref = p_self(ctx);
    uint32_t base = valid_ptr(ref) ? G32(ref + 0x24u) : 0u;
    uint32_t cntr = valid_ptr(base) ? skse_rtti_cast(ctx->c, base, TESV_RTTI_TESForm, TESV_RTTI_TESContainer) : 0u;
    if (!cntr) return 0;
    uint32_t entries = G32(cntr + 0x04u);
    uint32_t num = G32(cntr + 0x08u);
    if (!valid_ptr(entries) || num > 4096u) return 0;
    if (out_arr) *out_arr = entries;
    if (out_cnt) *out_cnt = num;
    return cntr;
}

// True for a VMValue that holds a non-null script object reference (type word is
// an even VMTypeInfo pointer, same classification as normalize_vm_type() in
// skse_papyrus.c; payload is the VMIdentifier).
static int vm_value_is_object(uint32_t v) {
    if (!valid_ptr(v)) return 0;
    uint32_t t = G32(v);
    return t >= 0x10u && (t & 1u) == 0 && valid_ptr(G32(v + 4u));
}

// Builds and returns an Alias[] of `size` elements (clamped to 4096 like the other
// Create*/Resize* array natives). Elements [0, keep) are VMValue copy-assigned from
// `src_arr` - the exact operation resize_typed_array() uses for ResizeFormArray -
// and the rest receive `fill_v` when it is a real object reference, else stay None.
// Nothing is packed from a raw pointer: Alias objects are only ever copied as the
// VMValues the VM itself handed us, so no handle-policy call is involved.
static void alias_array_return(PapyrusCtx *ctx, uint32_t elem_ti, uint32_t src_arr, uint32_t keep,
                               int32_t size, uint32_t fill_v) {
    if (!elem_ti) {  // VM does not know class Alias: nothing sensible to build
        skse_ctx_ret_form_arr(ctx, 0u, NULL, 0);
        return;
    }
    if (size < 0) size = 0;
    if (size > 4096) size = 4096;
    if (!valid_ptr(src_arr)) { src_arr = 0u; keep = 0u; }
    if (keep > (uint32_t)size) keep = (uint32_t)size;
    uint32_t arr = skse_vm_create_array(ctx->c, elem_ti, (uint32_t)size);
    if (!arr) return;
    for (uint32_t i = 0; i < keep; i++) {
        skse_vm_value_assign(ctx->c, arr + 0x14u + i * 8u, src_arr + 0x14u + i * 8u);
    }
    if (vm_value_is_object(fill_v)) {
        for (uint32_t i = keep; i < (uint32_t)size; i++) {
            skse_vm_value_assign(ctx->c, arr + 0x14u + i * 8u, fill_v);
        }
    }
    r_arr(ctx, elem_ti | 1u, arr);
}

// UICallback.Push*A: every element becomes one argument on the handle, which is how
// UI.Invoke*A in skse_papyrus.c treats its array. The handle pool caps a callback at
// SKSE_MAX_EVENT_ARGS and rejects further pushes.
static void uicallback_push_array(PapyrusCtx *ctx, SKSEEventArgKind kind) {
    int32_t handle = p_int(ctx, 0, 0);
    uint32_t len = 0;
    uint32_t arr = skse_ctx_arr(ctx, 1, &len);
    if (!valid_ptr(arr)) return;
    if (len > SKSE_MAX_EVENT_ARGS) len = SKSE_MAX_EVENT_ARGS;
    for (uint32_t i = 0; i < len; i++) {
        SKSEEventArg a;
        memset(&a, 0, sizeof(a));
        a.kind = kind;
        switch (kind) {
        case SKSE_ARG_BOOL:   a.i32 = skse_arr_int(arr, i, 0) != 0; break;
        case SKSE_ARG_INT:    a.i32 = skse_arr_int(arr, i, 0); break;
        case SKSE_ARG_FLOAT:  a.f32 = skse_arr_float(arr, i, 0.0f); break;
        case SKSE_ARG_STRING: {
            uint32_t e = skse_arr_elem(arr, i);
            uint32_t p = (e && G32(e) == SKSE_VM_STRING) ? G32(e + 4u) : 0u;
            snprintf(a.str, sizeof(a.str), "%s", valid_ptr(p) ? GSTR(p) : "");
            break;
        }
        default: return;
        }
        if (!skse_ui_callback_push(handle, &a)) break;
    }
}


// ---- TESNPC / TESRace accessors built on the verified layouts above ----

static uint32_t npc_self(PapyrusCtx *ctx) {
    uint32_t npc = p_self(ctx);
    return form_is_type(npc, P4B_FT_NPC) ? npc : 0u;
}

// A form-pointer field of `npc`, returned only when the target really is a form of `type`.
static uint32_t npc_form_field(uint32_t npc, uint32_t off, uint8_t type) {
    uint32_t f = npc ? G32(npc + off) : 0u;
    return form_is_type(f, type) ? f : 0u;
}

// Argument 0 stored into a form-pointer field of the receiver when it is None or a form of `type`.
static void npc_set_form_field(PapyrusCtx *ctx, uint32_t off, uint8_t type) {
    uint32_t npc = npc_self(ctx);
    uint32_t f = p_form(ctx, 0);
    if (npc && (f == 0u || form_is_type(f, type))) P32(npc + off, f);
}

// TESNPC HeadData {hair colour, head texture set}. With `create` set it allocates the
// 8 zeroed bytes exactly like the HCLF / FTST loader branches do.
static uint32_t npc_head_data(PapyrusCtx *ctx, uint32_t npc, int create) {
    uint32_t hd = npc ? G32(npc + P4B_NPC_HEADDATA) : 0u;
    if (valid_ptr(hd)) return hd;
    if (!npc || !create) return 0u;
    hd = skse_form_alloc(ctx->c, 8u);
    if (!valid_ptr(hd)) return 0u;
    P32(hd, 0u);
    P32(hd + 4u, 0u);
    P32(npc + P4B_NPC_HEADDATA, hd);
    return hd;
}

static uint32_t npc_head_part_array(uint32_t npc, uint32_t *out_count) {
    uint32_t arr = npc ? G32(npc + P4B_NPC_HEADPARTS) : 0u;
    uint32_t cnt = npc ? MEM[npc + P4B_NPC_NUMHEADPARTS] : 0u;
    if (!valid_ptr(arr)) cnt = 0;
    if (out_count) *out_count = cnt;
    return cnt ? arr : 0u;
}

static uint32_t npc_face_morphs(uint32_t npc) {
    uint32_t fm = npc ? G32(npc + P4B_NPC_FACEMORPHS) : 0u;
    return valid_ptr(fm) ? fm : 0u;
}

static uint32_t race_self(PapyrusCtx *ctx) {
    uint32_t race = p_self(ctx);
    return form_is_type(race, P4B_FT_RACE) ? race : 0u;
}


// ---- TESDataHandler form array of one FormType (same walk as dh_array_base() in
// skse_papyrus_forms.c; layout pinned in the block above) ----
static uint32_t dh_forms(uint32_t form_type, uint32_t *out_count) {
    if (out_count) *out_count = 0;
    uint32_t dh = G32(TESV_DATAHANDLER_PTR);
    if (!valid_ptr(dh) || form_type > 134u) return 0;
    uint32_t arr = dh + 0x08u + form_type * 12u;
    uint32_t entries = G32(arr + 0x00u);
    uint32_t count = G32(arr + 0x08u);
    if (!valid_ptr(entries) || count == 0 || count > 65536u) return 0;
    if (out_count) *out_count = count;
    return entries;
}

// ---- BGSPerk entry access ----
static uint32_t perk_self(PapyrusCtx *ctx) {
    uint32_t perk = p_self(ctx);
    return form_is_type(perk, P4B_FT_PERK) ? perk : 0u;
}

static uint32_t perk_nth_entry(uint32_t perk, int32_t n) {
    if (!perk) return 0u;
    uint32_t entries = G32(perk + P4B_PERK_ENTRIES);
    uint32_t count = G32(perk + P4B_PERK_NUMENTRIES);
    if (!valid_ptr(entries) || count > 4096u || n < 0 || (uint32_t)n >= count) return 0u;
    uint32_t e = G32(entries + (uint32_t)n * 4u);
    return valid_ptr(e) ? e : 0u;
}

// Function data of an entry-point perk entry, only when it is of the wanted class.
static uint32_t perk_func_data(uint32_t entry, uint32_t func_vtbl) {
    if (!entry || G32(entry) != P4B_PERKENTRY_VT_ENTRYPOINT) return 0u;
    uint32_t fd = G32(entry + 0x0Cu);
    return (valid_ptr(fd) && G32(fd) == func_vtbl) ? fd : 0u;
}

// The spell slot of an Ability entry (+8) or of a SpellItem function data (+4); returns
// the address of the slot, or 0.
static uint32_t perk_spell_slot(uint32_t entry) {
    if (!entry) return 0u;
    if (G32(entry) == P4B_PERKENTRY_VT_ABILITY) return entry + 0x08u;
    uint32_t fd = perk_func_data(entry, P4B_PERKFUNC_VT_SPELL);
    return fd ? fd + 0x04u : 0u;
}

// Address of the float slot `i` of a OneValue (i == 0) or TwoValue (i == 0, 1) function data.
static uint32_t perk_value_slot(uint32_t entry, int32_t i) {
    uint32_t fd = perk_func_data(entry, P4B_PERKFUNC_VT_ONEVALUE);
    if (fd) return i == 0 ? fd + 0x04u : 0u;
    fd = perk_func_data(entry, P4B_PERKFUNC_VT_TWOVALUE);
    return (fd && (i == 0 || i == 1)) ? fd + 0x04u + (uint32_t)i * 4u : 0u;
}


// ---- extra data / equipment helpers built on the layouts above ----

// Any TESObjectREFR subclass (kReference .. kHazard).
static uint32_t ref_of(uint32_t ref) {
    return (valid_ptr(ref) && MEM[ref + 0x12u] >= 0x3Du && MEM[ref + 0x12u] <= 0x46u) ? ref : 0u;
}

static uint32_t actor_of(uint32_t actor) {
    return form_is_type(actor, P4B_FT_CHARACTER) ? actor : 0u;
}

// BSExtraData of `type` in a BaseExtraList, through the engine's own GetByType.
static uint32_t extra_get_c(CPU *c, uint32_t list, uint32_t type) {
    if (!valid_ptr(list)) return 0u;
    uint32_t e = skse_call_thiscall(c, P4B_EXTRALIST_GETBYTYPE, list, 1, &type);
    return valid_ptr(e) ? e : 0u;
}
static uint32_t extra_get(PapyrusCtx *ctx, uint32_t list, uint32_t type) {
    return extra_get_c(ctx->c, list, type);
}

// Enchantment of an item: ExtraEnchantment when the instance has one, else the base form's.
static uint32_t item_enchantment(PapyrusCtx *ctx, uint32_t list, uint32_t base) {
    uint32_t ex = extra_get(ctx, list, P4B_EXTRA_ENCHANTMENT);
    uint32_t ench = 0u;
    if (ex) {
        ench = G32(ex + 0x08u);
    } else {
        uint32_t ef = valid_ptr(base) ? skse_rtti_cast(ctx->c, base, TESV_RTTI_TESForm, TESV_RTTI_TESEnchantableForm) : 0u;
        ench = ef ? G32(ef + 0x04u) : 0u;
    }
    return form_is_type(ench, P4B_FT_ENCHANTMENT) ? ench : 0u;
}

static uint32_t item_poison(PapyrusCtx *ctx, uint32_t list) {
    uint32_t ex = extra_get(ctx, list, P4B_EXTRA_POISON);
    uint32_t p = ex ? G32(ex + 0x08u) : 0u;
    return form_is_type(p, P4B_FT_POTION) ? p : 0u;
}

static float item_max_charge(PapyrusCtx *ctx, uint32_t list, uint32_t base) {
    uint32_t ex = extra_get(ctx, list, P4B_EXTRA_ENCHANTMENT);
    if (ex) return (float)(G32(ex + 0x0Cu) & 0xFFFFu);
    uint32_t ef = valid_ptr(base) ? skse_rtti_cast(ctx->c, base, TESV_RTTI_TESForm, TESV_RTTI_TESEnchantableForm) : 0u;
    return (ef && form_is_type(G32(ef + 0x04u), P4B_FT_ENCHANTMENT)) ? (float)((G32(ef + 0x08u) >> 16) & 0xFFFFu) : 0.0f;
}

// Current charge: ExtraCharge, or a full charge when the item has an enchantment but no
// ExtraCharge yet.
static float item_charge(PapyrusCtx *ctx, uint32_t list, uint32_t base) {
    uint32_t ex = extra_get(ctx, list, P4B_EXTRA_CHARGE);
    if (ex) {
        float f = 0.0f;
        uint32_t bits = G32(ex + 0x08u);
        memcpy(&f, &bits, 4);
        return f;
    }
    return item_enchantment(ctx, list, base) ? item_max_charge(ctx, list, base) : 0.0f;
}

// ExtraHealth float when present and non-negative (absent = -1.0 in ExtraData -> 1.0).
static float item_health_percent(PapyrusCtx *ctx, uint32_t list) {
    uint32_t ex = extra_get(ctx, list, P4B_EXTRA_HEALTH);
    if (ex) {
        uint32_t bits = G32(ex + 0x08u);
        float h = 0.0f;
        memcpy(&h, &bits, 4);
        if (h >= 0.0f) return h;
    }
    return 1.0f;
}

// The BaseExtraList of the worn instance WornObject.* addresses: an armor whose slot mask
// intersects `mask` (ExtraWorn), or, when mask == 0, the item in the left (hand 0, ExtraWornLeft)
// or right (hand 1, ExtraWorn) hand. Walks the actor's ExtraContainerChanges inventory.
static uint32_t worn_extra_list_c(CPU *c, uint32_t actor, int32_t hand, uint32_t mask, uint32_t *out_base) {
    if (out_base) *out_base = 0u;
    actor = actor_of(actor);
    if (!actor) return 0u;
    uint32_t want = 0u;
    if (mask == 0u) {
        uint32_t proc = G32(actor + P4B_ACTOR_PROCESS);
        if (!valid_ptr(proc) || (hand != 0 && hand != 1)) return 0u;
        want = G32(proc + (hand == 0 ? P4B_PROC_LEFT : P4B_PROC_RIGHT));
        if (!valid_ptr(want)) return 0u;
    }
    uint32_t cc = extra_get_c(c, actor + P4B_REF_EXTRALIST, P4B_EXTRA_CONTAINER);
    uint32_t data = cc ? G32(cc + 0x08u) : 0u;
    if (!valid_ptr(data)) return 0u;
    uint32_t node = G32(data);
    for (int guard = 0; valid_ptr(node) && guard < 4096; guard++, node = G32(node + 4u)) {
        uint32_t entry = G32(node);
        uint32_t form = valid_ptr(entry) ? G32(entry) : 0u;
        if (!valid_ptr(form)) continue;
        int is_armor = MEM[form + 0x12u] == P4B_FT_ARMOR;
        if (mask ? !(is_armor && (G32(form + P4B_ARMOR_SLOTMASK) & mask)) : form != want) continue;
        uint32_t ln = G32(entry + 4u);
        for (int g2 = 0; valid_ptr(ln) && g2 < 256; g2++, ln = G32(ln + 4u)) {
            uint32_t bl = G32(ln);
            if (!valid_ptr(bl)) continue;
            int worn = (mask == 0u && hand == 0)
                           ? (extra_get_c(c, bl, P4B_EXTRA_WORNLEFT) != 0u || (is_armor && extra_get_c(c, bl, P4B_EXTRA_WORN) != 0u))
                           : extra_get_c(c, bl, P4B_EXTRA_WORN) != 0u;
            if (worn) {
                if (out_base) *out_base = form;
                return bl;
            }
        }
    }
    return 0u;
}
static uint32_t worn_extra_list(PapyrusCtx *ctx, uint32_t actor, int32_t hand, uint32_t mask, uint32_t *out_base) {
    return worn_extra_list_c(ctx->c, actor, hand, mask, out_base);
}

uint32_t skse_actor_get_worn_form(CPU *c, uint32_t actor, uint32_t mask) {
    uint32_t base = 0u;
    uint32_t list = worn_extra_list_c(c, actor, -1, mask, &base);
    return list ? base : 0u;
}

// Deterministic SKSE item id combining base formID, ExtraUniqueID and custom ExtraTextDisplayData.
static int32_t calc_item_id(PapyrusCtx *ctx, uint32_t list, uint32_t base) {
    if (!valid_ptr(base)) return 0;
    uint32_t h = 2166136261u ^ G32(base + 0x0Cu);
    h *= 16777619u;
    uint32_t uid = list ? extra_get(ctx, list, P4B_EXTRA_UNIQUEID) : 0u;
    if (uid) {
        h ^= G32(uid + 0x08u);
        h *= 16777619u;
        h ^= (uint32_t)(MEM[uid + 0x0Cu] | ((uint32_t)MEM[uid + 0x0Du] << 8));
        h *= 16777619u;
    }
    uint32_t td = list ? extra_get(ctx, list, P4B_EXTRA_TEXTDISPLAY) : 0u;
    uint32_t ts = td ? G32(td + 0x08u) : 0u;
    if (valid_ptr(ts)) {
        const char *s = GSTR(ts);
        for (size_t i = 0; s[i]; i++) {
            h ^= (uint8_t)s[i];
            h *= 16777619u;
        }
    }
    return (int32_t)(h ? h : 1u);
}

static uint32_t find_item_extra_by_id(PapyrusCtx *ctx, uint32_t actor, uint32_t item, int32_t item_id) {
    actor = actor_of(actor);
    if (!actor || !valid_ptr(item)) return 0u;
    uint32_t cc = extra_get(ctx, actor + P4B_REF_EXTRALIST, P4B_EXTRA_CONTAINER);
    uint32_t data = cc ? G32(cc + 0x08u) : 0u;
    if (!valid_ptr(data)) return 0u;
    uint32_t node = G32(data);
    for (int guard = 0; valid_ptr(node) && guard < 4096; guard++, node = G32(node + 4u)) {
        uint32_t entry = G32(node);
        if (!valid_ptr(entry) || G32(entry) != item) continue;
        uint32_t ln = G32(entry + 4u);
        for (int g2 = 0; valid_ptr(ln) && g2 < 256; g2++, ln = G32(ln + 4u)) {
            uint32_t bl = G32(ln);
            if (!valid_ptr(bl)) continue;
            if (item_id == 0 || calc_item_id(ctx, bl, item) == item_id) return bl;
        }
    }
    return 0u;
}

static uint32_t equip_slot_from_int(int32_t slot) {
    // 1 = right hand (RHEQ idx 20), 2 = left hand (LHEQ idx 19), else default (0).
    uint32_t idx = 0u;
    if (slot == 1) idx = 20u;
    else if (slot == 2) idx = 19u;
    else return 0u;
    uint32_t f = G32(P4B_DEFAULT_OBJ_MGR + 0x14u + idx * 4u);
    return (valid_ptr(f) && MEM[f + 0x12u] == 0x78u) ? f : 0u;
}

static uint32_t ref_collect_aliases(PapyrusCtx *ctx, uint32_t extralist, uint32_t *out, uint32_t max_n) {
    uint32_t ex = extra_get(ctx, extralist, P4B_EXTRA_ALIASARRAY);
    uint32_t entries = ex ? G32(ex + 0x08u) : 0u;
    uint32_t count = ex ? G32(ex + 0x10u) : 0u;
    if (!valid_ptr(entries) || count == 0u || count > 1024u) return 0u;
    uint32_t n = 0u;
    for (uint32_t i = 0; i < count && n < max_n; i++) {
        uint32_t inst = G32(entries + i * 4u);
        if (!valid_ptr(inst)) continue;
        // BGSRefAliasInstanceData (0x004286A0): +0x00 TESQuest*, +0x04 BGSRefAlias*, +0x08 unk
        uint32_t al = G32(inst + 0x04u);
        if (!valid_ptr(al)) continue;
        uint32_t vt = G32(al);
        if (vt <= 0x0106B000u || vt >= 0x0123B000u) continue;
        int dup = 0;
        for (uint32_t k = 0; k < n && !dup; k++) dup = (out[k] == al);
        if (!dup) out[n++] = al;
    }
    return n;
}

static const char *list_get_display_name(PapyrusCtx *ctx, uint32_t list, uint32_t base) {
    uint32_t ex = valid_ptr(list) ? extra_get(ctx, list, P4B_EXTRA_TEXTDISPLAY) : 0u;
    uint32_t s = ex ? G32(ex + 0x08u) : 0u;
    if (valid_ptr(s) && GSTR(s)[0] != '\0') return GSTR(s);
    if (valid_ptr(base)) {
        uint32_t fn = skse_rtti_cast(ctx->c, base, TESV_RTTI_TESForm, TESV_RTTI_TESFullName);
        uint32_t bs = fn ? G32(fn + 4u) : 0u;
        if (valid_ptr(bs)) return GSTR(bs);
    }
    return "";
}

static int list_set_display_name(PapyrusCtx *ctx, uint32_t list, const char *name, int force) {
    if (!valid_ptr(list) || !name) return 0;
    uint32_t ex = extra_get(ctx, list, P4B_EXTRA_TEXTDISPLAY);
    if (ex && !force && (G32(ex + 0x14u) == 0xFFFFFFFEu || G32(ex + 0x0Cu) != 0u)) return 0;
    if (!ex) {
        uint32_t alloc_args[3] = { 0x20u, 0u, 0u };
        ex = skse_call_thiscall(ctx->c, P4B_FORMHEAP_ALLOC, P4B_FORMHEAP_PTR, 3, alloc_args);
        if (!valid_ptr(ex)) return 0;
        memset(MEM + ex, 0, 0x20u);
        P32(ex + 0x00u, P4B_TES_TEXTDISPLAY_VTBL);
        P32(ex + 0x14u, 0xFFFFFFFFu);
        P32(ex + 0x18u, 0x3F800000u);
        skse_call_thiscall(ctx->c, P4B_EXTRALIST_ADD, list, 1, &ex);
    }
    if (G32(ex + 0x08u)) skse_fixed_string_release(ctx->c, ex + 0x08u);
    skse_fixed_string_init(ctx->c, ex + 0x08u, name);
    size_t slen = strlen(name);
    if (slen > 0xFFFFu) slen = 0xFFFFu;
    MEM[ex + 0x1Cu] = (uint8_t)(slen & 0xFFu);
    MEM[ex + 0x1Du] = (uint8_t)((slen >> 8) & 0xFFu);
    P32(ex + 0x14u, name[0] ? 0xFFFFFFFEu : 0xFFFFFFFFu);
    return 1;
}

// Resolves a reference handle through the engine's own lookup and drops the counted reference
// the lookup took, exactly as 0x0049526D does. Returns the TESObjectREFR* (the world still owns
// it) or 0.
static uint32_t ref_from_handle_cpu(CPU *c, uint32_t handle) {
    if (!c || !MEM || !handle || handle == G32(P4B_NULL_REF_HANDLE)) return 0u;
    uint32_t tmp = gmalloc(8u);
    if (!tmp) return 0u;
    P32(tmp, handle);
    P32(tmp + 4u, 0u);
    uint32_t args[2] = { tmp, tmp + 4u };
    skse_call_cdecl(c, P4B_LOOKUP_REFR_BY_HANDLE, 2, args);
    uint32_t ref = G32(tmp + 4u);
    gfree(tmp);
    if (!ref_of(ref)) return 0u;
    uint32_t rc = __atomic_sub_fetch((uint32_t *)(void *)(MEM + ref + P4B_REF_REFCOUNT), 1u, __ATOMIC_ACQ_REL);
    if ((rc & 0x3FFu) == 0u) {
        skse_call_vtable(c, ref + P4B_REF_HANDLEOBJ, 4u, 0, NULL);
        return 0u;
    }
    return ref;
}

static uint32_t ref_from_handle(PapyrusCtx *ctx, uint32_t handle) {
    return ref_from_handle_cpu(ctx ? ctx->c : NULL, handle);
}

static int faction_rank_in_range(uint32_t entry, int32_t lo, int32_t hi) {
    int32_t rank = (int8_t)MEM[entry + 4u];
    return rank >= lo && rank <= hi;
}


// The BGSBaseAlias behind an Alias script object (`self`), through the engine's own unpack.
// The result is only trusted when it looks like a live engine object: a valid pointer whose
// vtable lies in the image's read-only data.
static uint32_t alias_self(PapyrusCtx *ctx) {
    if (!ctx->base_val || !ctx->reg) return 0u;
    uint32_t args[2] = { ctx->base_val, ctx->reg };
    uint32_t alias = skse_call_cdecl(ctx->c, P4B_ALIAS_UNPACK, 2, args);
    if (!valid_ptr(alias)) return 0u;
    uint32_t vt = G32(alias);
    return (vt > 0x0106B000u && vt < 0x0123B000u) ? alias : 0u;
}


// ---- extra data writers (engine functions above) ----
static uint32_t float_bits(float f) {
    uint32_t b = 0;
    memcpy(&b, &f, 4);
    return b;
}

static uint32_t clamp_u16(float f) {
    if (!(f > 0.0f)) return 0u;
    if (f > 65535.0f) return 65535u;
    return (uint32_t)f;
}

static void item_set_charge(PapyrusCtx *ctx, uint32_t list, float charge) {
    if (!valid_ptr(list) || !(charge >= 0.0f)) return;
    uint32_t bits = float_bits(charge);
    skse_call_thiscall(ctx->c, P4B_EXTRALIST_SETCHARGE, list, 1, &bits);
}

static void item_set_health(PapyrusCtx *ctx, uint32_t list, float health) {
    if (!valid_ptr(list) || health != health) return;
    uint32_t bits = float_bits(health);
    skse_call_thiscall(ctx->c, P4B_EXTRALIST_SETHEALTH, list, 1, &bits);
}

// Rewrites the instance's ExtraEnchantment with `ench` / `max_charge`, keeping the flag byte of
// an existing extra. Pass `ench == 0` to clear ExtraEnchantment.
static void item_set_enchantment(PapyrusCtx *ctx, uint32_t list, uint32_t ench, float max_charge) {
    if (!valid_ptr(list) || (ench && !form_is_type(ench, P4B_FT_ENCHANTMENT))) return;
    if (!ench) {
        uint32_t args[3] = { 0u, 0u, 0u };
        skse_call_thiscall(ctx->c, P4B_EXTRALIST_SETENCHANTMENT, list, 3, args);
        return;
    }
    uint32_t ex = extra_get(ctx, list, P4B_EXTRA_ENCHANTMENT);
    uint32_t args[3] = { ench, clamp_u16(max_charge), ex ? (uint32_t)MEM[ex + 0x0Eu] : 0u };
    skse_call_thiscall(ctx->c, P4B_EXTRALIST_SETENCHANTMENT, list, 3, args);
}

// Sets the instance's max charge: in place when it already has an ExtraEnchantment, otherwise
// by instantiating one from the base form's enchantment. Items with no enchantment are left alone.
static void item_set_max_charge(PapyrusCtx *ctx, uint32_t list, uint32_t base, float max_charge) {
    if (!valid_ptr(list)) return;
    uint32_t ex = extra_get(ctx, list, P4B_EXTRA_ENCHANTMENT);
    if (ex) {
        uint32_t v = clamp_u16(max_charge);
        MEM[ex + 0x0Cu] = (uint8_t)(v & 0xFFu);
        MEM[ex + 0x0Du] = (uint8_t)((v >> 8) & 0xFFu);
        return;
    }
    uint32_t ench = item_enchantment(ctx, list, base);
    if (ench) {
        uint32_t args[3] = { ench, clamp_u16(max_charge), 0u };
        skse_call_thiscall(ctx->c, P4B_EXTRALIST_SETENCHANTMENT, list, 3, args);
    }
}


// The ActiveEffect behind an ActiveMagicEffect script object (`self`), through the engine's own
// unpack, trusted only when it looks like a live engine object.
static uint32_t ame_self(PapyrusCtx *ctx) {
    if (!ctx->base_val || !ctx->reg) return 0u;
    uint32_t args[2] = { ctx->base_val, ctx->reg };
    uint32_t ae = skse_call_cdecl(ctx->c, P4B_AME_UNPACK, 2, args);
    if (!valid_ptr(ae)) return 0u;
    uint32_t vt = G32(ae);
    return (vt > 0x0106B000u && vt < 0x0123B000u) ? ae : 0u;
}

static float ame_float(PapyrusCtx *ctx, uint32_t off) {
    uint32_t ae = ame_self(ctx);
    float f = 0.0f;
    if (ae) {
        uint32_t bits = G32(ae + off);
        memcpy(&f, &bits, 4);
    }
    return f;
}


// Reference handle of `ref` through the engine's own 0x006BD6C0; 0 when it has none (the engine
// then writes its null handle, the value stored at 0x01310630).
static uint32_t ref_to_handle(PapyrusCtx *ctx, uint32_t ref) {
    if (!ref_of(ref)) return 0u;
    uint32_t out = gmalloc(8u);
    if (!out) return 0u;
    P32(out, 0u);
    skse_call_thiscall(ctx->c, P4B_REF_TO_HANDLE, ref, 1, &out);
    uint32_t handle = G32(out);
    gfree(out);
    return handle == G32(P4B_NULL_REF_HANDLE) ? 0u : handle;
}


// ---- ActiveMagicEffect (5) ----

// ActiveEffect +0x4C.
// Float GetDuration()
static void fn_ActiveMagicEffect_GetDuration(PapyrusCtx *ctx) {
    r_flt(ctx, ame_float(ctx, P4B_AME_DURATION));
}
// ActiveEffect +0x50.
// Float GetMagnitude()
static void fn_ActiveMagicEffect_GetMagnitude(PapyrusCtx *ctx) {
    r_flt(ctx, ame_float(ctx, P4B_AME_MAGNITUDE));
}
// ActiveEffect +0x48.
// Float GetTimeElapsed()
static void fn_ActiveMagicEffect_GetTimeElapsed(PapyrusCtx *ctx) {
    r_flt(ctx, ame_float(ctx, P4B_AME_ELAPSED));
}
// None RegisterForNiNodeUpdate()
static void fn_ActiveMagicEffect_RegisterForNiNodeUpdate(PapyrusCtx *ctx) {
    skse_events_reg_ninode_update(skse_ctx_self_handle(ctx));
}
// None UnregisterForNiNodeUpdate()
static void fn_ActiveMagicEffect_UnregisterForNiNodeUpdate(PapyrusCtx *ctx) {
    skse_events_unreg_ninode_update(skse_ctx_self_handle(ctx));
}

// ---- Actor (16) ----

// Swap a head part in both TESNPC's +0x14C array and the live 3D BSFaceGenNiNode (0x005AA4E0).
static void npc_replace_head_part_array(CPU *c, uint32_t npc, uint32_t old_hp, uint32_t new_hp) {
    if (!valid_ptr(npc)) return;
    uint32_t arr = G32(npc + P4B_NPC_HEADPARTS);
    uint32_t cnt = MEM[npc + P4B_NPC_NUMHEADPARTS];
    if (!valid_ptr(arr)) cnt = 0;

    if (old_hp) {
        for (uint32_t i = 0; i < cnt; i++) {
            if (G32(arr + i * 4u) == old_hp) {
                if (new_hp) {
                    P32(arr + i * 4u, new_hp);
                } else {
                    for (uint32_t j = i + 1u; j < cnt; j++) {
                        P32(arr + (j - 1u) * 4u, G32(arr + j * 4u));
                    }
                    if (cnt > 0u) P32(arr + (cnt - 1u) * 4u, 0u);
                    MEM[npc + P4B_NPC_NUMHEADPARTS] = (uint8_t)(cnt - 1u);
                }
                return;
            }
        }
    }
    if (!new_hp || cnt >= 255u) return;
    uint32_t new_arr = skse_form_alloc(c, (cnt + 1u) * 4u);
    if (!valid_ptr(new_arr)) return;
    for (uint32_t i = 0; i < cnt; i++) P32(new_arr + i * 4u, G32(arr + i * 4u));
    P32(new_arr + cnt * 4u, new_hp);
    P32(npc + P4B_NPC_HEADPARTS, new_arr);
    MEM[npc + P4B_NPC_NUMHEADPARTS] = (uint8_t)(cnt + 1u);
    if (arr) skse_form_free(c, arr);
}

static uint32_t actor_base_npc(uint32_t actor) {
    uint32_t base = actor ? G32(actor + P4B_ACTOR_BASE) : 0u;
    return form_is_type(base, P4B_FT_NPC) ? base : 0u;
}

// Replaces any existing headpart of matching BGSHeadPart::type (+0x3C) with `hPart`.
// None ChangeHeadPart(HeadPart hPart)
static void fn_Actor_ChangeHeadPart(PapyrusCtx *ctx) {
    uint32_t actor = actor_of(p_self(ctx));
    uint32_t new_hp = p_form(ctx, 0);
    if (!actor || !form_is_type(new_hp, P4B_FT_HEADPART)) return;
    uint32_t npc = actor_base_npc(actor);
    uint32_t want_type = G32(new_hp + P4B_HEADPART_TYPE);
    uint32_t want_extra = MEM[new_hp + 0x38u] & 8u;
    uint32_t old_hp = 0u;
    if (npc) {
        uint32_t cnt = 0u, arr = npc_head_part_array(npc, &cnt);
        for (uint32_t i = 0; arr && i < cnt; i++) {
            uint32_t hp = G32(arr + i * 4u);
            if (form_is_type(hp, P4B_FT_HEADPART) &&
                G32(hp + P4B_HEADPART_TYPE) == want_type &&
                (MEM[hp + 0x38u] & 8u) == want_extra) {
                old_hp = hp;
                break;
            }
        }
        npc_replace_head_part_array(ctx->c, npc, old_hp, new_hp);
    }
    uint32_t args[3] = { actor, old_hp, new_hp };
    skse_call_cdecl(ctx->c, 0x005AA4E0u, 3, args);
}
// None EquipItemById(Form item, Int itemId, Int equipSlot, Bool preventUnequip, Bool equipSound)
static void fn_Actor_EquipItemById(PapyrusCtx *ctx) {
    uint32_t actor = actor_of(p_self(ctx));
    uint32_t item = p_form(ctx, 0);
    int32_t item_id = p_int(ctx, 1, 0);
    uint32_t slot = equip_slot_from_int(p_int(ctx, 2, 0));
    uint32_t prevent = p_bool(ctx, 3, 0) ? 1u : 0u;
    uint32_t sound = p_bool(ctx, 4, 1) ? 1u : 0u;
    uint32_t mgr = G32(P4B_EQUIPMGR_PTR);
    if (!actor || !valid_ptr(item) || !valid_ptr(mgr)) return;
    uint32_t extra = find_item_extra_by_id(ctx, actor, item, item_id);
    uint32_t args[9] = { actor, item, extra, 1u, slot, 1u, prevent, sound, 0u };
    skse_call_thiscall(ctx->c, P4B_EQUIP_ITEM, mgr, 9, args);
}
// None EquipItemEx(Form item, Int equipSlot, Bool preventUnequip, Bool equipSound)
static void fn_Actor_EquipItemEx(PapyrusCtx *ctx) {
    uint32_t actor = actor_of(p_self(ctx));
    uint32_t item = p_form(ctx, 0);
    uint32_t slot = equip_slot_from_int(p_int(ctx, 1, 0));
    uint32_t prevent = p_bool(ctx, 2, 0) ? 1u : 0u;
    uint32_t sound = p_bool(ctx, 3, 1) ? 1u : 0u;
    uint32_t mgr = G32(P4B_EQUIPMGR_PTR);
    if (!actor || !valid_ptr(item) || !valid_ptr(mgr)) return;
    uint32_t args[9] = { actor, item, 0u, 1u, slot, 1u, prevent, sound, 0u };
    skse_call_thiscall(ctx->c, P4B_EQUIP_ITEM, mgr, 9, args);
}
// Int GetEquippedItemId(Int Location)
static void fn_Actor_GetEquippedItemId(PapyrusCtx *ctx) {
    uint32_t base = 0u;
    uint32_t list = worn_extra_list(ctx, p_self(ctx), p_int(ctx, 0, -1), 0u, &base);
    r_int(ctx, list ? calc_item_id(ctx, list, base) : 0);
}
// 0 = left hand (process+0x68), 1 = right hand (process+0x6C), 2 = voice (Actor+0x128).
// Form GetEquippedObject(Int Location)
static void fn_Actor_GetEquippedObject(PapyrusCtx *ctx) {
    uint32_t actor = actor_of(p_self(ctx));
    int32_t loc = p_int(ctx, 0, -1);
    uint32_t form = 0u;
    if (actor && loc == 2) {
        form = G32(actor + P4B_ACTOR_VOICE);
    } else if (actor && (loc == 0 || loc == 1)) {
        uint32_t proc = G32(actor + P4B_ACTOR_PROCESS);
        form = valid_ptr(proc) ? G32(proc + (loc == 0 ? P4B_PROC_LEFT : P4B_PROC_RIGHT)) : 0u;
    }
    r_form(ctx, (valid_ptr(form) && MEM[form + 0x12u] >= 1u && MEM[form + 0x12u] <= 0x86u) ? form : 0u);
}
// Effective membership the way Actor::GetFactionRank resolves it: ExtraFactionChanges entries
// override the base TESActorBaseData list, and a faction is returned when its rank lies in
// [minRank, maxRank]. Counts are clamped to 256 per list.
// Faction[] GetFactions(Int minRank, Int maxRank)
static void fn_Actor_GetFactions(PapyrusCtx *ctx) {
    uint32_t actor = actor_of(p_self(ctx));
    int32_t lo = p_int(ctx, 0, -128), hi = p_int(ctx, 1, 127);
    uint32_t out[256];
    uint32_t n = 0;
    uint32_t ex = actor ? extra_get(ctx, actor + P4B_REF_EXTRALIST, P4B_EXTRA_FACTIONCHANGES) : 0u;
    uint32_t ex_ent = ex ? G32(ex + P4B_EXFAC_ENTRIES) : 0u;
    uint32_t ex_cnt = ex ? G32(ex + P4B_EXFAC_COUNT) : 0u;
    if (!valid_ptr(ex_ent) || ex_cnt > 256u) ex_cnt = 0u;
    for (uint32_t i = 0; i < ex_cnt && n < 256u; i++) {
        uint32_t e = ex_ent + i * 8u, f = G32(e);
        int dup = 0;
        for (uint32_t j = 0; j < n && !dup; j++) dup = out[j] == f;
        if (form_is_type(f, P4B_FT_FACTION) && faction_rank_in_range(e, lo, hi) && !dup) out[n++] = f;
    }
    uint32_t base = actor ? G32(actor + P4B_ACTOR_BASE) : 0u;
    uint32_t b_ent = form_is_type(base, P4B_FT_NPC) ? G32(base + P4B_NPC_FACTIONS) : 0u;
    uint32_t b_cnt = b_ent ? G32(base + P4B_NPC_NUMFACTIONS) : 0u;
    if (!valid_ptr(b_ent) || b_cnt > 256u) b_cnt = 0u;
    for (uint32_t i = 0; i < b_cnt && n < 256u; i++) {
        uint32_t e = b_ent + i * 8u, f = G32(e);
        int overridden = 0;
        for (uint32_t k = 0; k < ex_cnt && !overridden; k++) overridden = G32(ex_ent + k * 8u) == f;
        if (!overridden && form_is_type(f, P4B_FT_FACTION) && faction_rank_in_range(e, lo, hi)) {
            int dup = 0;
            for (uint32_t j = 0; j < n && !dup; j++) dup = out[j] == f;
            if (!dup) out[n++] = f;
        }
    }
    skse_ctx_ret_form_arr(ctx, P4B_FT_FACTION, out, n);
}
// ObjectReference GetFurnitureReference()
static void fn_Actor_GetFurnitureReference(PapyrusCtx *ctx) {
    uint32_t actor = actor_of(p_self(ctx));
    uint32_t pm = actor ? G32(actor + P4B_ACTOR_PROCESS) : 0u;
    if (!valid_ptr(pm)) { r_form(ctx, 0); return; }
    uint32_t tmp = gmalloc(4u);
    if (!tmp) { r_form(ctx, 0); return; }
    P32(tmp, 0u);
    skse_call_thiscall(ctx->c, P4B_PROC_GET_FURN, pm, 1, &tmp);
    uint32_t handle = G32(tmp);
    gfree(tmp);
    if (handle == G32(P4B_NULL_REF_HANDLE)) handle = 0u;
    r_form(ctx, ref_from_handle(ctx, handle));
}
// Int GetWornItemId(Int slotMask)
static void fn_Actor_GetWornItemId(PapyrusCtx *ctx) {
    uint32_t mask = (uint32_t)p_int(ctx, 0, 0);
    if (!mask) { r_int(ctx, 0); return; }
    uint32_t base = 0u;
    uint32_t list = worn_extra_list(ctx, p_self(ctx), -1, mask, &base);
    r_int(ctx, list ? calc_item_id(ctx, list, base) : 0);
}
// Bit 0x2 of Actor+0x7C, the bit Actor::EnableAI sets and clears.
// Bool IsAIEnabled()
static void fn_Actor_IsAIEnabled(PapyrusCtx *ctx) {
    uint32_t actor = actor_of(p_self(ctx));
    r_bool(ctx, actor && (G32(actor + P4B_ACTOR_FLAGS2) & P4B_ACTOR_FLAG_AI) != 0u);
}
// Swaps `oPart` for `newPart` on both TESNPC and its 3D BSFaceGenNiNode.
// None ReplaceHeadPart(HeadPart oPart, HeadPart newPart)
static void fn_Actor_ReplaceHeadPart(PapyrusCtx *ctx) {
    uint32_t actor = actor_of(p_self(ctx));
    uint32_t old_hp = p_form(ctx, 0);
    uint32_t new_hp = p_form(ctx, 1);
    if (!actor) return;
    if (old_hp && !form_is_type(old_hp, P4B_FT_HEADPART)) return;
    if (new_hp && !form_is_type(new_hp, P4B_FT_HEADPART)) return;
    uint32_t npc = actor_base_npc(actor);
    if (npc) npc_replace_head_part_array(ctx->c, npc, old_hp, new_hp);
    uint32_t args[3] = { actor, old_hp, new_hp };
    skse_call_cdecl(ctx->c, 0x005AA4E0u, 3, args);
}
// None ResetAI()
static void fn_Actor_ResetAI(PapyrusCtx *ctx) {
    uint32_t actor = actor_of(p_self(ctx));
    if (!actor) return;
    uint32_t flags = G32(actor + 0x08u);
    if ((flags & ((1u << 5) | (1u << 11))) != 0u) return;
    uint32_t args[2] = { 0u, 1u };
    skse_call_thiscall(ctx->c, P4B_ACTOR_RESET_AI, actor, 2, args);
}
static void actor_set_facegen_kf(PapyrusCtx *ctx, uint32_t kf_off, uint32_t max_cnt, int32_t idx, float val) {
    uint32_t actor = actor_of(p_self(ctx));
    if (!actor || idx < 0 || (uint32_t)idx >= max_cnt) return;
    uint32_t anim = skse_call_vtable(ctx->c, actor, P4B_ACTOR_VT_FACEGEN, 0, NULL);
    if (!valid_ptr(anim)) return;
    uint32_t kf = anim + kf_off;
    uint32_t vals = G32(kf + 0x0Cu);
    uint32_t cnt = G32(kf + 0x10u);
    if (!valid_ptr(vals) || (uint32_t)idx >= cnt) return;
    if (!(val >= 0.0f)) val = 0.0f;
    if (val > 1.0f) val = 1.0f;
    P32(vals + (uint32_t)idx * 4u, float_bits(val));
    MEM[kf + 0x14u] = 1u;
}
// None SetExpressionModifier(Int index, Float value)
static void fn_Actor_SetExpressionModifier(PapyrusCtx *ctx) {
    actor_set_facegen_kf(ctx, 0xA0u, 17u, p_int(ctx, 0, -1), p_flt(ctx, 1, 0.0f));
}
// None SetExpressionPhoneme(Int index, Float value)
static void fn_Actor_SetExpressionPhoneme(PapyrusCtx *ctx) {
    actor_set_facegen_kf(ctx, 0xD0u, 16u, p_int(ctx, 0, -1), p_flt(ctx, 1, 0.0f));
}
// Actor::DrawSheatheWeapon(false): the same virtual (+0x294) the vanilla DrawWeapon native
// calls with true.
// None SheatheWeapon()
static void fn_Actor_SheatheWeapon(PapyrusCtx *ctx) {
    uint32_t actor = actor_of(p_self(ctx));
    uint32_t arg = 0u;
    if (actor) skse_call_vtable(ctx->c, actor, P4B_ACTOR_VT_DRAWSHEATHE, 1, &arg);
}
// None UnequipItemEx(Form item, Int equipSlot, Bool preventEquip)
static void fn_Actor_UnequipItemEx(PapyrusCtx *ctx) {
    uint32_t actor = actor_of(p_self(ctx));
    uint32_t item = p_form(ctx, 0);
    uint32_t slot = equip_slot_from_int(p_int(ctx, 1, 0));
    uint32_t prevent = p_bool(ctx, 2, 0) ? 1u : 0u;
    uint32_t mgr = G32(P4B_EQUIPMGR_PTR);
    if (!actor || !valid_ptr(item) || !valid_ptr(mgr)) return;
    uint32_t args[10] = { actor, item, 0u, 1u, slot, 1u, prevent, 1u, 0u, 0u };
    skse_call_thiscall(ctx->c, P4B_UNEQUIP_ITEM, mgr, 10, args);
}
// Applies neck morph delta on BSFaceGenNiNode (0x005A8270 / 0x005AA210) and updates 3D weight data (0x00730EE0).
// None UpdateWeight(Float neckDelta)
static void fn_Actor_UpdateWeight(PapyrusCtx *ctx) {
    uint32_t actor = actor_of(p_self(ctx));
    if (!actor) return;
    float delta = p_flt(ctx, 0, 0.0f);
    uint32_t fg = skse_call_vtable(ctx->c, actor, 0x184u, 0, NULL);
    if (valid_ptr(fg)) {
        uint32_t wargs[3] = { 3u, 0u, float_bits(delta) };
        skse_call_thiscall(ctx->c, 0x005A8270u, fg, 3, wargs);
        skse_call_cdecl(ctx->c, 0x005AA210u, 1, &fg);
    }
    uint32_t arg = 1u;
    skse_call_thiscall(ctx->c, 0x00730EE0u, actor, 1, &arg);
}

// ---- ActorBase (23) ----

// FaceMorphs.option[index] (raw engine value; FLT_MAX means "unset").
// Float GetFaceMorph(Int index)
static void fn_ActorBase_GetFaceMorph(PapyrusCtx *ctx) {
    uint32_t fm = npc_face_morphs(npc_self(ctx));
    int32_t idx = p_int(ctx, 0, -1);
    float v = 0.0f;
    if (fm && idx >= 0 && idx < P4B_FACEMORPH_COUNT) {
        uint32_t bits = G32(fm + (uint32_t)idx * 4u);
        memcpy(&v, &bits, 4);
    }
    r_flt(ctx, v);
}
// FaceMorphs.presets[index] (raw engine value; -1 means "unset").
// Int GetFacePreset(Int index)
static void fn_ActorBase_GetFacePreset(PapyrusCtx *ctx) {
    uint32_t fm = npc_face_morphs(npc_self(ctx));
    int32_t idx = p_int(ctx, 0, -1);
    r_int(ctx, (fm && idx >= 0 && idx < P4B_FACEPRESET_COUNT) ? (int32_t)G32(fm + P4B_FACEPRESET_OFF + (uint32_t)idx * 4u) : 0);
}
// HeadData+4 (BGSTextureSet).
// TextureSet GetFaceTextureSet()
static void fn_ActorBase_GetFaceTextureSet(PapyrusCtx *ctx) {
    uint32_t hd = npc_head_data(ctx, npc_self(ctx), 0);
    uint32_t ts = hd ? G32(hd + 4u) : 0u;
    r_form(ctx, form_is_type(ts, P4B_FT_TEXTURESET) ? ts : 0u);
}
// HeadData+0 (BGSColorForm).
// ColorForm GetHairColor()
static void fn_ActorBase_GetHairColor(PapyrusCtx *ctx) {
    uint32_t hd = npc_head_data(ctx, npc_self(ctx), 0);
    uint32_t hc = hd ? G32(hd) : 0u;
    r_form(ctx, form_is_type(hc, P4B_FT_COLORFORM) ? hc : 0u);
}
// First head part whose BGSHeadPart type (+0x3C) equals `type`, else -1.
// Int GetIndexOfHeadPartByType(Int type)
static void fn_ActorBase_GetIndexOfHeadPartByType(PapyrusCtx *ctx) {
    uint32_t cnt = 0, arr = npc_head_part_array(npc_self(ctx), &cnt);
    int32_t want = p_int(ctx, 0, -1);
    for (uint32_t i = 0; arr && i < cnt; i++) {
        uint32_t hp = G32(arr + i * 4u);
        if (form_is_type(hp, P4B_FT_HEADPART) && (int32_t)G32(hp + P4B_HEADPART_TYPE) == want) {
            r_int(ctx, (int32_t)i);
            return;
        }
    }
    r_int(ctx, -1);
}
static uint32_t npc_overlay_head_parts(PapyrusCtx *ctx, uint32_t npc, uint32_t *out_cnt) {
    if (out_cnt) *out_cnt = 0u;
    if (!npc) return 0u;
    uint32_t cnt = skse_call_cdecl(ctx->c, 0x005682F0u, 1, &npc);
    if (!cnt || cnt > 255u) return 0u;
    uint32_t arr = skse_call_cdecl(ctx->c, 0x00568280u, 1, &npc);
    if (!valid_ptr(arr)) return 0u;
    if (out_cnt) *out_cnt = cnt;
    return arr;
}
// Int GetIndexOfOverlayHeadPartByType(Int type)
static void fn_ActorBase_GetIndexOfOverlayHeadPartByType(PapyrusCtx *ctx) {
    uint32_t cnt = 0u, arr = npc_overlay_head_parts(ctx, npc_self(ctx), &cnt);
    int32_t want = p_int(ctx, 0, -1);
    for (uint32_t i = 0; arr && i < cnt; i++) {
        uint32_t hp = G32(arr + i * 4u);
        if (form_is_type(hp, P4B_FT_HEADPART) && (int32_t)G32(hp + P4B_HEADPART_TYPE) == want) {
            r_int(ctx, (int32_t)i);
            return;
        }
    }
    r_int(ctx, -1);
}
// Element n of the +0x14C BGSHeadPart* array.
// HeadPart GetNthHeadPart(Int slotPart)
static void fn_ActorBase_GetNthHeadPart(PapyrusCtx *ctx) {
    uint32_t cnt = 0, arr = npc_head_part_array(npc_self(ctx), &cnt);
    int32_t n = p_int(ctx, 0, -1);
    uint32_t hp = (arr && n >= 0 && (uint32_t)n < cnt) ? G32(arr + (uint32_t)n * 4u) : 0u;
    r_form(ctx, form_is_type(hp, P4B_FT_HEADPART) ? hp : 0u);
}
// HeadPart GetNthOverlayHeadPart(Int slotPart)
static void fn_ActorBase_GetNthOverlayHeadPart(PapyrusCtx *ctx) {
    uint32_t cnt = 0u, arr = npc_overlay_head_parts(ctx, npc_self(ctx), &cnt);
    int32_t n = p_int(ctx, 0, -1);
    uint32_t hp = (arr && n >= 0 && (uint32_t)n < cnt) ? G32(arr + (uint32_t)n * 4u) : 0u;
    r_form(ctx, form_is_type(hp, P4B_FT_HEADPART) ? hp : 0u);
}
// The uint8 count at +0x150 (0 when the array pointer is not valid).
// Int GetNumHeadParts()
static void fn_ActorBase_GetNumHeadParts(PapyrusCtx *ctx) {
    uint32_t cnt = 0;
    npc_head_part_array(npc_self(ctx), &cnt);
    r_int(ctx, (int32_t)cnt);
}
// Int GetNumOverlayHeadParts()
static void fn_ActorBase_GetNumOverlayHeadParts(PapyrusCtx *ctx) {
    uint32_t cnt = 0u;
    npc_overlay_head_parts(ctx, npc_self(ctx), &cnt);
    r_int(ctx, (int32_t)cnt);
}
// Far skin at +0x138 (TESObjectARMO), loader tag ANAM.
// Armor GetSkinFar()
static void fn_ActorBase_GetSkinFar(PapyrusCtx *ctx) {
    r_form(ctx, npc_form_field(npc_self(ctx), P4B_NPC_FARSKIN, P4B_FT_ARMOR));
}
// TESActorBaseData template (TPLT) at +0x44. It can also be a leveled character, which is
// not an ActorBase, so only a real TESNPC is returned.
// actorbase GetTemplate()
static void fn_ActorBase_GetTemplate(PapyrusCtx *ctx) {
    r_form(ctx, npc_form_field(npc_self(ctx), P4B_NPC_TEMPLATE, P4B_FT_NPC));
}
// TESActorBaseData voice type at +0x40 (BGSVoiceType).
// VoiceType GetVoiceType()
static void fn_ActorBase_GetVoiceType(PapyrusCtx *ctx) {
    r_form(ctx, npc_form_field(npc_self(ctx), P4B_NPC_VOICETYPE, P4B_FT_VOICETYPE));
}
// TESClass pointer at +0x10C. Only a real Class form on a real TESNPC is accepted.
// None SetClass(Class c)
static void fn_ActorBase_SetClass(PapyrusCtx *ctx) {
    npc_set_form_field(ctx, P4B_NPC_CLASS, P4B_FT_CLASS);
}
// Same field TESNPC vtable +0x158 writes (+0x118). Only a real CombatStyle form on a
// real TESNPC is accepted.
// None SetCombatStyle(CombatStyle cs)
static void fn_ActorBase_SetCombatStyle(PapyrusCtx *ctx) {
    npc_set_form_field(ctx, P4B_NPC_COMBATSTYLE, P4B_FT_COMBATSTYLE);
}
// Goes through the engine's own TESNPC::SetFaceMorph, which replaces the shared default
// FaceMorphs with a private one before writing. Index is clamped to 0..18.
// None SetFaceMorph(Float value, Int index)
static void fn_ActorBase_SetFaceMorph(PapyrusCtx *ctx) {
    uint32_t npc = npc_self(ctx);
    float v = p_flt(ctx, 0, 0.0f);
    int32_t idx = p_int(ctx, 1, -1);
    if (!npc || idx < 0 || idx >= P4B_FACEMORPH_COUNT) return;
    uint32_t bits = 0;
    memcpy(&bits, &v, 4);
    uint32_t args[2] = { (uint32_t)idx, bits };
    skse_call_thiscall(ctx->c, P4B_NPC_SET_FACEMORPH, npc, 2, args);
}
// Goes through the engine's own TESNPC::SetFacePreset (same default-swap as SetFaceMorph).
// Index is clamped to 0..3.
// None SetFacePreset(Int value, Int index)
static void fn_ActorBase_SetFacePreset(PapyrusCtx *ctx) {
    uint32_t npc = npc_self(ctx);
    int32_t val = p_int(ctx, 0, 0);
    int32_t idx = p_int(ctx, 1, -1);
    if (!npc || idx < 0 || idx >= P4B_FACEPRESET_COUNT) return;
    uint32_t args[2] = { (uint32_t)idx, (uint32_t)val };
    skse_call_thiscall(ctx->c, P4B_NPC_SET_FACEPRESET, npc, 2, args);
}
// HeadData+4; None clears the field without allocating a HeadData block.
// None SetFaceTextureSet(TextureSet textures)
static void fn_ActorBase_SetFaceTextureSet(PapyrusCtx *ctx) {
    uint32_t npc = npc_self(ctx);
    uint32_t ts = p_form(ctx, 0);
    if (!npc || (ts && !form_is_type(ts, P4B_FT_TEXTURESET))) return;
    uint32_t hd = npc_head_data(ctx, npc, ts != 0u);
    if (hd) P32(hd + 4u, ts);
}
// HeadData+0; None clears the field without allocating a HeadData block.
// None SetHairColor(ColorForm color)
static void fn_ActorBase_SetHairColor(PapyrusCtx *ctx) {
    uint32_t npc = npc_self(ctx);
    uint32_t hc = p_form(ctx, 0);
    if (!npc || (hc && !form_is_type(hc, P4B_FT_COLORFORM))) return;
    uint32_t hd = npc_head_data(ctx, npc, hc != 0u);
    if (hd) P32(hd, hc);
}
// Replaces element n of the existing head part array (the array is never grown or
// reallocated); only a real HeadPart form and an in-range index are accepted.
// None SetNthHeadPart(HeadPart HeadPart, Int slotPart)
static void fn_ActorBase_SetNthHeadPart(PapyrusCtx *ctx) {
    uint32_t cnt = 0, arr = npc_head_part_array(npc_self(ctx), &cnt);
    uint32_t hp = p_form(ctx, 0);
    int32_t n = p_int(ctx, 1, -1);
    if (arr && form_is_type(hp, P4B_FT_HEADPART) && n >= 0 && (uint32_t)n < cnt) P32(arr + (uint32_t)n * 4u, hp);
}
// BGSSkinForm.skin at +0x9C (TESObjectARMO). Only a real Armor on a real TESNPC.
// None SetSkin(Armor skin)
static void fn_ActorBase_SetSkin(PapyrusCtx *ctx) {
    npc_set_form_field(ctx, P4B_NPC_SKIN, P4B_FT_ARMOR);
}
// Far skin at +0x138 (TESObjectARMO). Only a real Armor on a real TESNPC.
// None SetSkinFar(Armor skin)
static void fn_ActorBase_SetSkinFar(PapyrusCtx *ctx) {
    npc_set_form_field(ctx, P4B_NPC_FARSKIN, P4B_FT_ARMOR);
}
// TESActorBaseData voice type at +0x40. Only a real VoiceType on a real TESNPC.
// None SetVoiceType(VoiceType nVoice)
static void fn_ActorBase_SetVoiceType(PapyrusCtx *ctx) {
    npc_set_form_field(ctx, P4B_NPC_VOICETYPE, P4B_FT_VOICETYPE);
}

// ---- Alias (4) ----

// Alias ID at +0xC of the BGSBaseAlias behind `self`.
// Int GetID()
static void fn_Alias_GetID(PapyrusCtx *ctx) {
    uint32_t alias = alias_self(ctx);
    r_int(ctx, alias ? (int32_t)G32(alias + P4B_ALIAS_ID) : 0);
}
// BSFixedString name at +4 of the BGSBaseAlias behind `self`.
// String GetName()
static void fn_Alias_GetName(PapyrusCtx *ctx) {
    uint32_t alias = alias_self(ctx);
    uint32_t s = alias ? G32(alias + P4B_ALIAS_NAME) : 0u;
    r_str(ctx, valid_ptr(s) ? GSTR(s) : "");
}
// None RegisterForNiNodeUpdate()
static void fn_Alias_RegisterForNiNodeUpdate(PapyrusCtx *ctx) {
    skse_events_reg_ninode_update(skse_ctx_self_handle(ctx));
}
// None UnregisterForNiNodeUpdate()
static void fn_Alias_UnregisterForNiNodeUpdate(PapyrusCtx *ctx) {
    skse_events_unreg_ninode_update(skse_ctx_self_handle(ctx));
}

// ---- DefaultObjectManager (2) ----

static int dom_lookup_index(const char *key) {
    if (!key || !key[0]) return -1;
    uint8_t k0 = (uint8_t)key[0], k1 = (uint8_t)key[1], k2 = (uint8_t)key[2], k3 = (uint8_t)key[3];
    int has4 = (k0 && k1 && k2 && k3 && !key[4]);
    for (uint32_t i = 0; i < P4B_DEFAULT_OBJ_COUNT; i++) {
        uint32_t entry = P4B_DEFAULT_OBJ_TABLE + i * 0x10u;
        if (has4) {
            uint32_t k4 = G32(entry + 8u);
            char ks[5] = { (char)(k4 & 0xFFu), (char)((k4 >> 8) & 0xFFu), (char)((k4 >> 16) & 0xFFu), (char)((k4 >> 24) & 0xFFu), 0 };
            if (strcasecmp(ks, key) == 0) return (int)i;
        }
        uint32_t nva = G32(entry + 0u);
        if (valid_ptr(nva) && strcasecmp(GSTR(nva), key) == 0) return (int)i;
    }
    return -1;
}
// Form GetForm(String key)
static void fn_DefaultObjectManager_GetForm(PapyrusCtx *ctx) {
    int idx = dom_lookup_index(p_str(ctx, 0));
    if (idx < 0 || MEM[P4B_DEFAULT_OBJ_MGR + 0x57Cu + (uint32_t)idx] == 0u) { r_form(ctx, 0); return; }
    uint32_t f = G32(P4B_DEFAULT_OBJ_MGR + 0x14u + (uint32_t)idx * 4u);
    r_form(ctx, valid_ptr(f) ? f : 0u);
}
// None SetForm(String key, Form newForm)
static void fn_DefaultObjectManager_SetForm(PapyrusCtx *ctx) {
    int idx = dom_lookup_index(p_str(ctx, 0));
    uint32_t f = p_form(ctx, 1);
    if (idx < 0) return;
    P32(P4B_DEFAULT_OBJ_MGR + 0x14u + (uint32_t)idx * 4u, valid_ptr(f) ? f : 0u);
    MEM[P4B_DEFAULT_OBJ_MGR + 0x57Cu + (uint32_t)idx] = valid_ptr(f) ? 1u : 0u;
}

// ---- Game (25) ----

// global ObjectReference GetCurrentConsoleRef()
static void fn_Game_GetCurrentConsoleRef(PapyrusCtx *ctx) {
    uint32_t h = G32(P4B_CONSOLE_PICKED_HANDLE);
    if (h == G32(P4B_NULL_REF_HANDLE)) h = 0u;
    r_form(ctx, ref_from_handle(ctx, h));
}
// global ObjectReference GetCurrentCrosshairRef()
static void fn_Game_GetCurrentCrosshairRef(PapyrusCtx *ctx) {
    uint32_t cpd = G32(P4B_CROSSHAIR_PICK_PTR);
    if (!valid_ptr(cpd)) { r_form(ctx, 0); return; }
    uint32_t null_h = G32(P4B_NULL_REF_HANDLE);
    uint32_t h = G32(cpd + 0x04u);
    uint32_t ref = (h && h != null_h) ? ref_from_handle(ctx, h) : 0u;
    if (!ref) {
        h = G32(cpd + 0x0Cu);
        if (h && h != null_h) ref = ref_from_handle(ctx, h);
    }
    r_form(ctx, ref);
}
// Speaker handle of the MenuTopicManager singleton (+0x38), resolved with the engine lookup.
// global ObjectReference GetDialogueTarget()
static void fn_Game_GetDialogueTarget(PapyrusCtx *ctx) {
    uint32_t mgr = G32(P4B_MENUTOPICMGR_PTR);
    uint32_t handle = valid_ptr(mgr) ? G32(mgr + P4B_MENUTOPIC_SPEAKER) : 0u;
    r_form(ctx, ref_from_handle(ctx, handle));
}
static uint32_t player_hotkey_scan(PapyrusCtx *ctx, int32_t hk, int unbind) {
    uint32_t player = G32(TESV_PLAYER_PTR);
    if (!valid_ptr(player)) return 0u;
    uint32_t cc = extra_get(ctx, player + P4B_REF_EXTRALIST, P4B_EXTRA_CONTAINER);
    uint32_t data = cc ? G32(cc + 0x08u) : 0u;
    if (!valid_ptr(data)) return 0u;
    uint32_t node = G32(data);
    for (int guard = 0; valid_ptr(node) && guard < 4096; guard++, node = G32(node + 4u)) {
        uint32_t entry = G32(node);
        uint32_t form = valid_ptr(entry) ? G32(entry) : 0u;
        if (!valid_ptr(form)) continue;
        uint32_t ln = G32(entry + 4u);
        for (int g2 = 0; valid_ptr(ln) && g2 < 256; g2++, ln = G32(ln + 4u)) {
            uint32_t bl = G32(ln);
            uint32_t ex = valid_ptr(bl) ? extra_get(ctx, bl, P4B_EXTRA_HOTKEY) : 0u;
            if (ex && (int8_t)MEM[ex + 0x08u] == hk) {
                if (unbind) MEM[ex + 0x08u] = 0xFFu;
                return form;
            }
        }
    }
    return 0u;
}
// global Form GetHotkeyBoundObject(Int hotkey)
static void fn_Game_GetHotkeyBoundObject(PapyrusCtx *ctx) {
    int32_t hk = p_int(ctx, 0, -1);
    if (hk < 0 || hk > 7) { r_form(ctx, 0); return; }
    uint32_t mf = G32(P4B_MAGICFAVORITES_PTR);
    uint32_t hk_u = (uint32_t)(uint8_t)hk;
    uint32_t form = valid_ptr(mf) ? skse_call_thiscall(ctx->c, P4B_MF_GETHOTKEY, mf, 1, &hk_u) : 0u;
    if (!valid_ptr(form)) form = player_hotkey_scan(ctx, hk, 0);
    r_form(ctx, valid_ptr(form) ? form : 0u);
}
// ---- PlayerCharacter TintMasks (+0x6E8 inline BSTArray, +0x6F4 overlay BSTArray*) ----
// TintMask struct: +0x00 TESTexture* (+0x04 BSFixedString path), +0x04 uint32 ABGR,
// +0x08 float alpha, +0x0C uint32 tintType (0x00568857, 0x005A920C, 0x00735F00).
static uint32_t player_tint_array(uint32_t *out_count) {
    if (out_count) *out_count = 0u;
    uint32_t p = G32(TESV_PLAYER_PTR);
    if (!valid_ptr(p)) return 0u;
    uint32_t ov = G32(p + 0x6F4u);
    uint32_t arr = valid_ptr(ov) ? ov : (p + 0x6E8u);
    uint32_t data = G32(arr + 0x00u);
    uint32_t cnt  = G32(arr + 0x08u);
    if (!valid_ptr(data) || cnt == 0u || cnt > 256u) return 0u;
    if (out_count) *out_count = cnt;
    return data;
}

static uint32_t player_tint_nth(int32_t n) {
    uint32_t cnt = 0u, data = player_tint_array(&cnt);
    if (!data || n < 0 || (uint32_t)n >= cnt) return 0u;
    uint32_t tm = G32(data + (uint32_t)n * 4u);
    return valid_ptr(tm) ? tm : 0u;
}

uint32_t skse_player_tint_count(void) {
    uint32_t cnt = 0u;
    player_tint_array(&cnt);
    return cnt;
}

uint32_t skse_player_tint_at(uint32_t idx) {
    return (idx <= 0x7FFFFFFFu) ? player_tint_nth((int32_t)idx) : 0u;
}

static uint32_t player_tint_by_type(int32_t type, int32_t idx) {
    if (idx < 0) return 0u;
    uint32_t cnt = 0u, data = player_tint_array(&cnt);
    int32_t seen = 0;
    for (uint32_t i = 0; data && i < cnt; i++) {
        uint32_t tm = G32(data + i * 4u);
        if (valid_ptr(tm) && (int32_t)G32(tm + 0x0Cu) == type) {
            if (seen == idx) return tm;
            seen++;
        }
    }
    return 0u;
}

static int32_t tint_get_argb(uint32_t tm) {
    if (!tm) return 0;
    uint32_t abgr = G32(tm + 0x04u);
    uint32_t abits = G32(tm + 0x08u);
    float alpha = 0.0f;
    memcpy(&alpha, &abits, 4);
    int32_t a = (int32_t)(alpha * 255.0f + 0.5f);
    if (a < 0) a = 0;
    if (a > 255) a = 255;
    uint32_t r = abgr & 0xFFu;
    uint32_t g = (abgr >> 8) & 0xFFu;
    uint32_t b = (abgr >> 16) & 0xFFu;
    return (int32_t)(((uint32_t)a << 24) | (r << 16) | (g << 8) | b);
}

static void tint_set_argb(uint32_t tm, int32_t argb) {
    if (!tm) return;
    uint32_t u = (uint32_t)argb;
    uint32_t a = (u >> 24) & 0xFFu;
    uint32_t r = (u >> 16) & 0xFFu;
    uint32_t g = (u >> 8)  & 0xFFu;
    uint32_t b = u & 0xFFu;
    P32(tm + 0x04u, r | (g << 8) | (b << 16) | (a << 24));
    P32(tm + 0x08u, float_bits((float)a / 255.0f));
}

static const char *tint_get_tex(uint32_t tm) {
    uint32_t tex = tm ? G32(tm + 0x00u) : 0u;
    uint32_t s = valid_ptr(tex) ? G32(tex + 0x04u) : 0u;
    return valid_ptr(s) ? GSTR(s) : "";
}

static void tint_set_tex(PapyrusCtx *ctx, uint32_t tm, const char *path) {
    uint32_t tex = tm ? G32(tm + 0x00u) : 0u;
    if (!valid_ptr(tex)) return;
    if (G32(tex + 0x04u)) skse_fixed_string_release(ctx->c, tex + 0x04u);
    skse_fixed_string_init(ctx->c, tex + 0x04u, path ? path : "");
}

// global Int GetNthTintMaskColor(Int n)
static void fn_Game_GetNthTintMaskColor(PapyrusCtx *ctx) {
    r_int(ctx, tint_get_argb(player_tint_nth(p_int(ctx, 0, -1))));
}
// global String GetNthTintMaskTexturePath(Int n)
static void fn_Game_GetNthTintMaskTexturePath(PapyrusCtx *ctx) {
    r_str(ctx, tint_get_tex(player_tint_nth(p_int(ctx, 0, -1))));
}
// global Int GetNthTintMaskType(Int n)
static void fn_Game_GetNthTintMaskType(PapyrusCtx *ctx) {
    uint32_t tm = player_tint_nth(p_int(ctx, 0, -1));
    r_int(ctx, tm ? (int32_t)G32(tm + 0x0Cu) : 0);
}
// global Int GetNumTintMasks()
static void fn_Game_GetNumTintMasks(PapyrusCtx *ctx) {
    uint32_t cnt = 0u;
    player_tint_array(&cnt);
    r_int(ctx, (int32_t)cnt);
}
// global Int GetNumTintsByType(Int type)
static void fn_Game_GetNumTintsByType(PapyrusCtx *ctx) {
    int32_t want = p_int(ctx, 0, -1);
    uint32_t cnt = 0u, data = player_tint_array(&cnt);
    int32_t n = 0;
    for (uint32_t i = 0; data && i < cnt; i++) {
        uint32_t tm = G32(data + i * 4u);
        if (valid_ptr(tm) && (int32_t)G32(tm + 0x0Cu) == want) n++;
    }
    r_int(ctx, n);
}
// global Int GetTintMaskColor(Int type, Int index)
static void fn_Game_GetTintMaskColor(PapyrusCtx *ctx) {
    r_int(ctx, tint_get_argb(player_tint_by_type(p_int(ctx, 0, -1), p_int(ctx, 1, -1))));
}
// global String GetTintMaskTexturePath(Int type, Int index)
static void fn_Game_GetTintMaskTexturePath(PapyrusCtx *ctx) {
    r_str(ctx, tint_get_tex(player_tint_by_type(p_int(ctx, 0, -1), p_int(ctx, 1, -1))));
}
static pthread_mutex_t g_saveload_lock = PTHREAD_MUTEX_INITIALIZER;
static int  g_pending_save;
static char g_pending_save_name[260];
static int  g_pending_load;
static char g_pending_load_name[260];
static int  g_in_deferred_saveload;
static int32_t  g_last_cam_state = -2;
static uint32_t g_last_xhair_handle = 0;
static int      g_last_xhair_inited = 0;
static int      g_last_player_drawn = -1;

void skse_p4b_reset(void) {
    pthread_mutex_lock(&g_saveload_lock);
    g_pending_save = 0;
    g_pending_save_name[0] = '\0';
    g_pending_load = 0;
    g_pending_load_name[0] = '\0';
    g_in_deferred_saveload = 0;
    g_last_cam_state = -2;
    g_last_xhair_handle = 0;
    g_last_xhair_inited = 0;
    g_last_player_drawn = -1;
    pthread_mutex_unlock(&g_saveload_lock);
}

static void poll_runtime_events(CPU *c) {
    if (skse_events_has_camera_state_subs()) {
        uint32_t cam = G32(TESV_PLAYERCAMERA_PTR);
        uint32_t st = valid_ptr(cam) ? G32(cam + 0x20u) : 0u;
        if (valid_ptr(st)) {
            int32_t cur = (int32_t)G32(st + 0x0Cu);
            if (g_last_cam_state >= 0 && cur != g_last_cam_state) {
                skse_events_dispatch_camera_state(c, g_last_cam_state, cur);
            }
            g_last_cam_state = cur;
        }
    }
    if (skse_events_has_crosshair_ref_subs()) {
        uint32_t cpd = G32(P4B_CROSSHAIR_PICK_PTR);
        uint32_t null_h = G32(P4B_NULL_REF_HANDLE);
        uint32_t h = valid_ptr(cpd) ? G32(cpd + 0x04u) : null_h;
        if (valid_ptr(cpd) && (!h || h == null_h)) h = G32(cpd + 0x0Cu);
        if (!h) h = null_h;
        if (!g_last_xhair_inited) {
            g_last_xhair_handle = h;
            g_last_xhair_inited = 1;
        } else if (h != g_last_xhair_handle) {
            uint32_t ref = (h != null_h) ? ref_from_handle_cpu(c, h) : 0u;
            skse_events_dispatch_crosshair_ref(c, ref);
            g_last_xhair_handle = h;
        }
    }
    if (skse_events_has_actor_action_subs()) {
        uint32_t player = G32(TESV_PLAYER_PTR);
        if (form_is_type(player, P4B_FT_CHARACTER)) {
            uint32_t bits = (G32(player + 0x6Cu) >> 5) & 7u;
            int drawn = (bits >= 3u) ? 1 : 0;
            if (g_last_player_drawn >= 0 && drawn != g_last_player_drawn) {
                uint32_t proc = G32(player + P4B_ACTOR_PROCESS);
                uint32_t rhand = valid_ptr(proc) ? G32(proc + P4B_PROC_RIGHT) : 0u;
                skse_events_dispatch_actor_action(c, drawn ? 7u : 9u, player, valid_ptr(rhand) ? rhand : 0u, 1u);
            }
            g_last_player_drawn = drawn;
        }
    }
}

void skse_process_deferred_tasks(CPU *c) {
    if (!c || !MEM || g_in_deferred_saveload) return;
    char save_name[260];
    char load_name[260];
    int do_save = 0, do_load = 0;
    pthread_mutex_lock(&g_saveload_lock);
    if (g_pending_save) {
        snprintf(save_name, sizeof(save_name), "%s", g_pending_save_name);
        g_pending_save = 0;
        do_save = 1;
    }
    if (g_pending_load) {
        snprintf(load_name, sizeof(load_name), "%s", g_pending_load_name);
        g_pending_load = 0;
        do_load = 1;
    }
    pthread_mutex_unlock(&g_saveload_lock);
    if (do_save || do_load) {
        uint32_t mgr = G32(P4B_SAVELOAD_MGR_PTR);
        if (valid_ptr(mgr)) {
            g_in_deferred_saveload = 1;
            if (do_save) {
                size_t sz = strlen(save_name) + 1u;
                uint32_t buf = gmalloc((uint32_t)sz);
                if (buf) {
                    memcpy(MEM + buf, save_name, sz);
                    uint32_t args[3] = { buf, 0xFFFFFFFFu, 0u };
                    skse_call_thiscall(c, P4B_SAVEGAME_FN, mgr, 3, args);
                    gfree(buf);
                }
            }
            if (do_load) {
                size_t sz = strlen(load_name) + 1u;
                uint32_t buf = gmalloc((uint32_t)sz);
                if (buf) {
                    memcpy(MEM + buf, load_name, sz);
                    uint32_t args[4] = { buf, 0xFFFFFFFFu, 0u, 1u };
                    skse_call_thiscall(c, P4B_LOADGAME_FN, mgr, 4, args);
                    gfree(buf);
                }
            }
            g_in_deferred_saveload = 0;
        }
    }
    poll_runtime_events(c);
}

// BGSSaveLoadManager::Save / Load call FreezeVM (0x00C52840) to wait for all
// running Papyrus threads to suspend. Calling them synchronously inside a
// native Papyrus callback deadlocks the calling thread, so queue them for the
// main loop frame boundary instead.
// global None LoadGame(String name)
static void fn_Game_LoadGame(PapyrusCtx *ctx) {
    const char *name = p_str(ctx, 0);
    uint32_t mgr = G32(P4B_SAVELOAD_MGR_PTR);
    if (!name[0] || !valid_ptr(mgr)) return;
    pthread_mutex_lock(&g_saveload_lock);
    snprintf(g_pending_load_name, sizeof(g_pending_load_name), "%s", name);
    g_pending_load = 1;
    pthread_mutex_unlock(&g_saveload_lock);
}
// global None SaveGame(String name)
static void fn_Game_SaveGame(PapyrusCtx *ctx) {
    const char *name = p_str(ctx, 0);
    uint32_t mgr = G32(P4B_SAVELOAD_MGR_PTR);
    if (!name[0] || !valid_ptr(mgr)) return;
    pthread_mutex_lock(&g_saveload_lock);
    snprintf(g_pending_save_name, sizeof(g_pending_save_name), "%s", name);
    g_pending_save = 1;
    pthread_mutex_unlock(&g_saveload_lock);
}
// Finds the entry in the engine's misc-stat table by the interned name pointer (the comparison
// IncrementStat / QueryStat make) and stores the value at +8.
// global None SetMiscStat(String name, Int value)
static void fn_Game_SetMiscStat(PapyrusCtx *ctx) {
    const char *name = p_str(ctx, 0);
    int32_t value = p_int(ctx, 1, 0);
    uint32_t entries = G32(P4B_MISCSTAT_ENTRIES);
    uint32_t count = G32(P4B_MISCSTAT_COUNT);
    if (!name[0] || !MEM[P4B_MISCSTAT_ENABLED] || !valid_ptr(entries) || count == 0u || count > 4096u) return;
    uint32_t fs = gmalloc(8u);
    if (!fs) return;
    skse_fixed_string_init(ctx->c, fs, name);
    uint32_t key = G32(fs);
    for (uint32_t i = 0; key && i < count; i++) {
        uint32_t e = entries + i * P4B_MISCSTAT_STRIDE;
        if (G32(e) == key) P32(e + 8u, (uint32_t)value);
    }
    skse_fixed_string_release(ctx->c, fs);
    gfree(fs);
}
// global None SetNthTintMaskColor(Int n, Int color)
static void fn_Game_SetNthTintMaskColor(PapyrusCtx *ctx) {
    tint_set_argb(player_tint_nth(p_int(ctx, 0, -1)), p_int(ctx, 1, 0));
}
// global None SetNthTintMaskTexturePath(String path, Int n)
static void fn_Game_SetNthTintMaskTexturePath(PapyrusCtx *ctx) {
    tint_set_tex(ctx, player_tint_nth(p_int(ctx, 1, -1)), p_str(ctx, 0));
}
// The uint16 TESActorBaseData::GetLevel returns for the player's base NPC (TESNPC +0x2C).
// global None SetPlayerLevel(Int level)
static void fn_Game_SetPlayerLevel(PapyrusCtx *ctx) {
    uint32_t player = G32(TESV_PLAYER_PTR);
    uint32_t base = form_is_type(player, P4B_FT_CHARACTER) ? G32(player + P4B_ACTOR_BASE) : 0u;
    int32_t level = p_int(ctx, 0, 0);
    if (form_is_type(base, P4B_FT_NPC) && level >= 0 && level <= 0xFFFF) {
        MEM[base + P4B_NPC_LEVEL] = (uint8_t)(level & 0xFF);
        MEM[base + P4B_NPC_LEVEL + 1u] = (uint8_t)((level >> 8) & 0xFF);
    }
}
// The engine's own player setter (vtable +0x448) fed with the horse's reference handle.
// global None SetPlayersLastRiddenHorse(Actor horse)
static void fn_Game_SetPlayersLastRiddenHorse(PapyrusCtx *ctx) {
    uint32_t player = G32(TESV_PLAYER_PTR);
    uint32_t horse = actor_of(p_form(ctx, 0));
    if (!form_is_type(player, P4B_FT_CHARACTER) || !horse) return;
    uint32_t handle = ref_to_handle(ctx, horse);
    if (handle) skse_call_vtable(ctx->c, player, P4B_PLAYER_VT_SETHORSE, 1, &handle);
}
// global None SetTintMaskColor(Int color, Int type, Int index)
static void fn_Game_SetTintMaskColor(PapyrusCtx *ctx) {
    tint_set_argb(player_tint_by_type(p_int(ctx, 1, -1), p_int(ctx, 2, -1)), p_int(ctx, 0, 0));
}
// global None SetTintMaskTexturePath(String path, Int type, Int index)
static void fn_Game_SetTintMaskTexturePath(PapyrusCtx *ctx) {
    tint_set_tex(ctx, player_tint_by_type(p_int(ctx, 1, -1), p_int(ctx, 2, -1)), p_str(ctx, 0));
}
// global None UnbindObjectHotkey(Int hotkey)
static void fn_Game_UnbindObjectHotkey(PapyrusCtx *ctx) {
    int32_t hk = p_int(ctx, 0, -1);
    if (hk < 0 || hk > 7) return;
    uint32_t mf = G32(P4B_MAGICFAVORITES_PTR);
    uint32_t hk_u = (uint32_t)(uint8_t)hk;
    if (valid_ptr(mf)) skse_call_thiscall(ctx->c, P4B_MF_CLEARHOTKEY, mf, 1, &hk_u);
    player_hotkey_scan(ctx, hk, 1);
}
// global None UpdateHairColor()
static void fn_Game_UpdateHairColor(PapyrusCtx *ctx) {
    uint32_t player = G32(TESV_PLAYER_PTR);
    if (!form_is_type(player, P4B_FT_CHARACTER)) return;
    uint32_t npc = actor_base_npc(player);
    uint32_t hd = npc_head_data(ctx, npc, 0);
    uint32_t cf = hd ? G32(hd) : 0u;
    if (!form_is_type(cf, P4B_FT_COLORFORM)) return;
    uint32_t abgr = G32(cf + 0x1Cu);
    uint32_t buf = gmalloc(12u);
    if (!buf) return;
    float rgb[3] = {
        (float)(abgr & 0xFFu) / 255.0f,
        (float)((abgr >> 8) & 0xFFu) / 255.0f,
        (float)((abgr >> 16) & 0xFFu) / 255.0f,
    };
    memcpy(MEM + buf, rgb, 12u);
    uint32_t args[2] = { player, buf };
    skse_call_cdecl(ctx->c, 0x005A9A60u, 2, args);
    gfree(buf);
}
// global None UpdateThirdPerson()
static void fn_Game_UpdateThirdPerson(PapyrusCtx *ctx) {
    uint32_t player = G32(TESV_PLAYER_PTR);
    if (!form_is_type(player, P4B_FT_CHARACTER)) return;
    uint32_t arg = 1u;
    skse_call_thiscall(ctx->c, 0x00730EE0u, player, 1, &arg);
}
// global None UpdateTintMaskColors()
static void fn_Game_UpdateTintMaskColors(PapyrusCtx *ctx) {
    if (form_is_type(G32(TESV_PLAYER_PTR), P4B_FT_CHARACTER)) {
        skse_call_cdecl(ctx->c, 0x0087EE70u, 0, NULL);
    }
}

// ---- GameData (9) ----

static int gd_mod_index(const char *mod_name) {
    if (!mod_name || !mod_name[0]) return -1;
    uint32_t dh = G32(TESV_DATAHANDLER_PTR);
    if (!valid_ptr(dh)) return -2;
    uint32_t node = dh + 0x694u;
    for (int guard = 0; valid_ptr(node) && guard < 512; guard++, node = G32(node + 4u)) {
        uint32_t m = G32(node);
        if (valid_ptr(m) && MEM[m + 0x40Cu] != 0xFFu && strcasecmp(GSTR(m + 0x20u), mod_name) == 0) {
            return (int)MEM[m + 0x40Cu];
        }
    }
    return -2;
}

static int gd_has_all_keywords(PapyrusCtx *ctx, uint32_t form, const uint32_t *kws, uint32_t kw_n) {
    if (kw_n == 0u) return 1;
    uint32_t kwf = skse_call_cdecl(ctx->c, TESV_FORM_TO_KEYWORDFORM, 1, &form);
    if (!valid_ptr(kwf)) return 0;
    uint32_t f_arr = G32(kwf + 4u);
    uint32_t f_cnt = G32(kwf + 8u);
    if (!valid_ptr(f_arr) || f_cnt == 0u || f_cnt > 4096u) return 0;
    for (uint32_t i = 0; i < kw_n; i++) {
        uint32_t want = kws[i];
        int found = 0;
        for (uint32_t j = 0; j < f_cnt && !found; j++) {
            if (G32(f_arr + j * 4u) == want) found = 1;
        }
        if (!found) return 0;
    }
    return 1;
}

typedef int (*GdFilterFn)(uint32_t form, void *ud);

static void gd_collect(PapyrusCtx *ctx, uint32_t form_type, GdFilterFn pred, void *ud) {
    int mod_idx = gd_mod_index(p_str(ctx, 0));
    if (mod_idx == -2) { skse_ctx_ret_form_arr(ctx, 0x00u, NULL, 0); return; }
    uint32_t kws[128];
    uint32_t kw_n = 0u;
    uint32_t arr_len = 0u;
    uint32_t arr = skse_ctx_arr(ctx, 1, &arr_len);
    if (arr && arr_len > 0u) {
        if (arr_len > 128u) arr_len = 128u;
        for (uint32_t i = 0; i < arr_len; i++) {
            uint32_t kw = skse_arr_form(ctx, arr, i);
            if (valid_ptr(kw)) kws[kw_n++] = kw;
        }
    }
    uint32_t cnt = 0u, forms = dh_forms(form_type, &cnt);
    uint32_t out[4096];
    uint32_t n = 0u;
    for (uint32_t i = 0; forms && i < cnt && n < 4096u; i++) {
        uint32_t f = G32(forms + i * 4u);
        if (!form_is_type(f, (uint8_t)form_type)) continue;
        if (mod_idx >= 0 && (G32(f + 0x0Cu) >> 24) != (uint32_t)mod_idx) continue;
        if (!gd_has_all_keywords(ctx, f, kws, kw_n)) continue;
        if (pred && !pred(f, ud)) continue;
        out[n++] = f;
    }
    skse_ctx_ret_form_arr(ctx, 0x00u, out, n);
}

static int gd_filter_ammo(uint32_t f, void *ud) {
    int playable = *(int *)ud;
    if (!playable) return 1;
    // TESAmmo::IsPlayable (0x00495BA0, vtable +0x64): bit 1 (0x02) at +0x90 is kNonPlayable
    // (bit 2, 0x04, is Non-Bolt — set on all arrows).
    return (G32(f + 0x08u) & 4u) == 0u && (G32(f + 0x90u) & 2u) == 0u;
}
struct GdArmorCfg { int playable, ignore_tmpl, ignore_ench, only_ench, ignore_skin; };
static int gd_filter_armor(uint32_t f, void *ud) {
    const struct GdArmorCfg *c = (const struct GdArmorCfg *)ud;
    if (c->playable && (G32(f + 0x08u) & 4u) != 0u) return 0;
    if (c->ignore_tmpl && valid_ptr(G32(f + 0x120u))) return 0;
    uint32_t ench = G32(f + 0x34u);
    if (c->ignore_ench && valid_ptr(ench)) return 0;
    if (c->only_ench && !valid_ptr(ench)) return 0;
    if (c->ignore_skin && G32(f + 0xE4u) == 0u) return 0;
    return 1;
}
struct GdBookCfg { int regular, spell, skill; };
static int gd_filter_book(uint32_t f, void *ud) {
    const struct GdBookCfg *c = (const struct GdBookCfg *)ud;
    uint8_t fl = MEM[f + 0x94u];
    return (c->regular && !(fl & 5u)) || (c->spell && (fl & 4u)) || (c->skill && (fl & 1u));
}
struct GdPotionCfg { int potions, food, poison; };
static int gd_filter_potion(uint32_t f, void *ud) {
    const struct GdPotionCfg *c = (const struct GdPotionCfg *)ud;
    uint32_t fl = G32(f + 0xA8u);
    return (c->potions && !(fl & 0x20002u)) || (c->food && (fl & 2u)) || (c->poison && (fl & 0x20000u));
}
struct GdWeaponCfg { int playable, ignore_tmpl, ignore_ench, only_ench; uint32_t types; };
static int gd_filter_weapon(uint32_t f, void *ud) {
    const struct GdWeaponCfg *c = (const struct GdWeaponCfg *)ud;
    if (c->playable && ((G32(f + 0x08u) & 4u) != 0u || (MEM[f + 0xF2u] & 0x80u) != 0u)) return 0;
    if (c->ignore_tmpl && valid_ptr(G32(f + 0x128u))) return 0;
    uint32_t ench = G32(f + 0x50u);
    if (c->ignore_ench && valid_ptr(ench)) return 0;
    if (c->only_ench && !valid_ptr(ench)) return 0;
    if (c->types && ((1u << MEM[f + 0xF1u]) & c->types) == 0u) return 0;
    return 1;
}

// global Form[] GetAllAmmo(String modName, Keyword[] keywords, Bool playable)
static void fn_GameData_GetAllAmmo(PapyrusCtx *ctx) {
    int playable = p_bool(ctx, 2, 0);
    gd_collect(ctx, P4B_FT_AMMO, gd_filter_ammo, &playable);
}
// global Form[] GetAllArmor(String modName, Keyword[] keywords, Bool playable, Bool ignoreTemplates, Bool ignoreEnchantments, Bool onlyEnchanted, Bool ignoreSkin)
static void fn_GameData_GetAllArmor(PapyrusCtx *ctx) {
    struct GdArmorCfg cfg = { p_bool(ctx, 2, 0), p_bool(ctx, 3, 1), p_bool(ctx, 4, 1), p_bool(ctx, 5, 0), p_bool(ctx, 6, 1) };
    gd_collect(ctx, P4B_FT_ARMOR, gd_filter_armor, &cfg);
}
// global Form[] GetAllBooks(String modName, Keyword[] keywords, Bool regular, Bool spell, Bool skill)
static void fn_GameData_GetAllBooks(PapyrusCtx *ctx) {
    struct GdBookCfg cfg = { p_bool(ctx, 2, 1), p_bool(ctx, 3, 1), p_bool(ctx, 4, 1) };
    gd_collect(ctx, P4B_FT_BOOK, gd_filter_book, &cfg);
}
// global Form[] GetAllIngredients(String modName, Keyword[] keywords)
static void fn_GameData_GetAllIngredients(PapyrusCtx *ctx) { gd_collect(ctx, P4B_FT_INGR, NULL, NULL); }
// global Form[] GetAllKeys(String modName, Keyword[] keywords)
static void fn_GameData_GetAllKeys(PapyrusCtx *ctx) { gd_collect(ctx, P4B_FT_KEYM, NULL, NULL); }
// global Form[] GetAllMiscItems(String modName, Keyword[] keywords)
static void fn_GameData_GetAllMiscItems(PapyrusCtx *ctx) { gd_collect(ctx, P4B_FT_MISC, NULL, NULL); }
// global Form[] GetAllPotions(String modName, Keyword[] keywords, Bool potions, Bool food, Bool poison)
static void fn_GameData_GetAllPotions(PapyrusCtx *ctx) {
    struct GdPotionCfg cfg = { p_bool(ctx, 2, 1), p_bool(ctx, 3, 1), p_bool(ctx, 4, 1) };
    gd_collect(ctx, P4B_FT_POTION, gd_filter_potion, &cfg);
}
// global Form[] GetAllScrolls(String modName, Keyword[] keywords)
static void fn_GameData_GetAllScrolls(PapyrusCtx *ctx) { gd_collect(ctx, P4B_FT_SCROLL, NULL, NULL); }
// global Form[] GetAllWeapons(String modName, Keyword[] keywords, Bool playable, Bool ignoreTemplates, Bool ignoreEnchantments, Bool onlyEnchanted, Int weaponTypes)
static void fn_GameData_GetAllWeapons(PapyrusCtx *ctx) {
    struct GdWeaponCfg cfg = { p_bool(ctx, 2, 0), p_bool(ctx, 3, 1), p_bool(ctx, 4, 1), p_bool(ctx, 5, 0), (uint32_t)p_int(ctx, 6, 0) };
    gd_collect(ctx, P4B_FT_WEAPON, gd_filter_weapon, &cfg);
}

// ---- Math (1) ----

// Pure computation: natural logarithm, i.e. C log() (log(0) = -inf, log(<0) = NaN).
// global Float Log(Float arg1)
static void fn_Math_Log(PapyrusCtx *ctx) {
    r_flt(ctx, (float)log((double)p_flt(ctx, 0, 0.0f)));
}

// ---- ObjectReference (17) ----

static void create_enchantment_on_list(PapyrusCtx *ctx, uint32_t base_form, uint32_t extra_list,
                                       float max_charge, int idx_eff, int idx_mag, int idx_area, int idx_dur) {
    if (!valid_ptr(base_form) || !valid_ptr(extra_list)) return;
    uint8_t ftype = MEM[base_form + 0x12u];
    int is_weapon = (ftype == P4B_FT_WEAPON);
    int is_armor  = (ftype == P4B_FT_ARMOR);
    if (!is_weapon && !is_armor) return;

    uint32_t mgr = G32(TESV_CREATEDOBJMGR_PTR);
    if (!valid_ptr(mgr)) return;

    uint32_t n_eff = 0, n_mag = 0, n_area = 0, n_dur = 0;
    uint32_t a_eff  = skse_ctx_arr(ctx, idx_eff, &n_eff);
    uint32_t a_mag  = skse_ctx_arr(ctx, idx_mag, &n_mag);
    uint32_t a_area = skse_ctx_arr(ctx, idx_area, &n_area);
    uint32_t a_dur  = skse_ctx_arr(ctx, idx_dur, &n_dur);
    uint32_t n = n_eff;
    if (n_mag < n) n = n_mag;
    if (n_area < n) n = n_area;
    if (n_dur < n) n = n_dur;
    if (!a_eff || !a_mag || !a_area || !a_dur || n == 0u) return;
    if (n > 64u) n = 64u;

    uint32_t buf = gmalloc(16u + n * 0x18u);
    if (!buf) return;
    memset(MEM + buf, 0, (size_t)(16u + n * 0x18u));
    uint32_t items = buf + 16u;
    uint32_t valid_cnt = 0u;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t mgef = skse_arr_form(ctx, a_eff, i);
        if (!form_is_type(mgef, 0x12u)) continue;
        float mag = skse_arr_float(a_mag, i, 0.0f);
        int32_t area = skse_arr_int(a_area, i, 0);
        int32_t dur  = skse_arr_int(a_dur, i, 0);
        if (area < 0) area = 0;
        if (dur < 0) dur = 0;
        uint32_t it = items + valid_cnt * 0x18u;
        P32(it + 0x00u, float_bits(mag));
        P32(it + 0x04u, (uint32_t)area);
        P32(it + 0x08u, (uint32_t)dur);
        P32(it + 0x0Cu, mgef);
        valid_cnt++;
    }
    if (valid_cnt > 0u) {
        P32(buf + 0x00u, items);
        P32(buf + 0x04u, valid_cnt);
        P32(buf + 0x08u, valid_cnt);
        uint32_t fn = is_weapon ? 0x00689D30u : 0x00689D80u;
        uint32_t ench = skse_call_thiscall(ctx->c, fn, mgr, 1, &buf);
        if (form_is_type(ench, P4B_FT_ENCHANTMENT)) {
            item_set_enchantment(ctx, extra_list, ench, max_charge);
        }
    }
    gfree(buf);
}

// None CreateEnchantment(Float maxCharge, MagicEffect[] effects, Float[] magnitudes, Int[] areas, Int[] durations)
static void fn_ObjectReference_CreateEnchantment(PapyrusCtx *ctx) {
    uint32_t ref = ref_of(p_self(ctx));
    if (!ref) return;
    create_enchantment_on_list(ctx, G32(ref + 0x24u), ref + P4B_REF_EXTRALIST,
                               p_flt(ctx, 0, 0.0f), 1, 2, 3, 4);
}
// Walks the same base-form container entries as ObjectReference.GetContainerForms /
// GetNthForm (skse_papyrus_forms.c) and appends each distinct form to the FormList
// through BGSListForm::AddForm, the call FormList.AddForms already uses. Like those
// neighbours it sees the base TESContainer only, not ExtraContainerChanges.
// None GetAllForms(FormList toFill)
static void fn_ObjectReference_GetAllForms(PapyrusCtx *ctx) {
    uint32_t flist = p_form(ctx, 0);
    if (!form_is_type(flist, 0x5Bu)) return;  // kList
    uint32_t cnt = 0, entries = 0;
    objref_base_container(ctx, &cnt, &entries);
    if (!entries) return;
    for (uint32_t i = 0; i < cnt; i++) {
        uint32_t e = G32(entries + i * 4u);
        uint32_t f = valid_ptr(e) ? G32(e + 0x04u) : 0u;
        if (!valid_ptr(f)) continue;
        int seen = 0;
        for (uint32_t j = 0; j < i && !seen; j++) {
            uint32_t pe = G32(entries + j * 4u);
            if (valid_ptr(pe) && G32(pe + 0x04u) == f) seen = 1;
        }
        if (!seen) skse_call_thiscall(ctx->c, TESV_FORMLIST_ADDFORM, flist, 1, &f);
    }
}
// ExtraEnchantment of the reference, else the base form's enchantment.
// Enchantment GetEnchantment()
static void fn_ObjectReference_GetEnchantment(PapyrusCtx *ctx) {
    uint32_t ref = ref_of(p_self(ctx));
    r_form(ctx, ref ? item_enchantment(ctx, ref + P4B_REF_EXTRALIST, G32(ref + 0x24u)) : 0u);
}
// ExtraCharge, or the full charge when enchanted without an ExtraCharge.
// Float GetItemCharge()
static void fn_ObjectReference_GetItemCharge(PapyrusCtx *ctx) {
    uint32_t ref = ref_of(p_self(ctx));
    r_flt(ctx, ref ? item_charge(ctx, ref + P4B_REF_EXTRALIST, G32(ref + 0x24u)) : 0.0f);
}
// ExtraEnchantment max charge, else the base form's TESEnchantableForm amount (+0x0A).
// Float GetItemMaxCharge()
static void fn_ObjectReference_GetItemMaxCharge(PapyrusCtx *ctx) {
    uint32_t ref = ref_of(p_self(ctx));
    r_flt(ctx, ref ? item_max_charge(ctx, ref + P4B_REF_EXTRALIST, G32(ref + 0x24u)) : 0.0f);
}
// ReferenceAlias GetNthReferenceAlias(Int n)
static void fn_ObjectReference_GetNthReferenceAlias(PapyrusCtx *ctx) {
    uint32_t ref = ref_of(p_self(ctx));
    int32_t n = p_int(ctx, 0, -1);
    uint32_t out[256];
    uint32_t cnt = ref ? ref_collect_aliases(ctx, ref + P4B_REF_EXTRALIST, out, 256u) : 0u;
    skse_ctx_ret_refalias(ctx, (n >= 0 && (uint32_t)n < cnt) ? out[(uint32_t)n] : 0u);
}
// Int GetNumReferenceAliases()
static void fn_ObjectReference_GetNumReferenceAliases(PapyrusCtx *ctx) {
    uint32_t ref = ref_of(p_self(ctx));
    uint32_t out[256];
    r_int(ctx, ref ? (int32_t)ref_collect_aliases(ctx, ref + P4B_REF_EXTRALIST, out, 256u) : 0);
}
// ExtraPoison of the reference.
// Potion GetPoison()
static void fn_ObjectReference_GetPoison(PapyrusCtx *ctx) {
    uint32_t ref = ref_of(p_self(ctx));
    r_form(ctx, ref ? item_poison(ctx, ref + P4B_REF_EXTRALIST) : 0u);
}
// ReferenceAlias[] GetReferenceAliases()
static void fn_ObjectReference_GetReferenceAliases(PapyrusCtx *ctx) {
    uint32_t ref = ref_of(p_self(ctx));
    uint32_t out[256];
    uint32_t cnt = ref ? ref_collect_aliases(ctx, ref + P4B_REF_EXTRALIST, out, 256u) : 0u;
    skse_ctx_ret_alias_arr(ctx, SKSE_CLS_REFERENCEALIAS, out, cnt);
}
typedef struct {
    uint32_t form;
    int32_t count;
} ArmorCountEntry;

static void armor_count_add(ArmorCountEntry *arr, uint32_t *n, uint32_t cap, uint32_t form, int32_t delta) {
    if (!form_is_type(form, P4B_FT_ARMOR)) return;
    for (uint32_t i = 0; i < *n; i++) {
        if (arr[i].form == form) {
            arr[i].count += delta;
            return;
        }
    }
    if (*n < cap) {
        arr[*n].form = form;
        arr[*n].count = delta;
        (*n)++;
    }
}

// Total weight of all kArmor (0x1A) items in container, combining base TESContainer + ExtraContainerChanges deltas.
// Float GetTotalArmorWeight()
static void fn_ObjectReference_GetTotalArmorWeight(PapyrusCtx *ctx) {
    uint32_t ref = ref_of(p_self(ctx));
    if (!ref) { r_flt(ctx, 0.0f); return; }

    ArmorCountEntry items[512];
    uint32_t nitems = 0u;
    uint32_t cnt = 0u, entries = 0u;
    objref_base_container(ctx, &cnt, &entries);
    for (uint32_t i = 0; entries && i < cnt; i++) {
        uint32_t e = G32(entries + i * 4u);
        if (!valid_ptr(e)) continue;
        armor_count_add(items, &nitems, 512u, G32(e + 0x04u), (int32_t)G32(e + 0x00u));
    }

    uint32_t cc = extra_get(ctx, ref + P4B_REF_EXTRALIST, P4B_EXTRA_CONTAINER);
    uint32_t data = cc ? G32(cc + 0x08u) : 0u;
    uint32_t node = valid_ptr(data) ? G32(data) : 0u;
    for (int guard = 0; valid_ptr(node) && guard < 4096; guard++, node = G32(node + 4u)) {
        uint32_t entry = G32(node);
        if (!valid_ptr(entry)) continue;
        armor_count_add(items, &nitems, 512u, G32(entry + 0x00u), (int32_t)G32(entry + 0x08u));
    }

    float total = 0.0f;
    for (uint32_t i = 0; i < nitems; i++) {
        if (items[i].count <= 0) continue;
        uint32_t wf = skse_rtti_cast(ctx->c, items[i].form, TESV_RTTI_TESForm, TESV_RTTI_TESWeightForm);
        if (!wf) continue;
        uint32_t wbits = G32(wf + 0x04u);
        float w = 0.0f;
        memcpy(&w, &wbits, 4);
        total += (float)items[i].count * w;
    }
    r_flt(ctx, total);
}
// Bool IsOffLimits()
static void fn_ObjectReference_IsOffLimits(PapyrusCtx *ctx) {
    uint32_t ref = ref_of(p_self(ctx));
    r_bool(ctx, ref ? (skse_call_thiscall(ctx->c, P4B_REF_ISOFFLIMITS, ref, 0, NULL) & 1u) : 0);
}
// None ResetInventory()
static void fn_ObjectReference_ResetInventory(PapyrusCtx *ctx) {
    uint32_t ref = ref_of(p_self(ctx));
    uint32_t arg = 0u;
    if (ref) skse_call_vtable(ctx->c, ref, P4B_REF_VT_RESETINV, 1, &arg);
}
// Bool SetDisplayName(String name, Bool force)
static void fn_ObjectReference_SetDisplayName(PapyrusCtx *ctx) {
    uint32_t ref = ref_of(p_self(ctx));
    r_bool(ctx, ref ? list_set_display_name(ctx, ref + P4B_REF_EXTRALIST, p_str(ctx, 0), p_bool(ctx, 1, 0)) : 0);
}
// Engine BaseExtraList::SetExtraEnchantment on the reference; the source must be a real Enchantment.
// None SetEnchantment(Enchantment source, Float maxCharge)
static void fn_ObjectReference_SetEnchantment(PapyrusCtx *ctx) {
    uint32_t ref = ref_of(p_self(ctx));
    if (ref) item_set_enchantment(ctx, ref + P4B_REF_EXTRALIST, p_form(ctx, 0), p_flt(ctx, 1, 0.0f));
}
// Engine BaseExtraList::SetExtraCharge on the reference (+0x48); negative values are ignored.
// None SetItemCharge(Float charge)
static void fn_ObjectReference_SetItemCharge(PapyrusCtx *ctx) {
    uint32_t ref = ref_of(p_self(ctx));
    if (ref) item_set_charge(ctx, ref + P4B_REF_EXTRALIST, p_flt(ctx, 0, -1.0f));
}
// Engine BaseExtraList::SetExtraHealth on the reference (-1.0 removes the extra).
// None SetItemHealthPercent(Float health)
static void fn_ObjectReference_SetItemHealthPercent(PapyrusCtx *ctx) {
    uint32_t ref = ref_of(p_self(ctx));
    if (ref) item_set_health(ctx, ref + P4B_REF_EXTRALIST, p_flt(ctx, 0, 1.0f));
}
// In-place on an existing ExtraEnchantment, else instantiated from the base form's enchantment.
// None SetItemMaxCharge(Float maxCharge)
static void fn_ObjectReference_SetItemMaxCharge(PapyrusCtx *ctx) {
    uint32_t ref = ref_of(p_self(ctx));
    if (ref) item_set_max_charge(ctx, ref + P4B_REF_EXTRALIST, G32(ref + 0x24u), p_flt(ctx, 0, 0.0f));
}

// ---- Perk (18) ----

// BGSPerk* at +0x48 (loader NNAM).
// perk GetNextPerk()
static void fn_Perk_GetNextPerk(PapyrusCtx *ctx) {
    uint32_t perk = perk_self(ctx);
    uint32_t next = perk ? G32(perk + P4B_PERK_NEXT) : 0u;
    r_form(ctx, form_is_type(next, P4B_FT_PERK) ? next : 0u);
}
// Entry-point entry whose function data is a LeveledList: TESLevItem* at +4.
// LeveledItem GetNthEntryLeveledList(Int n)
static void fn_Perk_GetNthEntryLeveledList(PapyrusCtx *ctx) {
    uint32_t fd = perk_func_data(perk_nth_entry(perk_self(ctx), p_int(ctx, 0, -1)), P4B_PERKFUNC_VT_LEVELED);
    uint32_t ll = fd ? G32(fd + 0x04u) : 0u;
    r_form(ctx, form_is_type(ll, P4B_FT_LEVITEM) ? ll : 0u);
}
// uint8 at entry+5, present on every entry class.
// Int GetNthEntryPriority(Int n)
static void fn_Perk_GetNthEntryPriority(PapyrusCtx *ctx) {
    uint32_t e = perk_nth_entry(perk_self(ctx), p_int(ctx, 0, -1));
    r_int(ctx, e ? (int32_t)MEM[e + P4B_PERKENTRY_PRIORITY] : 0);
}
// QuestPerkEntry only: TESQuest* at +8.
// Quest GetNthEntryQuest(Int n)
static void fn_Perk_GetNthEntryQuest(PapyrusCtx *ctx) {
    uint32_t e = perk_nth_entry(perk_self(ctx), p_int(ctx, 0, -1));
    uint32_t q = (e && G32(e) == P4B_PERKENTRY_VT_QUEST) ? G32(e + 0x08u) : 0u;
    r_form(ctx, form_is_type(q, P4B_FT_QUEST) ? q : 0u);
}
// uint8 at entry+4, present on every entry class.
// Int GetNthEntryRank(Int n)
static void fn_Perk_GetNthEntryRank(PapyrusCtx *ctx) {
    uint32_t e = perk_nth_entry(perk_self(ctx), p_int(ctx, 0, -1));
    r_int(ctx, e ? (int32_t)MEM[e + P4B_PERKENTRY_RANK] : 0);
}
// AbilityPerkEntry (+8) or an entry-point entry whose function data is a SpellItem (+4).
// Spell GetNthEntrySpell(Int n)
static void fn_Perk_GetNthEntrySpell(PapyrusCtx *ctx) {
    uint32_t slot = perk_spell_slot(perk_nth_entry(perk_self(ctx), p_int(ctx, 0, -1)));
    uint32_t sp = slot ? G32(slot) : 0u;
    r_form(ctx, form_is_type(sp, P4B_FT_SPELL) ? sp : 0u);
}
// QuestPerkEntry only: uint16 stage at +0xC.
// Int GetNthEntryStage(Int n)
static void fn_Perk_GetNthEntryStage(PapyrusCtx *ctx) {
    uint32_t e = perk_nth_entry(perk_self(ctx), p_int(ctx, 0, -1));
    r_int(ctx, (e && G32(e) == P4B_PERKENTRY_VT_QUEST) ? (int32_t)(G32(e + 0x0Cu) & 0xFFFFu) : 0);
}
// Entry-point entry whose function data is a Text: BSFixedString at +4.
// String GetNthEntryText(Int n)
static void fn_Perk_GetNthEntryText(PapyrusCtx *ctx) {
    uint32_t fd = perk_func_data(perk_nth_entry(perk_self(ctx), p_int(ctx, 0, -1)), P4B_PERKFUNC_VT_TEXT);
    uint32_t s = fd ? G32(fd + 0x04u) : 0u;
    r_str(ctx, valid_ptr(s) ? GSTR(s) : "");
}
// OneValue: float at +4 (i = 0); TwoValue: floats at +4 / +8 (i = 0 / 1).
// Float GetNthEntryValue(Int n, Int i)
static void fn_Perk_GetNthEntryValue(PapyrusCtx *ctx) {
    uint32_t slot = perk_value_slot(perk_nth_entry(perk_self(ctx), p_int(ctx, 0, -1)), p_int(ctx, 1, -1));
    float v = 0.0f;
    if (slot) { uint32_t bits = G32(slot); memcpy(&v, &bits, 4); }
    r_flt(ctx, v);
}
// Count of the BGSPerkEntry* tArray at +0x3C (count word at +0x44).
// Int GetNumEntries()
static void fn_Perk_GetNumEntries(PapyrusCtx *ctx) {
    uint32_t perk = perk_self(ctx);
    uint32_t count = perk ? G32(perk + P4B_PERK_NUMENTRIES) : 0u;
    r_int(ctx, (perk && valid_ptr(G32(perk + P4B_PERK_ENTRIES)) && count <= 4096u) ? (int32_t)count : 0);
}
// LeveledList function data only; the new list must be a real LeveledItem form.
// Bool SetNthEntryLeveledList(Int n, LeveledItem lList)
static void fn_Perk_SetNthEntryLeveledList(PapyrusCtx *ctx) {
    uint32_t fd = perk_func_data(perk_nth_entry(perk_self(ctx), p_int(ctx, 0, -1)), P4B_PERKFUNC_VT_LEVELED);
    uint32_t ll = p_form(ctx, 1);
    if (!fd || !form_is_type(ll, P4B_FT_LEVITEM)) { r_bool(ctx, 0); return; }
    P32(fd + 0x04u, ll);
    r_bool(ctx, 1);
}
// uint8 at entry+5; returns whether the entry exists.
// Bool SetNthEntryPriority(Int n, Int priority)
static void fn_Perk_SetNthEntryPriority(PapyrusCtx *ctx) {
    uint32_t e = perk_nth_entry(perk_self(ctx), p_int(ctx, 0, -1));
    int32_t v = p_int(ctx, 1, -1);
    if (!e || v < 0 || v > 255) { r_bool(ctx, 0); return; }
    MEM[e + P4B_PERKENTRY_PRIORITY] = (uint8_t)v;
    r_bool(ctx, 1);
}
// QuestPerkEntry only; the new quest must be a real Quest form.
// Bool SetNthEntryQuest(Int n, Quest newQuest)
static void fn_Perk_SetNthEntryQuest(PapyrusCtx *ctx) {
    uint32_t e = perk_nth_entry(perk_self(ctx), p_int(ctx, 0, -1));
    uint32_t q = p_form(ctx, 1);
    if (!e || G32(e) != P4B_PERKENTRY_VT_QUEST || !form_is_type(q, P4B_FT_QUEST)) { r_bool(ctx, 0); return; }
    P32(e + 0x08u, q);
    r_bool(ctx, 1);
}
// uint8 at entry+4; returns whether the entry exists.
// Bool SetNthEntryRank(Int n, Int rank)
static void fn_Perk_SetNthEntryRank(PapyrusCtx *ctx) {
    uint32_t e = perk_nth_entry(perk_self(ctx), p_int(ctx, 0, -1));
    int32_t v = p_int(ctx, 1, -1);
    if (!e || v < 0 || v > 255) { r_bool(ctx, 0); return; }
    MEM[e + P4B_PERKENTRY_RANK] = (uint8_t)v;
    r_bool(ctx, 1);
}
// AbilityPerkEntry or SpellItem function data; the new spell must be a real Spell form.
// Bool SetNthEntrySpell(Int n, Spell newSpell)
static void fn_Perk_SetNthEntrySpell(PapyrusCtx *ctx) {
    uint32_t slot = perk_spell_slot(perk_nth_entry(perk_self(ctx), p_int(ctx, 0, -1)));
    uint32_t sp = p_form(ctx, 1);
    if (!slot || !form_is_type(sp, P4B_FT_SPELL)) { r_bool(ctx, 0); return; }
    P32(slot, sp);
    r_bool(ctx, 1);
}
// QuestPerkEntry only; stage is a uint16 at +0xC.
// Bool SetNthEntryStage(Int n, Int stage)
static void fn_Perk_SetNthEntryStage(PapyrusCtx *ctx) {
    uint32_t e = perk_nth_entry(perk_self(ctx), p_int(ctx, 0, -1));
    int32_t stage = p_int(ctx, 1, -1);
    if (!e || G32(e) != P4B_PERKENTRY_VT_QUEST || stage < 0 || stage > 0xFFFF) { r_bool(ctx, 0); return; }
    MEM[e + 0x0Cu] = (uint8_t)((uint32_t)stage & 0xFFu);
    MEM[e + 0x0Du] = (uint8_t)(((uint32_t)stage >> 8) & 0xFFu);
    r_bool(ctx, 1);
}
// Text function data only: the BSFixedString at +4 is released and rebuilt from the new
// string, the same pair the loader (0x0054BCC0) and Form.SetName use.
// Bool SetNthEntryText(Int n, String newText)
static void fn_Perk_SetNthEntryText(PapyrusCtx *ctx) {
    uint32_t fd = perk_func_data(perk_nth_entry(perk_self(ctx), p_int(ctx, 0, -1)), P4B_PERKFUNC_VT_TEXT);
    const char *text = p_str(ctx, 1);
    if (!fd) { r_bool(ctx, 0); return; }
    if (G32(fd + 0x04u)) skse_fixed_string_release(ctx->c, fd + 0x04u);
    skse_fixed_string_init(ctx->c, fd + 0x04u, text);
    r_bool(ctx, 1);
}
// OneValue / TwoValue function data only.
// Bool SetNthEntryValue(Int n, Int i, Float value)
static void fn_Perk_SetNthEntryValue(PapyrusCtx *ctx) {
    uint32_t slot = perk_value_slot(perk_nth_entry(perk_self(ctx), p_int(ctx, 0, -1)), p_int(ctx, 1, -1));
    float v = p_flt(ctx, 2, 0.0f);
    if (!slot) { r_bool(ctx, 0); return; }
    uint32_t bits = 0;
    memcpy(&bits, &v, 4);
    P32(slot, bits);
    r_bool(ctx, 1);
}

// ---- Quest (3) ----

// Alias[] GetAliases()
static void fn_Quest_GetAliases(PapyrusCtx *ctx) {
    uint32_t q = p_self(ctx);
    uint32_t entries = form_is_type(q, P4B_FT_QUEST) ? G32(q + 0x30u) : 0u;
    uint32_t cnt = form_is_type(q, P4B_FT_QUEST) ? G32(q + 0x38u) : 0u;
    if (!valid_ptr(entries) || cnt == 0u || cnt > 1024u) {
        skse_ctx_ret_alias_arr(ctx, SKSE_CLS_ALIAS, NULL, 0u);
        return;
    }
    uint32_t out[1024];
    uint32_t n = 0u;
    for (uint32_t i = 0; i < cnt; i++) {
        uint32_t al = G32(entries + i * 4u);
        out[n++] = valid_ptr(al) ? al : 0u;
    }
    skse_ctx_ret_alias_arr(ctx, SKSE_CLS_ALIAS, out, n);
}
// The quest ID string at +0x13C (what TESQuest::GetEditorID returns).
// String GetID()
static void fn_Quest_GetID(PapyrusCtx *ctx) {
    uint32_t q = p_self(ctx);
    uint32_t s = form_is_type(q, P4B_FT_QUEST) ? G32(q + P4B_QUEST_ID) : 0u;
    r_str(ctx, valid_ptr(s) ? GSTR(s) : "");
}
// Case-insensitive match of the quest ID (+0x13C) over the DataHandler's quest array.
// global quest GetQuest(String editorId)
static void fn_Quest_GetQuest(PapyrusCtx *ctx) {
    const char *id = p_str(ctx, 0);
    uint32_t cnt = 0, forms = id[0] ? dh_forms(P4B_FT_QUEST, &cnt) : 0u;
    for (uint32_t i = 0; forms && i < cnt; i++) {
        uint32_t q = G32(forms + i * 4u);
        if (!form_is_type(q, P4B_FT_QUEST)) continue;
        uint32_t s = G32(q + P4B_QUEST_ID);
        if (valid_ptr(s) && strcasecmp(GSTR(s), id) == 0) { r_form(ctx, q); return; }
    }
    r_form(ctx, 0);
}

// ---- Race (5) ----

// raceFlags dword at +0xA0; n is a flag mask (the Race script constants are 0x1, 0x2, 0x4 ...).
// None ClearRaceFlag(Int n)
static void fn_Race_ClearRaceFlag(PapyrusCtx *ctx) {
    uint32_t race = race_self(ctx);
    uint32_t n = (uint32_t)p_int(ctx, 0, 0);
    if (race && n) P32(race + P4B_RACE_FLAGS, G32(race + P4B_RACE_FLAGS) & ~n);
}
// raceFlags dword at +0xA0; true when every bit of the mask is set (an empty mask is false).
// Bool IsRaceFlagSet(Int n)
static void fn_Race_IsRaceFlagSet(PapyrusCtx *ctx) {
    uint32_t race = race_self(ctx);
    uint32_t n = (uint32_t)p_int(ctx, 0, 0);
    r_bool(ctx, race && n && (G32(race + P4B_RACE_FLAGS) & n) == n);
}
// Male voice at +0x18C, female at +0x190. None clears the field.
// None SetDefaultVoiceType(Bool female, VoiceType voice)
static void fn_Race_SetDefaultVoiceType(PapyrusCtx *ctx) {
    uint32_t race = race_self(ctx);
    int female = p_bool(ctx, 0, 0);
    uint32_t voice = p_form(ctx, 1);
    if (race && (voice == 0u || form_is_type(voice, P4B_FT_VOICETYPE))) {
        P32(race + (female ? P4B_RACE_VOICE_FEMALE : P4B_RACE_VOICE_MALE), voice);
    }
}
// raceFlags dword at +0xA0; n is a flag mask.
// None SetRaceFlag(Int n)
static void fn_Race_SetRaceFlag(PapyrusCtx *ctx) {
    uint32_t race = race_self(ctx);
    uint32_t n = (uint32_t)p_int(ctx, 0, 0);
    if (race && n) P32(race + P4B_RACE_FLAGS, G32(race + P4B_RACE_FLAGS) | n);
}
// BGSSkinForm.skin at +0x34. None clears the field.
// None SetSkin(Armor skin)
static void fn_Race_SetSkin(PapyrusCtx *ctx) {
    uint32_t race = race_self(ctx);
    uint32_t skin = p_form(ctx, 0);
    if (race && (skin == 0u || form_is_type(skin, P4B_FT_ARMOR))) P32(race + P4B_RACE_SKIN, skin);
}

// ---- SpawnerTask (4) ----

#define P4B_SPAWN_TASKS 16
#define P4B_SPAWN_ITEMS 64
struct SpawnItem {
    uint32_t form, target;
    float pos[3], rot[3];
    int32_t count;
    int force_persist, init_disabled;
};
struct SpawnTask {
    int in_use, count;
    struct SpawnItem items[P4B_SPAWN_ITEMS];
};
static struct SpawnTask g_spawn_tasks[P4B_SPAWN_TASKS];

// global None AddSpawn(Int handle, Form formToPlace, ObjectReference target, Float[] positionOffset, Float[] rotation, Int count, Bool bForcePersist, Bool bInitiallyDisabled)
static void fn_SpawnerTask_AddSpawn(PapyrusCtx *ctx) {
    int32_t h = p_int(ctx, 0, 0);
    if (h < 1 || h > P4B_SPAWN_TASKS) return;
    struct SpawnTask *t = &g_spawn_tasks[h - 1];
    if (!t->in_use || t->count >= P4B_SPAWN_ITEMS) return;
    uint32_t form = p_form(ctx, 1);
    uint32_t target = ref_of(p_form(ctx, 2));
    int32_t cnt = p_int(ctx, 5, 1);
    if (!valid_ptr(form) || !target || cnt <= 0) return;
    struct SpawnItem *it = &t->items[t->count++];
    memset(it, 0, sizeof(*it));
    it->form = form;
    it->target = target;
    it->count = cnt > 256 ? 256 : cnt;
    it->force_persist = p_bool(ctx, 6, 0);
    it->init_disabled = p_bool(ctx, 7, 0);
    uint32_t p_len = 0, p_arr = skse_ctx_arr(ctx, 3, &p_len);
    for (uint32_t i = 0; i < 3 && p_arr && i < p_len; i++) it->pos[i] = skse_arr_float(p_arr, i, 0.0f);
    uint32_t r_len = 0, r_arr = skse_ctx_arr(ctx, 4, &r_len);
    for (uint32_t i = 0; i < 3 && r_arr && i < r_len; i++) it->rot[i] = skse_arr_float(r_arr, i, 0.0f);
}
// global None Cancel(Int handle)
static void fn_SpawnerTask_Cancel(PapyrusCtx *ctx) {
    int32_t h = p_int(ctx, 0, 0);
    if (h >= 1 && h <= P4B_SPAWN_TASKS) g_spawn_tasks[h - 1].in_use = 0;
}
// global Int Create()
static void fn_SpawnerTask_Create(PapyrusCtx *ctx) {
    for (int i = 0; i < P4B_SPAWN_TASKS; i++) {
        if (!g_spawn_tasks[i].in_use) {
            memset(&g_spawn_tasks[i], 0, sizeof(g_spawn_tasks[i]));
            g_spawn_tasks[i].in_use = 1;
            r_int(ctx, i + 1);
            return;
        }
    }
    r_int(ctx, 0);
}
// global ObjectReference[] Run(Int handle)
static void fn_SpawnerTask_Run(PapyrusCtx *ctx) {
    int32_t h = p_int(ctx, 0, 0);
    if (h < 1 || h > P4B_SPAWN_TASKS || !g_spawn_tasks[h - 1].in_use) {
        skse_ctx_ret_form_arr(ctx, 0x3Du, NULL, 0);
        return;
    }
    struct SpawnTask task = g_spawn_tasks[h - 1];
    g_spawn_tasks[h - 1].in_use = 0;
    uint32_t dh = G32(TESV_DATAHANDLER_PTR);
    if (!valid_ptr(dh)) { skse_ctx_ret_form_arr(ctx, 0x3Du, NULL, 0); return; }
    uint32_t scratch = gmalloc(32u);
    if (!scratch) { skse_ctx_ret_form_arr(ctx, 0x3Du, NULL, 0); return; }
    uint32_t out[1024];
    uint32_t n_out = 0u;
    const float deg2rad = 3.14159265358979323846f / 180.0f;
    for (int i = 0; i < task.count && n_out < 1024u; i++) {
        const struct SpawnItem *it = &task.items[i];
        uint32_t cell = G32(it->target + 0x40u);
        uint32_t ws = skse_call_thiscall(ctx->c, P4B_REF_GETWORLDSPACE, it->target, 0, NULL);
        for (int k = 0; k < 3; k++) {
            float tp = 0.0f, tr = 0.0f;
            uint32_t pb = G32(it->target + 0x34u + (uint32_t)k * 4u);
            uint32_t rb = G32(it->target + 0x28u + (uint32_t)k * 4u);
            memcpy(&tp, &pb, 4);
            memcpy(&tr, &rb, 4);
            P32(scratch + 4u + (uint32_t)k * 4u, float_bits(tp + it->pos[k]));
            P32(scratch + 16u + (uint32_t)k * 4u, float_bits(tr + it->rot[k] * deg2rad));
        }
        for (int c = 0; c < it->count && n_out < 1024u; c++) {
            P32(scratch, 0u);
            uint32_t args[11] = {
                scratch, it->form, scratch + 4u, scratch + 16u, cell, ws,
                0u, 0u, 0u, it->force_persist ? 1u : 0u, 1u
            };
            uint32_t hptr = skse_call_thiscall(ctx->c, P4B_DH_CREATE_REF_AT_LOC, dh, 11, args);
            uint32_t ref_h = valid_ptr(hptr) ? G32(hptr) : G32(scratch);
            if (ref_h == G32(P4B_NULL_REF_HANDLE)) ref_h = 0u;
            uint32_t spawned = ref_from_handle(ctx, ref_h);
            if (spawned) {
                if (it->init_disabled) skse_call_vtable(ctx->c, spawned, P4B_REF_VT_DISABLE, 0, NULL);
                out[n_out++] = spawned;
            }
        }
    }
    gfree(scratch);
    skse_ctx_ret_form_arr(ctx, 0x3Du, out, n_out);
}

// ---- UICallback (4) ----

// global None PushBoolA(Int handle, Bool[] args)
static void fn_UICallback_PushBoolA(PapyrusCtx *ctx) { uicallback_push_array(ctx, SKSE_ARG_BOOL); }
// global None PushFloatA(Int handle, Float[] args)
static void fn_UICallback_PushFloatA(PapyrusCtx *ctx) { uicallback_push_array(ctx, SKSE_ARG_FLOAT); }
// global None PushIntA(Int handle, Int[] args)
static void fn_UICallback_PushIntA(PapyrusCtx *ctx) { uicallback_push_array(ctx, SKSE_ARG_INT); }
// global None PushStringA(Int handle, String[] args)
static void fn_UICallback_PushStringA(PapyrusCtx *ctx) { uicallback_push_array(ctx, SKSE_ARG_STRING); }

// ---- Utility (2) ----

// Element type is the VM's own "Alias" class info; `fill` is copied VMValue-to-VMValue
// (never packed), so a None fill gives a None-filled Alias[] of `size`.
// global Alias[] CreateAliasArray(Int size, Alias fill)
static void fn_Utility_CreateAliasArray(PapyrusCtx *ctx) {
    alias_array_return(ctx, skse_get_class_type_info(ctx->c, ctx->reg, "Alias"), 0u, 0u,
                       p_int(ctx, 0, 0), skse_ctx_raw_arg(ctx, 1));
}
// Same shape as resize_typed_array() in skse_papyrus.c (element type taken from the
// source array when it has one), plus the SKSE contract that new slots get `fill`.
// global Alias[] ResizeAliasArray(Alias[] source, Int size, Alias fill)
static void fn_Utility_ResizeAliasArray(PapyrusCtx *ctx) {
    uint32_t old_len = 0;
    uint32_t src = skse_ctx_arr(ctx, 0, &old_len);
    uint32_t src_v = skse_ctx_raw_arg(ctx, 0);
    uint32_t src_t = (src && valid_ptr(src_v)) ? G32(src_v) : 0u;
    uint32_t ti = (src_t >= 0x10u && (src_t & 1u)) ? (src_t & ~1u)
                                                   : skse_get_class_type_info(ctx->c, ctx->reg, "Alias");
    alias_array_return(ctx, ti, src, old_len, p_int(ctx, 1, 0), skse_ctx_raw_arg(ctx, 2));
}

// ---- WornObject (14) ----

// global None CreateEnchantment(Actor akActor, Int handSlot, Int slotMask, Float maxCharge, MagicEffect[] effects, Float[] magnitudes, Int[] areas, Int[] durations)
static void fn_WornObject_CreateEnchantment(PapyrusCtx *ctx) {
    uint32_t base = 0u;
    uint32_t list = worn_extra_list(ctx, p_form(ctx, 0), p_int(ctx, 1, -1), (uint32_t)p_int(ctx, 2, 0), &base);
    if (!list || !base) return;
    create_enchantment_on_list(ctx, base, list, p_flt(ctx, 3, 0.0f), 4, 5, 6, 7);
}
// global String GetDisplayName(Actor akActor, Int handSlot, Int slotMask)
static void fn_WornObject_GetDisplayName(PapyrusCtx *ctx) {
    uint32_t base = 0u;
    uint32_t list = worn_extra_list(ctx, p_form(ctx, 0), p_int(ctx, 1, -1), (uint32_t)p_int(ctx, 2, 0), &base);
    r_str(ctx, list ? list_get_display_name(ctx, list, base) : "");
}
// Worn instance picked by worn_extra_list(); ExtraEnchantment else the base form's.
// global Enchantment GetEnchantment(Actor akActor, Int handSlot, Int slotMask)
static void fn_WornObject_GetEnchantment(PapyrusCtx *ctx) {
    uint32_t base = 0u;
    uint32_t list = worn_extra_list(ctx, p_form(ctx, 0), p_int(ctx, 1, -1), (uint32_t)p_int(ctx, 2, 0), &base);
    r_form(ctx, list ? item_enchantment(ctx, list, base) : 0u);
}
// Worn instance picked by worn_extra_list(); ExtraCharge, or full when enchanted without one.
// global Float GetItemCharge(Actor akActor, Int handSlot, Int slotMask)
static void fn_WornObject_GetItemCharge(PapyrusCtx *ctx) {
    uint32_t base = 0u;
    uint32_t list = worn_extra_list(ctx, p_form(ctx, 0), p_int(ctx, 1, -1), (uint32_t)p_int(ctx, 2, 0), &base);
    r_flt(ctx, list ? item_charge(ctx, list, base) : 0.0f);
}
// Worn instance picked by worn_extra_list(); same rule as vanilla ObjectReference.GetItemHealthPercent.
// global Float GetItemHealthPercent(Actor akActor, Int handSlot, Int slotMask)
static void fn_WornObject_GetItemHealthPercent(PapyrusCtx *ctx) {
    uint32_t base = 0u;
    uint32_t list = worn_extra_list(ctx, p_form(ctx, 0), p_int(ctx, 1, -1), (uint32_t)p_int(ctx, 2, 0), &base);
    r_flt(ctx, list ? item_health_percent(ctx, list) : 0.0f);
}
// Worn instance picked by worn_extra_list(); ExtraEnchantment max charge else base amount.
// global Float GetItemMaxCharge(Actor akActor, Int handSlot, Int slotMask)
static void fn_WornObject_GetItemMaxCharge(PapyrusCtx *ctx) {
    uint32_t base = 0u;
    uint32_t list = worn_extra_list(ctx, p_form(ctx, 0), p_int(ctx, 1, -1), (uint32_t)p_int(ctx, 2, 0), &base);
    r_flt(ctx, list ? item_max_charge(ctx, list, base) : 0.0f);
}
// global ReferenceAlias GetNthReferenceAlias(Actor akActor, Int handSlot, Int slotMask, Int n)
static void fn_WornObject_GetNthReferenceAlias(PapyrusCtx *ctx) {
    uint32_t list = worn_extra_list(ctx, p_form(ctx, 0), p_int(ctx, 1, -1), (uint32_t)p_int(ctx, 2, 0), NULL);
    int32_t n = p_int(ctx, 3, -1);
    uint32_t out[256];
    uint32_t cnt = list ? ref_collect_aliases(ctx, list, out, 256u) : 0u;
    skse_ctx_ret_refalias(ctx, (n >= 0 && (uint32_t)n < cnt) ? out[(uint32_t)n] : 0u);
}
// global Int GetNumReferenceAliases(Actor akActor, Int handSlot, Int slotMask)
static void fn_WornObject_GetNumReferenceAliases(PapyrusCtx *ctx) {
    uint32_t list = worn_extra_list(ctx, p_form(ctx, 0), p_int(ctx, 1, -1), (uint32_t)p_int(ctx, 2, 0), NULL);
    uint32_t out[256];
    r_int(ctx, list ? (int32_t)ref_collect_aliases(ctx, list, out, 256u) : 0);
}
// Worn instance picked by worn_extra_list(); ExtraPoison.
// global Potion GetPoison(Actor akActor, Int handSlot, Int slotMask)
static void fn_WornObject_GetPoison(PapyrusCtx *ctx) {
    uint32_t base = 0u;
    uint32_t list = worn_extra_list(ctx, p_form(ctx, 0), p_int(ctx, 1, -1), (uint32_t)p_int(ctx, 2, 0), &base);
    r_form(ctx, list ? item_poison(ctx, list) : 0u);
}
// global ReferenceAlias[] GetReferenceAliases(Actor akActor, Int handSlot, Int slotMask)
static void fn_WornObject_GetReferenceAliases(PapyrusCtx *ctx) {
    uint32_t list = worn_extra_list(ctx, p_form(ctx, 0), p_int(ctx, 1, -1), (uint32_t)p_int(ctx, 2, 0), NULL);
    uint32_t out[256];
    uint32_t cnt = list ? ref_collect_aliases(ctx, list, out, 256u) : 0u;
    skse_ctx_ret_alias_arr(ctx, SKSE_CLS_REFERENCEALIAS, out, cnt);
}
// global Bool SetDisplayName(Actor akActor, Int handSlot, Int slotMask, String name, Bool force)
static void fn_WornObject_SetDisplayName(PapyrusCtx *ctx) {
    uint32_t list = worn_extra_list(ctx, p_form(ctx, 0), p_int(ctx, 1, -1), (uint32_t)p_int(ctx, 2, 0), NULL);
    r_bool(ctx, list ? list_set_display_name(ctx, list, p_str(ctx, 3), p_bool(ctx, 4, 0)) : 0);
}
// Worn instance picked by worn_extra_list(); engine SetExtraEnchantment with a real Enchantment.
// global None SetEnchantment(Actor akActor, Int handSlot, Int slotMask, Enchantment source, Float maxCharge)
static void fn_WornObject_SetEnchantment(PapyrusCtx *ctx) {
    uint32_t base = 0u;
    uint32_t list = worn_extra_list(ctx, p_form(ctx, 0), p_int(ctx, 1, -1), (uint32_t)p_int(ctx, 2, 0), &base);
    if (list) item_set_enchantment(ctx, list, p_form(ctx, 3), p_flt(ctx, 4, 0.0f));
}
// Worn instance picked by worn_extra_list(); engine SetExtraHealth (-1.0 removes the extra).
// global None SetItemHealthPercent(Actor akActor, Int handSlot, Int slotMask, Float health)
static void fn_WornObject_SetItemHealthPercent(PapyrusCtx *ctx) {
    uint32_t base = 0u;
    uint32_t list = worn_extra_list(ctx, p_form(ctx, 0), p_int(ctx, 1, -1), (uint32_t)p_int(ctx, 2, 0), &base);
    if (list) item_set_health(ctx, list, p_flt(ctx, 3, 1.0f));
}
// Worn instance picked by worn_extra_list(); same rule as ObjectReference.SetItemMaxCharge.
// global None SetItemMaxCharge(Actor akActor, Int handSlot, Int slotMask, Float maxCharge)
static void fn_WornObject_SetItemMaxCharge(PapyrusCtx *ctx) {
    uint32_t base = 0u;
    uint32_t list = worn_extra_list(ctx, p_form(ctx, 0), p_int(ctx, 1, -1), (uint32_t)p_int(ctx, 2, 0), &base);
    if (list) item_set_max_charge(ctx, list, base, p_flt(ctx, 3, 0.0f));
}
void skse_register_phase4b_papyrus(CPU *c, uint32_t reg) {
    { // ---- ActiveMagicEffect (5) ----
        reg_pfn(c, reg, "ActiveMagicEffect", "GetDuration", 0, SKSE_VM_FLOAT, 0, NULL, fn_ActiveMagicEffect_GetDuration);
        reg_pfn(c, reg, "ActiveMagicEffect", "GetMagnitude", 0, SKSE_VM_FLOAT, 0, NULL, fn_ActiveMagicEffect_GetMagnitude);
        reg_pfn(c, reg, "ActiveMagicEffect", "GetTimeElapsed", 0, SKSE_VM_FLOAT, 0, NULL, fn_ActiveMagicEffect_GetTimeElapsed);
        reg_pfn(c, reg, "ActiveMagicEffect", "RegisterForNiNodeUpdate", 0, SKSE_VM_NONE, 0, NULL, fn_ActiveMagicEffect_RegisterForNiNodeUpdate);
        reg_pfn(c, reg, "ActiveMagicEffect", "UnregisterForNiNodeUpdate", 0, SKSE_VM_NONE, 0, NULL, fn_ActiveMagicEffect_UnregisterForNiNodeUpdate);
    }
    { // ---- Actor (16) ----
        uint32_t a_F_i_b[] = { SKSE_TYPE_FORM_MARKER, SKSE_VM_INT, SKSE_VM_BOOL };
        uint32_t a_F_i_b_b[] = { SKSE_TYPE_FORM_MARKER, SKSE_VM_INT, SKSE_VM_BOOL, SKSE_VM_BOOL };
        uint32_t a_F_i_i_b_b[] = { SKSE_TYPE_FORM_MARKER, SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_BOOL, SKSE_VM_BOOL };
        uint32_t a_f[] = { SKSE_VM_FLOAT };
        uint32_t a_i[] = { SKSE_VM_INT };
        uint32_t a_i_f[] = { SKSE_VM_INT, SKSE_VM_FLOAT };
        uint32_t a_i_i[] = { SKSE_VM_INT, SKSE_VM_INT };
        uint32_t a_t0c[] = { SKSE_TYPE_TYPED_MARKER(0x0C) };
        uint32_t a_t0c_t0c[] = { SKSE_TYPE_TYPED_MARKER(0x0C), SKSE_TYPE_TYPED_MARKER(0x0C) };
        reg_pfn(c, reg, "Actor", "ChangeHeadPart", 0, SKSE_VM_NONE, 1, a_t0c, fn_Actor_ChangeHeadPart);
        reg_pfn(c, reg, "Actor", "EquipItemById", 0, SKSE_VM_NONE, 5, a_F_i_i_b_b, fn_Actor_EquipItemById);
        reg_pfn(c, reg, "Actor", "EquipItemEx", 0, SKSE_VM_NONE, 4, a_F_i_b_b, fn_Actor_EquipItemEx);
        reg_pfn(c, reg, "Actor", "GetEquippedItemId", 0, SKSE_VM_INT, 1, a_i, fn_Actor_GetEquippedItemId);
        reg_pfn(c, reg, "Actor", "GetEquippedObject", 0, SKSE_TYPE_FORM_MARKER, 1, a_i, fn_Actor_GetEquippedObject);
        reg_pfn(c, reg, "Actor", "GetFactions", 0, SKSE_TYPE_TYPED_ARR_MARKER(0x0B), 2, a_i_i, fn_Actor_GetFactions);
        reg_pfn(c, reg, "Actor", "GetFurnitureReference", 0, SKSE_TYPE_TYPED_MARKER(0x3D), 0, NULL, fn_Actor_GetFurnitureReference);
        reg_pfn(c, reg, "Actor", "GetWornItemId", 0, SKSE_VM_INT, 1, a_i, fn_Actor_GetWornItemId);
        reg_pfn(c, reg, "Actor", "IsAIEnabled", 0, SKSE_VM_BOOL, 0, NULL, fn_Actor_IsAIEnabled);
        reg_pfn(c, reg, "Actor", "ReplaceHeadPart", 0, SKSE_VM_NONE, 2, a_t0c_t0c, fn_Actor_ReplaceHeadPart);
        reg_pfn(c, reg, "Actor", "ResetAI", 0, SKSE_VM_NONE, 0, NULL, fn_Actor_ResetAI);
        reg_pfn(c, reg, "Actor", "SetExpressionModifier", 0, SKSE_VM_NONE, 2, a_i_f, fn_Actor_SetExpressionModifier);
        reg_pfn(c, reg, "Actor", "SetExpressionPhoneme", 0, SKSE_VM_NONE, 2, a_i_f, fn_Actor_SetExpressionPhoneme);
        reg_pfn(c, reg, "Actor", "SheatheWeapon", 0, SKSE_VM_NONE, 0, NULL, fn_Actor_SheatheWeapon);
        reg_pfn(c, reg, "Actor", "UnequipItemEx", 0, SKSE_VM_NONE, 3, a_F_i_b, fn_Actor_UnequipItemEx);
        reg_pfn(c, reg, "Actor", "UpdateWeight", 0, SKSE_VM_NONE, 1, a_f, fn_Actor_UpdateWeight);
    }
    { // ---- ActorBase (23) ----
        uint32_t a_f_i[] = { SKSE_VM_FLOAT, SKSE_VM_INT };
        uint32_t a_i[] = { SKSE_VM_INT };
        uint32_t a_i_i[] = { SKSE_VM_INT, SKSE_VM_INT };
        uint32_t a_t07[] = { SKSE_TYPE_TYPED_MARKER(0x07) };
        uint32_t a_t0a[] = { SKSE_TYPE_TYPED_MARKER(0x0A) };
        uint32_t a_t0c_i[] = { SKSE_TYPE_TYPED_MARKER(0x0C), SKSE_VM_INT };
        uint32_t a_t1a[] = { SKSE_TYPE_TYPED_MARKER(0x1A) };
        uint32_t a_t50[] = { SKSE_TYPE_TYPED_MARKER(0x50) };
        uint32_t a_t62[] = { SKSE_TYPE_TYPED_MARKER(0x62) };
        uint32_t a_t85[] = { SKSE_TYPE_TYPED_MARKER(0x85) };
        reg_pfn(c, reg, "ActorBase", "GetFaceMorph", 0, SKSE_VM_FLOAT, 1, a_i, fn_ActorBase_GetFaceMorph);
        reg_pfn(c, reg, "ActorBase", "GetFacePreset", 0, SKSE_VM_INT, 1, a_i, fn_ActorBase_GetFacePreset);
        reg_pfn(c, reg, "ActorBase", "GetFaceTextureSet", 0, SKSE_TYPE_TYPED_MARKER(0x07), 0, NULL, fn_ActorBase_GetFaceTextureSet);
        reg_pfn(c, reg, "ActorBase", "GetHairColor", 0, SKSE_TYPE_TYPED_MARKER(0x85), 0, NULL, fn_ActorBase_GetHairColor);
        reg_pfn(c, reg, "ActorBase", "GetIndexOfHeadPartByType", 0, SKSE_VM_INT, 1, a_i, fn_ActorBase_GetIndexOfHeadPartByType);
        reg_pfn(c, reg, "ActorBase", "GetIndexOfOverlayHeadPartByType", 0, SKSE_VM_INT, 1, a_i, fn_ActorBase_GetIndexOfOverlayHeadPartByType);
        reg_pfn(c, reg, "ActorBase", "GetNthHeadPart", 0, SKSE_TYPE_TYPED_MARKER(0x0C), 1, a_i, fn_ActorBase_GetNthHeadPart);
        reg_pfn(c, reg, "ActorBase", "GetNthOverlayHeadPart", 0, SKSE_TYPE_TYPED_MARKER(0x0C), 1, a_i, fn_ActorBase_GetNthOverlayHeadPart);
        reg_pfn(c, reg, "ActorBase", "GetNumHeadParts", 0, SKSE_VM_INT, 0, NULL, fn_ActorBase_GetNumHeadParts);
        reg_pfn(c, reg, "ActorBase", "GetNumOverlayHeadParts", 0, SKSE_VM_INT, 0, NULL, fn_ActorBase_GetNumOverlayHeadParts);
        reg_pfn(c, reg, "ActorBase", "GetSkinFar", 0, SKSE_TYPE_TYPED_MARKER(0x1A), 0, NULL, fn_ActorBase_GetSkinFar);
        reg_pfn(c, reg, "ActorBase", "GetTemplate", 0, SKSE_TYPE_TYPED_MARKER(0x2B), 0, NULL, fn_ActorBase_GetTemplate);
        reg_pfn(c, reg, "ActorBase", "GetVoiceType", 0, SKSE_TYPE_TYPED_MARKER(0x62), 0, NULL, fn_ActorBase_GetVoiceType);
        reg_pfn(c, reg, "ActorBase", "SetClass", 0, SKSE_VM_NONE, 1, a_t0a, fn_ActorBase_SetClass);
        reg_pfn(c, reg, "ActorBase", "SetCombatStyle", 0, SKSE_VM_NONE, 1, a_t50, fn_ActorBase_SetCombatStyle);
        reg_pfn(c, reg, "ActorBase", "SetFaceMorph", 0, SKSE_VM_NONE, 2, a_f_i, fn_ActorBase_SetFaceMorph);
        reg_pfn(c, reg, "ActorBase", "SetFacePreset", 0, SKSE_VM_NONE, 2, a_i_i, fn_ActorBase_SetFacePreset);
        reg_pfn(c, reg, "ActorBase", "SetFaceTextureSet", 0, SKSE_VM_NONE, 1, a_t07, fn_ActorBase_SetFaceTextureSet);
        reg_pfn(c, reg, "ActorBase", "SetHairColor", 0, SKSE_VM_NONE, 1, a_t85, fn_ActorBase_SetHairColor);
        reg_pfn(c, reg, "ActorBase", "SetNthHeadPart", 0, SKSE_VM_NONE, 2, a_t0c_i, fn_ActorBase_SetNthHeadPart);
        reg_pfn(c, reg, "ActorBase", "SetSkin", 0, SKSE_VM_NONE, 1, a_t1a, fn_ActorBase_SetSkin);
        reg_pfn(c, reg, "ActorBase", "SetSkinFar", 0, SKSE_VM_NONE, 1, a_t1a, fn_ActorBase_SetSkinFar);
        reg_pfn(c, reg, "ActorBase", "SetVoiceType", 0, SKSE_VM_NONE, 1, a_t62, fn_ActorBase_SetVoiceType);
    }
    { // ---- Alias (4) ----
        reg_pfn(c, reg, "Alias", "GetID", 0, SKSE_VM_INT, 0, NULL, fn_Alias_GetID);
        reg_pfn(c, reg, "Alias", "GetName", 0, SKSE_VM_STRING, 0, NULL, fn_Alias_GetName);
        reg_pfn(c, reg, "Alias", "RegisterForNiNodeUpdate", 0, SKSE_VM_NONE, 0, NULL, fn_Alias_RegisterForNiNodeUpdate);
        reg_pfn(c, reg, "Alias", "UnregisterForNiNodeUpdate", 0, SKSE_VM_NONE, 0, NULL, fn_Alias_UnregisterForNiNodeUpdate);
    }
    { // ---- DefaultObjectManager (2) ----
        uint32_t a_s[] = { SKSE_VM_STRING };
        uint32_t a_s_F[] = { SKSE_VM_STRING, SKSE_TYPE_FORM_MARKER };
        reg_pfn(c, reg, "DefaultObjectManager", "GetForm", 0, SKSE_TYPE_FORM_MARKER, 1, a_s, fn_DefaultObjectManager_GetForm);
        reg_pfn(c, reg, "DefaultObjectManager", "SetForm", 0, SKSE_VM_NONE, 2, a_s_F, fn_DefaultObjectManager_SetForm);
    }
    { // ---- Game (25) ----
        uint32_t a_i[] = { SKSE_VM_INT };
        uint32_t a_i_i[] = { SKSE_VM_INT, SKSE_VM_INT };
        uint32_t a_i_i_i[] = { SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_INT };
        uint32_t a_s[] = { SKSE_VM_STRING };
        uint32_t a_s_i[] = { SKSE_VM_STRING, SKSE_VM_INT };
        uint32_t a_s_i_i[] = { SKSE_VM_STRING, SKSE_VM_INT, SKSE_VM_INT };
        uint32_t a_t3e[] = { SKSE_TYPE_TYPED_MARKER(0x3E) };
        reg_pfn(c, reg, "Game", "GetCurrentConsoleRef", 1, SKSE_TYPE_TYPED_MARKER(0x3D), 0, NULL, fn_Game_GetCurrentConsoleRef);
        reg_pfn(c, reg, "Game", "GetCurrentCrosshairRef", 1, SKSE_TYPE_TYPED_MARKER(0x3D), 0, NULL, fn_Game_GetCurrentCrosshairRef);
        reg_pfn(c, reg, "Game", "GetDialogueTarget", 1, SKSE_TYPE_TYPED_MARKER(0x3D), 0, NULL, fn_Game_GetDialogueTarget);
        reg_pfn(c, reg, "Game", "GetHotkeyBoundObject", 1, SKSE_TYPE_FORM_MARKER, 1, a_i, fn_Game_GetHotkeyBoundObject);
        reg_pfn(c, reg, "Game", "GetNthTintMaskColor", 1, SKSE_VM_INT, 1, a_i, fn_Game_GetNthTintMaskColor);
        reg_pfn(c, reg, "Game", "GetNthTintMaskTexturePath", 1, SKSE_VM_STRING, 1, a_i, fn_Game_GetNthTintMaskTexturePath);
        reg_pfn(c, reg, "Game", "GetNthTintMaskType", 1, SKSE_VM_INT, 1, a_i, fn_Game_GetNthTintMaskType);
        reg_pfn(c, reg, "Game", "GetNumTintMasks", 1, SKSE_VM_INT, 0, NULL, fn_Game_GetNumTintMasks);
        reg_pfn(c, reg, "Game", "GetNumTintsByType", 1, SKSE_VM_INT, 1, a_i, fn_Game_GetNumTintsByType);
        reg_pfn(c, reg, "Game", "GetTintMaskColor", 1, SKSE_VM_INT, 2, a_i_i, fn_Game_GetTintMaskColor);
        reg_pfn(c, reg, "Game", "GetTintMaskTexturePath", 1, SKSE_VM_STRING, 2, a_i_i, fn_Game_GetTintMaskTexturePath);
        reg_pfn(c, reg, "Game", "LoadGame", 1, SKSE_VM_NONE, 1, a_s, fn_Game_LoadGame);
        reg_pfn(c, reg, "Game", "SaveGame", 1, SKSE_VM_NONE, 1, a_s, fn_Game_SaveGame);
        reg_pfn(c, reg, "Game", "SetMiscStat", 1, SKSE_VM_NONE, 2, a_s_i, fn_Game_SetMiscStat);
        reg_pfn(c, reg, "Game", "SetNthTintMaskColor", 1, SKSE_VM_NONE, 2, a_i_i, fn_Game_SetNthTintMaskColor);
        reg_pfn(c, reg, "Game", "SetNthTintMaskTexturePath", 1, SKSE_VM_NONE, 2, a_s_i, fn_Game_SetNthTintMaskTexturePath);
        reg_pfn(c, reg, "Game", "SetPlayerLevel", 1, SKSE_VM_NONE, 1, a_i, fn_Game_SetPlayerLevel);
        reg_pfn(c, reg, "Game", "SetPlayersLastRiddenHorse", 1, SKSE_VM_NONE, 1, a_t3e, fn_Game_SetPlayersLastRiddenHorse);
        reg_pfn(c, reg, "Game", "SetTintMaskColor", 1, SKSE_VM_NONE, 3, a_i_i_i, fn_Game_SetTintMaskColor);
        reg_pfn(c, reg, "Game", "SetTintMaskTexturePath", 1, SKSE_VM_NONE, 3, a_s_i_i, fn_Game_SetTintMaskTexturePath);
        reg_pfn(c, reg, "Game", "UnbindObjectHotkey", 1, SKSE_VM_NONE, 1, a_i, fn_Game_UnbindObjectHotkey);
        reg_pfn(c, reg, "Game", "UpdateHairColor", 1, SKSE_VM_NONE, 0, NULL, fn_Game_UpdateHairColor);
        reg_pfn(c, reg, "Game", "UpdateThirdPerson", 1, SKSE_VM_NONE, 0, NULL, fn_Game_UpdateThirdPerson);
        reg_pfn(c, reg, "Game", "UpdateTintMaskColors", 1, SKSE_VM_NONE, 0, NULL, fn_Game_UpdateTintMaskColors);
    }
    { // ---- GameData (9) ----
        uint32_t a_s_t04a[] = { SKSE_VM_STRING, SKSE_TYPE_TYPED_ARR_MARKER(0x04) };
        uint32_t a_s_t04a_b[] = { SKSE_VM_STRING, SKSE_TYPE_TYPED_ARR_MARKER(0x04), SKSE_VM_BOOL };
        uint32_t a_s_t04a_b_b_b[] = { SKSE_VM_STRING, SKSE_TYPE_TYPED_ARR_MARKER(0x04), SKSE_VM_BOOL, SKSE_VM_BOOL, SKSE_VM_BOOL };
        uint32_t a_s_t04a_b_b_b_b_b[] = { SKSE_VM_STRING, SKSE_TYPE_TYPED_ARR_MARKER(0x04), SKSE_VM_BOOL, SKSE_VM_BOOL, SKSE_VM_BOOL, SKSE_VM_BOOL, SKSE_VM_BOOL };
        uint32_t a_s_t04a_b_b_b_b_i[] = { SKSE_VM_STRING, SKSE_TYPE_TYPED_ARR_MARKER(0x04), SKSE_VM_BOOL, SKSE_VM_BOOL, SKSE_VM_BOOL, SKSE_VM_BOOL, SKSE_VM_INT };
        reg_pfn(c, reg, "GameData", "GetAllAmmo", 1, SKSE_TYPE_FORM_ARR_MARKER, 3, a_s_t04a_b, fn_GameData_GetAllAmmo);
        reg_pfn(c, reg, "GameData", "GetAllArmor", 1, SKSE_TYPE_FORM_ARR_MARKER, 7, a_s_t04a_b_b_b_b_b, fn_GameData_GetAllArmor);
        reg_pfn(c, reg, "GameData", "GetAllBooks", 1, SKSE_TYPE_FORM_ARR_MARKER, 5, a_s_t04a_b_b_b, fn_GameData_GetAllBooks);
        reg_pfn(c, reg, "GameData", "GetAllIngredients", 1, SKSE_TYPE_FORM_ARR_MARKER, 2, a_s_t04a, fn_GameData_GetAllIngredients);
        reg_pfn(c, reg, "GameData", "GetAllKeys", 1, SKSE_TYPE_FORM_ARR_MARKER, 2, a_s_t04a, fn_GameData_GetAllKeys);
        reg_pfn(c, reg, "GameData", "GetAllMiscItems", 1, SKSE_TYPE_FORM_ARR_MARKER, 2, a_s_t04a, fn_GameData_GetAllMiscItems);
        reg_pfn(c, reg, "GameData", "GetAllPotions", 1, SKSE_TYPE_FORM_ARR_MARKER, 5, a_s_t04a_b_b_b, fn_GameData_GetAllPotions);
        reg_pfn(c, reg, "GameData", "GetAllScrolls", 1, SKSE_TYPE_FORM_ARR_MARKER, 2, a_s_t04a, fn_GameData_GetAllScrolls);
        reg_pfn(c, reg, "GameData", "GetAllWeapons", 1, SKSE_TYPE_FORM_ARR_MARKER, 7, a_s_t04a_b_b_b_b_i, fn_GameData_GetAllWeapons);
    }
    { // ---- Math (1) ----
        uint32_t a_f[] = { SKSE_VM_FLOAT };
        reg_pfn(c, reg, "Math", "Log", 1, SKSE_VM_FLOAT, 1, a_f, fn_Math_Log);
    }
    { // ---- ObjectReference (17) ----
        uint32_t a_f[] = { SKSE_VM_FLOAT };
        uint32_t a_f_t12a_fa_ia_ia[] = { SKSE_VM_FLOAT, SKSE_TYPE_TYPED_ARR_MARKER(0x12), SKSE_VM_FLOAT_ARR, SKSE_VM_INT_ARR, SKSE_VM_INT_ARR };
        uint32_t a_i[] = { SKSE_VM_INT };
        uint32_t a_s_b[] = { SKSE_VM_STRING, SKSE_VM_BOOL };
        uint32_t a_t15_f[] = { SKSE_TYPE_TYPED_MARKER(0x15), SKSE_VM_FLOAT };
        uint32_t a_t5b[] = { SKSE_TYPE_TYPED_MARKER(0x5B) };
        reg_pfn(c, reg, "ObjectReference", "CreateEnchantment", 0, SKSE_VM_NONE, 5, a_f_t12a_fa_ia_ia, fn_ObjectReference_CreateEnchantment);
        reg_pfn(c, reg, "ObjectReference", "GetAllForms", 0, SKSE_VM_NONE, 1, a_t5b, fn_ObjectReference_GetAllForms);
        reg_pfn(c, reg, "ObjectReference", "GetEnchantment", 0, SKSE_TYPE_TYPED_MARKER(0x15), 0, NULL, fn_ObjectReference_GetEnchantment);
        reg_pfn(c, reg, "ObjectReference", "GetItemCharge", 0, SKSE_VM_FLOAT, 0, NULL, fn_ObjectReference_GetItemCharge);
        reg_pfn(c, reg, "ObjectReference", "GetItemMaxCharge", 0, SKSE_VM_FLOAT, 0, NULL, fn_ObjectReference_GetItemMaxCharge);
        reg_pfn(c, reg, "ObjectReference", "GetNthReferenceAlias", 0, SKSE_TYPE_CLASS_MARKER(SKSE_CLS_REFERENCEALIAS), 1, a_i, fn_ObjectReference_GetNthReferenceAlias);
        reg_pfn(c, reg, "ObjectReference", "GetNumReferenceAliases", 0, SKSE_VM_INT, 0, NULL, fn_ObjectReference_GetNumReferenceAliases);
        reg_pfn(c, reg, "ObjectReference", "GetPoison", 0, SKSE_TYPE_TYPED_MARKER(0x2E), 0, NULL, fn_ObjectReference_GetPoison);
        reg_pfn(c, reg, "ObjectReference", "GetReferenceAliases", 0, SKSE_TYPE_CLASS_ARR_MARKER(SKSE_CLS_REFERENCEALIAS), 0, NULL, fn_ObjectReference_GetReferenceAliases);
        reg_pfn(c, reg, "ObjectReference", "GetTotalArmorWeight", 0, SKSE_VM_FLOAT, 0, NULL, fn_ObjectReference_GetTotalArmorWeight);
        reg_pfn(c, reg, "ObjectReference", "IsOffLimits", 0, SKSE_VM_BOOL, 0, NULL, fn_ObjectReference_IsOffLimits);
        reg_pfn(c, reg, "ObjectReference", "ResetInventory", 0, SKSE_VM_NONE, 0, NULL, fn_ObjectReference_ResetInventory);
        reg_pfn(c, reg, "ObjectReference", "SetDisplayName", 0, SKSE_VM_BOOL, 2, a_s_b, fn_ObjectReference_SetDisplayName);
        reg_pfn(c, reg, "ObjectReference", "SetEnchantment", 0, SKSE_VM_NONE, 2, a_t15_f, fn_ObjectReference_SetEnchantment);
        reg_pfn(c, reg, "ObjectReference", "SetItemCharge", 0, SKSE_VM_NONE, 1, a_f, fn_ObjectReference_SetItemCharge);
        reg_pfn(c, reg, "ObjectReference", "SetItemHealthPercent", 0, SKSE_VM_NONE, 1, a_f, fn_ObjectReference_SetItemHealthPercent);
        reg_pfn(c, reg, "ObjectReference", "SetItemMaxCharge", 0, SKSE_VM_NONE, 1, a_f, fn_ObjectReference_SetItemMaxCharge);
    }
    { // ---- Perk (18) ----
        uint32_t a_i[] = { SKSE_VM_INT };
        uint32_t a_i_i[] = { SKSE_VM_INT, SKSE_VM_INT };
        uint32_t a_i_i_f[] = { SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_FLOAT };
        uint32_t a_i_s[] = { SKSE_VM_INT, SKSE_VM_STRING };
        uint32_t a_i_t16[] = { SKSE_VM_INT, SKSE_TYPE_TYPED_MARKER(0x16) };
        uint32_t a_i_t35[] = { SKSE_VM_INT, SKSE_TYPE_TYPED_MARKER(0x35) };
        uint32_t a_i_t4d[] = { SKSE_VM_INT, SKSE_TYPE_TYPED_MARKER(0x4D) };
        reg_pfn(c, reg, "Perk", "GetNextPerk", 0, SKSE_TYPE_TYPED_MARKER(0x5C), 0, NULL, fn_Perk_GetNextPerk);
        reg_pfn(c, reg, "Perk", "GetNthEntryLeveledList", 0, SKSE_TYPE_TYPED_MARKER(0x35), 1, a_i, fn_Perk_GetNthEntryLeveledList);
        reg_pfn(c, reg, "Perk", "GetNthEntryPriority", 0, SKSE_VM_INT, 1, a_i, fn_Perk_GetNthEntryPriority);
        reg_pfn(c, reg, "Perk", "GetNthEntryQuest", 0, SKSE_TYPE_TYPED_MARKER(0x4D), 1, a_i, fn_Perk_GetNthEntryQuest);
        reg_pfn(c, reg, "Perk", "GetNthEntryRank", 0, SKSE_VM_INT, 1, a_i, fn_Perk_GetNthEntryRank);
        reg_pfn(c, reg, "Perk", "GetNthEntrySpell", 0, SKSE_TYPE_TYPED_MARKER(0x16), 1, a_i, fn_Perk_GetNthEntrySpell);
        reg_pfn(c, reg, "Perk", "GetNthEntryStage", 0, SKSE_VM_INT, 1, a_i, fn_Perk_GetNthEntryStage);
        reg_pfn(c, reg, "Perk", "GetNthEntryText", 0, SKSE_VM_STRING, 1, a_i, fn_Perk_GetNthEntryText);
        reg_pfn(c, reg, "Perk", "GetNthEntryValue", 0, SKSE_VM_FLOAT, 2, a_i_i, fn_Perk_GetNthEntryValue);
        reg_pfn(c, reg, "Perk", "GetNumEntries", 0, SKSE_VM_INT, 0, NULL, fn_Perk_GetNumEntries);
        reg_pfn(c, reg, "Perk", "SetNthEntryLeveledList", 0, SKSE_VM_BOOL, 2, a_i_t35, fn_Perk_SetNthEntryLeveledList);
        reg_pfn(c, reg, "Perk", "SetNthEntryPriority", 0, SKSE_VM_BOOL, 2, a_i_i, fn_Perk_SetNthEntryPriority);
        reg_pfn(c, reg, "Perk", "SetNthEntryQuest", 0, SKSE_VM_BOOL, 2, a_i_t4d, fn_Perk_SetNthEntryQuest);
        reg_pfn(c, reg, "Perk", "SetNthEntryRank", 0, SKSE_VM_BOOL, 2, a_i_i, fn_Perk_SetNthEntryRank);
        reg_pfn(c, reg, "Perk", "SetNthEntrySpell", 0, SKSE_VM_BOOL, 2, a_i_t16, fn_Perk_SetNthEntrySpell);
        reg_pfn(c, reg, "Perk", "SetNthEntryStage", 0, SKSE_VM_BOOL, 2, a_i_i, fn_Perk_SetNthEntryStage);
        reg_pfn(c, reg, "Perk", "SetNthEntryText", 0, SKSE_VM_BOOL, 2, a_i_s, fn_Perk_SetNthEntryText);
        reg_pfn(c, reg, "Perk", "SetNthEntryValue", 0, SKSE_VM_BOOL, 3, a_i_i_f, fn_Perk_SetNthEntryValue);
    }
    { // ---- Quest (3) ----
        uint32_t a_s[] = { SKSE_VM_STRING };
        reg_pfn(c, reg, "Quest", "GetAliases", 0, SKSE_TYPE_CLASS_ARR_MARKER(SKSE_CLS_ALIAS), 0, NULL, fn_Quest_GetAliases);
        reg_pfn(c, reg, "Quest", "GetID", 0, SKSE_VM_STRING, 0, NULL, fn_Quest_GetID);
        reg_pfn(c, reg, "Quest", "GetQuest", 1, SKSE_TYPE_TYPED_MARKER(0x4D), 1, a_s, fn_Quest_GetQuest);
    }
    { // ---- Race (5) ----
        uint32_t a_b_t62[] = { SKSE_VM_BOOL, SKSE_TYPE_TYPED_MARKER(0x62) };
        uint32_t a_i[] = { SKSE_VM_INT };
        uint32_t a_t1a[] = { SKSE_TYPE_TYPED_MARKER(0x1A) };
        reg_pfn(c, reg, "Race", "ClearRaceFlag", 0, SKSE_VM_NONE, 1, a_i, fn_Race_ClearRaceFlag);
        reg_pfn(c, reg, "Race", "IsRaceFlagSet", 0, SKSE_VM_BOOL, 1, a_i, fn_Race_IsRaceFlagSet);
        reg_pfn(c, reg, "Race", "SetDefaultVoiceType", 0, SKSE_VM_NONE, 2, a_b_t62, fn_Race_SetDefaultVoiceType);
        reg_pfn(c, reg, "Race", "SetRaceFlag", 0, SKSE_VM_NONE, 1, a_i, fn_Race_SetRaceFlag);
        reg_pfn(c, reg, "Race", "SetSkin", 0, SKSE_VM_NONE, 1, a_t1a, fn_Race_SetSkin);
    }
    { // ---- SpawnerTask (4) ----
        uint32_t a_i[] = { SKSE_VM_INT };
        uint32_t a_i_F_t3d_fa_fa_i_b_b[] = { SKSE_VM_INT, SKSE_TYPE_FORM_MARKER, SKSE_TYPE_TYPED_MARKER(0x3D), SKSE_VM_FLOAT_ARR, SKSE_VM_FLOAT_ARR, SKSE_VM_INT, SKSE_VM_BOOL, SKSE_VM_BOOL };
        reg_pfn(c, reg, "SpawnerTask", "AddSpawn", 1, SKSE_VM_NONE, 8, a_i_F_t3d_fa_fa_i_b_b, fn_SpawnerTask_AddSpawn);
        reg_pfn(c, reg, "SpawnerTask", "Cancel", 1, SKSE_VM_NONE, 1, a_i, fn_SpawnerTask_Cancel);
        reg_pfn(c, reg, "SpawnerTask", "Create", 1, SKSE_VM_INT, 0, NULL, fn_SpawnerTask_Create);
        reg_pfn(c, reg, "SpawnerTask", "Run", 1, SKSE_TYPE_TYPED_ARR_MARKER(0x3D), 1, a_i, fn_SpawnerTask_Run);
    }
    { // ---- UICallback (4) ----
        uint32_t a_i_ba[] = { SKSE_VM_INT, SKSE_VM_BOOL_ARR };
        uint32_t a_i_fa[] = { SKSE_VM_INT, SKSE_VM_FLOAT_ARR };
        uint32_t a_i_ia[] = { SKSE_VM_INT, SKSE_VM_INT_ARR };
        uint32_t a_i_sa[] = { SKSE_VM_INT, SKSE_VM_STRING_ARR };
        reg_pfn(c, reg, "UICallback", "PushBoolA", 1, SKSE_VM_NONE, 2, a_i_ba, fn_UICallback_PushBoolA);
        reg_pfn(c, reg, "UICallback", "PushFloatA", 1, SKSE_VM_NONE, 2, a_i_fa, fn_UICallback_PushFloatA);
        reg_pfn(c, reg, "UICallback", "PushIntA", 1, SKSE_VM_NONE, 2, a_i_ia, fn_UICallback_PushIntA);
        reg_pfn(c, reg, "UICallback", "PushStringA", 1, SKSE_VM_NONE, 2, a_i_sa, fn_UICallback_PushStringA);
    }
    { // ---- Utility (2) ----
        uint32_t a_calia_i_cali[] = { SKSE_TYPE_CLASS_ARR_MARKER(SKSE_CLS_ALIAS), SKSE_VM_INT, SKSE_TYPE_CLASS_MARKER(SKSE_CLS_ALIAS) };
        uint32_t a_i_cali[] = { SKSE_VM_INT, SKSE_TYPE_CLASS_MARKER(SKSE_CLS_ALIAS) };
        reg_pfn(c, reg, "Utility", "CreateAliasArray", 1, SKSE_TYPE_CLASS_ARR_MARKER(SKSE_CLS_ALIAS), 2, a_i_cali, fn_Utility_CreateAliasArray);
        reg_pfn(c, reg, "Utility", "ResizeAliasArray", 1, SKSE_TYPE_CLASS_ARR_MARKER(SKSE_CLS_ALIAS), 3, a_calia_i_cali, fn_Utility_ResizeAliasArray);
    }
    { // ---- WornObject (14) ----
        uint32_t a_t3e_i_i[] = { SKSE_TYPE_TYPED_MARKER(0x3E), SKSE_VM_INT, SKSE_VM_INT };
        uint32_t a_t3e_i_i_f[] = { SKSE_TYPE_TYPED_MARKER(0x3E), SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_FLOAT };
        uint32_t a_t3e_i_i_f_t12a_fa_ia_ia[] = { SKSE_TYPE_TYPED_MARKER(0x3E), SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_FLOAT, SKSE_TYPE_TYPED_ARR_MARKER(0x12), SKSE_VM_FLOAT_ARR, SKSE_VM_INT_ARR, SKSE_VM_INT_ARR };
        uint32_t a_t3e_i_i_i[] = { SKSE_TYPE_TYPED_MARKER(0x3E), SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_INT };
        uint32_t a_t3e_i_i_s_b[] = { SKSE_TYPE_TYPED_MARKER(0x3E), SKSE_VM_INT, SKSE_VM_INT, SKSE_VM_STRING, SKSE_VM_BOOL };
        uint32_t a_t3e_i_i_t15_f[] = { SKSE_TYPE_TYPED_MARKER(0x3E), SKSE_VM_INT, SKSE_VM_INT, SKSE_TYPE_TYPED_MARKER(0x15), SKSE_VM_FLOAT };
        reg_pfn(c, reg, "WornObject", "CreateEnchantment", 1, SKSE_VM_NONE, 8, a_t3e_i_i_f_t12a_fa_ia_ia, fn_WornObject_CreateEnchantment);
        reg_pfn(c, reg, "WornObject", "GetDisplayName", 1, SKSE_VM_STRING, 3, a_t3e_i_i, fn_WornObject_GetDisplayName);
        reg_pfn(c, reg, "WornObject", "GetEnchantment", 1, SKSE_TYPE_TYPED_MARKER(0x15), 3, a_t3e_i_i, fn_WornObject_GetEnchantment);
        reg_pfn(c, reg, "WornObject", "GetItemCharge", 1, SKSE_VM_FLOAT, 3, a_t3e_i_i, fn_WornObject_GetItemCharge);
        reg_pfn(c, reg, "WornObject", "GetItemHealthPercent", 1, SKSE_VM_FLOAT, 3, a_t3e_i_i, fn_WornObject_GetItemHealthPercent);
        reg_pfn(c, reg, "WornObject", "GetItemMaxCharge", 1, SKSE_VM_FLOAT, 3, a_t3e_i_i, fn_WornObject_GetItemMaxCharge);
        reg_pfn(c, reg, "WornObject", "GetNthReferenceAlias", 1, SKSE_TYPE_CLASS_MARKER(SKSE_CLS_REFERENCEALIAS), 4, a_t3e_i_i_i, fn_WornObject_GetNthReferenceAlias);
        reg_pfn(c, reg, "WornObject", "GetNumReferenceAliases", 1, SKSE_VM_INT, 3, a_t3e_i_i, fn_WornObject_GetNumReferenceAliases);
        reg_pfn(c, reg, "WornObject", "GetPoison", 1, SKSE_TYPE_TYPED_MARKER(0x2E), 3, a_t3e_i_i, fn_WornObject_GetPoison);
        reg_pfn(c, reg, "WornObject", "GetReferenceAliases", 1, SKSE_TYPE_CLASS_ARR_MARKER(SKSE_CLS_REFERENCEALIAS), 3, a_t3e_i_i, fn_WornObject_GetReferenceAliases);
        reg_pfn(c, reg, "WornObject", "SetDisplayName", 1, SKSE_VM_BOOL, 5, a_t3e_i_i_s_b, fn_WornObject_SetDisplayName);
        reg_pfn(c, reg, "WornObject", "SetEnchantment", 1, SKSE_VM_NONE, 5, a_t3e_i_i_t15_f, fn_WornObject_SetEnchantment);
        reg_pfn(c, reg, "WornObject", "SetItemHealthPercent", 1, SKSE_VM_NONE, 4, a_t3e_i_i_f, fn_WornObject_SetItemHealthPercent);
        reg_pfn(c, reg, "WornObject", "SetItemMaxCharge", 1, SKSE_VM_NONE, 4, a_t3e_i_i_f, fn_WornObject_SetItemMaxCharge);
    }
}
