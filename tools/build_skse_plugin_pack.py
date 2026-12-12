#!/usr/bin/env python3
"""Build the bundled SKSE Native Plugin Pack (SKSEPluginPack.zip).

Produces:
  - FISS.esp                 (StartGameEnabled quest 0x01000D62 running FISSInterface)
  - Scripts/FISSInterface.pex
  - Scripts/FISSFactory.pex
  - Scripts/ConsoleUtil.pex
  - Scripts/MfgConsoleFunc.pex
  - Scripts/PapyrusUtil.pex
  - Scripts/StorageUtil.pex
  - Scripts/JsonUtil.pex
  - Scripts/MiscUtil.pex
  - Scripts/ActorUtil.pex
  - Scripts/JContainers.pex
  - Scripts/JValue.pex
  - Scripts/JMap.pex
  - Scripts/JArray.pex
  - Scripts/JIntMap.pex
  - Scripts/JFormMap.pex
  - Scripts/JDB.pex
  - Scripts/JFormDB.pex
  - Scripts/JString.pex
  - Scripts/NiOverride.pex
  - Scripts/CharGen.pex
  - skse_plugin_pack.json

All .pex files are generated deterministically via tools/pex_asm.py and
round-trip validated via tools/papyrus_pex.py.
"""
import argparse
import json
import os
from pathlib import Path
import struct
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT / 'tools') not in sys.path:
    sys.path.insert(0, str(ROOT / 'tools'))
import papyrus_pex
from pex_asm import PexScript, Ident

PACK_VERSION = '3.1'
PACK_PLUGINS = ['ConsoleUtil', 'FISS', 'MfgConsoleFunc', 'PapyrusUtil', 'JContainers', 'NiOverride', 'CharGen']


def _sub(tag: str, payload: bytes) -> bytes:
    return tag.encode('latin1') + struct.pack('<H', len(payload)) + payload


def _rec(rtype: str, form_id: int, subs, flags: int = 0) -> bytes:
    body = b''.join(subs)
    hdr = struct.pack('<4sIIIIHH', rtype.encode('latin1'), len(body), flags, form_id, 0, 43, 0)
    return hdr + body


def _grup(label: str, records) -> bytes:
    body = b''.join(records)
    return struct.pack('<4sI4sIII', b'GRUP', 24 + len(body), label.encode('latin1'), 0, 0, 0) + body


def _vmad_simple(script_name: str) -> bytes:
    sb = script_name.encode('utf-8')
    return (
        struct.pack('<HH', 5, 2) +
        struct.pack('<H', 1) +
        struct.pack('<H', len(sb)) + sb +
        struct.pack('<BH', 0, 0)
    )


def build_fiss_esp_bytes() -> bytes:
    """Minimal Skyrim LE TES4 plugin providing the FISS quest form (0x01000D62)."""
    fid_quest = 0x01000D62
    qust_dnam = struct.pack('<HBBII', 0x0011, 50, 0, 0, 0)  # StartGameEnabled | RunOnce
    qust_rec = _rec('QUST', fid_quest, [
        _sub('EDID', b'FISS\x00'),
        _sub('VMAD', _vmad_simple('FISSInterface')),
        _sub('DNAM', qust_dnam),
    ])
    qust_grup = _grup('QUST', [qust_rec])
    # HEDR.numRecords = 1 record + 1 GRUP header = 2
    hedr = struct.pack('<fII', 1.70, 2, 0xE00)
    tes4 = _rec('TES4', 0, [
        _sub('HEDR', hedr),
        _sub('CNAM', b'SKYgame\x00'),
        _sub('SNAM', b'FISS Native Quest Provider\x00'),
        _sub('MAST', b'Skyrim.esm\x00'),
        _sub('DATA', b'\x00' * 8),
    ])
    return tes4 + qust_grup


def _add_native(script: PexScript, name: str, ret: str, params, is_static: bool = True):
    fn = script.add_fn(name, ret=ret, params=params, is_static=is_static)
    fn.flags = (0x01 if is_static else 0x00) | 0x02  # global/static + native
    return fn


def _write_and_check(s: PexScript, tmp_dir: Path, expect_static: bool = True, allow_non_native: bool = False) -> bytes:
    out_path = tmp_dir / f'{s.name}.pex'
    parsed = s.write(str(out_path))
    assert parsed['functions'], f'{s.name}: expected functions'
    assert any(f['native'] for f in parsed['functions']), f'{s.name}: expected native functions'
    if expect_static:
        assert all(f['static'] and (allow_non_native or f['native']) for f in parsed['functions']), s.name
    return out_path.read_bytes()


def build_consoleutil_pex(tmp_dir: Path) -> bytes:
    s = PexScript('ConsoleUtil', parent='')
    _add_native(s, 'GetVersion', 'Int', [])
    _add_native(s, 'ExecuteCommand', 'None', [('command', 'String')])
    _add_native(s, 'GetSelectedReference', 'ObjectReference', [])
    _add_native(s, 'SetSelectedReference', 'None', [('reference', 'ObjectReference')])
    _add_native(s, 'ReadMessage', 'String', [])
    _add_native(s, 'PrintMessage', 'None', [('message', 'String')])
    return _write_and_check(s, tmp_dir)


def build_fiss_interface_pex(tmp_dir: Path) -> bytes:
    s = PexScript('FISSInterface', parent='Quest')
    _add_native(s, 'beginSave', 'None', [('filename', 'String'), ('modname', 'String')], is_static=False)
    _add_native(s, 'endSave', 'String', [], is_static=False)
    _add_native(s, 'saveBool', 'None', [('name', 'String'), ('value', 'Bool')], is_static=False)
    _add_native(s, 'saveString', 'None', [('name', 'String'), ('value', 'String')], is_static=False)
    _add_native(s, 'saveInt', 'None', [('name', 'String'), ('value', 'Int')], is_static=False)
    _add_native(s, 'saveFloat', 'None', [('name', 'String'), ('value', 'Float')], is_static=False)
    _add_native(s, 'beginLoad', 'None', [('filename', 'String')], is_static=False)
    _add_native(s, 'endLoad', 'String', [], is_static=False)
    _add_native(s, 'loadBool', 'Bool', [('name', 'String')], is_static=False)
    _add_native(s, 'loadString', 'String', [('name', 'String')], is_static=False)
    _add_native(s, 'loadInt', 'Int', [('name', 'String')], is_static=False)
    _add_native(s, 'loadFloat', 'Float', [('name', 'String')], is_static=False)
    _add_native(s, 'xmlToString', 'String', [], is_static=False)
    _add_native(s, 'getVersion', 'String', [], is_static=False)
    _add_native(s, 'fiss_saveTextToFile', 'String', [('filename', 'String'), ('text', 'String')], is_static=True)
    _add_native(s, 'fiss_loadTextFromFile', 'String', [('filename', 'String')], is_static=True)
    out_path = tmp_dir / 'FISSInterface.pex'
    parsed = s.write(str(out_path))
    assert len(parsed['functions']) == 16
    return out_path.read_bytes()


def build_fiss_factory_pex(tmp_dir: Path) -> bytes:
    s = PexScript('FISSFactory', parent='')
    fn = s.add_fn('getFISS', ret='FISSInterface', params=[], is_static=True)
    form = fn.call_static('Game', 'GetFormFromFile', 0x00000D62, 'FISS.esp', ret='Form')
    casted = fn.cast(form, 'FISSInterface')
    fn.ret(casted)
    out_path = tmp_dir / 'FISSFactory.pex'
    parsed = s.write(str(out_path))
    assert parsed['functions'][0]['name'] == 'getFISS'
    assert parsed['functions'][0]['static'] is True
    return out_path.read_bytes()


