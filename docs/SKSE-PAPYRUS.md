# SKSE 1.7.3 Papyrus natives

How the recomp host provides the native Papyrus functions that the SKSE 1.7.3
scripts declare, and how to verify a change to them.

## Why signatures are load-bearing

The SKSE scripts installed in `Data/Scripts` are compiled Papyrus (`.pex`). Each
function they mark `native` has no bytecode, so the VM resolves it at script-load
time against the functions the host registered with `VMClassRegistry`. Two failures
are possible, both of which the game reports through its Papyrus error sink (hooked
by `skse_hook_papyrus_error`, see `tools/skse_hooks.py`):

- `Native function X in empty state does not match existing signature on linked
  type C. Function will not be bound.` — a binding exists but its global flag,
  arity, parameter types or return type differ from the declaration.
- `Native function X in empty state could find no matching function on linked type
  C. Function will not be bound.` — the host registered something the script does
  not declare (wrong name, wrong class, or a function implemented in Papyrus rather
  than natively).

A dropped binding is silent at load time and only shows up later as
`Unbound native function "X" called`, so the registered surface is checked against
the shipped scripts instead of being eyeballed.

These errors are logged lazily, when a script is first linked, so a clean session
log does not mean the surface is clean — run the audit.

## Where the code lives

| File | Contents |
|---|---|
| `upstream/recomp/host/skse/skse_papyrus.c` | VM plumbing: argument/return marshalling, shared array helpers, `reg_fn`, the dispatch thunk, and the `SKSE`/`StringUtil`/`Math`/`Utility`/`Game`/`Input`/`UI`/`Form`/`FormList`/`ModEvent`/`UICallback` bindings |
| `upstream/recomp/host/skse/skse_papyrus_forms.c` | phase 3: `Keyword`, `Race`, `Armor`, `Weapon`, the `MagicItem` and `LeveledList` families, `MagicEffect`, `ObjectReference`, `ActorBase`, `Actor`, `Quest`, `Cell` |
| `upstream/recomp/host/skse/skse_papyrus_p4a.c` | phase 4A: items, equipment and appearance forms |
| `upstream/recomp/host/skse/skse_papyrus_p4b.c` | phase 4B: actors, references, quests, game globals |
| `upstream/recomp/host/skse/skse_papyrus_p4c.c` | phase 4C: combat styles, magic effects, factions, actor values, NiNode access |
| `upstream/recomp/host/skse/skse_papyrus_internal.h` | `PapyrusCtx`, the type markers, the argument/return helpers |
| `upstream/recomp/host/skse/skse_guest.h` | verified TESV.exe 1.9.32.0.8 addresses and RTTI descriptors |

`tools/build_ios.py` globs `host/skse/*.c`, as does `tests/skse_test.py`, so a new
file in that directory is picked up without touching the build.

## Registering a function

```c
reg_pfn(c, reg, "Weapon", "GetCritMultiplier", /*isStatic=*/0,
        SKSE_VM_FLOAT, /*nargs=*/0, NULL, fn_Weapon_GetCritMultiplier);
```

Return and parameter types are *markers*, not VM type ids: `resolve_type` turns
them into a `VMTypeInfo*` at registration time, when the registry is live.

| Marker | Papyrus type |
|---|---|
| `SKSE_VM_NONE` / `INT` / `FLOAT` / `BOOL` / `STRING` | the scalar types |
| `SKSE_VM_INT_ARR` / `FLOAT_ARR` / `BOOL_ARR` / `STRING_ARR` | scalar arrays |
| `SKSE_TYPE_FORM_MARKER` / `SKSE_TYPE_FORM_ARR_MARKER` | `Form` / `Form[]` |
| `SKSE_TYPE_TYPED_MARKER(ft)` / `SKSE_TYPE_TYPED_ARR_MARKER(ft)` | the script class bound to FormType `ft` |
| `SKSE_TYPE_CLASS_MARKER(i)` / `SKSE_TYPE_CLASS_ARR_MARKER(i)` | a Papyrus class that is not a `TESForm`, identified by `g_class_type_ids[i]` |

