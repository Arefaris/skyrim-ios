#!/usr/bin/env python3
"""Build the bundled SKSE Native Plugin Pack (SKSEPluginPack.zip).

Produces:
  - FISS.esp                 (StartGameEnabled quest 0x01000D62 running FISSInterface)
  - Scripts/FISSInterface.pex
  - Scripts/FISSFactory.pex
  - Scripts/ConsoleUtil.pex
  - Scripts/MfgConsoleFunc.pex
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
from pex_asm import PexScript

PACK_VERSION = '1.0'
PACK_PLUGINS = ['ConsoleUtil', 'FISS', 'MfgConsoleFunc']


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


def build_consoleutil_pex(tmp_dir: Path) -> bytes:
    s = PexScript('ConsoleUtil', parent='')
    _add_native(s, 'GetVersion', 'Int', [])
    _add_native(s, 'ExecuteCommand', 'None', [('command', 'String')])
    _add_native(s, 'GetSelectedReference', 'ObjectReference', [])
    _add_native(s, 'SetSelectedReference', 'None', [('reference', 'ObjectReference')])
    _add_native(s, 'ReadMessage', 'String', [])
    _add_native(s, 'PrintMessage', 'None', [('message', 'String')])
    out_path = tmp_dir / 'ConsoleUtil.pex'
    parsed = s.write(str(out_path))
    assert all(f['native'] and f['static'] for f in parsed['functions'])
    return out_path.read_bytes()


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
    out_path = tmp_dir / 'MfgConsoleFunc.pex'
    parsed = s.write(str(out_path))
    assert all(f['native'] and f['static'] for f in parsed['functions'])
    return out_path.read_bytes()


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