def build_mfg_pex(tmp_dir: Path) -> bytes:
    s = PexScript('MfgConsoleFunc', parent='')
    _add_native(s, 'SetPhonemeModifier', 'Bool', [('akActor', 'Actor'), ('mode', 'Int'), ('id', 'Int'), ('value', 'Int')])
    _add_native(s, 'GetPhonemeModifier', 'Int', [('akActor', 'Actor'), ('mode', 'Int'), ('id', 'Int')])
    _add_native(s, 'GetPhoneme', 'Int', [('akActor', 'Actor'), ('id', 'Int')])
    _add_native(s, 'GetModifier', 'Int', [('akActor', 'Actor'), ('id', 'Int')])
    _add_native(s, 'SetPhoneme', 'Bool', [('akActor', 'Actor'), ('id', 'Int'), ('value', 'Int')])
    _add_native(s, 'SetModifier', 'Bool', [('akActor', 'Actor'), ('id', 'Int'), ('value', 'Int')])
    _add_native(s, 'GetExpression', 'Int', [('akActor', 'Actor')])
    _add_native(s, 'GetExpressionValue', 'Int', [('akActor', 'Actor')])
    _add_native(s, 'Reset', 'Bool', [('akActor', 'Actor')])
    return _write_and_check(s, tmp_dir)


def build_papyrusutil_pex(tmp_dir: Path) -> bytes:
    s = PexScript('PapyrusUtil', parent='')
    _add_native(s, 'GetVersion', 'Int', [])
    _add_native(s, 'GetScriptVersion', 'Int', [])
    _add_native(s, 'ClampInt', 'Int', [('value', 'Int'), ('min', 'Int'), ('max', 'Int')])
    _add_native(s, 'ClampFloat', 'Float', [('value', 'Float'), ('min', 'Float'), ('max', 'Float')])
    _add_native(s, 'WrapInt', 'Int', [('value', 'Int'), ('end', 'Int'), ('start', 'Int')])
    _add_native(s, 'WrapFloat', 'Float', [('value', 'Float'), ('end', 'Float'), ('start', 'Float')])
    _add_native(s, 'SignInt', 'Int', [('sign', 'Bool'), ('value', 'Int')])
    _add_native(s, 'SignFloat', 'Float', [('sign', 'Bool'), ('value', 'Float')])
    _add_native(s, 'AddValues', 'Float', [('values', 'Float[]')])
    _add_native(s, 'AddIntValues', 'Int', [('values', 'Int[]')])
    _add_native(s, 'StringSplit', 'String[]', [('argString', 'String'), ('argDelimiter', 'String')])
    _add_native(s, 'StringJoin', 'String', [('argString', 'String[]'), ('argDelimiter', 'String')])
    _add_native(s, 'ClearEmpty', 'String[]', [('ArrayValues', 'String[]')])
    _add_native(s, 'ClearNone', 'Form[]', [('ArrayValues', 'Form[]')])
    _add_native(s, 'SortIntArray', 'None', [('ArrayValues', 'Int[]'), ('Descending', 'Bool')])
    _add_native(s, 'SortFloatArray', 'None', [('ArrayValues', 'Float[]'), ('Descending', 'Bool')])
    _add_native(s, 'SortStringArray', 'None', [('ArrayValues', 'String[]'), ('Descending', 'Bool')])

    specs = [
        ('Int',    'Int',             'Int[]',             'IntArray'),
        ('Float',  'Float',           'Float[]',           'FloatArray'),
        ('String', 'String',          'String[]',          'StringArray'),
        ('Bool',   'Bool',            'Bool[]',            'BoolArray'),
        ('Form',   'Form',            'Form[]',            'FormArray'),
        ('Alias',  'Alias',           'Alias[]',           'AliasArray'),
        ('Actor',  'Actor',           'Actor[]',           'ActorArray'),
        ('ObjRef', 'ObjectReference', 'ObjectReference[]', 'ObjRefArray'),
    ]
    for suf, t, at, cr_name in specs:
        _add_native(s, cr_name, at, [('size', 'Int'), ('filler', t)])
        _add_native(s, f'Resize{suf}Array', at, [('ArrayValues', at), ('toSize', 'Int'), ('filler', t)])
        _add_native(s, f'Push{suf}', at, [('ArrayValues', at), ('push', t)])
        _add_native(s, f'Remove{suf}', at, [('ArrayValues', at), ('toRemove', t)])
        _add_native(s, f'RemoveDupe{suf}', at, [('ArrayValues', at)])
        _add_native(s, f'Merge{suf}Array', at, [('ArrayValues1', at), ('ArrayValues2', at), ('RemoveDupes', 'Bool')])
        _add_native(s, f'Slice{suf}Array', at, [('ArrayValues', at), ('StartIndex', 'Int'), ('EndIndex', 'Int')])
        _add_native(s, f'Count{suf}', 'Int', [('ArrayValues', at), ('EqualTo', t)])
        _add_native(s, f'GetMatching{suf}', at, [('ArrayValues1', at), ('ArrayValues2', at)])
        _add_native(s, f'GetDiff{suf}', at, [('ArrayValues1', at), ('ArrayValues2', at), ('CompareBoth', 'Bool'), ('IncludeDupes', 'Bool')])
    return _write_and_check(s, tmp_dir)


def _add_storage_or_json_typed_ops(s: PexScript, first_param):
    for pfx, t, at in [('Int', 'Int', 'Int[]'), ('Float', 'Float', 'Float[]'),
                       ('String', 'String', 'String[]'), ('Form', 'Form', 'Form[]')]:
        _add_native(s, f'Set{pfx}Value', t, [first_param, ('KeyName', 'String'), ('value', t)])
        _add_native(s, f'Get{pfx}Value', t, [first_param, ('KeyName', 'String'), ('missing', t)])
        _add_native(s, f'Unset{pfx}Value', 'Bool', [first_param, ('KeyName', 'String')])
        _add_native(s, f'Has{pfx}Value', 'Bool', [first_param, ('KeyName', 'String')])
        _add_native(s, f'Pluck{pfx}Value', t, [first_param, ('KeyName', 'String'), ('missing', t)])
    _add_native(s, 'AdjustIntValue', 'Int', [first_param, ('KeyName', 'String'), ('amount', 'Int')])
    _add_native(s, 'AdjustFloatValue', 'Float', [first_param, ('KeyName', 'String'), ('amount', 'Float')])
    _add_native(s, 'IntListAdjust', 'Int', [first_param, ('KeyName', 'String'), ('index', 'Int'), ('amount', 'Int')])
    _add_native(s, 'FloatListAdjust', 'Float', [first_param, ('KeyName', 'String'), ('index', 'Int'), ('amount', 'Float')])

    for pfx, t, at in [('Int', 'Int', 'Int[]'), ('Float', 'Float', 'Float[]'),
                       ('String', 'String', 'String[]'), ('Form', 'Form', 'Form[]')]:
        _add_native(s, f'{pfx}ListAdd', 'Int', [first_param, ('KeyName', 'String'), ('value', t), ('allowDuplicate', 'Bool')])
        _add_native(s, f'{pfx}ListGet', t, [first_param, ('KeyName', 'String'), ('index', 'Int')])
        _add_native(s, f'{pfx}ListSet', t, [first_param, ('KeyName', 'String'), ('index', 'Int'), ('value', t)])
        _add_native(s, f'{pfx}ListPluck', t, [first_param, ('KeyName', 'String'), ('index', 'Int'), ('missing', t)])
        _add_native(s, f'{pfx}ListShift', t, [first_param, ('KeyName', 'String')])
        _add_native(s, f'{pfx}ListPop', t, [first_param, ('KeyName', 'String')])
        _add_native(s, f'{pfx}ListRemove', 'Int', [first_param, ('KeyName', 'String'), ('value', t), ('allInstances', 'Bool')])
        _add_native(s, f'{pfx}ListInsert', 'Bool', [first_param, ('KeyName', 'String'), ('index', 'Int'), ('value', t)])
        _add_native(s, f'{pfx}ListRemoveAt', 'Bool', [first_param, ('KeyName', 'String'), ('index', 'Int')])
        _add_native(s, f'{pfx}ListClear', 'Int', [first_param, ('KeyName', 'String')])
        _add_native(s, f'{pfx}ListCount', 'Int', [first_param, ('KeyName', 'String')])
        _add_native(s, f'{pfx}ListCountValue', 'Int', [first_param, ('KeyName', 'String'), ('value', t), ('exclude', 'Bool')])
        _add_native(s, f'{pfx}ListFind', 'Int', [first_param, ('KeyName', 'String'), ('value', t)])
        _add_native(s, f'{pfx}ListHas', 'Bool', [first_param, ('KeyName', 'String'), ('value', t)])
        _add_native(s, f'{pfx}ListSort', 'None', [first_param, ('KeyName', 'String')])
        _add_native(s, f'{pfx}ListSlice', 'None', [first_param, ('KeyName', 'String'), ('slice', at), ('startIndex', 'Int')])
        _add_native(s, f'{pfx}ListResize', 'Int', [first_param, ('KeyName', 'String'), ('toLength', 'Int'), ('filler', t)])
        _add_native(s, f'{pfx}ListCopy', 'Bool', [first_param, ('KeyName', 'String'), ('copy', at)])
        _add_native(s, f'{pfx}ListToArray', at, [first_param, ('KeyName', 'String')])