`SKSE_TYPE_TYPED_MARKER` and `SKSE_TYPE_CLASS_MARKER` both resolve through
`VMClassRegistry::GetFormTypeInfo(typeId)` at vtable slot `+0x28`: `Alias` and
`ReferenceAlias` are not `TESForm` subclasses, yet the engine hands out their
`VMTypeInfo`s under type IDs `0x88` (`0x00915F27`) and `0x89` (`0x008C7DB7`).
`skse_get_class_type_info` looks up the ID for the class name (falling back to
the `Form` type info if unknown). Vanilla `SkyrimVM` also omits the 10 SKSE-only
`Form` subclasses (`HeadPart`, `TreeObject`, `CombatStyle`, `ActorValueInfo`,
`ArmorAddon`, `DefaultObjectManager`, `EquipSlot`, `Art`, `SoundDescriptor`,
`ColorForm`), so `skse_hook_register_papyrus` registers them first via
`VMClassRegistry::RegisterForm` (`+0x20`) before resolving native parameter types.

Wrong form type ids are the single easiest way to break a binding — `0x61` for
`CombatStyle` (which is `kCameraPath`) and `0x7D` for `Outfit` (which is `kArt`)
both shipped once. The ids below come from the `FormType.psc` the SKSE scripts
themselves ship, so they are what the VM uses:

| | | | |
|---|---|---|---|
| kNone = 0 | kStatic = 34 | kConeProjectile = 68 | kARMA = 102 |
| kTES4 = 1 | kStaticCollection = 35 | kBarrierProjectile = 69 | kEncounterZone = 103 |
| kGroup = 2 | kMovableStatic = 36 | kPHZD = 70 | kLocation = 104 |
| kGMST = 3 | kGrass = 37 | kWorldSpace = 71 | kMessage = 105 |
| kKeyword = 4 | kTree = 38 | kLand = 72 | kRagdoll = 106 |
| kLocationRef = 5 | kFlora = 39 | kNavMesh = 73 | kDefaultObject = 107 |
| kAction = 6 | kFurniture = 40 | kTLOD = 74 | kLightingTemplate = 108 |
| kTextureSet = 7 | kWeapon = 41 | kTopic = 75 | kMusicType = 109 |
| kMenuIcon = 8 | kAmmo = 42 | kTopicInfo = 76 | kFootstep = 110 |
| kGlobal = 9 | kNPC = 43 | kQuest = 77 | kFootstepSet = 111 |
| kClass = 10 | kLeveledCharacter = 44 | kIdle = 78 | kStoryBranchNode = 112 |
| kFaction = 11 | kKey = 45 | kPackage = 79 | kStoryQuestNode = 113 |
| kHeadPart = 12 | kPotion = 46 | kCombatStyle = 80 | kStoryEventNode = 114 |
| kEyes = 13 | kIdleMarker = 47 | kLoadScreen = 81 | kDialogueBranch = 115 |
| kRace = 14 | kNote = 48 | kLeveledSpell = 82 | kMusicTrack = 116 |
| kSound = 15 | kConstructibleObject = 49 | kANIO = 83 | kDLVW = 117 |
| kAcousticSpace = 16 | kProjectile = 50 | kWater = 84 | kWordOfPower = 118 |
| kSkill = 17 | kHazard = 51 | kEffectShader = 85 | kShout = 119 |
| kEffectSetting = 18 | kSoulGem = 52 | kTOFT = 86 | kEquipSlot = 120 |
| kScript = 19 | kLeveledItem = 53 | kExplosion = 87 | kRelationship = 121 |
| kLandTexture = 20 | kWeather = 54 | kDebris = 88 | kScene = 122 |
| kEnchantment = 21 | kClimate = 55 | kImageSpace = 89 | kAssociationType = 123 |
| kSpell = 22 | kShaderParticleGeometryData = 56 | kImageSpaceModifier = 90 | kOutfit = 124 |
| kScrollItem = 23 | kReferenceEffect = 57 | kList = 91 | kArt = 125 |
| kActivator = 24 | kRegion = 58 | kPerk = 92 | kMaterial = 126 |
| kTalkingActivator = 25 | kNAVI = 59 | kBodyPartData = 93 | kMovementType = 127 |
| kArmor = 26 | kCell = 60 | kAddonNode = 94 | kSoundDescriptor = 128 |
| kBook = 27 | kReference = 61 | kActorValueInfo = 95 | kDualCastData = 129 |
| kContainer = 28 | kCharacter = 62 | kCameraShot = 96 | kSoundCategory = 130 |
| kDoor = 29 | kMissile = 63 | kCameraPath = 97 | kSoundOutput = 131 |
| kIngredient = 30 | kArrow = 64 | kVoiceType = 98 | kCollisionLayer = 132 |
| kLight = 31 | kGrenade = 65 | kMaterialType = 99 | kColorForm = 133 |
| kMisc = 32 | kBeamProjectile = 66 | kImpactData = 100 | kReverbParam = 134 |
| kApparatus = 33 | kFlameProjectile = 67 | kImpactDataSet = 101 |  |