def build_storageutil_pex(tmp_dir: Path) -> bytes:
    s = PexScript('StorageUtil', parent='')
    _add_storage_or_json_typed_ops(s, ('ObjKey', 'Form'))
    _add_native(s, 'ClearAllPrefix', 'Int', [('Prefix', 'String')])
    _add_native(s, 'ClearAllObjPrefix', 'Int', [('ObjKey', 'Form'), ('Prefix', 'String')])
    for nm in ['ClearObjIntPrefix', 'ClearObjFloatPrefix', 'ClearObjStringPrefix', 'ClearObjFormPrefix',
               'ClearObjIntListPrefix', 'ClearObjFloatListPrefix', 'ClearObjStringListPrefix', 'ClearObjFormListPrefix']:
        _add_native(s, nm, 'Int', [('ObjKey', 'Form'), ('Prefix', 'String')])
    _add_native(s, 'ClearAll', 'None', [])
    _add_native(s, 'ClearObj', 'None', [('ObjKey', 'Form')])
    _add_native(s, 'DebugCleanup', 'Int', [])
    for nm in ['CountIntValue', 'CountFloatValue', 'CountStringValue', 'CountFormValue',
               'CountIntList', 'CountFloatList', 'CountStringList', 'CountFormList', 'CountAll']:
        _add_native(s, nm, 'Int', [])
    _add_native(s, 'FileExists', 'Bool', [('fileName', 'String')])
    _add_native(s, 'ImportFile', 'Bool', [('fileName', 'String'), ('restrictKey', 'String'), ('restrictType', 'Int'),
                                          ('restrictForm', 'Form'), ('restrictGlobal', 'Bool'), ('keyContains', 'Bool')])
    _add_native(s, 'ExportFile', 'Bool', [('fileName', 'String'), ('restrictKey', 'String'), ('restrictType', 'Int'),
                                          ('restrictForm', 'Form'), ('restrictGlobal', 'Bool'), ('keyContains', 'Bool'), ('append', 'Bool')])
    return _write_and_check(s, tmp_dir)


def build_jsonutil_pex(tmp_dir: Path) -> bytes:
    s = PexScript('JsonUtil', parent='')
    _add_native(s, 'Load', 'Bool', [('FileName', 'String')])
    _add_native(s, 'Save', 'Bool', [('FileName', 'String'), ('minify', 'Bool')])
    _add_native(s, 'Unload', 'Bool', [('FileName', 'String'), ('saveChanges', 'Bool'), ('minify', 'Bool')])
    _add_native(s, 'IsPendingSave', 'Bool', [('FileName', 'String')])
    _add_native(s, 'IsGood', 'Bool', [('FileName', 'String')])
    _add_native(s, 'GetErrors', 'String', [('FileName', 'String')])
    _add_native(s, 'JsonExists', 'Bool', [('FileName', 'String')])
    _add_native(s, 'JsonInFolder', 'String[]', [('folderPath', 'String')])
    _add_native(s, 'ClearAll', 'Bool', [('FileName', 'String')])
    _add_native(s, 'ResetAll', 'None', [])
    _add_storage_or_json_typed_ops(s, ('FileName', 'String'))
    for pfx, t, at in [('Int', 'Int', 'Int[]'), ('Float', 'Float', 'Float[]'),
                       ('String', 'String', 'String[]'), ('Form', 'Form', 'Form[]')]:
        _add_native(s, f'GetPath{pfx}Value', t, [('FileName', 'String'), ('Path', 'String'), ('missing', t)])
        _add_native(s, f'SetPath{pfx}Value', 'None', [('FileName', 'String'), ('Path', 'String'), ('value', t)])
        _add_native(s, f'SetPath{pfx}Array', 'None', [('FileName', 'String'), ('Path', 'String'), ('arr', at), ('append', 'Bool')])
        _add_native(s, f'Path{pfx}Elements', at, [('FileName', 'String'), ('Path', 'String'), ('invalidType', t)])
    _add_native(s, 'PathCount', 'Int', [('FileName', 'String'), ('Path', 'String')])
    _add_native(s, 'PathMembers', 'String[]', [('FileName', 'String'), ('Path', 'String')])
    _add_native(s, 'CanResolvePath', 'Bool', [('FileName', 'String'), ('Path', 'String')])
    _add_native(s, 'IsPathString', 'Bool', [('FileName', 'String'), ('Path', 'String')])
    _add_native(s, 'IsPathNumber', 'Bool', [('FileName', 'String'), ('Path', 'String')])
    _add_native(s, 'IsPathArray', 'Bool', [('FileName', 'String'), ('Path', 'String')])
    _add_native(s, 'IsPathObject', 'Bool', [('FileName', 'String'), ('Path', 'String')])
    _add_native(s, 'IsPathForm', 'Bool', [('FileName', 'String'), ('Path', 'String')])
    _add_native(s, 'ClearPath', 'None', [('FileName', 'String'), ('Path', 'String')])
    _add_native(s, 'SetRawPathValue', 'Bool', [('FileName', 'String'), ('Path', 'String'), ('RawJSON', 'String')])
    return _write_and_check(s, tmp_dir)


def build_miscutil_pex(tmp_dir: Path) -> bytes:
    s = PexScript('MiscUtil', parent='')
    _add_native(s, 'FileExists', 'Bool', [('fileName', 'String')])
    _add_native(s, 'FilesInFolder', 'String[]', [('directoryPath', 'String'), ('extension', 'String')])
    _add_native(s, 'FoldersInFolder', 'String[]', [('directoryPath', 'String')])
    _add_native(s, 'ReadFromFile', 'String', [('fileName', 'String')])
    _add_native(s, 'WriteToFile', 'Bool', [('fileName', 'String'), ('text', 'String'), ('append', 'Bool'), ('timestamp', 'Bool')])
    _add_native(s, 'PrintConsole', 'None', [('text', 'String')])
    _add_native(s, 'SetFreeCameraState', 'None', [('enable', 'Bool'), ('speed', 'Float')])
    _add_native(s, 'ToggleFreeCamera', 'None', [('stopTime', 'Bool')])
    _add_native(s, 'SetFreeCameraSpeed', 'None', [('speed', 'Float')])
    _add_native(s, 'SetMenus', 'None', [('enabled', 'Bool')])
    _add_native(s, 'GetRaceEditorID', 'String', [('raceForm', 'Race')])
    _add_native(s, 'GetActorRaceEditorID', 'String', [('actorRef', 'Actor')])
    _add_native(s, 'ScanCellNPCs', 'Actor[]', [('CenterOn', 'ObjectReference'), ('radius', 'Float'), ('HasKeyword', 'Keyword'), ('IgnoreDead', 'Bool')])
    _add_native(s, 'ScanCellNPCsByFaction', 'Actor[]', [('FindFaction', 'Faction'), ('CenterOn', 'ObjectReference'), ('radius', 'Float'), ('minRank', 'Int'), ('maxRank', 'Int'), ('IgnoreDead', 'Bool')])
    _add_native(s, 'ScanCellObjects', 'ObjectReference[]', [('formType', 'Int'), ('CenterOn', 'ObjectReference'), ('radius', 'Float'), ('HasKeyword', 'Keyword')])
    _add_native(s, 'GetNodeRotation', 'Float', [('obj', 'ObjectReference'), ('nodeName', 'String'), ('firstPerson', 'Bool'), ('rotationType', 'Int')])
    _add_native(s, 'SetNodeRotation', 'None', [('obj', 'ObjectReference'), ('nodeName', 'String'), ('firstPerson', 'Bool'), ('value', 'Float'), ('rotationType', 'Int')])
    return _write_and_check(s, tmp_dir)


def build_actorutil_pex(tmp_dir: Path) -> bytes:
    s = PexScript('ActorUtil', parent='')
    _add_native(s, 'AddPackageOverride', 'None', [('targetActor', 'Actor'), ('targetPackage', 'Package'), ('priority', 'Int'), ('flags', 'Int')])
    _add_native(s, 'RemovePackageOverride', 'Bool', [('targetActor', 'Actor'), ('targetPackage', 'Package')])
    _add_native(s, 'CountPackageOverride', 'Int', [('targetActor', 'Actor')])
    _add_native(s, 'ClearPackageOverride', 'Int', [('targetActor', 'Actor')])
    _add_native(s, 'RemoveAllPackageOverride', 'Int', [('targetPackage', 'Package')])
    _add_native(s, 'GetPackageOverride', 'Package', [('targetActor', 'Actor')])
    return _write_and_check(s, tmp_dir)


def build_jcontainers_pex(tmp_dir: Path) -> bytes:
    s = PexScript('JContainers', parent='')
    _add_native(s, 'APIVersion', 'Int', [])
    _add_native(s, 'featureVersion', 'Int', [])
    _add_native(s, 'isInstalled', 'Bool', [])
    _add_native(s, 'fileExistsAtPath', 'Bool', [('path', 'String')])
    _add_native(s, 'contentsOfDirectoryAtPath', 'String[]', [('directoryPath', 'String'), ('extension', 'String')])
    _add_native(s, 'removeFileAtPath', 'None', [('path', 'String')])
    _add_native(s, 'userDirectory', 'String', [])
    return _write_and_check(s, tmp_dir)


def build_jvalue_pex(tmp_dir: Path) -> bytes:
    s = PexScript('JValue', parent='')
    _add_native(s, 'retain', 'Int', [('object', 'Int'), ('tag', 'String')])
    _add_native(s, 'release', 'Int', [('object', 'Int')])
    _add_native(s, 'releaseAndZero', 'Int', [('object', 'Int')])
    _add_native(s, 'zeroLifetime', 'Int', [('object', 'Int')])
    _add_native(s, 'addToPool', 'Int', [('object', 'Int'), ('poolName', 'String')])
    _add_native(s, 'cleanPool', 'None', [('poolName', 'String')])
    _add_native(s, 'releaseObjectsWithTag', 'None', [('tag', 'String')])
    for nm in ['isExists', 'isArray', 'isMap', 'isFormMap', 'isIntegerMap', 'empty']:
        _add_native(s, nm, 'Bool', [('object', 'Int')])
    _add_native(s, 'count', 'Int', [('object', 'Int')])
    _add_native(s, 'clear', 'None', [('object', 'Int')])
    _add_native(s, 'readFromFile', 'Int', [('filePath', 'String')])
    _add_native(s, 'readFromDirectory', 'Int', [('directoryPath', 'String'), ('extension', 'String')])
    _add_native(s, 'objectFromPrototype', 'Int', [('prototype', 'String')])
    _add_native(s, 'writeToFile', 'None', [('object', 'Int'), ('filePath', 'String')])
    _add_native(s, 'shallowCopy', 'Int', [('object', 'Int')])
    _add_native(s, 'deepCopy', 'Int', [('object', 'Int')])
    _add_native(s, 'hasPath', 'Bool', [('object', 'Int'), ('path', 'String')])
    _add_native(s, 'solvedValueType', 'Int', [('object', 'Int'), ('path', 'String')])
    for suf, t in [('Flt', 'Float'), ('Int', 'Int'), ('Str', 'String'), ('Obj', 'Int'), ('Form', 'Form')]:
        _add_native(s, f'solve{suf}', t, [('object', 'Int'), ('path', 'String'), ('default', t)])
        _add_native(s, f'solve{suf}Setter', 'Bool', [('object', 'Int'), ('path', 'String'), ('value', t), ('createMissingKeys', 'Bool')])
        _add_native(s, f'evalLua{suf}', t, [('object', 'Int'), ('luaCode', 'String'), ('default', t)])
    _add_native(s, 'enableAPILog', 'None', [('enable', 'Bool')])
    return _write_and_check(s, tmp_dir)


def build_jarray_pex(tmp_dir: Path) -> bytes:
    s = PexScript('JArray', parent='')
    _add_native(s, 'object', 'Int', [])
    _add_native(s, 'objectWithSize', 'Int', [('size', 'Int')])
    _add_native(s, 'objectWithInts', 'Int', [('values', 'Int[]')])
    _add_native(s, 'objectWithStrings', 'Int', [('values', 'String[]')])
    _add_native(s, 'objectWithFloats', 'Int', [('values', 'Float[]')])
    _add_native(s, 'objectWithBooleans', 'Int', [('values', 'Bool[]')])
    _add_native(s, 'objectWithForms', 'Int', [('values', 'Form[]')])
    _add_native(s, 'subArray', 'Int', [('object', 'Int'), ('startIndex', 'Int'), ('endIndex', 'Int')])
    _add_native(s, 'addFromArray', 'None', [('object', 'Int'), ('anotherArray', 'Int'), ('insertAtIndex', 'Int')])
    _add_native(s, 'addFromFormList', 'None', [('object', 'Int'), ('source', 'FormList'), ('insertAtIndex', 'Int')])
    for suf, t in [('Int', 'Int'), ('Flt', 'Float'), ('Str', 'String'), ('Obj', 'Int'), ('Form', 'Form')]:
        _add_native(s, f'get{suf}', t, [('object', 'Int'), ('index', 'Int'), ('default', t)])
        _add_native(s, f'find{suf}', 'Int', [('object', 'Int'), ('value', t), ('pyIndex', 'Int')])
        _add_native(s, f'set{suf}', 'None', [('object', 'Int'), ('index', 'Int'), ('value', t)])
        _add_native(s, f'add{suf}', 'None', [('object', 'Int'), ('value', t), ('addToIndex', 'Int')])
    for suf, at in [('Int', 'Int[]'), ('Float', 'Float[]'), ('String', 'String[]'), ('Form', 'Form[]')]:
        _add_native(s, f'as{suf}Array', at, [('object', 'Int')])
    _add_native(s, 'count', 'Int', [('object', 'Int')])
    _add_native(s, 'clear', 'None', [('object', 'Int')])
    _add_native(s, 'eraseIndex', 'None', [('object', 'Int'), ('index', 'Int')])
    _add_native(s, 'eraseRange', 'None', [('object', 'Int'), ('first', 'Int'), ('last', 'Int')])
    _add_native(s, 'valueType', 'Int', [('object', 'Int'), ('index', 'Int')])
    _add_native(s, 'swapItems', 'None', [('object', 'Int'), ('indexA', 'Int'), ('indexB', 'Int')])
    _add_native(s, 'sort', 'Int', [('object', 'Int')])
    _add_native(s, 'unique', 'Int', [('object', 'Int')])
    _add_native(s, 'reverse', 'Int', [('object', 'Int')])
    for nm, t, at in [('Integer', 'Int', 'Int[]'), ('Float', 'Float', 'Float[]'),
                      ('String', 'String', 'String[]'), ('Form', 'Form', 'Form[]')]:
        _add_native(s, f'writeTo{nm}PArray', 'Bool', [
            ('object', 'Int'), ('targetArray', at), ('writeAtIdx', 'Int'),
            ('stopWriteAtIdx', 'Int'), ('readIdx', 'Int'), ('defaultRead', t),
        ])
    return _write_and_check(s, tmp_dir)