Not every subclass declares the whole family its parent suggests:
`Enchantment` has the nine scalar effect accessors but none of the four array ones;
`LeveledActor` has no `ChanceNone` accessors; `LeveledSpell` has no `GetNthCount`.
`register_magic_item_cls` and `register_leveled_cls` take flags for exactly this.

## Writing a handler

Arguments come in through `skse_ctx_*` (`p_int`, `p_flt`, `p_bool`, `p_str`,
`p_form`, `p_self` for the `self` object), results go out through `skse_ctx_ret_*`
(`r_int`, `r_flt`, `r_bool`, `r_str`, `r_form`, and the `skse_ctx_ret_*_arr`
family). `skse_ctx_arr` plus `skse_arr_int` / `skse_arr_float` / `skse_arr_form`
read array arguments. A `r_form(ctx, 0)` return is `None`, which Papyrus handles.

Guest memory is reached with `G32`/`P32`/`GSTR`; `skse_valid_ptr` rejects the
obviously bogus. Guest functions are called through `skse_call_cdecl`,
`skse_call_thiscall` and `skse_call_vtable`, which preserve the caller's CPU state.
A guest function that returns a float or a double hands it back in ST0, which the
register restore wipes, so those need `skse_call_thiscall_st0` /
`skse_call_vtable_st0`; `skse_read_st0` reads the register after the restore and
cannot be used for a return value. `skse_rtti_cast` is the safe way to get from a
`TESForm*` to a subclass or to one of its multiple-inheritance bases, and it returns
0 when the object is not of that class, which makes it a free type check.

`skse_av_name` / `skse_av_id` convert between actor value ids and the engine's own
`ActorValueList` spellings. Use them rather than a local table, so that the getters
and setters across classes cannot disagree.

Never invent a struct offset. A wrong offset silently reads or writes arbitrary
guest memory, and the resulting corruption surfaces far from the cause. When the
layout is not known, leave the neutral stub (`0`, `false`, `""`, an empty array)
and keep its `TODO(phase4)` marker: an unimplemented-but-bound function returns a
harmless default, while a mis-implemented one can corrupt a save.

## Pinning an offset

The unpacked `TESV.exe` whose SHA-256 is `sha256_steamless_cli` in
`symbols/skyrim/metadata.json` is the image this recompilation was generated from,
so offsets read out of it are authoritative for this build rather than merely
plausible. Disassemble it read-only (`xcrun llvm-objdump --disassemble
--start-address=... --stop-address=...`); `symbols/skyrim/functions.tsv` lists the
78k function entry points, unnamed, which is enough to find boundaries.

For a form, three places settle a layout between them:

- the **constructor** stores the form-type byte at `+0x12` and the field defaults;
- the **loader** at vtable `+0x18` copies the ESM subrecords straight into the
  object, which fixes both the data-block base and the per-field order, because the
  order is the record's;
- **InitItem** at vtable `+0x4C` turns the loaded FormIDs into RTTI-checked
  pointers, which fixes each pointer field's class.

RTTI gives the rest: a class's complete object locator leads to its base class
array, and each `_RTTIBaseClassDescriptor` carries the `mdisp` at which that base
sits inside the derived class — the same displacement `skse_rtti_cast` returns. So a
field offset inside a base is the absolute offset the loader writes minus that base's
`mdisp`. Cross-check the resulting labels against real values in `Skyrim.esm`.

### Offsets this found wrong

Every phase 3 offset below was unverified and wrong. They are listed because the
failure mode is instructive: a wrong *read* hands Papyrus an arbitrary word as an
object, and a wrong *write* corrupts whatever really lives there, usually a pointer
the engine dereferences later. Each is now pinned, carries its evidence in a comment,
and has a regression test that fails if the offset moves back.