def _build_jmap_like_pex(tmp_dir: Path, cls: str, key_t: str, key_arr_t: str) -> bytes:
    s = PexScript(cls, parent='')
    _add_native(s, 'object', 'Int', [])
    for suf, t in [('Int', 'Int'), ('Flt', 'Float'), ('Str', 'String'), ('Obj', 'Int'), ('Form', 'Form')]:
        _add_native(s, f'get{suf}', t, [('object', 'Int'), ('key', key_t), ('default', t)])
        _add_native(s, f'set{suf}', 'None', [('object', 'Int'), ('key', key_t), ('value', t)])
    _add_native(s, 'hasKey', 'Bool', [('object', 'Int'), ('key', key_t)])
    _add_native(s, 'valueType', 'Int', [('object', 'Int'), ('key', key_t)])
    _add_native(s, 'allKeys', 'Int', [('object', 'Int')])
    _add_native(s, 'allKeysPArray', key_arr_t, [('object', 'Int')])
    _add_native(s, 'allValues', 'Int', [('object', 'Int')])
    _add_native(s, 'removeKey', 'Bool', [('object', 'Int'), ('key', key_t)])
    _add_native(s, 'count', 'Int', [('object', 'Int')])
    _add_native(s, 'clear', 'None', [('object', 'Int')])
    _add_native(s, 'addPairs', 'None', [('object', 'Int'), ('source', 'Int'), ('overrideDuplicates', 'Bool')])
    _add_native(s, 'nextKey', key_t, [('object', 'Int'), ('previousKey', key_t), ('endKey', key_t)])
    _add_native(s, 'getNthKey', key_t, [('object', 'Int'), ('keyIndex', 'Int')])
    return _write_and_check(s, tmp_dir)


def build_jdb_pex(tmp_dir: Path) -> bytes:
    s = PexScript('JDB', parent='')
    for suf, t in [('Flt', 'Float'), ('Int', 'Int'), ('Str', 'String'), ('Obj', 'Int'), ('Form', 'Form')]:
        _add_native(s, f'solve{suf}', t, [('path', 'String'), ('default', t)])
        _add_native(s, f'solve{suf}Setter', 'Bool', [('path', 'String'), ('value', t), ('createMissingKeys', 'Bool')])
    _add_native(s, 'setObj', 'None', [('key', 'String'), ('object', 'Int')])
    _add_native(s, 'hasPath', 'Bool', [('path', 'String')])
    _add_native(s, 'allKeys', 'Int', [])
    _add_native(s, 'allValues', 'Int', [])
    _add_native(s, 'writeToFile', 'None', [('path', 'String')])
    _add_native(s, 'root', 'Int', [])
    return _write_and_check(s, tmp_dir)


def build_jformdb_pex(tmp_dir: Path) -> bytes:
    s = PexScript('JFormDB', parent='')
    _add_native(s, 'setEntry', 'None', [('storageName', 'String'), ('fKey', 'Form'), ('entry', 'Int')])
    _add_native(s, 'makeEntries', 'Int', [('storageName', 'String')])
    _add_native(s, 'findEntry', 'Int', [('storageName', 'String'), ('fKey', 'Form')])
    for suf, t in [('Flt', 'Float'), ('Int', 'Int'), ('Str', 'String'), ('Obj', 'Int'), ('Form', 'Form')]:
        _add_native(s, f'solve{suf}', t, [('fKey', 'Form'), ('path', 'String'), ('default', t)])
        _add_native(s, f'solve{suf}Setter', 'Bool', [('fKey', 'Form'), ('path', 'String'), ('value', t), ('createMissingKeys', 'Bool')])
        _add_native(s, f'get{suf}', t, [('fKey', 'Form'), ('key', 'String')])
        _add_native(s, f'set{suf}', 'None', [('fKey', 'Form'), ('key', 'String'), ('value', t)])
    _add_native(s, 'hasPath', 'Bool', [('fKey', 'Form'), ('path', 'String')])
    _add_native(s, 'allKeys', 'Int', [('fKey', 'Form'), ('key', 'String')])
    _add_native(s, 'allValues', 'Int', [('fKey', 'Form'), ('key', 'String')])
    return _write_and_check(s, tmp_dir)


def build_jstring_pex(tmp_dir: Path) -> bytes:
    s = PexScript('JString', parent='')
    _add_native(s, 'wrap', 'Int', [('sourceText', 'String'), ('charactersPerLine', 'Int')])
    _add_native(s, 'encodeFormToString', 'String', [('value', 'Form')])
    _add_native(s, 'decodeFormStringToForm', 'Form', [('formString', 'String')])
    _add_native(s, 'generateUUID', 'String', [])
    return _write_and_check(s, tmp_dir)


def build_nioverride_pex(tmp_dir: Path) -> bytes:
    s = PexScript('NiOverride', parent='')

    fn_ver = s.add_fn('GetScriptVersion', ret='Int', params=[], is_static=True)
    fn_ver.ret(6)

    # Legacy morph wrappers (RaceMenu 3.4.5 compatibility)
    fn_smv = s.add_fn('SetMorphValue', ret='None', params=[('ref', 'ObjectReference'), ('morphName', 'String'), ('value', 'Float')], is_static=True)
    fn_smv.call_static('NiOverride', 'SetBodyMorph', Ident('ref'), Ident('morphName'), 'RSMLegacy', Ident('value'))
    fn_smv.ret()

    fn_gmv = s.add_fn('GetMorphValue', ret='Float', params=[('ref', 'ObjectReference'), ('morphName', 'String')], is_static=True)
    fn_gmv.ret(fn_gmv.call_static('NiOverride', 'GetBodyMorph', Ident('ref'), Ident('morphName'), 'RSMLegacy', ret='Float'))

    fn_cmv = s.add_fn('ClearMorphValue', ret='None', params=[('ref', 'ObjectReference'), ('morphName', 'String')], is_static=True)
    fn_cmv.call_static('NiOverride', 'ClearBodyMorph', Ident('ref'), Ident('morphName'), 'RSMLegacy')
    fn_cmv.ret()

    # Overlay counts (8)
    for nm in ('GetNumBodyOverlays', 'GetNumHandOverlays', 'GetNumFeetOverlays', 'GetNumFaceOverlays',
               'GetNumSpellBodyOverlays', 'GetNumSpellHandOverlays', 'GetNumSpellFeetOverlays', 'GetNumSpellFaceOverlays'):
        _add_native(s, nm, 'Int', [])

    # Overlays (7)
    p_ref = [('akRef', 'ObjectReference')]
    _add_native(s, 'AddOverlays', 'None', p_ref)
    _add_native(s, 'HasOverlays', 'Bool', p_ref)
    _add_native(s, 'RemoveOverlays', 'None', p_ref)
    _add_native(s, 'RevertOverlays', 'None', p_ref)
    _add_native(s, 'RevertOverlay', 'None', [('akRef', 'ObjectReference'), ('nodeName', 'String'), ('key', 'Int'), ('index', 'Int')])
    _add_native(s, 'RevertHeadOverlays', 'None', p_ref)
    _add_native(s, 'RevertHeadOverlay', 'None', [('akRef', 'ObjectReference'), ('nodeName', 'String'), ('key', 'Int'), ('index', 'Int')])

    # Armor overrides (17)
    p_a7 = [('akRef', 'ObjectReference'), ('isFemale', 'Bool'), ('akArmor', 'Armor'), ('akAddon', 'ArmorAddon'),
            ('nodeName', 'String'), ('key', 'Int'), ('index', 'Int')]
    _add_native(s, 'HasOverride', 'Bool', p_a7)
    for suf, t in (('Float', 'Float'), ('Int', 'Int'), ('Bool', 'Bool'), ('String', 'String'), ('TextureSet', 'TextureSet')):
        _add_native(s, f'AddOverride{suf}', 'None', p_a7 + [('value', t), ('persist', 'Bool')])
    _add_native(s, 'ApplyOverrides', 'None', p_ref)
    _add_native(s, 'HasArmorAddonNode', 'Bool', [
        ('akRef', 'ObjectReference'), ('firstPerson', 'Bool'), ('akArmor', 'Armor'),
        ('akAddon', 'ArmorAddon'), ('nodeName', 'String'), ('debug', 'Bool'),
    ])
    for suf, t in (('Float', 'Float'), ('Int', 'Int'), ('Bool', 'Bool'), ('String', 'String'), ('TextureSet', 'TextureSet')):
        _add_native(s, f'GetOverride{suf}', t, p_a7)
    p_p7 = [('akRef', 'ObjectReference'), ('firstPerson', 'Bool'), ('akArmor', 'Armor'), ('akAddon', 'ArmorAddon'),
            ('nodeName', 'String'), ('key', 'Int'), ('index', 'Int')]
    for suf, t in (('Float', 'Float'), ('Int', 'Int'), ('Bool', 'Bool'), ('String', 'String')):
        _add_native(s, f'GetProperty{suf}', t, p_p7)

    # Node overrides (16)
    p_n5 = [('akRef', 'ObjectReference'), ('isFemale', 'Bool'), ('nodeName', 'String'), ('key', 'Int'), ('index', 'Int')]
    _add_native(s, 'HasNodeOverride', 'Bool', p_n5)
    for suf, t in (('Float', 'Float'), ('Int', 'Int'), ('Bool', 'Bool'), ('String', 'String'), ('TextureSet', 'TextureSet')):
        _add_native(s, f'AddNodeOverride{suf}', 'None', p_n5 + [('value', t), ('persist', 'Bool')])
    _add_native(s, 'ApplyNodeOverrides', 'None', p_ref)
    for suf, t in (('Float', 'Float'), ('Int', 'Int'), ('Bool', 'Bool'), ('String', 'String'), ('TextureSet', 'TextureSet')):
        _add_native(s, f'GetNodeOverride{suf}', t, p_n5)
    p_np5 = [('akRef', 'ObjectReference'), ('firstPerson', 'Bool'), ('nodeName', 'String'), ('key', 'Int'), ('index', 'Int')]
    for suf, t in (('Float', 'Float'), ('Int', 'Int'), ('Bool', 'Bool'), ('String', 'String')):
        _add_native(s, f'GetNodeProperty{suf}', t, p_np5)

    # Weapon overrides (17)
    p_w7 = [('akRef', 'ObjectReference'), ('isFemale', 'Bool'), ('firstPerson', 'Bool'), ('akWeapon', 'Weapon'),
            ('nodeName', 'String'), ('key', 'Int'), ('index', 'Int')]
    _add_native(s, 'HasWeaponOverride', 'Bool', p_w7)
    for suf, t in (('Float', 'Float'), ('Int', 'Int'), ('Bool', 'Bool'), ('String', 'String'), ('TextureSet', 'TextureSet')):
        _add_native(s, f'AddWeaponOverride{suf}', 'None', p_w7 + [('value', t), ('persist', 'Bool')])
    _add_native(s, 'ApplyWeaponOverrides', 'None', p_ref)
    _add_native(s, 'HasWeaponNode', 'Bool', [
        ('akRef', 'ObjectReference'), ('firstPerson', 'Bool'), ('akWeapon', 'Weapon'),
        ('nodeName', 'String'), ('debug', 'Bool'),
    ])
    for suf, t in (('Float', 'Float'), ('Int', 'Int'), ('Bool', 'Bool'), ('String', 'String'), ('TextureSet', 'TextureSet')):
        _add_native(s, f'GetWeaponOverride{suf}', t, p_w7)
    p_wp6 = [('akRef', 'ObjectReference'), ('firstPerson', 'Bool'), ('akWeapon', 'Weapon'),
             ('nodeName', 'String'), ('key', 'Int'), ('index', 'Int')]
    for suf, t in (('Float', 'Float'), ('Int', 'Int'), ('Bool', 'Bool'), ('String', 'String')):
        _add_native(s, f'GetWeaponProperty{suf}', t, p_wp6)

    # Skin overrides (16)
    p_s6 = [('akRef', 'ObjectReference'), ('isFemale', 'Bool'), ('firstPerson', 'Bool'),
            ('slotMask', 'Int'), ('key', 'Int'), ('index', 'Int')]
    _add_native(s, 'HasSkinOverride', 'Bool', p_s6)
    for suf, t in (('Float', 'Float'), ('Int', 'Int'), ('Bool', 'Bool'), ('String', 'String'), ('TextureSet', 'TextureSet')):
        _add_native(s, f'AddSkinOverride{suf}', 'None', p_s6 + [('value', t), ('persist', 'Bool')])
    _add_native(s, 'ApplySkinOverrides', 'None', p_ref)
    for suf, t in (('Float', 'Float'), ('Int', 'Int'), ('Bool', 'Bool'), ('String', 'String'), ('TextureSet', 'TextureSet')):
        _add_native(s, f'GetSkinOverride{suf}', t, p_s6)
    p_sp5 = [('akRef', 'ObjectReference'), ('firstPerson', 'Bool'), ('slotMask', 'Int'), ('key', 'Int'), ('index', 'Int')]
    for suf, t in (('Float', 'Float'), ('Int', 'Int'), ('Bool', 'Bool'), ('String', 'String')):
        _add_native(s, f'GetSkinProperty{suf}', t, p_sp5)

    # Remove functions (19)
    _add_native(s, 'RemoveAllOverrides', 'None', [])
    _add_native(s, 'RemoveAllReferenceOverrides', 'None', p_ref)
    _add_native(s, 'RemoveAllArmorOverrides', 'None', [('akRef', 'ObjectReference'), ('isFemale', 'Bool'), ('akArmor', 'Armor')])
    _add_native(s, 'RemoveAllArmorAddonOverrides', 'None', [('akRef', 'ObjectReference'), ('isFemale', 'Bool'), ('akArmor', 'Armor'), ('akAddon', 'ArmorAddon')])
    _add_native(s, 'RemoveAllArmorAddonNodeOverrides', 'None', [('akRef', 'ObjectReference'), ('isFemale', 'Bool'), ('akArmor', 'Armor'), ('akAddon', 'ArmorAddon'), ('nodeName', 'String')])
    _add_native(s, 'RemoveOverride', 'None', p_a7)

    _add_native(s, 'RemoveAllNodeOverrides', 'None', [])
    _add_native(s, 'RemoveAllReferenceNodeOverrides', 'None', p_ref)
    _add_native(s, 'RemoveAllNodeNameOverrides', 'None', [('akRef', 'ObjectReference'), ('isFemale', 'Bool'), ('nodeName', 'String')])
    _add_native(s, 'RemoveNodeOverride', 'None', p_n5)

    _add_native(s, 'RemoveAllWeaponBasedOverrides', 'None', [])
    _add_native(s, 'RemoveAllReferenceWeaponOverrides', 'None', p_ref)
    _add_native(s, 'RemoveAllWeaponOverrides', 'None', [('akRef', 'ObjectReference'), ('isFemale', 'Bool'), ('firstPerson', 'Bool'), ('akWeapon', 'Weapon')])
    _add_native(s, 'RemoveAllWeaponNodeOverrides', 'None', [('akRef', 'ObjectReference'), ('isFemale', 'Bool'), ('firstPerson', 'Bool'), ('akWeapon', 'Weapon'), ('nodeName', 'String')])
    _add_native(s, 'RemoveWeaponOverride', 'None', p_w7)

    _add_native(s, 'RemoveAllSkinBasedOverrides', 'None', [])
    _add_native(s, 'RemoveAllReferenceSkinOverrides', 'None', p_ref)
    _add_native(s, 'RemoveAllSkinOverrides', 'None', [('akRef', 'ObjectReference'), ('isFemale', 'Bool'), ('firstPerson', 'Bool'), ('slotMask', 'Int')])
    _add_native(s, 'RemoveSkinOverride', 'None', p_s6)

    # BodyMorphs (14)
    _add_native(s, 'HasBodyMorph', 'Bool', [('akRef', 'ObjectReference'), ('morphName', 'String'), ('keyName', 'String')])
    _add_native(s, 'SetBodyMorph', 'None', [('akRef', 'ObjectReference'), ('morphName', 'String'), ('keyName', 'String'), ('value', 'Float')])
    _add_native(s, 'GetBodyMorph', 'Float', [('akRef', 'ObjectReference'), ('morphName', 'String'), ('keyName', 'String')])
    _add_native(s, 'ClearBodyMorph', 'None', [('akRef', 'ObjectReference'), ('morphName', 'String'), ('keyName', 'String')])
    _add_native(s, 'HasBodyMorphKey', 'Bool', [('akRef', 'ObjectReference'), ('keyName', 'String')])
    _add_native(s, 'ClearBodyMorphKeys', 'None', [('akRef', 'ObjectReference'), ('keyName', 'String')])
    _add_native(s, 'HasBodyMorphName', 'Bool', [('akRef', 'ObjectReference'), ('morphName', 'String')])
    _add_native(s, 'ClearBodyMorphNames', 'None', [('akRef', 'ObjectReference'), ('morphName', 'String')])
    _add_native(s, 'ClearMorphs', 'None', p_ref)
    _add_native(s, 'UpdateModelWeight', 'None', p_ref)
    _add_native(s, 'GetMorphNames', 'String[]', p_ref)
    _add_native(s, 'GetMorphKeys', 'String[]', [('akRef', 'ObjectReference'), ('morphName', 'String')])
    _add_native(s, 'GetMorphedReferences', 'ObjectReference[]', [])
    _add_native(s, 'ForEachMorphedReference', 'None', [('callback', 'String'), ('receiver', 'Form')])

    # Unique Items & Dyeing & TintCache (14)
    _add_native(s, 'GetItemUniqueID', 'Int', [('akRef', 'ObjectReference'), ('weaponSlot', 'Int'), ('slotMask', 'Int'), ('makeUnique', 'Bool')])
    _add_native(s, 'GetObjectUniqueID', 'Int', [('akRef', 'ObjectReference'), ('makeUnique', 'Bool')])
    _add_native(s, 'GetFormFromUniqueID', 'Form', [('uniqueId', 'Int')])
    _add_native(s, 'GetOwnerOfUniqueID', 'Form', [('uniqueId', 'Int')])
    _add_native(s, 'SetItemDyeColor', 'None', [('uniqueId', 'Int'), ('maskIndex', 'Int'), ('color', 'Int')])
    _add_native(s, 'GetItemDyeColor', 'Int', [('uniqueId', 'Int'), ('maskIndex', 'Int')])
    _add_native(s, 'ClearItemDyeColor', 'None', [('uniqueId', 'Int'), ('maskIndex', 'Int')])
    _add_native(s, 'UpdateItemDyeColor', 'None', [('akRef', 'ObjectReference'), ('uniqueId', 'Int')])
    _add_native(s, 'EnableTintTextureCache', 'None', [])
    _add_native(s, 'ReleaseTintTextureCache', 'None', [])
    _add_native(s, 'IsFormDye', 'Bool', [('akForm', 'Form')])
    _add_native(s, 'GetFormDyeColor', 'Int', [('akForm', 'Form')])
    _add_native(s, 'RegisterFormDyeColor', 'None', [('akForm', 'Form'), ('color', 'Int')])
    _add_native(s, 'UnregisterFormDyeColor', 'None', [('akForm', 'Form')])

    # Node Transforms (22)
    p_xf3 = [('akRef', 'ObjectReference'), ('firstPerson', 'Bool'), ('isFemale', 'Bool')]
    p_xf4 = p_xf3 + [('nodeName', 'String')]
    p_xf5 = p_xf4 + [('key', 'String')]
    _add_native(s, 'HasNodeTransformPosition', 'Bool', p_xf5)
    _add_native(s, 'AddNodeTransformPosition', 'None', p_xf5 + [('pos', 'Float[]')])
    _add_native(s, 'GetNodeTransformPosition', 'Float[]', p_xf5)
    _add_native(s, 'RemoveNodeTransformPosition', 'Bool', p_xf5)
    _add_native(s, 'HasNodeTransformScale', 'Bool', p_xf5)
    _add_native(s, 'AddNodeTransformScale', 'None', p_xf5 + [('scale', 'Float')])
    _add_native(s, 'GetNodeTransformScale', 'Float', p_xf5)
    _add_native(s, 'RemoveNodeTransformScale', 'Bool', p_xf5)
    _add_native(s, 'HasNodeTransformRotation', 'Bool', p_xf5)
    _add_native(s, 'AddNodeTransformRotation', 'None', p_xf5 + [('rot', 'Float[]')])
    _add_native(s, 'GetNodeTransformRotation', 'Float[]', p_xf5 + [('type', 'Int')])
    _add_native(s, 'RemoveNodeTransformRotation', 'Bool', p_xf5)
    _add_native(s, 'UpdateAllReferenceTransforms', 'None', p_ref)
    _add_native(s, 'UpdateNodeTransform', 'None', p_xf4)
    _add_native(s, 'RemoveAllReferenceTransforms', 'None', p_ref)
    _add_native(s, 'RemoveAllTransforms', 'None', [])
    _add_native(s, 'GetInverseTransform', 'Float', [('inPosition', 'Float[]'), ('inRotation', 'Float[]'), ('inScale', 'Float')])
    _add_native(s, 'SetNodeDestination', 'None', [('akRef', 'ObjectReference'), ('firstPerson', 'Bool'), ('isFemale', 'Bool'), ('nodeName', 'String'), ('destination', 'String')])
    _add_native(s, 'RemoveNodeDestination', 'Bool', p_xf4)
    _add_native(s, 'GetNodeDestination', 'String', p_xf4)
    _add_native(s, 'GetNodeTransformNames', 'String[]', p_xf3)
    _add_native(s, 'GetNodeTransformKeys', 'String[]', p_xf4)

    # Extra Data (7)
    p_ed4 = [('akRef', 'ObjectReference'), ('firstPerson', 'Bool'), ('nodeName', 'String'), ('key', 'String')]
    _add_native(s, 'GetBooleanExtraData', 'Bool', p_ed4)
    _add_native(s, 'GetIntegerExtraData', 'Int', p_ed4)
    _add_native(s, 'GetIntegersExtraData', 'Int[]', p_ed4)
    _add_native(s, 'GetFloatExtraData', 'Float', p_ed4)
    _add_native(s, 'GetFloatsExtraData', 'Float[]', p_ed4)
    _add_native(s, 'GetStringExtraData', 'String', p_ed4)
    _add_native(s, 'GetStringsExtraData', 'String[]', p_ed4)

    return _write_and_check(s, tmp_dir, allow_non_native=True)