| What | Was | Is | Pinned by |
|---|---|---|---|
| `TESEnchantableForm` enchantment | `+0x08` | `+0x04` | subobject at ARMO `+0x30` / WEAP `+0x4C`; ARMO EITM → `[form+0x34]`, EAMT → `[form+0x3A]`; WEAP EITM → `[form+0x50]` |
| Armor slot mask / armor type | `TESBipedModelForm +0x04/+0x08` | `BGSBipedObjectForm +0x04/+0x08` | the two are different bases: ARMO `+0x60` is the MODEL block, `+0xE0` is the biped object; BOD2 → `[form+0xE4]` |
| Weapon speed / reach / min / max / stagger | `+0xD4 … +0xEC` | `+0xC4 … +0xDC` | DNAM is 0x34 bytes copied to `[weapon+0xC0]` at 0x4A98F9 |
| Weapon crit damage | `+0xF8` | `+0xFC` | the CRDT handler writes mult `+0xF4`, `SpellItem*` `+0xF8`, u16 damage `+0xFC`, flags `+0xFE` |
| TESNPC skin | `+0x100` | `+0x9C` | store at 0x565901 |
| TESNPC combat style | `+0x104` | `+0x118` | `InitItem` casts to `TESCombatStyle` and stores at 0x568BB2 |
| TESNPC outfits | `+0x138` / `+0x13C` | `+0x13C` / `+0x140` | DOFT → 0x565F29, sleeping → 0x565F67; `+0x138` is the far skin |
| TESRace skin | `+0xE0` | `+0x34` | store at 0x578CFB |
| TESRace default voices | `+0xD4` / `+0xD8` | `+0x18C` / `+0x190` | stores at 0x578C16 / 0x578C22 |
| TESRace playable flag | `+0x38` | `+0xA0` | DATA is 0xA4 bytes copied to `[race+0x80]` at 0x578881 |

Two of those were not merely wrong but reliably broken: `Weapon.SetCritDamage` wrote a
damage number over the critical-effect `SpellItem*`, and `+0x38` in `TESRace` is the
`BGSBipedObjectForm` vtable pointer, which is always even, so `Race.GetNumPlayableRaces`
returned 0 for every load order.

Reading a form out of a field is now type-checked against the FormType the script
declares, so an unresolved FormID or a field that has moved yields `None` instead of a
wrongly typed object.

### Non-TESForm classes

`Alias` and `ReferenceAlias` are Papyrus classes with no FormType, but the registry
still hands out their `VMTypeInfo` through the same vtable slot as the form types,
under their own VM type ids: the engine asks for `0x88` (`BGSBaseAlias`) at 0x00915F27
and `0x89` (`BGSRefAlias`) at 0x008C7DB7, so `skse_get_form_type_info` covers them and
`skse_get_class_type_info` is just a name-to-id wrapper over it. Packing one into a
`VMValue` needs the engine's own alias packer at 0x00917010 (`skse_pack_alias`), not
`skse_pack_form`: the form packer asks for the *Form* type info and builds the handle
through the form handle policy, so it yields a handle that resolves to nothing or to
an unrelated form.

## Verifying

```bash
python3 tests/skse_test.py
```

Compiles `host/skse/*.c` for arm64 with `-Wall -Wextra -Werror` against a mock
`VMClassRegistry` and exercises the registration path and a sample of handlers.

```bash
python3 tools/skse_audit.py --pex-dir <SKSE scripts> --vanilla-pex-dir <vanilla scripts>
```

Diffs the registered surface against the shipped scripts and fails on any mismatch
in class, name, global flag, arity, return type or parameter type, on any SKSE-only
native with no binding, and on duplicate registrations. The vanilla scripts for the
second flag come out of the game archives:

```bash
python3 tools/bsa_extract.py extract /tmp/vanilla scripts/ "<Data>"/*.bsa
```

`SKSE_DUMP_REGISTRATIONS=<path> python3 tests/skse_test.py` writes
`Class<TAB>Function<TAB>isStatic<TAB>argc` for every binding, which is what the
audit consumes.

1381 natives are declared across the 60 SKSE scripts, 592 of which the vanilla game
already provides, leaving 789 that the host must supply. All 789 are registered with
signatures checked against the scripts; 5 further bindings (`Form.GetGoldValue`,
`Game.GetGameSetting{Float,Int,String}`, `MagicEffect.GetAssociatedSkill`) shadow
vanilla natives harmlessly. `MAX_PAPYRUS_FNS` is 1024.

Each phase 4 file also carries, in a marked block at the top, the addresses and
layouts that were pinned while implementing it, with the disassembly evidence in
comments. `skse_guest.h` holds the addresses shared across files; the per-file blocks
have not been folded into it, because those files are generated from out-of-repo
sources and hand edits to them drift.

Registration is not implementation: a `TODO(phase4)` count per phase 4 file says how
many of its bodies are still neutral stubs: `p4a` has 0 stubs (`2` header comment matches),
`p4c` has 1 (`SetNodeTextureSet`; `2` matches), and `p4b` holds the remaining unpinned
stubs (`23` stubs; `24` matches).

    grep -c 'TODO(phase4)' upstream/recomp/host/skse/skse_papyrus_p4?.c

(one of the matches in each file is the header comment, plus an extra doc-block mention in `p4a`).