def build_chargen_pex(tmp_dir: Path) -> bytes:
    s = PexScript('CharGen', parent='')

    fn_ver = s.add_fn('GetScriptVersion', ret='Int', params=[], is_static=True)
    fn_ver.ret(4)

    _add_native(s, 'SaveCharacter', 'None', [('strFile', 'String')])
    _add_native(s, 'LoadCharacterEx', 'Bool', [('akTarget', 'Actor'), ('akRace', 'Race'), ('strFile', 'String'), ('flags', 'Int')])
    _add_native(s, 'DeleteCharacter', 'None', [('strFile', 'String')])
    _add_native(s, 'DeleteFaceGenData', 'Int', [('akNPC', 'ActorBase')])
    _add_native(s, 'SaveExternalCharacter', 'None', [('strFile', 'String')])
    _add_native(s, 'LoadExternalCharacterEx', 'Bool', [('akTarget', 'Actor'), ('akRace', 'Race'), ('strFile', 'String'), ('flags', 'Int')])
    _add_native(s, 'ClearPreset', 'Bool', [('akNPC', 'ActorBase')])
    _add_native(s, 'ClearPresets', 'None', [])
    _add_native(s, 'IsExternalEnabled', 'Bool', [])
    _add_native(s, 'ExportHead', 'None', [('strFile', 'String')])
    _add_native(s, 'ExportSlot', 'None', [('strFile', 'String')])
    _add_native(s, 'LoadCharacterPresetEx', 'Bool', [('akTarget', 'Actor'), ('strFile', 'String'), ('hairColor', 'ColorForm'), ('flags', 'Int')])
    _add_native(s, 'SaveCharacterPreset', 'None', [('akTarget', 'Actor'), ('strFile', 'String')])

    fn_lc = s.add_fn('LoadCharacter', ret='Bool', params=[('akTarget', 'Actor'), ('akRace', 'Race'), ('strFile', 'String')], is_static=True)
    r = fn_lc.call_static('CharGen', 'LoadCharacterEx', Ident('akTarget'), Ident('akRace'), Ident('strFile'), 0, ret='Bool')
    fn_lc.ret(r)

    fn_lec = s.add_fn('LoadExternalCharacter', ret='Bool', params=[('akTarget', 'Actor'), ('akRace', 'Race'), ('strFile', 'String')], is_static=True)
    r = fn_lec.call_static('CharGen', 'LoadExternalCharacterEx', Ident('akTarget'), Ident('akRace'), Ident('strFile'), 0, ret='Bool')
    fn_lec.ret(r)

    fn_lcp = s.add_fn('LoadCharacterPreset', ret='Bool', params=[('akTarget', 'Actor'), ('strFile', 'String'), ('hairColor', 'ColorForm')], is_static=True)
    r = fn_lcp.call_static('CharGen', 'LoadCharacterPresetEx', Ident('akTarget'), Ident('strFile'), Ident('hairColor'), -1, ret='Bool')
    fn_lcp.ret(r)

    fn_sp = s.add_fn('SavePreset', ret='None', params=[('characterName', 'String')], is_static=True)
    sp_player = fn_sp.call_static('Game', 'GetPlayer', ret='Actor')
    fn_sp.call_static('CharGen', 'SaveCharacterPreset', sp_player, Ident('characterName'))
    fn_sp.ret()

    fn_lp = s.add_fn('LoadPreset', ret='Bool', params=[('characterName', 'String')], is_static=True)
    lp_player = fn_lp.call_static('Game', 'GetPlayer', ret='Actor')
    lp_hc_raw = fn_lp.call_static('Game', 'GetFormFromFile', 2049, 'RaceMenu.esp', ret='Form')
    lp_hc = fn_lp.cast(lp_hc_raw, 'ColorForm')
    lp_ret = fn_lp.call_static('CharGen', 'LoadCharacterPreset', lp_player, Ident('characterName'), lp_hc, ret='Bool')
    lbl_lp_done = fn_lp.new_label('lp_done')
    fn_lp.jmpf(lp_ret, lbl_lp_done)
    fn_lp.call_method(lp_player, 'SendModEvent', 'RSM_RequestTintSave', '', 0.0)
    fn_lp.label(lbl_lp_done)
    fn_lp.ret(lp_ret)

    return _write_and_check(s, tmp_dir, allow_non_native=True)


def build_pack_zip(output_zip: Path) -> Path:
    output_zip = Path(output_zip)
    output_zip.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        files = {
            'FISS.esp': build_fiss_esp_bytes(),
            'Scripts/ConsoleUtil.pex': build_consoleutil_pex(tmp),
            'Scripts/FISSInterface.pex': build_fiss_interface_pex(tmp),
            'Scripts/FISSFactory.pex': build_fiss_factory_pex(tmp),
            'Scripts/MfgConsoleFunc.pex': build_mfg_pex(tmp),
            'Scripts/PapyrusUtil.pex': build_papyrusutil_pex(tmp),
            'Scripts/StorageUtil.pex': build_storageutil_pex(tmp),
            'Scripts/JsonUtil.pex': build_jsonutil_pex(tmp),
            'Scripts/MiscUtil.pex': build_miscutil_pex(tmp),
            'Scripts/ActorUtil.pex': build_actorutil_pex(tmp),
            'Scripts/JContainers.pex': build_jcontainers_pex(tmp),
            'Scripts/JValue.pex': build_jvalue_pex(tmp),
            'Scripts/JArray.pex': build_jarray_pex(tmp),
            'Scripts/JMap.pex': _build_jmap_like_pex(tmp, 'JMap', 'String', 'String[]'),
            'Scripts/JIntMap.pex': _build_jmap_like_pex(tmp, 'JIntMap', 'Int', 'Int[]'),
            'Scripts/JFormMap.pex': _build_jmap_like_pex(tmp, 'JFormMap', 'Form', 'Form[]'),
            'Scripts/JDB.pex': build_jdb_pex(tmp),
            'Scripts/JFormDB.pex': build_jformdb_pex(tmp),
            'Scripts/JString.pex': build_jstring_pex(tmp),
            'Scripts/NiOverride.pex': build_nioverride_pex(tmp),
            'Scripts/CharGen.pex': build_chargen_pex(tmp),
        }
        manifest = {
            'version': PACK_VERSION,
            'plugins': PACK_PLUGINS,
            'files': sorted(files.keys()),
        }
        files['skse_plugin_pack.json'] = (json.dumps(manifest, indent=2) + '\n').encode('utf-8')

        tmp_zip = output_zip.with_suffix('.zip.tmp')
        with zipfile.ZipFile(tmp_zip, 'w', zipfile.ZIP_DEFLATED) as zf:
            for rel, data in files.items():
                zi = zipfile.ZipInfo(rel, date_time=(2026, 1, 1, 0, 0, 0))
                zf.writestr(zi, data)
        os.replace(tmp_zip, output_zip)
    return output_zip


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--out', type=Path, default=ROOT / 'build' / 'SKSEPluginPack.zip')
    args = p.parse_args()
    out = build_pack_zip(args.out)
    print(f'Built SKSE Plugin Pack v{PACK_VERSION} -> {out}')


if __name__ == '__main__':
    main()
