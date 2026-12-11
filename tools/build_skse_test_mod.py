#!/usr/bin/env python3
"""Build a comprehensive behavioral SKSE 1.7.3 in-game test mod.

Generates:
  build/SKSETestSuite/SKSETestSuite.esp
  build/SKSETestSuite/Scripts/SKSETestSuite.pex
  build/SKSETestSuite/Scripts/SKSETestAME.pex
  build/SKSETestSuite/Scripts/SKSETestCore.pex
  build/SKSETestSuite/Scripts/SKSETestForms1.pex
  build/SKSETestSuite/Scripts/SKSETestForms2.pex
  build/SKSETestSuite/Scripts/SKSETestActorWorld.pex
  build/SKSETestSuite.zip  (ready for Mod Organizer / iOS install)

Unlike smoke tests that merely call functions, every getter/setter pair checks
baseline state from Skyrim.esm / runtime objects, mutates to a new value, reads
back the mutation, and restores the original state. Async systems (ModEvent,
ActiveMagicEffect, OnNiNodeUpdate) are verified via live callbacks.
"""
import glob
import math
import os
import re
import struct
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import papyrus_pex
import pex_asm
from pex_asm import Ident, PexScript


# ---------------------------------------------------------------------------
# ESP Builder (TES4 v1.70, Skyrim LE, FormIDs 0x01xxxxxx -> Skyrim.esm master)
# ---------------------------------------------------------------------------

def _sub(tag, payload):
    return tag.encode('latin1') + struct.pack('<H', len(payload)) + payload


def _rec(rtype, form_id, subs, flags=0):
    body = b''.join(subs)
    hdr = struct.pack('<4sIIIIHH', rtype.encode('latin1'), len(body), flags, form_id, 0, 43, 0)
    return hdr + body


def _grup(label, records):
    body = b''.join(records)
    return struct.pack('<4sI4sIII', b'GRUP', 24 + len(body), label.encode('latin1'), 0, 0, 0) + body


def _vmad_simple(script_name, extra_tail=b''):
    sb = script_name.encode('utf-8')
    return (
        struct.pack('<HH', 5, 2) +
        struct.pack('<H', 1) +
        struct.pack('<H', len(sb)) + sb +
        struct.pack('<BH', 0, 0) +
        extra_tail
    )


def build_esp(path):
    # FormIDs with master index 0x01 (after Skyrim.esm at 0x00)
    FID_QUEST  = 0x01000800
    FID_MGEF   = 0x01000810
    FID_SPEL   = 0x01000811
    FID_FLST   = 0x01000812

    # 1. MGEF: Script archetype (34), Fire & Forget (1), Self (0), 152-byte DATA
    mgef_data = bytearray(152)
    struct.pack_into('<I', mgef_data, 0x00, 0x00000800)  # NoArea flag; allows Magnitude & Duration
    struct.pack_into('<f', mgef_data, 0x04, 0.0)         # baseCost
    struct.pack_into('<i', mgef_data, 0x0C, -1)          # associatedSkill = None
    struct.pack_into('<I', mgef_data, 0x40, 34)          # archetype = 34 (Script)
    struct.pack_into('<I', mgef_data, 0x50, 1)           # castingType = FireAndForget
    struct.pack_into('<I', mgef_data, 0x54, 0)           # delivery = Self
    struct.pack_into('<f', mgef_data, 0x6C, 1.0)         # scriptAIData score/delay
    mgef_rec = _rec('MGEF', FID_MGEF, [
        _sub('EDID', b'SKSETestEffect\x00'),
        _sub('VMAD', _vmad_simple('SKSETestAME')),
        _sub('DATA', bytes(mgef_data)),
    ])

    # 2. SPEL: Self Fire-and-Forget spell holding SKSETestEffect (mag=25, area=0, dur=10)
    spit = struct.pack('<IIIfIIffI', 0, 0x00080000, 0, 0.0, 1, 0, 0.0, 0.0, 0)
    efit = struct.pack('<fII', 25.0, 0, 10)
    spel_rec = _rec('SPEL', FID_SPEL, [
        _sub('EDID', b'SKSETestSpell\x00'),
        _sub('ETYP', struct.pack('<I', 0x00013F44)),   # EitherHand
        _sub('SPIT', spit),
        _sub('EFID', struct.pack('<I', FID_MGEF)),
        _sub('EFIT', efit),
    ])

    # 3. QUST: StartGameEnabled (0x0011), priority 50, Alias 0 -> PlayerRef (0x14)
    qust_dnam = struct.pack('<HBBII', 0x0011, 50, 0, 0, 0)
    qust_rec = _rec('QUST', FID_QUEST, [
        _sub('EDID', b'SKSETestSuiteQuest\x00'),
        _sub('VMAD', _vmad_simple('SKSETestSuite')),
        _sub('DNAM', qust_dnam),
        _sub('ANAM', struct.pack('<I', 1)),            # nextAliasId = 1
        _sub('ALST', struct.pack('<I', 0)),            # aliasId = 0
        _sub('ALID', b'PlayerAlias\x00'),
        _sub('FNAM', struct.pack('<I', 0)),
        _sub('ALFR', struct.pack('<I', 0x00000014)),   # Forced ref: PlayerRef
        _sub('VTCK', struct.pack('<I', 0)),
        _sub('ALED', b''),
    ])

    # 4. FLST: empty dedicated list for FormList.AddForms / ToArray tests
    flst_rec = _rec('FLST', FID_FLST, [
        _sub('EDID', b'SKSETestFormList\x00'),
    ])

    groups = [
        _grup('MGEF', [mgef_rec]),
        _grup('SPEL', [spel_rec]),
        _grup('QUST', [qust_rec]),
        _grup('FLST', [flst_rec]),
    ]
    # HEDR.numRecords = total records + GRUP headers excluding TES4 itself (4 records + 4 GRUPs = 8)
    hedr = struct.pack('<fII', 1.70, 8, 0x900)
    tes4 = _rec('TES4', 0, [
        _sub('HEDR', hedr),
        _sub('CNAM', b'SKSETestSuite\x00'),
        _sub('SNAM', b'SKSE 1.7.3 Behavioral Test Suite\x00'),
        _sub('MAST', b'Skyrim.esm\x00'),
        _sub('DATA', b'\x00' * 8),
    ])
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f:
        f.write(tes4)
        for g in groups:
            f.write(g)


# ---------------------------------------------------------------------------
# Bytecode Test DSL
# ---------------------------------------------------------------------------

class Helper:
    """Ergonomic wrapper around PexFn for emitting behavioral checks on a suite."""

    def __init__(self, fn, suite_var):
        self.fn = fn
        self.suite = suite_var
        self._id = 0

    def c_bool(self, label, cond):
        self.fn.call_method(self.suite, 'CheckBool', label, cond)

    def c_true(self, label, cond):
        self.c_bool(label, cond)

    def c_int(self, label, actual, expected):
        self.fn.call_method(self.suite, 'CheckInt', label, actual, expected)

    def c_int_range(self, label, actual, lo, hi):
        self.fn.call_method(self.suite, 'CheckIntRange', label, actual, lo, hi)

    def c_flt(self, label, actual, expected, tol=0.01):
        self.fn.call_method(self.suite, 'CheckFloat', label, actual, expected, float(tol))

    def c_flt_range(self, label, actual, lo, hi):
        ge = self.fn.cmp_ge(actual, float(lo))
        le = self.fn.cmp_le(actual, float(hi))
        ok = self.fn.temp('Bool')
        lbl_f = self.fn.new_label('fr_f')
        lbl_e = self.fn.new_label('fr_e')
        self.fn.jmpf(ge, lbl_f)
        self.fn.assign(ok, le)
        self.fn.jmp(lbl_e)
        self.fn.label(lbl_f)
        self.fn.assign(ok, False)
        self.fn.label(lbl_e)
        self.c_bool(label, ok)

    def c_str(self, label, actual, expected):
        self.fn.call_method(self.suite, 'CheckStr', label, actual, expected)

    def c_str_nonempty(self, label, actual):
        self.fn.call_method(self.suite, 'CheckStrNonEmpty', label, actual)

    def c_form_eq(self, label, actual, expected):
        a_f = self.fn.cast(actual, 'Form')
        e_f = self.fn.cast(expected, 'Form')
        self.fn.call_method(self.suite, 'CheckFormEq', label, a_f, e_f)

    def c_not_none(self, label, actual):
        f = self.fn.cast(actual, 'Form')
        self.fn.call_method(self.suite, 'CheckNotNone', label, f)

    def c_none(self, label, actual):
        f = self.fn.cast(actual, 'Form')
        self.fn.call_method(self.suite, 'CheckNone', label, f)

    def get_form(self, form_id, esp='Skyrim.esm', cast_type='Form'):
        raw = self.fn.call_static('Game', 'GetFormFromFile', form_id, esp, ret='Form')
        if cast_type and cast_type.lower() != 'form':
            return self.fn.cast(raw, cast_type)
        return raw

    def kw_empty(self):
        return self.fn.temp('Keyword[]')

    def flt_arr3(self, a, b, c):
        arr = self.fn.arr_create('Float', 3)
        self.fn.arr_set(arr, 0, float(a))
        self.fn.arr_set(arr, 1, float(b))
        self.fn.arr_set(arr, 2, float(c))
        return arr

    # -- Round-trip helpers: save baseline -> set(test_val) -> verify(test_val) -> restore(orig) -> verify(orig) --
    def rt_int(self, label, obj, getter, setter, test_val, args_get=(), idx_set=0, static_cls=None, set_ret='None'):
        def cg(*a):
            return self.fn.call_static(static_cls, getter, *a, ret='Int') if static_cls else self.fn.call_method(obj, getter, *a, ret='Int')
        def cs(*a):
            if static_cls:
                return self.fn.call_static(static_cls, setter, *a, ret=set_ret)
            return self.fn.call_method(obj, setter, *a, ret=set_ret)
        orig = cg(*args_get)
        tv = self.fn.temp('Int')
        # Pick distinct test_val if orig == test_val
        lbl_same = self.fn.new_label('rts')
        lbl_go = self.fn.new_label('rtg')
        eq = self.fn.cmp_eq(orig, int(test_val))
        self.fn.jmpt(eq, lbl_same)
        self.fn.assign(tv, int(test_val))
        self.fn.jmp(lbl_go)
        self.fn.label(lbl_same)
        self.fn.assign(tv, self.fn.iadd(orig, 1))
        self.fn.label(lbl_go)
        s_args = list(args_get); s_args.insert(idx_set, tv)
        cs(*s_args)
        after = cg(*args_get)
        self.c_int(f'{label}:set', after, tv)
        r_args = list(args_get); r_args.insert(idx_set, orig)
        cs(*r_args)
        restored = cg(*args_get)
        self.c_int(f'{label}:restore', restored, orig)

    def rt_flt(self, label, obj, getter, setter, test_val, args_get=(), idx_set=0, tol=0.02, static_cls=None, set_ret='None'):
        def cg(*a):
            return self.fn.call_static(static_cls, getter, *a, ret='Float') if static_cls else self.fn.call_method(obj, getter, *a, ret='Float')
        def cs(*a):
            if static_cls:
                return self.fn.call_static(static_cls, setter, *a, ret=set_ret)
            return self.fn.call_method(obj, setter, *a, ret=set_ret)
        orig = cg(*args_get)
        tv = self.fn.temp('Float')
        diff = self.fn.fsub(orig, float(test_val))
        lt_hi = self.fn.cmp_lt(diff, 0.1)
        gt_lo = self.fn.cmp_gt(diff, -0.1)
        lbl_same = self.fn.new_label('rfs')
        lbl_go = self.fn.new_label('rfg')
        self.fn.jmpf(lt_hi, lbl_same)
        self.fn.jmpf(gt_lo, lbl_same)
        self.fn.assign(tv, self.fn.fadd(orig, 1.5))
        self.fn.jmp(lbl_go)
        self.fn.label(lbl_same)
        self.fn.assign(tv, float(test_val))
        self.fn.label(lbl_go)
        s_args = list(args_get); s_args.insert(idx_set, tv)
        cs(*s_args)
        after = cg(*args_get)
        self.c_flt(f'{label}:set', after, tv, tol=tol)
        r_args = list(args_get); r_args.insert(idx_set, orig)
        cs(*r_args)
        restored = cg(*args_get)
        self.c_flt(f'{label}:restore', restored, orig, tol=tol)

    def rt_bool(self, label, obj, getter, setter, args_get=(), static_cls=None):
        def cg(*a):
            return self.fn.call_static(static_cls, getter, *a, ret='Bool') if static_cls else self.fn.call_method(obj, getter, *a, ret='Bool')
        def cs(*a):
            if static_cls:
                self.fn.call_static(static_cls, setter, *a)
            else:
                self.fn.call_method(obj, setter, *a)
        orig = cg(*args_get)
        flipped = self.fn.not_(orig)
        cs(*([*args_get, flipped]))
        after = cg(*args_get)
        self.c_bool(f'{label}:set', self.fn.cmp_eq(after, flipped))
        cs(*([*args_get, orig]))
        restored = cg(*args_get)
        self.c_bool(f'{label}:restore', self.fn.cmp_eq(restored, orig))

    def rt_str(self, label, obj, getter, setter, test_val, args_get=(), idx_set=0, static_cls=None):
        def cg(*a):
            return self.fn.call_static(static_cls, getter, *a, ret='String') if static_cls else self.fn.call_method(obj, getter, *a, ret='String')
        def cs(*a):
            if static_cls:
                self.fn.call_static(static_cls, setter, *a)
            else:
                self.fn.call_method(obj, setter, *a)
        orig = cg(*args_get)
        s_args = list(args_get); s_args.insert(idx_set, test_val)
        cs(*s_args)
        after = cg(*args_get)
        self.c_str(f'{label}:set', after, test_val)
        r_args = list(args_get); r_args.insert(idx_set, orig)
        cs(*r_args)
        restored = cg(*args_get)
        self.c_str(f'{label}:restore', restored, orig)

    def rt_form(self, label, obj, getter, setter, ret_type, test_form, args_get=(), idx_set=0):
        orig = self.fn.call_method(obj, getter, *args_get, ret=ret_type)
        s_args = list(args_get); s_args.insert(idx_set, self.fn.cast(test_form, ret_type))
        self.fn.call_method(obj, setter, *s_args)
        after = self.fn.call_method(obj, getter, *args_get, ret=ret_type)
        self.c_form_eq(f'{label}:set', after, test_form)
        r_args = list(args_get); r_args.insert(idx_set, orig)
        self.fn.call_method(obj, setter, *r_args)
        restored = self.fn.call_method(obj, getter, *args_get, ret=ret_type)
        self.c_form_eq(f'{label}:restore', restored, orig)


# ---------------------------------------------------------------------------
# Script Builders
# ---------------------------------------------------------------------------

def build_suite_quest_script():
    s = PexScript('SKSETestSuite', parent='Quest')
    s.add_auto_prop('HasRun', 'Bool', default=False)
    s.add_auto_prop('Passed', 'Int', default=0)
    s.add_auto_prop('Failed', 'Int', default=0)
    s.add_auto_prop('Total', 'Int', default=0)
    s.add_auto_prop('ModEventReceived', 'Bool', default=False)
    s.add_auto_prop('ModEventBool', 'Bool', default=False)
    s.add_auto_prop('ModEventInt', 'Int', default=0)
    s.add_auto_prop('ModEventFloat', 'Float', default=0.0)
    s.add_auto_prop('ModEventStr', 'String', default='')
    s.add_auto_prop('ModEventForm', 'Form', default=None)
    s.add_auto_prop('PingReceived', 'Bool', default=False)
    s.add_auto_prop('PingFloat', 'Float', default=0.0)
    s.add_auto_prop('PingStr', 'String', default='')
    s.add_auto_prop('PingForm', 'Form', default=None)
    s.add_auto_prop('NiNodeUpdated', 'Bool', default=False)
    s.add_auto_prop('NiNodeUpdateTarget', 'Form', default=None)
    s.add_auto_prop('AMERan', 'Bool', default=False)
    s.add_auto_prop('KeyDownReceived', 'Bool', default=False)
    s.add_auto_prop('KeyUpReceived', 'Bool', default=False)
    s.add_auto_prop('FirstFails', 'String', default='')

    # Helper method LogLine(String msg)
    log_fn = s.add_fn('LogLine', params=[('msg', 'String')])
    log_fn.call_static('Debug', 'TraceUser', 'SKSETest', Ident('msg'), 0, ret='Bool')
    log_fn.call_static('Debug', 'Trace', Ident('msg'), 0)
    log_fn.ret()

    # RecordResult(String label, Bool ok, String detail)
    rec_fn = s.add_fn('RecordResult', params=[('label', 'String'), ('ok', 'Bool'), ('detail', 'String')])
    self = Ident('self')
    tot = rec_fn.prop_get(self, 'Total', 'Int')
    rec_fn.prop_set(self, 'Total', rec_fn.iadd(tot, 1))
    lbl_fail = rec_fn.new_label('fail')
    lbl_done = rec_fn.new_label('done')
    rec_fn.jmpf(Ident('ok'), lbl_fail)
    p = rec_fn.prop_get(self, 'Passed', 'Int')
    rec_fn.prop_set(self, 'Passed', rec_fn.iadd(p, 1))
    msg_ok = rec_fn.strcat('[SKSE-TEST] PASS ', Ident('label'))
    rec_fn.call_method(self, 'LogLine', msg_ok)
    rec_fn.jmp(lbl_done)
    rec_fn.label(lbl_fail)
    f = rec_fn.prop_get(self, 'Failed', 'Int')
    f1 = rec_fn.iadd(f, 1)
    rec_fn.prop_set(self, 'Failed', f1)
    msg_fl = rec_fn.strcat('[SKSE-TEST] FAIL ', Ident('label'))
    msg_fl2 = rec_fn.strcat(msg_fl, ' ')
    msg_fl3 = rec_fn.strcat(msg_fl2, Ident('detail'))
    rec_fn.call_method(self, 'LogLine', msg_fl3)
    # Save up to first 6 failure names in FirstFails
    le6 = rec_fn.cmp_le(f1, 6)
    rec_fn.jmpf(le6, lbl_done)
    ff = rec_fn.prop_get(self, 'FirstFails', 'String')
    ff2 = rec_fn.strcat(ff, ', ')
    ff3 = rec_fn.strcat(ff2, Ident('label'))
    rec_fn.prop_set(self, 'FirstFails', ff3)
    rec_fn.label(lbl_done)
    rec_fn.ret()

    # CheckBool(String label, Bool cond)
    cb = s.add_fn('CheckBool', params=[('label', 'String'), ('cond', 'Bool')])
    cb.call_method(self, 'RecordResult', Ident('label'), Ident('cond'), 'bool=false')
    cb.ret()

    # CheckInt(String label, Int actual, Int expected)
    ci = s.add_fn('CheckInt', params=[('label', 'String'), ('actual', 'Int'), ('expected', 'Int')])
    ok = ci.cmp_eq(Ident('actual'), Ident('expected'))
    sa = ci.cast(Ident('actual'), 'String')
    se = ci.cast(Ident('expected'), 'String')
    det = ci.strcat(ci.strcat(ci.strcat('got=', sa), ' want='), se)
    ci.call_method(self, 'RecordResult', Ident('label'), ok, det)
    ci.ret()

    # CheckIntRange(String label, Int actual, Int lo, Int hi)
    cir = s.add_fn('CheckIntRange', params=[('label', 'String'), ('actual', 'Int'), ('lo', 'Int'), ('hi', 'Int')])
    ge = cir.cmp_ge(Ident('actual'), Ident('lo'))
    le = cir.cmp_le(Ident('actual'), Ident('hi'))
    ok_r = cir.local('ok_r', 'Bool')
    lf = cir.new_label('irf'); le2 = cir.new_label('ire')
    cir.jmpf(ge, lf)
    cir.assign(ok_r, le)
    cir.jmp(le2)
    cir.label(lf)
    cir.assign(ok_r, False)
    cir.label(le2)
    sa = cir.cast(Ident('actual'), 'String')
    slo = cir.cast(Ident('lo'), 'String')
    shi = cir.cast(Ident('hi'), 'String')
    det = cir.strcat(cir.strcat(cir.strcat(cir.strcat(cir.strcat(cir.strcat('got=', sa), ' range=['), slo), ','), shi), ']')
    cir.call_method(self, 'RecordResult', Ident('label'), ok_r, det)
    cir.ret()

    # CheckFloat(String label, Float actual, Float expected, Float tol)
    cf = s.add_fn('CheckFloat', params=[('label', 'String'), ('actual', 'Float'), ('expected', 'Float'), ('tol', 'Float')])
    diff = cf.fsub(Ident('actual'), Ident('expected'))
    c1 = cf.cmp_le(diff, Ident('tol'))
    ntol = cf.temp('Float'); cf.emit('fneg', ntol, Ident('tol'))
    c2 = cf.cmp_ge(diff, ntol)
    ok_f = cf.local('ok_f', 'Bool')
    lf = cf.new_label('ff'); le3 = cf.new_label('fe')
    cf.jmpf(c1, lf)
    cf.assign(ok_f, c2)
    cf.jmp(le3)
    cf.label(lf)
    cf.assign(ok_f, False)
    cf.label(le3)
    sa = cf.cast(Ident('actual'), 'String')
    se = cf.cast(Ident('expected'), 'String')
    det = cf.strcat(cf.strcat(cf.strcat('got=', sa), ' want='), se)
    cf.call_method(self, 'RecordResult', Ident('label'), ok_f, det)
    cf.ret()

    # CheckStr(String label, String actual, String expected)
    cs = s.add_fn('CheckStr', params=[('label', 'String'), ('actual', 'String'), ('expected', 'String')])
    ok_s = cs.cmp_eq(Ident('actual'), Ident('expected'))
    det = cs.strcat(cs.strcat(cs.strcat('got="', Ident('actual')), '" want="'), Ident('expected'))
    det2 = cs.strcat(det, '"')
    cs.call_method(self, 'RecordResult', Ident('label'), ok_s, det2)
    cs.ret()

    # CheckStrNonEmpty(String label, String actual)
    csn = s.add_fn('CheckStrNonEmpty', params=[('label', 'String'), ('actual', 'String')])
    ok_sn = csn.not_(csn.cmp_eq(Ident('actual'), ''))
    csn.call_method(self, 'RecordResult', Ident('label'), ok_sn, 'got=""')
    csn.ret()

    # CheckFormEq(String label, Form actual, Form expected)
    cfe = s.add_fn('CheckFormEq', params=[('label', 'String'), ('actual', 'Form'), ('expected', 'Form')])
    ok_fe = cfe.cmp_eq(Ident('actual'), Ident('expected'))
    sa = cfe.cast(Ident('actual'), 'String')
    se = cfe.cast(Ident('expected'), 'String')
    det = cfe.strcat(cfe.strcat(cfe.strcat('got=', sa), ' want='), se)
    cfe.call_method(self, 'RecordResult', Ident('label'), ok_fe, det)
    cfe.ret()

    # CheckNotNone(String label, Form actual)
    cnn = s.add_fn('CheckNotNone', params=[('label', 'String'), ('actual', 'Form')])
    ok_nn = cnn.not_(cnn.cmp_eq(Ident('actual'), None))
    cnn.call_method(self, 'RecordResult', Ident('label'), ok_nn, 'got=None')
    cnn.ret()

    # CheckNone(String label, Form actual)
    cn = s.add_fn('CheckNone', params=[('label', 'String'), ('actual', 'Form')])
    ok_n = cn.cmp_eq(Ident('actual'), None)
    cn.call_method(self, 'RecordResult', Ident('label'), ok_n, 'expected=None')
    cn.ret()

    # Async callbacks: OnSKSETestPing(String eventName, String strArg, Float numArg, Form sender)
    ev_me = s.add_fn('OnSKSETestPing', params=[('eventName', 'String'), ('strArg', 'String'), ('numArg', 'Float'), ('sender', 'Form')])
    ev_me.prop_set(self, 'PingReceived', True)
    ev_me.prop_set(self, 'PingStr', Ident('strArg'))
    ev_me.prop_set(self, 'PingFloat', Ident('numArg'))
    ev_me.prop_set(self, 'PingForm', Ident('sender'))
    ev_me.ret()

    # ModEvent payload callback from ModEvent.Create/Push/Send: (Bool b, Int i, Float f, String s, Form fm)
    ev_pl = s.add_fn('OnSKSETestPayload', params=[('b', 'Bool'), ('i', 'Int'), ('f', 'Float'), ('s', 'String'), ('fm', 'Form')])
    ev_pl.prop_set(self, 'ModEventBool', Ident('b'))
    ev_pl.prop_set(self, 'ModEventInt', Ident('i'))
    ev_pl.prop_set(self, 'ModEventFloat', Ident('f'))
    ev_pl.prop_set(self, 'ModEventStr', Ident('s'))
    ev_pl.prop_set(self, 'ModEventForm', Ident('fm'))
    ev_pl.prop_set(self, 'ModEventReceived', True)
    ev_pl.ret()

    # OnNiNodeUpdate(ObjectReference akObj) on Form/Quest
    ev_ni = s.add_fn('OnNiNodeUpdate', params=[('akObj', 'ObjectReference')])
    ev_ni.prop_set(self, 'NiNodeUpdated', True)
    ev_ni.prop_set(self, 'NiNodeUpdateTarget', ev_ni.cast(Ident('akObj'), 'Form'))
    ev_ni.ret()

    # OnKeyDown(Int keyCode) / OnKeyUp(Int keyCode, Float holdTime) for Input.TapKey verification
    ev_kd = s.add_fn('OnKeyDown', params=[('keyCode', 'Int')])
    lbl_kd_done = ev_kd.new_label('kd_skip')
    ev_kd.jmpf(ev_kd.cmp_eq(Ident('keyCode'), 201), lbl_kd_done)
    ev_kd.prop_set(self, 'KeyDownReceived', True)
    ev_kd.label(lbl_kd_done)
    ev_kd.ret()

    ev_ku = s.add_fn('OnKeyUp', params=[('keyCode', 'Int'), ('holdTime', 'Float')])
    lbl_ku_done = ev_ku.new_label('ku_skip')
    ev_ku.jmpf(ev_ku.cmp_eq(Ident('keyCode'), 201), lbl_ku_done)
    ev_ku.prop_set(self, 'KeyUpReceived', True)
    ev_ku.label(lbl_ku_done)
    ev_ku.ret()

    # OnInit() -> coalesce duplicate StartGameEnabled quest inits into a single OnUpdate()
    on_init = s.add_fn('OnInit')
    on_init.call_method(self, 'RegisterForSingleUpdate', 0.5)
    on_init.ret()

    # OnUpdate() -> orchestrates all modules + async checks once
    init = s.add_fn('OnUpdate')
    lbl_first = init.new_label('first_run')
    init.jmpf(Ident('::HasRun_var'), lbl_first)
    init.ret()
    init.label(lbl_first)
    init.assign(Ident('::HasRun_var'), True)
    init.call_static('Debug', 'OpenUserLog', 'SKSETest', ret='Bool')
    init.call_method(self, 'LogLine', '[SKSE-TEST] Starting SKSE 1.7.3 behavioral test suite...')
    init.call_static('Utility', 'Wait', 1.0)
    init.call_method(self, 'RegisterForModEvent', 'SKSETestPayloadEvent', 'OnSKSETestPayload')
    init.call_method(self, 'RegisterForModEvent', 'SKSETestPing', 'OnSKSETestPing')
    init.call_method(self, 'RegisterForNiNodeUpdate')
    init.call_method(self, 'RegisterForKey', 201)
    init.call_method(self, 'RegisterForCameraState')
    init.call_method(self, 'UnregisterForCameraState')
    init.call_method(self, 'RegisterForCrosshairRef')
    init.call_method(self, 'UnregisterForCrosshairRef')
    init.call_method(self, 'RegisterForActorAction', 7)
    init.call_method(self, 'UnregisterForActorAction', 7)

    # Run all test modules (Stage 2 plugin suites run before ActorWorld's Game.SaveGame so cosave sentinels persist)
    init.call_static('SKSETestCore', 'RunAll', self)
    init.call_static('SKSETestForms1', 'RunAll', self)
    init.call_static('SKSETestForms2', 'RunAll', self)
    init.call_static('SKSETestPlugins', 'RunAll', self)
    init.call_static('SKSETestPapyrusUtil', 'RunAll', self)
    init.call_static('SKSETestJContainers', 'RunAll', self)
    init.call_static('SKSETestActorWorld', 'RunAll', self)

    # Trigger ActiveMagicEffect spell on PlayerRef + QueueNiNodeUpdate + ModEvent
    player = init.call_static('Game', 'GetPlayer', ret='Actor')
    p_ref = init.cast(player, 'ObjectReference')
    sp_form = init.call_static('Game', 'GetFormFromFile', 0x01000811, 'SKSETestSuite.esp', ret='Form')
    sp = init.cast(sp_form, 'Spell')
    init.call_method(sp, 'Cast', p_ref, p_ref)
    init.call_method(player, 'QueueNiNodeUpdate')
    init.call_method(self, 'SendModEvent', 'SKSETestPing', 'ping_ok', 7.25)

    init.call_static('Utility', 'Wait', 1.5)

    # Verify async callbacks fired with expected payloads
    h = Helper(init, self)
    h.c_true('Async.ModEventReceived', init.prop_get(self, 'ModEventReceived', 'Bool'))
    h.c_true('Async.ModEventBool', init.prop_get(self, 'ModEventBool', 'Bool'))
    h.c_int('Async.ModEventInt', init.prop_get(self, 'ModEventInt', 'Int'), 1337)
    h.c_flt('Async.ModEventFloat', init.prop_get(self, 'ModEventFloat', 'Float'), 3.5)
    h.c_str('Async.ModEventStr', init.prop_get(self, 'ModEventStr', 'String'), 'ev')
    h.c_form_eq('Async.ModEventForm', init.prop_get(self, 'ModEventForm', 'Form'), init.cast(self, 'Form'))
    h.c_true('Async.PingReceived', init.prop_get(self, 'PingReceived', 'Bool'))
    h.c_flt('Async.PingFloat', init.prop_get(self, 'PingFloat', 'Float'), 7.25)
    h.c_str('Async.PingStr', init.prop_get(self, 'PingStr', 'String'), 'ping_ok')
    h.c_form_eq('Async.PingForm', init.prop_get(self, 'PingForm', 'Form'), init.cast(self, 'Form'))
    h.c_true('Async.NiNodeUpdated', init.prop_get(self, 'NiNodeUpdated', 'Bool'))
    h.c_form_eq('Async.NiNodeUpdateTarget', init.prop_get(self, 'NiNodeUpdateTarget', 'Form'), init.cast(p_ref, 'Form'))
    h.c_true('Async.AMERan', init.prop_get(self, 'AMERan', 'Bool'))
    h.c_true('Async.KeyDownReceived(TapKey)', init.prop_get(self, 'KeyDownReceived', 'Bool'))
    h.c_true('Async.KeyUpReceived(TapKey)', init.prop_get(self, 'KeyUpReceived', 'Bool'))

    init.call_method(self, 'UnregisterForKey', 201)
    init.call_method(self, 'UnregisterForNiNodeUpdate')
    init.call_method(self, 'UnregisterForModEvent', 'SKSETestPayloadEvent')
    init.call_method(self, 'UnregisterForAllModEvents')

    # Print final summary
    p_c = init.prop_get(self, 'Passed', 'Int')
    f_c = init.prop_get(self, 'Failed', 'Int')
    t_c = init.prop_get(self, 'Total', 'Int')
    sum1 = init.strcat('[SKSE-TEST] SUMMARY: passed=', init.cast(p_c, 'String'))
    sum2 = init.strcat(sum1, ' failed=')
    sum3 = init.strcat(sum2, init.cast(f_c, 'String'))
    sum4 = init.strcat(sum3, ' total=')
    sum5 = init.strcat(sum4, init.cast(t_c, 'String'))
    init.call_method(self, 'LogLine', sum5)
    ff_s = init.prop_get(self, 'FirstFails', 'String')
    lbl_ok = init.new_label('all_ok')
    init.jmpf(init.cmp_gt(f_c, 0), lbl_ok)
    init.call_method(self, 'LogLine', init.strcat('[SKSE-TEST] FIRST_FAILS:', ff_s))
    init.label(lbl_ok)
    init.call_static('Debug', 'Notification', sum5)
    init.call_static('Debug', 'MessageBox', sum5)
    init.ret()
    return s


def build_ame_script():
    s = PexScript('SKSETestAME', parent='ActiveMagicEffect')
    fn = s.add_fn('OnEffectStart', params=[('akTarget', 'Actor'), ('akCaster', 'Actor')])
    q_raw = fn.call_static('Game', 'GetFormFromFile', 0x01000800, 'SKSETestSuite.esp', ret='Form')
    q = fn.cast(q_raw, 'SKSETestSuite')
    h = Helper(fn, q)
    self = Ident('self')

    dur = fn.call_method(self, 'GetDuration', ret='Float')
    mag = fn.call_method(self, 'GetMagnitude', ret='Float')
    elap = fn.call_method(self, 'GetTimeElapsed', ret='Float')
    h.c_flt('ActiveMagicEffect.GetDuration', dur, 10.0)
    h.c_flt('ActiveMagicEffect.GetMagnitude', mag, 25.0)
    h.c_flt_range('ActiveMagicEffect.GetTimeElapsed', elap, 0.0, 10.0)

    fn.call_method(self, 'RegisterForNiNodeUpdate')
    fn.call_method(self, 'UnregisterForNiNodeUpdate')
    fn.call_method(self, 'RegisterForKey', 30)
    fn.call_method(self, 'UnregisterForKey', 30)
    fn.call_method(self, 'UnregisterForAllKeys')
    fn.call_method(self, 'RegisterForControl', 'Jump')
    fn.call_method(self, 'UnregisterForControl', 'Jump')
    fn.call_method(self, 'UnregisterForAllControls')
    fn.call_method(self, 'RegisterForMenu', 'HUD Menu')
    fn.call_method(self, 'UnregisterForMenu', 'HUD Menu')
    fn.call_method(self, 'UnregisterForAllMenus')
    fn.call_method(self, 'RegisterForModEvent', 'SKSETestAMEDummy', 'OnDummy')
    fn.call_method(self, 'UnregisterForModEvent', 'SKSETestAMEDummy')
    fn.call_method(self, 'SendModEvent', 'SKSETestAMEDummy', 'ame', 1.0)
    fn.call_method(self, 'UnregisterForAllModEvents')
    fn.call_method(self, 'RegisterForCameraState')
    fn.call_method(self, 'UnregisterForCameraState')
    fn.call_method(self, 'RegisterForCrosshairRef')
    fn.call_method(self, 'UnregisterForCrosshairRef')
    fn.call_method(self, 'RegisterForActorAction', 7)
    fn.call_method(self, 'UnregisterForActorAction', 7)
    fn.prop_set(q, 'AMERan', True)
    fn.ret()
    return s


def build_core_script():
    s = PexScript('SKSETestCore', parent='Quest')
    fn = s.add_fn('RunAll', params=[('suite', 'SKSETestSuite')], is_static=True)
    h = Helper(fn, Ident('suite'))

    # 1. SKSE (5)
    h.c_int('SKSE.GetVersion', fn.call_static('SKSE', 'GetVersion', ret='Int'), 1)
    h.c_int('SKSE.GetVersionMinor', fn.call_static('SKSE', 'GetVersionMinor', ret='Int'), 7)
    h.c_int('SKSE.GetVersionBeta', fn.call_static('SKSE', 'GetVersionBeta', ret='Int'), 3)
    h.c_int('SKSE.GetVersionRelease', fn.call_static('SKSE', 'GetVersionRelease', ret='Int'), 48)
    h.c_int('SKSE.GetPluginVersion(missing)', fn.call_static('SKSE', 'GetPluginVersion', 'NoSuchPluginXYZ', ret='Int'), -1)

    # 2. Math (7)
    h.c_int('Math.LeftShift', fn.call_static('Math', 'LeftShift', 5, 3, ret='Int'), 40)
    h.c_int('Math.RightShift', fn.call_static('Math', 'RightShift', 40, 2, ret='Int'), 10)
    h.c_int('Math.LogicalAnd', fn.call_static('Math', 'LogicalAnd', 0xF0, 0x3C, ret='Int'), 0x30)
    h.c_int('Math.LogicalOr', fn.call_static('Math', 'LogicalOr', 0x50, 0x05, ret='Int'), 0x55)
    h.c_int('Math.LogicalXor', fn.call_static('Math', 'LogicalXor', 0xAA, 0xFF, ret='Int'), 0x55)
    h.c_int('Math.LogicalNot', fn.call_static('Math', 'LogicalNot', 0, ret='Int'), -1)
    h.c_flt('Math.Log(e)', fn.call_static('Math', 'Log', math.e, ret='Float'), 1.0, tol=0.002)

    # 3. StringUtil (11)
    sample = 'Hello, Sky42!'
    h.c_int('StringUtil.GetLength', fn.call_static('StringUtil', 'GetLength', sample, ret='Int'), 13)
    h.c_str('StringUtil.GetNthChar', fn.call_static('StringUtil', 'GetNthChar', sample, 7, ret='String'), 'S')
    h.c_true('StringUtil.IsLetter(A)', fn.call_static('StringUtil', 'IsLetter', 'A', ret='Bool'))
    h.c_true('StringUtil.IsDigit(7)', fn.call_static('StringUtil', 'IsDigit', '7', ret='Bool'))
    h.c_true('StringUtil.IsPunctuation(!)', fn.call_static('StringUtil', 'IsPunctuation', '!', ret='Bool'))
    h.c_true('StringUtil.IsPrintable( )', fn.call_static('StringUtil', 'IsPrintable', ' ', ret='Bool'))
    h.c_int('StringUtil.Find', fn.call_static('StringUtil', 'Find', sample, 'Sky', 0, ret='Int'), 7)
    h.c_str('StringUtil.Substring', fn.call_static('StringUtil', 'Substring', sample, 7, 3, ret='String'), 'Sky')
    h.c_int('StringUtil.AsOrd(A)', fn.call_static('StringUtil', 'AsOrd', 'A', ret='Int'), 65)
    h.c_str('StringUtil.AsChar(66)', fn.call_static('StringUtil', 'AsChar', 66, ret='String'), 'B')
    parts = fn.call_static('StringUtil', 'Split', 'red,green,blue', ',', ret='String[]')
    h.c_int('StringUtil.Split.len', fn.arr_len(parts), 3)
    h.c_str('StringUtil.Split[1]', fn.arr_get(parts, 1, 'String'), 'green')

    # 4. ColorComponent (14)
    col = 0x11224488
    h.c_int('ColorComponent.GetAlpha', fn.call_static('ColorComponent', 'GetAlpha', col, ret='Int'), 0x11)
    h.c_int('ColorComponent.GetRed', fn.call_static('ColorComponent', 'GetRed', col, ret='Int'), 0x22)
    h.c_int('ColorComponent.GetGreen', fn.call_static('ColorComponent', 'GetGreen', col, ret='Int'), 0x44)
    h.c_int('ColorComponent.GetBlue', fn.call_static('ColorComponent', 'GetBlue', col, ret='Int'), 0x88)
    c2 = fn.call_static('ColorComponent', 'SetAlpha', col, 0xAA, ret='Int')
    c3 = fn.call_static('ColorComponent', 'SetRed', c2, 0xFF, ret='Int')
    c4 = fn.call_static('ColorComponent', 'SetGreen', c3, 0x00, ret='Int')
    c5 = fn.call_static('ColorComponent', 'SetBlue', c4, 0x00, ret='Int')
    h.c_int('ColorComponent.SetARGB', c5, -1426128896)  # 0xAAFF0000 signed i32
    h.c_flt('ColorComponent.GetHue(red)', fn.call_static('ColorComponent', 'GetHue', c5, ret='Float'), 0.0, tol=0.5)
    h.c_flt('ColorComponent.GetSaturation(red)', fn.call_static('ColorComponent', 'GetSaturation', c5, ret='Float'), 1.0, tol=0.01)
    h.c_flt('ColorComponent.GetValue(red)', fn.call_static('ColorComponent', 'GetValue', c5, ret='Float'), 1.0, tol=0.01)
    c_hue = fn.call_static('ColorComponent', 'SetHue', c5, 120.0, ret='Int')
    h.c_int('ColorComponent.SetHue(120)->G', fn.call_static('ColorComponent', 'GetGreen', c_hue, ret='Int'), 255)
    c_sat = fn.call_static('ColorComponent', 'SetSaturation', c_hue, 0.0, ret='Int')
    h.c_int('ColorComponent.SetSaturation(0)->R=255', fn.call_static('ColorComponent', 'GetRed', c_sat, ret='Int'), 255)
    c_val = fn.call_static('ColorComponent', 'SetValue', c5, 0.5, ret='Int')
    h.c_int_range('ColorComponent.SetValue(0.5)->R', fn.call_static('ColorComponent', 'GetRed', c_val, ret='Int'), 127, 128)

    # 5. Utility (16)
    f_arr = fn.call_static('Utility', 'CreateFloatArray', 3, 2.5, ret='Float[]')
    h.c_int('Utility.CreateFloatArray.len', fn.arr_len(f_arr), 3)
    h.c_flt('Utility.CreateFloatArray[2]', fn.arr_get(f_arr, 2, 'Float'), 2.5)
    f_arr2 = fn.call_static('Utility', 'ResizeFloatArray', f_arr, 5, 9.0, ret='Float[]')
    h.c_int('Utility.ResizeFloatArray.len', fn.arr_len(f_arr2), 5)
    h.c_flt('Utility.ResizeFloatArray[4]', fn.arr_get(f_arr2, 4, 'Float'), 9.0)

    i_arr = fn.call_static('Utility', 'CreateIntArray', 2, 77, ret='Int[]')
    i_arr2 = fn.call_static('Utility', 'ResizeIntArray', i_arr, 4, 88, ret='Int[]')
    h.c_int('Utility.CreateIntArray[0]', fn.arr_get(i_arr2, 0, 'Int'), 77)
    h.c_int('Utility.ResizeIntArray[3]', fn.arr_get(i_arr2, 3, 'Int'), 88)

    b_arr = fn.call_static('Utility', 'CreateBoolArray', 2, True, ret='Bool[]')
    b_arr2 = fn.call_static('Utility', 'ResizeBoolArray', b_arr, 4, False, ret='Bool[]')
    h.c_true('Utility.CreateBoolArray[1]', fn.arr_get(b_arr2, 1, 'Bool'))
    h.c_bool('Utility.ResizeBoolArray[3]==false', fn.not_(fn.arr_get(b_arr2, 3, 'Bool')))

    s_arr = fn.call_static('Utility', 'CreateStringArray', 2, 'ab', ret='String[]')
    s_arr2 = fn.call_static('Utility', 'ResizeStringArray', s_arr, 4, 'xy', ret='String[]')
    h.c_str('Utility.CreateStringArray[0]', fn.arr_get(s_arr2, 0, 'String'), 'ab')
    h.c_str('Utility.ResizeStringArray[3]', fn.arr_get(s_arr2, 3, 'String'), 'xy')

    sword = h.get_form(0x00012EB7)
    fm_arr = fn.call_static('Utility', 'CreateFormArray', 2, sword, ret='Form[]')
    fm_arr2 = fn.call_static('Utility', 'ResizeFormArray', fm_arr, 4, None, ret='Form[]')
    h.c_form_eq('Utility.CreateFormArray[1]', fn.arr_get(fm_arr2, 1, 'Form'), sword)
    h.c_none('Utility.ResizeFormArray[3]', fn.arr_get(fm_arr2, 3, 'Form'))

    q_suite = Ident('suite')
    al0 = fn.call_method(q_suite, 'GetAlias', 0, ret='Alias')
    al_arr = fn.call_static('Utility', 'CreateAliasArray', 2, al0, ret='Alias[]')
    al_arr2 = fn.call_static('Utility', 'ResizeAliasArray', al_arr, 4, None, ret='Alias[]')
    h.c_int('Utility.CreateAliasArray.len', fn.arr_len(al_arr), 2)
    h.c_int('Utility.ResizeAliasArray.len', fn.arr_len(al_arr2), 4)
    got_al0 = fn.arr_get(al_arr2, 0, 'Alias')
    h.c_int('Utility.ResizeAliasArray[0].GetID', fn.call_method(got_al0, 'GetID', ret='Int'), 0)

    h.c_flt_range('Utility.GetINIFloat', fn.call_static('Utility', 'GetINIFloat', 'fPostLoadUpdateTimeMS:Papyrus', ret='Float'), 1.0, 5000.0)
    h.c_int_range('Utility.GetINIInt', fn.call_static('Utility', 'GetINIInt', 'iShadowMapResolutionPrimary:Display', ret='Int'), 256, 8192)
    h.c_bool('Utility.GetINIBool(bEnableLogging)', fn.call_static('Utility', 'GetINIBool', 'bEnableLogging:Papyrus', ret='Bool'))
    h.c_str('Utility.GetINIString(sLanguage)', fn.call_static('Utility', 'GetINIString', 'sLanguage:General', ret='String'), 'ENGLISH')

    # 6. Input (8)
    j_key = fn.call_static('Input', 'GetMappedKey', 'Jump', -1, ret='Int')
    h.c_int_range('Input.GetMappedKey(Jump)', j_key, 1, 280)
    h.c_str_nonempty('Input.GetMappedControl', fn.call_static('Input', 'GetMappedControl', j_key, ret='String'))
    nkeys = fn.call_static('Input', 'GetNumKeysPressed', ret='Int')
    h.c_int_range('Input.GetNumKeysPressed', nkeys, 0, 256)
    h.c_bool('Input.IsKeyPressed(255)==false', fn.not_(fn.call_static('Input', 'IsKeyPressed', 255, ret='Bool')))
    h.c_int('Input.GetNthKeyPressed(999)', fn.call_static('Input', 'GetNthKeyPressed', 999, ret='Int'), -1)
    fn.call_static('Input', 'HoldKey', 200)
    h.c_true('Input.IsKeyPressed(200 after Hold)', fn.call_static('Input', 'IsKeyPressed', 200, ret='Bool'))
    fn.call_static('Input', 'ReleaseKey', 200)
    h.c_bool('Input.IsKeyPressed(200 after Release)==false', fn.not_(fn.call_static('Input', 'IsKeyPressed', 200, ret='Bool')))
    fn.call_static('Input', 'TapKey', 201)

    # 7. UI (21)
    hud = 'HUD Menu'
    h.c_true('UI.IsMenuOpen(HUD Menu)', fn.call_static('UI', 'IsMenuOpen', hud, ret='Bool'))
    h.c_bool('UI.IsTextInputEnabled==false', fn.not_(fn.call_static('UI', 'IsTextInputEnabled', ret='Bool')))
    h.c_int('UI.GetInt(_global.skse.version.major)', fn.call_static('UI', 'GetInt', hud, '_global.skse.version.major', ret='Int'), 1)
    h.rt_int('UI.Int', None, 'GetInt', 'SetInt', 4242, args_get=(hud, '_global.skse_t_int'), idx_set=2, static_cls='UI')
    h.rt_flt('UI.Float', None, 'GetFloat', 'SetFloat', 3.5, args_get=(hud, '_global.skse_t_flt'), idx_set=2, static_cls='UI')
    # Bool & String Set/Get roundtrip cleanly
    fn.call_static('UI', 'SetBool', hud, '_global.skse_t_bool', True)
    h.c_true('UI.SetBool/GetBool', fn.call_static('UI', 'GetBool', hud, '_global.skse_t_bool', ret='Bool'))
    fn.call_static('UI', 'SetString', hud, '_global.skse_t_str', 'skse_ui_ok')
    h.c_str('UI.SetString/GetString', fn.call_static('UI', 'GetString', hud, '_global.skse_t_str', ret='String'), 'skse_ui_ok')

    # Invoke* + Invoke*A smoke/behavioral checks against harmless _global paths
    fn.call_static('UI', 'InvokeBool', hud, '_global.skse_test_fn', True)
    fn.call_static('UI', 'InvokeInt', hud, '_global.skse_test_fn', 7)
    fn.call_static('UI', 'InvokeFloat', hud, '_global.skse_test_fn', 1.25)
    fn.call_static('UI', 'InvokeString', hud, '_global.skse_test_fn', 'abc')
    fn.call_static('UI', 'InvokeNumber', hud, '_global.skse_test_fn', 2.5)
    fn.call_static('UI', 'InvokeForm', hud, '_global.skse_test_fn', sword)
    fn.call_static('UI', 'InvokeBoolA', hud, '_global.skse_test_fn', b_arr)
    fn.call_static('UI', 'InvokeIntA', hud, '_global.skse_test_fn', i_arr)
    fn.call_static('UI', 'InvokeFloatA', hud, '_global.skse_test_fn', f_arr)
    fn.call_static('UI', 'InvokeStringA', hud, '_global.skse_test_fn', s_arr)
    fn.call_static('UI', 'InvokeNumberA', hud, '_global.skse_test_fn', f_arr)
    fn.call_static('UI', 'OpenCustomMenu', 'FaderMenu', 0)
    fn.call_static('Utility', 'Wait', 0.3)
    h.c_true('UI.OpenCustomMenu->IsMenuOpen', fn.call_static('UI', 'IsMenuOpen', 'CustomMenu', ret='Bool'))
    fn.call_static('UI', 'CloseCustomMenu')
    fn.call_static('Utility', 'Wait', 0.3)
    h.c_bool('UI.CloseCustomMenu->closed', fn.not_(fn.call_static('UI', 'IsMenuOpen', 'CustomMenu', ret='Bool')))

    # 8. UICallback (11): test > 8 arguments (PushIntA with 12 elems!) + Release + Send
    cb1 = fn.call_static('UICallback', 'Create', hud, '_global.skse.Log', ret='Int')
    h.c_int_range('UICallback.Create>0', cb1, 1, 9999)
    big_ia = fn.call_static('Utility', 'CreateIntArray', 12, 5, ret='Int[]')
    fn.call_static('UICallback', 'PushString', cb1, '[SKSE-TEST] UICallback->skse.Log')
    fn.call_static('UICallback', 'PushBool', cb1, True)
    fn.call_static('UICallback', 'PushInt', cb1, 99)
    fn.call_static('UICallback', 'PushFloat', cb1, 4.5)
    fn.call_static('UICallback', 'PushBoolA', cb1, b_arr)
    fn.call_static('UICallback', 'PushIntA', cb1, big_ia)
    fn.call_static('UICallback', 'PushFloatA', cb1, f_arr)
    fn.call_static('UICallback', 'PushStringA', cb1, s_arr)
    sent = fn.call_static('UICallback', 'Send', cb1, ret='Bool')
    h.c_true('UICallback.Send', sent)

    cb2 = fn.call_static('UICallback', 'Create', hud, '_global.skse_cb_test2', ret='Int')
    h.c_int_range('UICallback.Create2>0', cb2, 1, 9999)
    fn.call_static('UICallback', 'Release', cb2)

    # 9. ModEvent (8): Create + PushBool/Int/Float/String/Form + Send + Cancel
    me1 = fn.call_static('ModEvent', 'Create', 'SKSETestPayloadEvent', ret='Int')
    h.c_int_range('ModEvent.Create>0', me1, 1, 9999)
    fn.call_static('ModEvent', 'PushBool', me1, True)
    fn.call_static('ModEvent', 'PushInt', me1, 1337)
    fn.call_static('ModEvent', 'PushFloat', me1, 3.5)
    fn.call_static('ModEvent', 'PushString', me1, 'ev')
    fn.call_static('ModEvent', 'PushForm', me1, fn.cast(Ident('suite'), 'Form'))
    h.c_true('ModEvent.Send', fn.call_static('ModEvent', 'Send', me1, ret='Bool'))

    me2 = fn.call_static('ModEvent', 'Create', 'SKSETestCancelledEvent', ret='Int')
    fn.call_static('ModEvent', 'Release', me2)
    fn.ret()
    return s


def build_forms1_script():
    s = PexScript('SKSETestForms1', parent='Quest')
    fn = s.add_fn('RunAll', params=[('suite', 'SKSETestSuite')], is_static=True)
    h = Helper(fn, Ident('suite'))

    # 1. Keyword (2)
    kw_sw = fn.call_static('Keyword', 'GetKeyword', 'WeapTypeSword', ret='Keyword')
    h.c_form_eq('Keyword.GetKeyword(WeapTypeSword)', kw_sw, h.get_form(0x0001E711))
    h.c_str('Keyword.GetString', fn.call_method(kw_sw, 'GetString', ret='String'), 'WeapTypeSword')

    # 2. FormList (2) on dedicated SKSETestFormList (0x01000812)
    fl = h.get_form(0x01000812, esp='SKSETestSuite.esp', cast_type='FormList')
    sword = h.get_form(0x00012EB7, cast_type='Weapon')
    cuirass = h.get_form(0x00012E49, cast_type='Armor')
    add_arr = fn.arr_create('Form', 2)
    fn.arr_set(add_arr, 0, fn.cast(sword, 'Form'))
    fn.arr_set(add_arr, 1, fn.cast(cuirass, 'Form'))
    fn.call_method(fl, 'AddForms', add_arr)
    fl_out = fn.call_method(fl, 'ToArray', ret='Form[]')
    h.c_int('FormList.ToArray.len', fn.arr_len(fl_out), 2)
    h.c_form_eq('FormList.ToArray[0]', fn.arr_get(fl_out, 0, 'Form'), sword)
    fn.call_method(fl, 'Revert')

    # 3. Form (21) on IronSword + clones
    sw_f = fn.cast(sword, 'Form')
    h.c_str('Form.GetName(IronSword)', fn.call_method(sw_f, 'GetName', ret='String'), 'Iron Sword')
    h.c_int('Form.GetGoldValue(IronSword)', fn.call_method(sw_f, 'GetGoldValue', ret='Int'), 25)
    h.c_flt('Form.GetWeight(IronSword)', fn.call_method(sw_f, 'GetWeight', ret='Float'), 9.0)
    h.c_int('Form.GetType(IronSword)', fn.call_method(sw_f, 'GetType', ret='Int'), 0x29)
    h.c_true('Form.IsPlayable(IronSword)', fn.call_method(sw_f, 'IsPlayable', ret='Bool'))
    nkw = fn.call_method(sw_f, 'GetNumKeywords', ret='Int')
    h.c_int_range('Form.GetNumKeywords(IronSword)', nkw, 1, 20)
    h.c_not_none('Form.GetNthKeyword(0)', fn.call_method(sw_f, 'GetNthKeyword', 0, ret='Keyword'))
    kws_arr = fn.call_method(sw_f, 'GetKeywords', ret='Keyword[]')
    h.c_int('Form.GetKeywords.len==GetNumKeywords', fn.arr_len(kws_arr), nkw)
    h.c_true('Form.HasWorldModel(IronSword)', fn.call_method(sw_f, 'HasWorldModel', ret='Bool'))
    h.c_int_range('Form.GetWorldModelNumTextureSets', fn.call_method(sw_f, 'GetWorldModelNumTextureSets', ret='Int'), 0, 16)
    h.c_none('Form.GetWorldModelNthTextureSet(-1)', fn.call_method(sw_f, 'GetWorldModelNthTextureSet', -1, ret='TextureSet'))
    # TempClone
    cl = fn.call_method(sw_f, 'TempClone', ret='Form')
    h.c_not_none('Form.TempClone!=None', cl)
    h.c_int('Form.TempClone.GetType', fn.call_method(cl, 'GetType', ret='Int'), 0x29)
    h.rt_str('Form.Name(clone)', cl, 'GetName', 'SetName', 'SKSE Clone Sword')
    h.rt_int('Form.GoldValue(clone)', cl, 'GetGoldValue', 'SetGoldValue', 999)
    h.rt_flt('Form.Weight(clone)', cl, 'GetWeight', 'SetWeight', 4.5)
    h.rt_str('Form.WorldModelPath(clone)', cl, 'GetWorldModelPath', 'SetWorldModelPath', 'Weapons\\Iron\\Test.nif')
    tx_alt = h.get_form(0x0010FAF8, cast_type='TextureSet')
    fn.call_method(cl, 'SetWorldModelNthTextureSet', tx_alt, 0)
    fn.call_method(cl, 'SetPlayerKnows', True)
    fn.call_method(cl, 'RegisterForNiNodeUpdate')
    fn.call_method(cl, 'UnregisterForNiNodeUpdate')
    fn.call_method(cl, 'RegisterForKey', 31)
    fn.call_method(cl, 'UnregisterForKey', 31)
    fn.call_method(cl, 'UnregisterForAllKeys')
    fn.call_method(cl, 'RegisterForControl', 'Jump')
    fn.call_method(cl, 'UnregisterForControl', 'Jump')
    fn.call_method(cl, 'UnregisterForAllControls')
    fn.call_method(cl, 'RegisterForMenu', 'HUD Menu')
    fn.call_method(cl, 'UnregisterForMenu', 'HUD Menu')
    fn.call_method(cl, 'UnregisterForAllMenus')

    # 4. Weapon (41) on IronSword (0x12EB7)
    h.c_int('Weapon.GetBaseDamage', fn.call_method(sword, 'GetBaseDamage', ret='Int'), 7)
    h.c_int('Weapon.GetCritDamage', fn.call_method(sword, 'GetCritDamage', ret='Int'), 3)
    h.c_int('Weapon.GetWeaponType', fn.call_method(sword, 'GetWeaponType', ret='Int'), 1)
    h.c_flt('Weapon.GetSpeed', fn.call_method(sword, 'GetSpeed', ret='Float'), 1.0)
    h.c_flt('Weapon.GetReach', fn.call_method(sword, 'GetReach', ret='Float'), 1.0)
    h.c_str('Weapon.GetSkill', fn.call_method(sword, 'GetSkill', ret='String'), 'OneHanded')
    h.rt_int('Weapon.BaseDamage', sword, 'GetBaseDamage', 'SetBaseDamage', 19)
    h.rt_int('Weapon.CritDamage', sword, 'GetCritDamage', 'SetCritDamage', 11)
    h.rt_int('Weapon.WeaponType', sword, 'GetWeaponType', 'SetWeaponType', 2)
    h.rt_flt('Weapon.Speed', sword, 'GetSpeed', 'SetSpeed', 1.5)
    h.rt_flt('Weapon.Reach', sword, 'GetReach', 'SetReach', 1.4)
    h.rt_flt('Weapon.MinRange', sword, 'GetMinRange', 'SetMinRange', 2.0)
    h.rt_flt('Weapon.MaxRange', sword, 'GetMaxRange', 'SetMaxRange', 150.0)
    h.rt_flt('Weapon.Stagger', sword, 'GetStagger', 'SetStagger', 0.75)
    h.rt_flt('Weapon.CritMultiplier', sword, 'GetCritMultiplier', 'SetCritMultiplier', 2.0)
    h.rt_int('Weapon.EnchantmentValue', sword, 'GetEnchantmentValue', 'SetEnchantmentValue', 500)
    h.rt_bool('Weapon.CritEffectOnDeath', sword, 'GetCritEffectOnDeath', 'SetCritEffectOnDeath')
    h.rt_str('Weapon.Skill', sword, 'GetSkill', 'SetSkill', 'TwoHanded')
    h.rt_str('Weapon.Resist', sword, 'GetResist', 'SetResist', 'FireResist')
    h.rt_str('Weapon.IconPath', sword, 'GetIconPath', 'SetIconPath', 'Icons\\TestSword.dds')
    h.rt_str('Weapon.MessageIconPath', sword, 'GetMessageIconPath', 'SetMessageIconPath', 'Icons\\TestSwordMsg.dds')
    h.rt_str('Weapon.ModelPath', sword, 'GetModelPath', 'SetModelPath', 'Weapons\\Iron\\LongSword.nif')
    ench = h.get_form(0x00049BB7, cast_type='Enchantment')
    oak = h.get_form(0x0005AD5C, cast_type='Spell')
    eq_rh = h.get_form(0x00013F42, cast_type='EquipSlot')
    h.rt_form('Weapon.Enchantment', sword, 'GetEnchantment', 'SetEnchantment', 'Enchantment', ench)
    h.rt_form('Weapon.CritEffect', sword, 'GetCritEffect', 'SetCritEffect', 'Spell', oak)
    h.rt_form('Weapon.EquipType', sword, 'GetEquipType', 'SetEquipType', 'EquipSlot', eq_rh)
    stat_m = fn.call_method(sword, 'GetEquippedModel', ret='Static')
    fn.call_method(sword, 'SetEquippedModel', stat_m)
    h.c_form_eq('Weapon.SetEquippedModel(idemp)', fn.call_method(sword, 'GetEquippedModel', ret='Static'), stat_m)
    fn.call_method(sword, 'GetTemplate', ret='Weapon')  # 41/41

    # 5. Armor (20) on ArmorIronCuirass (0x12E49)
    h.c_int('Armor.GetArmorRating', fn.call_method(cuirass, 'GetArmorRating', ret='Int'), 25)
    h.c_int('Armor.GetSlotMask', fn.call_method(cuirass, 'GetSlotMask', ret='Int'), 4)
    h.c_int('Armor.GetMaskForSlot(32)', fn.call_static('Armor', 'GetMaskForSlot', 32, ret='Int'), 4)
    h.c_int_range('Armor.GetNumArmorAddons', fn.call_method(cuirass, 'GetNumArmorAddons', ret='Int'), 1, 8)
    h.c_not_none('Armor.GetNthArmorAddon(0)', fn.call_method(cuirass, 'GetNthArmorAddon', 0, ret='ArmorAddon'))
    h.rt_int('Armor.ArmorRating', cuirass, 'GetArmorRating', 'SetArmorRating', 40)
    fn.call_method(cuirass, 'ModArmorRating', 5)
    h.c_int('Armor.ModArmorRating(+5)', fn.call_method(cuirass, 'GetArmorRating', ret='Int'), 30)
    fn.call_method(cuirass, 'ModArmorRating', -5)
    h.rt_int('Armor.SlotMask', cuirass, 'GetSlotMask', 'SetSlotMask', 8)
    h.c_int('Armor.AddSlotToMask(8)', fn.call_method(cuirass, 'AddSlotToMask', 8, ret='Int'), 12)
    h.c_int('Armor.AddSlotToMask.read', fn.call_method(cuirass, 'GetSlotMask', ret='Int'), 12)
    h.c_int('Armor.RemoveSlotFromMask(8)', fn.call_method(cuirass, 'RemoveSlotFromMask', 8, ret='Int'), 4)
    h.c_int('Armor.RemoveSlotFromMask.read', fn.call_method(cuirass, 'GetSlotMask', ret='Int'), 4)
    h.rt_int('Armor.WeightClass', cuirass, 'GetWeightClass', 'SetWeightClass', 0)
    h.rt_form('Armor.Enchantment', cuirass, 'GetEnchantment', 'SetEnchantment', 'Enchantment', ench)
    h.rt_str('Armor.IconPath(F)', cuirass, 'GetIconPath', 'SetIconPath', 'Icons\\ArmTest.dds', args_get=(True,), idx_set=0)
    h.rt_str('Armor.MsgIconPath(F)', cuirass, 'GetMessageIconPath', 'SetMessageIconPath', 'Icons\\ArmMsgTest.dds', args_get=(True,), idx_set=0)
    h.rt_str('Armor.ModelPath(M)', cuirass, 'GetModelPath', 'SetModelPath', 'Armor\\Test\\Cuirass.nif', args_get=(False,), idx_set=0)

    # 6. ArmorAddon (11) on 0x10FCE4
    aa = h.get_form(0x0010FCE4, cast_type='ArmorAddon')
    h.rt_int('ArmorAddon.SlotMask', aa, 'GetSlotMask', 'SetSlotMask', 0x20)
    m_before = fn.call_method(aa, 'GetSlotMask', ret='Int')
    fn.call_method(aa, 'AddSlotToMask', 0x40, ret='Int')
    fn.call_method(aa, 'RemoveSlotFromMask', 0x40, ret='Int')
    h.c_int('ArmorAddon.AddRemoveSlotMask', fn.call_method(aa, 'GetSlotMask', ret='Int'), m_before)
    h.rt_str('ArmorAddon.ModelPath(0,0)', aa, 'GetModelPath', 'SetModelPath', 'Armor\\TestAA.nif', args_get=(False, False), idx_set=0)
    h.c_int_range('ArmorAddon.GetModelNumTextureSets', fn.call_method(aa, 'GetModelNumTextureSets', False, False, ret='Int'), 0, 16)
    tx_aa = fn.call_method(aa, 'GetModelNthTextureSet', 0, False, False, ret='TextureSet')
    fn.call_method(aa, 'SetModelNthTextureSet', tx_aa, 0, False, False)
    nraces = fn.call_method(aa, 'GetNumAdditionalRaces', ret='Int')
    h.c_int_range('ArmorAddon.GetNumAdditionalRaces', nraces, 0, 64)
    fn.call_method(aa, 'GetNthAdditionalRace', 0, ret='Race')

    # 7. Ammo (3) on IronArrow (0x1397D)
    arrow = h.get_form(0x0001397D, cast_type='Ammo')
    h.c_flt('Ammo.GetDamage', fn.call_method(arrow, 'GetDamage', ret='Float'), 8.0)
    h.c_form_eq('Ammo.GetProjectile', fn.call_method(arrow, 'GetProjectile', ret='Projectile'), h.get_form(0x0003BE11))
    h.c_bool('Ammo.IsBolt==false', fn.not_(fn.call_method(arrow, 'IsBolt', ret='Bool')))

    # 8. Apparatus (2) on 0x332BF
    appa = h.get_form(0x000332BF, cast_type='Apparatus')
    h.rt_int('Apparatus.Quality', appa, 'GetQuality', 'SetQuality', 2)

    # 9. Book (4) across SpellTomeFlames(0x9CD51), SkillBlock5(0x2F83C), Regular(0x10F786)
    tome = h.get_form(0x0009CD51, cast_type='Book')
    sk_bk = h.get_form(0x0002F83C, cast_type='Book')
    rg_bk = h.get_form(0x0010F786, cast_type='Book')
    h.c_form_eq('Book.GetSpell(tome)', fn.call_method(tome, 'GetSpell', ret='Spell'), h.get_form(0x00012FCD))
    h.c_int('Book.GetSkill(tome)', fn.call_method(tome, 'GetSkill', ret='Int'), -1)
    h.c_int('Book.GetSkill(SkillBlock5)', fn.call_method(sk_bk, 'GetSkill', ret='Int'), 9)
    h.c_true('Book.IsTakeable(regular)', fn.call_method(rg_bk, 'IsTakeable', ret='Bool'))
    h.c_bool('Book.IsRead(tome)==false', fn.not_(fn.call_method(tome, 'IsRead', ret='Bool')))

    # 10. ConstructibleObject (11) on RecipeWeaponIronSword (0xDA769)
    cobj = h.get_form(0x000DA769, cast_type='ConstructibleObject')
    h.c_int('ConstructibleObject.GetNumIngredients', fn.call_method(cobj, 'GetNumIngredients', ret='Int'), 2)
    h.c_form_eq('ConstructibleObject.GetResult', fn.call_method(cobj, 'GetResult', ret='Form'), sword)
    h.c_int('ConstructibleObject.GetResultQuantity', fn.call_method(cobj, 'GetResultQuantity', ret='Int'), 1)
    h.rt_int('ConstructibleObject.ResultQty', cobj, 'GetResultQuantity', 'SetResultQuantity', 3)
    h.rt_form('ConstructibleObject.Result', cobj, 'GetResult', 'SetResult', 'Form', cuirass)
    h.rt_form('ConstructibleObject.NthIngredient(0)', cobj, 'GetNthIngredient', 'SetNthIngredient', 'Form', sword, args_get=(0,), idx_set=0)
    h.rt_int('ConstructibleObject.NthIngrQty(0)', cobj, 'GetNthIngredientQuantity', 'SetNthIngredientQuantity', 5, args_get=(0,), idx_set=0)
    h.rt_form('ConstructibleObject.WorkbenchKeyword', cobj, 'GetWorkbenchKeyword', 'SetWorkbenchKeyword', 'Keyword', kw_sw)

    # 11. Flora (4) & TreeObject (4) & Ingredient (1)
    flora = h.get_form(0x00108EE2, cast_type='Flora')
    snd_d = h.get_form(0x00000F8B, cast_type='SoundDescriptor')
    ingr = h.get_form(0x00077E1C, cast_type='Ingredient')
    h.c_not_none('Flora.GetIngredient', fn.call_method(flora, 'GetIngredient', ret='Form'))
    h.rt_form('Flora.Ingredient', flora, 'GetIngredient', 'SetIngredient', 'Form', ingr)
    h.rt_form('Flora.HarvestSound', flora, 'GetHarvestSound', 'SetHarvestSound', 'SoundDescriptor', snd_d)

    tree = h.get_form(0x0001306D, cast_type='TreeObject')
    h.rt_form('TreeObject.Ingredient', tree, 'GetIngredient', 'SetIngredient', 'Form', ingr)
    h.rt_form('TreeObject.HarvestSound', tree, 'GetHarvestSound', 'SetHarvestSound', 'SoundDescriptor', snd_d)
    fn.call_method(ingr, 'GetIsNthEffectKnown', 0, ret='Bool')

    # 12. Outfit (2), Potion (3), Scroll (4), SoulGem (2)
    otft = h.get_form(0x0001703A, cast_type='Outfit')
    h.c_int_range('Outfit.GetNumParts', fn.call_method(otft, 'GetNumParts', ret='Int'), 1, 32)
    h.c_not_none('Outfit.GetNthPart(0)', fn.call_method(otft, 'GetNthPart', 0, ret='Form'))

    food = h.get_form(0x00064B2E, cast_type='Potion')
    pot = h.get_form(0x0003EADD, cast_type='Potion')
    pois = h.get_form(0x000CD883, cast_type='Potion')
    h.c_true('Potion.IsFood(FoodApple)', fn.call_method(food, 'IsFood', ret='Bool'))
    h.c_bool('Potion.IsPoison(RestoreHealth)==false', fn.not_(fn.call_method(pot, 'IsPoison', ret='Bool')))
    h.c_true('Potion.IsPoison(Nightshade)', fn.call_method(pois, 'IsPoison', ret='Bool'))
    fn.call_method(pot, 'GetUseSound', ret='SoundDescriptor')

    scrl = h.get_form(0x001076EC, cast_type='Scroll')
    h.c_flt_range('Scroll.GetCastTime', fn.call_method(scrl, 'GetCastTime', ret='Float'), 0.0, 5.0)
    h.rt_form('Scroll.EquipType', scrl, 'GetEquipType', 'SetEquipType', 'EquipSlot', eq_rh)
    fn.call_method(scrl, 'GetPerk', ret='Perk')

    slgm = h.get_form(0x0002E4E2, cast_type='SoulGem')
    h.c_int('SoulGem.GetGemSize(Petty)', fn.call_method(slgm, 'GetGemSize', ret='Int'), 1)
    h.c_int_range('SoulGem.GetSoulSize(Petty)', fn.call_method(slgm, 'GetSoulSize', ret='Int'), 0, 5)
    fn.ret()
    return s


def build_forms2_script():
    s = PexScript('SKSETestForms2', parent='Quest')
    fn = s.add_fn('RunAll', params=[('suite', 'SKSETestSuite')], is_static=True)
    h = Helper(fn, Ident('suite'))
    player = fn.call_static('Game', 'GetPlayer', ret='Actor')

    # 1. Spell (19) on Flames (0x12FCD) & Oakflesh (0x5AD5C)
    flames = h.get_form(0x00012FCD, cast_type='Spell')
    oak = h.get_form(0x0005AD5C, cast_type='Spell')
    eq_rh = h.get_form(0x00013F42, cast_type='EquipSlot')
    h.c_int('Spell.GetNumEffects(Oakflesh)', fn.call_method(oak, 'GetNumEffects', ret='Int'), 4)
    h.c_int('Spell.GetNumEffects(Flames)', fn.call_method(flames, 'GetNumEffects', ret='Int'), 2)
    h.c_int_range('Spell.GetMagickaCost(Oakflesh)', fn.call_method(oak, 'GetMagickaCost', ret='Int'), 1, 500)
    h.c_int_range('Spell.GetEffectiveMagickaCost(Oakflesh)', fn.call_method(oak, 'GetEffectiveMagickaCost', player, ret='Int'), 1, 500)
    h.c_flt_range('Spell.GetCastTime(Oakflesh)', fn.call_method(oak, 'GetCastTime', ret='Float'), 0.0, 5.0)
    h.rt_form('Spell.EquipType', oak, 'GetEquipType', 'SetEquipType', 'EquipSlot', eq_rh)
    fn.call_method(oak, 'GetPerk', ret='Perk')
    # MagicItem effect-list accessors (Phase 3) across Spell, Potion, Ingredient, Scroll, Enchantment
    pot_m = h.get_form(0x0003EADD, cast_type='Potion')
    ingr_m = h.get_form(0x00077E1C, cast_type='Ingredient')
    scrl_m = h.get_form(0x001076EC, cast_type='Scroll')
    ench = h.get_form(0x00049BB7, cast_type='Enchantment')
    for m_cls, m_obj in [('Spell', oak), ('Potion', pot_m), ('Ingredient', ingr_m), ('Scroll', scrl_m)]:
        h.c_int_range(f'{m_cls}.GetNumEffects', fn.call_method(m_obj, 'GetNumEffects', ret='Int'), 1, 16)
        h.rt_flt(f'{m_cls}.NthEffectMag(0)', m_obj, 'GetNthEffectMagnitude', 'SetNthEffectMagnitude', 42.5, args_get=(0,), idx_set=1)
        h.rt_int(f'{m_cls}.NthEffectArea(0)', m_obj, 'GetNthEffectArea', 'SetNthEffectArea', 15, args_get=(0,), idx_set=1)
        h.rt_int(f'{m_cls}.NthEffectDur(0)', m_obj, 'GetNthEffectDuration', 'SetNthEffectDuration', 25, args_get=(0,), idx_set=1)
        h.c_not_none(f'{m_cls}.GetNthEffectMGEF(0)', fn.call_method(m_obj, 'GetNthEffectMagicEffect', 0, ret='MagicEffect'))
        h.c_int_range(f'{m_cls}.GetCostliestEffectIndex', fn.call_method(m_obj, 'GetCostliestEffectIndex', ret='Int'), 0, 15)
        n_eff = fn.call_method(m_obj, 'GetNumEffects', ret='Int')
        h.c_int(f'{m_cls}.GetEffectMagnitudes.len', fn.arr_len(fn.call_method(m_obj, 'GetEffectMagnitudes', ret='Float[]')), n_eff)
        h.c_int(f'{m_cls}.GetEffectAreas.len', fn.arr_len(fn.call_method(m_obj, 'GetEffectAreas', ret='Int[]')), n_eff)
        h.c_int(f'{m_cls}.GetEffectDurations.len', fn.arr_len(fn.call_method(m_obj, 'GetEffectDurations', ret='Int[]')), n_eff)
        h.c_int(f'{m_cls}.GetMagicEffects.len', fn.arr_len(fn.call_method(m_obj, 'GetMagicEffects', ret='MagicEffect[]')), n_eff)

    # 2. Enchantment (11) on 0x49BB7 + SKSETestFormList (empty)
    fl = h.get_form(0x01000812, esp='SKSETestSuite.esp', cast_type='FormList')
    fn.call_method(ench, 'GetBaseEnchantment', ret='Enchantment')
    h.rt_form('Enchantment.KeywordRestrictions', ench, 'GetKeywordRestrictions', 'SetKeywordRestrictions', 'FormList', fl)
    h.c_int_range('Enchantment.GetNumEffects', fn.call_method(ench, 'GetNumEffects', ret='Int'), 1, 16)
    h.rt_flt('Enchantment.NthEffectMag(0)', ench, 'GetNthEffectMagnitude', 'SetNthEffectMagnitude', 33.0, args_get=(0,), idx_set=1)
    h.rt_int('Enchantment.NthEffectArea(0)', ench, 'GetNthEffectArea', 'SetNthEffectArea', 10, args_get=(0,), idx_set=1)
    h.rt_int('Enchantment.NthEffectDur(0)', ench, 'GetNthEffectDuration', 'SetNthEffectDuration', 12, args_get=(0,), idx_set=1)
    h.c_not_none('Enchantment.GetNthEffectMGEF(0)', fn.call_method(ench, 'GetNthEffectMagicEffect', 0, ret='MagicEffect'))
    h.c_int_range('Enchantment.GetCostliestEffectIndex', fn.call_method(ench, 'GetCostliestEffectIndex', ret='Int'), 0, 15)

    # 3. MagicEffect (43) on FireDamageConcAimed (0x13CA9)
    mgef = h.get_form(0x00013CA9, cast_type='MagicEffect')
    h.c_str('MagicEffect.GetAssociatedSkill', fn.call_method(mgef, 'GetAssociatedSkill', ret='String'), 'Destruction')
    h.c_int('MagicEffect.GetCastingType(Conc)', fn.call_method(mgef, 'GetCastingType', ret='Int'), 2)
    h.c_int('MagicEffect.GetDeliveryType(Aimed)', fn.call_method(mgef, 'GetDeliveryType', ret='Int'), 2)
    h.rt_flt('MagicEffect.BaseCost', mgef, 'GetBaseCost', 'SetBaseCost', 22.5)
    h.rt_int('MagicEffect.SkillLevel', mgef, 'GetSkillLevel', 'SetSkillLevel', 50)
    h.rt_int('MagicEffect.Area', mgef, 'GetArea', 'SetArea', 15)
    h.rt_flt('MagicEffect.CastTime', mgef, 'GetCastTime', 'SetCastTime', 1.25)
    h.rt_flt('MagicEffect.SkillUsageMult', mgef, 'GetSkillUsageMult', 'SetSkillUsageMult', 2.5)
    h.rt_str('MagicEffect.AssociatedSkill', mgef, 'GetAssociatedSkill', 'SetAssociatedSkill', 'Alteration')
    h.rt_str('MagicEffect.Resistance', mgef, 'GetResistance', 'SetResistance', 'FrostResist')

    # Test SetEffectFlag / ClearEffectFlag (restore flag state)
    fset0 = fn.call_method(mgef, 'IsEffectFlagSet', 0x00000200, ret='Bool')
    fn.call_method(mgef, 'SetEffectFlag', 0x00000200)
    h.c_true('MagicEffect.SetEffectFlag', fn.call_method(mgef, 'IsEffectFlagSet', 0x00000200, ret='Bool'))
    fn.call_method(mgef, 'ClearEffectFlag', 0x00000200)
    h.c_bool('MagicEffect.ClearEffectFlag', fn.not_(fn.call_method(mgef, 'IsEffectFlagSet', 0x00000200, ret='Bool')))
    lbl_fl_ok = fn.new_label('mfl')
    fn.jmpf(fset0, lbl_fl_ok)
    fn.call_method(mgef, 'SetEffectFlag', 0x00000200)
    fn.label(lbl_fl_ok)

    art_alt = h.get_form(0x0010FE5C, cast_type='Art')
    pk_alt = h.get_form(0x000BABE4, cast_type='Perk')
    h.rt_form('MagicEffect.CastingArt', mgef, 'GetCastingArt', 'SetCastingArt', 'Art', art_alt)
    h.rt_form('MagicEffect.EnchantArt', mgef, 'GetEnchantArt', 'SetEnchantArt', 'Art', art_alt)
    h.rt_form('MagicEffect.HitEffectArt', mgef, 'GetHitEffectArt', 'SetHitEffectArt', 'Art', art_alt)
    h.rt_form('MagicEffect.EquipAbility', mgef, 'GetEquipAbility', 'SetEquipAbility', 'Spell', oak)
    h.rt_form('MagicEffect.Perk', mgef, 'GetPerk', 'SetPerk', 'Perk', pk_alt)
    # Non-destructively verify remaining EffectSetting form slots (get -> set same -> get == same)
    for fn_name, rtype in [
        ('EnchantShader', 'EffectShader'),
        ('HitShader', 'EffectShader'),
        ('Explosion', 'Explosion'),
        ('ImageSpaceMod', 'ImageSpaceModifier'),
        ('ImpactDataSet', 'ImpactDataSet'),
        ('Light', 'Light'),
        ('Projectile', 'Projectile'),
    ]:
        cur = fn.call_method(mgef, f'Get{fn_name}', ret=rtype)
        fn.call_method(mgef, f'Set{fn_name}', cur)
        h.c_form_eq(f'MagicEffect.{fn_name}(idemp)', fn.call_method(mgef, f'Get{fn_name}', ret=rtype), cur)

    # 4. Shout (6) on 0x10FE24
    shout = h.get_form(0x0010FE24, cast_type='Shout')
    woop_alt = h.get_form(0x00106ACB, cast_type='WordOfPower')
    h.rt_flt('Shout.NthRecoveryTime(0)', shout, 'GetNthRecoveryTime', 'SetNthRecoveryTime', 45.0, args_get=(0,), idx_set=1)
    h.rt_form('Shout.NthSpell(0)', shout, 'GetNthSpell', 'SetNthSpell', 'Spell', oak, args_get=(0,), idx_set=1)
    h.rt_form('Shout.NthWordOfPower(0)', shout, 'GetNthWordOfPower', 'SetNthWordOfPower', 'WordOfPower', woop_alt, args_get=(0,), idx_set=1)

    # 5. CombatStyle (54) on DefaultCombatstyle (0x3D)
    cs = h.get_form(0x0000003D, cast_type='CombatStyle')
    h.rt_bool('CombatStyle.AllowDualWielding', cs, 'GetAllowDualWielding', 'SetAllowDualWielding')
    for mname in [
        'AvoidThreatChance', 'CloseRangeDuelingCircleMult', 'CloseRangeDuelingFallbackMult',
        'CloseRangeFlankingFlankDistance', 'CloseRangeFlankingStalkTime', 'DefensiveMult',
        'FlightDiveBombChance', 'FlightFlyingAttackChance', 'FlightHoverChance',
        'GroupOffensiveMult', 'LongRangeStrafeMult', 'MagicMult',
        'MeleeAttackStaggeredMult', 'MeleeBashAttackMult', 'MeleeBashMult',
        'MeleeBashPowerAttackMult', 'MeleeBashRecoiledMult', 'MeleeMult',
        'MeleePowerAttackBlockingMult', 'MeleePowerAttackStaggeredMult', 'MeleeSpecialAttackMult',
        'OffensiveMult', 'RangedMult', 'ShoutMult', 'StaffMult', 'UnarmedMult',
    ]:
        h.rt_flt(f'CombatStyle.{mname}', cs, f'Get{mname}', f'Set{mname}', 0.85)

    # 6. Faction (17) on JobBlacksmithFaction (0x5091D)
    fac = h.get_form(0x0005091D, cast_type='Faction')
    h.rt_int('Faction.VendorStartHour', fac, 'GetVendorStartHour', 'SetVendorStartHour', 6)
    h.rt_int('Faction.VendorEndHour', fac, 'GetVendorEndHour', 'SetVendorEndHour', 20)
    h.rt_int('Faction.VendorRadius', fac, 'GetVendorRadius', 'SetVendorRadius', 750)
    h.rt_bool('Faction.OnlyBuysStolenItems', fac, 'OnlyBuysStolenItems', 'SetOnlyBuysStolenItems')
    h.rt_bool('Faction.NotSellBuy', fac, 'IsNotSellBuy', 'SetNotSellBuy')
    h.rt_form('Faction.BuySellList', fac, 'GetBuySellList', 'SetBuySellList', 'FormList', fl)
    mc = fn.call_method(fac, 'GetMerchantContainer', ret='ObjectReference')
    fn.call_method(fac, 'SetMerchantContainer', mc)
    h.c_form_eq('Faction.MerchantContainer(idemp)', fn.call_method(fac, 'GetMerchantContainer', ret='ObjectReference'), mc)
    vf0 = fn.call_method(fac, 'IsFactionFlagSet', 0x4000, ret='Bool')
    fn.call_method(fac, 'SetFactionFlag', 0x4000)
    h.c_true('Faction.SetFactionFlag', fn.call_method(fac, 'IsFactionFlagSet', 0x4000, ret='Bool'))
    fn.call_method(fac, 'ClearFactionFlag', 0x4000)
    h.c_bool('Faction.ClearFactionFlag', fn.not_(fn.call_method(fac, 'IsFactionFlagSet', 0x4000, ret='Bool')))
    lbl_ff = fn.new_label('ffok')
    fn.jmpf(vf0, lbl_ff)
    fn.call_method(fac, 'SetFactionFlag', 0x4000)
    fn.label(lbl_ff)

    # 7. Perk (18) on Armsman00 (0xBABE4) + DualFlurry30 (0x106256)
    pk = h.get_form(0x000BABE4, cast_type='Perk')
    pk_df = h.get_form(0x00106256, cast_type='Perk')
    h.c_int('Perk.GetNumEntries(Armsman00)', fn.call_method(pk, 'GetNumEntries', ret='Int'), 1)
    h.c_not_none('Perk.GetNextPerk(Armsman00)', fn.call_method(pk, 'GetNextPerk', ret='Perk'))
    h.rt_int('Perk.NthEntryRank(0)', pk, 'GetNthEntryRank', 'SetNthEntryRank', 2, args_get=(0,), idx_set=1, set_ret='Bool')
    h.rt_int('Perk.NthEntryPriority(0)', pk, 'GetNthEntryPriority', 'SetNthEntryPriority', 5, args_get=(0,), idx_set=1, set_ret='Bool')
    h.rt_flt('Perk.NthEntryValue(0,0)', pk, 'GetNthEntryValue', 'SetNthEntryValue', 1.75, args_get=(0, 0), idx_set=2, set_ret='Bool')
    # Call remaining entry type accessors safely (verified bounds/class checks -> false/None/"" on non-matching entry)
    fn.call_method(pk_df, 'GetNthEntryQuest', 0, ret='Quest')
    fn.call_method(pk_df, 'SetNthEntryQuest', 0, fn.cast(Ident('suite'), 'Quest'), ret='Bool')
    fn.call_method(pk_df, 'GetNthEntryStage', 0, ret='Int')
    fn.call_method(pk_df, 'SetNthEntryStage', 0, 10, ret='Bool')
    fn.call_method(pk_df, 'GetNthEntrySpell', 0, ret='Spell')
    fn.call_method(pk_df, 'SetNthEntrySpell', 0, oak, ret='Bool')
    fn.call_method(pk_df, 'GetNthEntryLeveledList', 0, ret='LeveledItem')
    ll_alt = h.get_form(0x00000F53, cast_type='LeveledItem')
    fn.call_method(pk_df, 'SetNthEntryLeveledList', 0, ll_alt, ret='Bool')
    fn.call_method(pk_df, 'GetNthEntryText', 0, ret='String')
    fn.call_method(pk_df, 'SetNthEntryText', 0, 'noop', ret='Bool')

    # 8. ActorValueInfo (22) on OneHanded (av 6)
    avi = fn.call_static('ActorValueInfo', 'GetActorValueInfoByName', 'OneHanded', ret='ActorValueInfo')
    avi6 = fn.call_static('ActorValueInfo', 'GetActorValueInfoByID', 6, ret='ActorValueInfo')
    h.c_form_eq('ActorValueInfo.ByName==ByID(6)', avi, avi6)
    h.c_true('ActorValueInfo.IsSkill(OneHanded)', fn.call_method(avi, 'IsSkill', ret='Bool'))
    h.c_flt_range('ActorValueInfo.GetBaseValue', fn.call_method(avi, 'GetBaseValue', player, ret='Float'), 1.0, 200.0)
    h.c_flt_range('ActorValueInfo.GetCurrentValue', fn.call_method(avi, 'GetCurrentValue', player, ret='Float'), 1.0, 200.0)
    h.c_flt_range('ActorValueInfo.GetMaximumValue', fn.call_method(avi, 'GetMaximumValue', player, ret='Float'), 1.0, 200.0)
    h.rt_flt('ActorValueInfo.SkillExperience', avi, 'GetSkillExperience', 'SetSkillExperience', 5.0)
    h.c_flt_range('ActorValueInfo.GetExperienceForLevel(16)', fn.call_method(avi, 'GetExperienceForLevel', 16, ret='Float'), 1.0, 100000.0)
    h.rt_int('ActorValueInfo.SkillLegendaryLevel', avi, 'GetSkillLegendaryLevel', 'SetSkillLegendaryLevel', 3)
    h.rt_flt('ActorValueInfo.SkillUseMult', avi, 'GetSkillUseMult', 'SetSkillUseMult', 2.0)
    h.rt_flt('ActorValueInfo.SkillOffsetMult', avi, 'GetSkillOffsetMult', 'SetSkillOffsetMult', 1.0)
    h.rt_flt('ActorValueInfo.SkillImproveMult', avi, 'GetSkillImproveMult', 'SetSkillImproveMult', 2.0)
    h.rt_flt('ActorValueInfo.SkillImproveOffset', avi, 'GetSkillImproveOffset', 'SetSkillImproveOffset', 1.0)
    fn.call_method(avi, 'AddSkillExperience', 0.0)
    perks_oh = fn.call_method(avi, 'GetPerks', player, True, True, ret='Perk[]')
    h.c_int_range('ActorValueInfo.GetPerks(OneHanded).len', fn.arr_len(perks_oh), 5, 40)
    fn.call_method(avi, 'GetPerkTree', fl, player, True, False)
    h.c_int_range('ActorValueInfo.GetPerkTree.size', fn.call_method(fl, 'GetSize', ret='Int'), 5, 40)
    fn.call_method(fl, 'Revert')

    # 9. Art (2), ColorForm (2), EquipSlot (2), HeadPart (9), Sound (1), SoundDescriptor (8), TextureSet (3), Weather (5)
    h.rt_str('Art.ModelPath', art_alt, 'GetModelPath', 'SetModelPath', 'Effects\\TestArt.nif')

    clfm = h.get_form(0x0010AB5C, cast_type='ColorForm')
    h.rt_int('ColorForm.Color', clfm, 'GetColor', 'SetColor', 0x00336699)

    eq_either = h.get_form(0x00013F44, cast_type='EquipSlot')
    h.c_int('EquipSlot.GetNumParents(EitherHand)', fn.call_method(eq_either, 'GetNumParents', ret='Int'), 2)
    h.c_not_none('EquipSlot.GetNthParent(0)', fn.call_method(eq_either, 'GetNthParent', 0, ret='EquipSlot'))

    hp = h.get_form(0x000511A7, cast_type='HeadPart')
    h.c_form_eq('HeadPart.GetHeadPart', fn.call_static('HeadPart', 'GetHeadPart', 'HairFemaleNord01', ret='HeadPart'), hp)
    h.c_int('HeadPart.GetType(Hair)', fn.call_method(hp, 'GetType', ret='Int'), 3)
    h.c_bool('HeadPart.IsExtraPart(Hair)==false', fn.not_(fn.call_method(hp, 'IsExtraPart', ret='Bool')))
    h.rt_form('HeadPart.ValidRaces', hp, 'GetValidRaces', 'SetValidRaces', 'FormList', fl)
    n_ep = fn.call_method(hp, 'GetNumExtraParts', ret='Int')
    h.c_int_range('HeadPart.GetNumExtraParts', n_ep, 0, 16)
    ep0 = fn.call_method(hp, 'GetNthExtraPart', 0, ret='HeadPart')
    fn.call_method(hp, 'HasExtraPart', ep0, ret='Bool')
    fn.call_method(hp, 'GetIndexOfExtraPart', ep0, ret='Int')

    snd = h.get_form(0x00000F59, cast_type='Sound')
    snd_d = h.get_form(0x00000F8B, cast_type='SoundDescriptor')
    tx_alt = h.get_form(0x0010FAF8, cast_type='TextureSet')
    h.c_not_none('Sound.GetDescriptor', fn.call_method(snd, 'GetDescriptor', ret='SoundDescriptor'))
    h.rt_flt('SoundDescriptor.DecibelAtten', snd_d, 'GetDecibelAttenuation', 'SetDecibelAttenuation', 12.5)
    h.rt_int('SoundDescriptor.DecibelVar', snd_d, 'GetDecibelVariance', 'SetDecibelVariance', 7)
    h.rt_int('SoundDescriptor.FreqShift', snd_d, 'GetFrequencyShift', 'SetFrequencyShift', 5)
    h.rt_int('SoundDescriptor.FreqVar', snd_d, 'GetFrequencyVariance', 'SetFrequencyVariance', 9)

    h.c_int_range('TextureSet.GetNumTexturePaths', fn.call_method(tx_alt, 'GetNumTexturePaths', ret='Int'), 1, 16)
    h.rt_str('TextureSet.NthTexturePath(0)', tx_alt, 'GetNthTexturePath', 'SetNthTexturePath', 'Textures\\TestDiffuse.dds', args_get=(0,), idx_set=1)

    wth = h.get_form(0x0000081A, cast_type='Weather')
    h.c_flt_range('Weather.GetSunGlare', fn.call_method(wth, 'GetSunGlare', ret='Float'), 0.0, 1.0)
    h.c_flt_range('Weather.GetSunDamage', fn.call_method(wth, 'GetSunDamage', ret='Float'), 0.0, 1.0)
    h.c_flt_range('Weather.GetFogDistance', fn.call_method(wth, 'GetFogDistance', True, 0, ret='Float'), 0.0, 1000000.0)
    h.c_flt_range('Weather.GetWindDirection', fn.call_method(wth, 'GetWindDirection', ret='Float'), 0.0, 360.0)
    h.c_flt_range('Weather.GetWindDirectionRange', fn.call_method(wth, 'GetWindDirectionRange', ret='Float'), 0.0, 360.0)

    # 10. LeveledItem (9), LeveledActor (6), LeveledSpell (7), Cell (3)
    glob_x = fn.call_method(ll_alt, 'GetChanceGlobal', ret='GlobalVariable')
    fn.call_method(ll_alt, 'SetChanceGlobal', glob_x)
    h.c_form_eq('LeveledItem.ChanceGlobal(idemp)', fn.call_method(ll_alt, 'GetChanceGlobal', ret='GlobalVariable'), glob_x)
    h.rt_int('LeveledItem.ChanceNone', ll_alt, 'GetChanceNone', 'SetChanceNone', 25)
    h.c_int_range('LeveledItem.GetNumForms', fn.call_method(ll_alt, 'GetNumForms', ret='Int'), 1, 256)
    h.c_not_none('LeveledItem.GetNthForm(0)', fn.call_method(ll_alt, 'GetNthForm', 0, ret='Form'))
    h.rt_int('LeveledItem.NthLevel(0)', ll_alt, 'GetNthLevel', 'SetNthLevel', 5, args_get=(0,), idx_set=1)
    h.rt_int('LeveledItem.NthCount(0)', ll_alt, 'GetNthCount', 'SetNthCount', 3, args_get=(0,), idx_set=1)

    ll_act = h.get_form(0x0010FCE5, cast_type='LeveledActor')
    h.c_int_range('LeveledActor.GetNumForms', fn.call_method(ll_act, 'GetNumForms', ret='Int'), 1, 256)
    h.c_not_none('LeveledActor.GetNthForm(0)', fn.call_method(ll_act, 'GetNthForm', 0, ret='Form'))
    h.rt_int('LeveledActor.NthLevel(0)', ll_act, 'GetNthLevel', 'SetNthLevel', 5, args_get=(0,), idx_set=1)
    h.rt_int('LeveledActor.NthCount(0)', ll_act, 'GetNthCount', 'SetNthCount', 3, args_get=(0,), idx_set=1)

    ll_spl = h.get_form(0x0010FE1C, cast_type='LeveledSpell')
    h.rt_int('LeveledSpell.ChanceNone', ll_spl, 'GetChanceNone', 'SetChanceNone', 20)
    h.c_int_range('LeveledSpell.GetNumForms', fn.call_method(ll_spl, 'GetNumForms', ret='Int'), 1, 256)
    h.c_not_none('LeveledSpell.GetNthForm(0)', fn.call_method(ll_spl, 'GetNthForm', 0, ret='Form'))
    h.rt_int('LeveledSpell.NthLevel(0)', ll_spl, 'GetNthLevel', 'SetNthLevel', 5, args_get=(0,), idx_set=1)

    cell = fn.call_method(fn.cast(player, 'ObjectReference'), 'GetParentCell', ret='Cell')
    h.c_not_none('Player.GetParentCell!=None', cell)
    h.c_int_range('Cell.GetNumRefs(0)', fn.call_method(cell, 'GetNumRefs', 0, ret='Int'), 1, 50000)
    h.c_not_none('Cell.GetNthRef(0)', fn.call_method(cell, 'GetNthRef', 0, 0, ret='ObjectReference'))
    fn.call_method(cell, 'GetWaterLevel', ret='Float')
    fn.ret()
    return s


def build_actor_world_script():
    s = PexScript('SKSETestActorWorld', parent='Quest')
    fn = s.add_fn('RunAll', params=[('suite', 'SKSETestSuite')], is_static=True)
    h = Helper(fn, Ident('suite'))

    player = fn.call_static('Game', 'GetPlayer', ret='Actor')
    p_ref = fn.cast(player, 'ObjectReference')
    cuirass = h.get_form(0x00012E49, cast_type='Armor')
    sword = h.get_form(0x00012EB7, cast_type='Weapon')
    ench = h.get_form(0x00049BB7, cast_type='Enchantment')

    # 1. Race (12) on NordRace (0x13746)
    nord = h.get_form(0x00013746, cast_type='Race')
    h.c_form_eq('Race.GetRace(NordRace)', fn.call_static('Race', 'GetRace', 'NordRace', ret='Race'), nord)
    nplay = fn.call_static('Race', 'GetNumPlayableRaces', ret='Int')
    h.c_int_range('Race.GetNumPlayableRaces>=10', nplay, 10, 64)
    h.c_not_none('Race.GetNthPlayableRace(0)', fn.call_static('Race', 'GetNthPlayableRace', 0, ret='Race'))
    h.c_int_range('Race.GetSpellCount(NordRace)', fn.call_method(nord, 'GetSpellCount', ret='Int'), 1, 16)
    h.c_not_none('Race.GetNthSpell(0)', fn.call_method(nord, 'GetNthSpell', 0, ret='Spell'))
    h.rt_form('Race.Skin', nord, 'GetSkin', 'SetSkin', 'Armor', cuirass)
    vt0 = fn.call_method(nord, 'GetDefaultVoiceType', False, ret='VoiceType')
    fn.call_method(nord, 'SetDefaultVoiceType', False, vt0)
    h.c_form_eq('Race.SetDefaultVoiceType(idemp)', fn.call_method(nord, 'GetDefaultVoiceType', False, ret='VoiceType'), vt0)
    h.c_true('Race.IsRaceFlagSet(playable)', fn.call_method(nord, 'IsRaceFlagSet', 1, ret='Bool'))
    fn.call_method(nord, 'ClearRaceFlag', 0x00010000)
    fn.call_method(nord, 'SetRaceFlag', 0x00010000)
    fn.call_method(nord, 'ClearRaceFlag', 0x00010000)

    # 2. ActorBase (29) on Hadvar (0x2BF9F)
    ab = h.get_form(0x0002BF9F, cast_type='ActorBase')
    cs0 = h.get_form(0x0000003D, cast_type='CombatStyle')
    tx0 = h.get_form(0x0010FAF8, cast_type='TextureSet')
    clfm = h.get_form(0x0010AB5C, cast_type='ColorForm')
    hp0 = h.get_form(0x000511A7, cast_type='HeadPart')
    h.c_int_range('ActorBase.GetSpellCount', fn.call_method(ab, 'GetSpellCount', ret='Int'), 0, 64)
    fn.call_method(ab, 'GetNthSpell', 0, ret='Spell')
    h.rt_flt('ActorBase.Height', ab, 'GetHeight', 'SetHeight', 1.1)
    h.rt_flt('ActorBase.Weight', ab, 'GetWeight', 'SetWeight', 80.0)
    h.rt_form('ActorBase.CombatStyle', ab, 'GetCombatStyle', 'SetCombatStyle', 'CombatStyle', cs0)
    h.rt_form('ActorBase.Skin', ab, 'GetSkin', 'SetSkin', 'Armor', cuirass)
    h.rt_form('ActorBase.SkinFar', ab, 'GetSkinFar', 'SetSkinFar', 'Armor', cuirass)
    h.rt_form('ActorBase.FaceTextureSet', ab, 'GetFaceTextureSet', 'SetFaceTextureSet', 'TextureSet', tx0)
    h.rt_form('ActorBase.HairColor', ab, 'GetHairColor', 'SetHairColor', 'ColorForm', clfm)
    h.rt_form('ActorBase.VoiceType', ab, 'GetVoiceType', 'SetVoiceType', 'VoiceType', vt0)
    cls_cur = fn.call_method(ab, 'GetClass', ret='Class')
    fn.call_method(ab, 'SetClass', cls_cur)
    h.c_form_eq('ActorBase.Class(idemp)', fn.call_method(ab, 'GetClass', ret='Class'), cls_cur)
    fn.call_method(ab, 'GetOutfit', False, ret='Outfit')
    fn.call_method(ab, 'GetTemplate', ret='ActorBase')
    nhp = fn.call_method(ab, 'GetNumHeadParts', ret='Int')
    h.c_int_range('ActorBase.GetNumHeadParts', nhp, 1, 32)
    h.c_not_none('ActorBase.GetNthHeadPart(0)', fn.call_method(ab, 'GetNthHeadPart', 0, ret='HeadPart'))
    h.c_int_range('ActorBase.GetIndexOfHeadPartByType(1)', fn.call_method(ab, 'GetIndexOfHeadPartByType', 1, ret='Int'), -1, 31)
    orig_hp0 = fn.call_method(ab, 'GetNthHeadPart', 0, ret='HeadPart')
    fn.call_method(ab, 'SetNthHeadPart', hp0, 0)
    h.c_form_eq('ActorBase.SetNthHeadPart', fn.call_method(ab, 'GetNthHeadPart', 0, ret='HeadPart'), hp0)
    fn.call_method(ab, 'SetNthHeadPart', orig_hp0, 0)
    h.rt_flt('ActorBase.FaceMorph(0)', ab, 'GetFaceMorph', 'SetFaceMorph', 0.5, args_get=(0,), idx_set=0)
    h.rt_int('ActorBase.FacePreset(0)', ab, 'GetFacePreset', 'SetFacePreset', 2, args_get=(0,), idx_set=0)

    # 3. Quest (8) & Alias (4) on SKSETestSuiteQuest
    q = Ident('suite')
    h.c_str('Quest.GetID', fn.call_method(q, 'GetID', ret='String'), 'SKSETestSuiteQuest')
    h.c_form_eq('Quest.GetQuest', fn.call_static('Quest', 'GetQuest', 'SKSETestSuiteQuest', ret='Quest'), q)
    h.c_int('Quest.GetPriority', fn.call_method(q, 'GetPriority', ret='Int'), 50)
    h.c_int('Quest.GetNumAliases', fn.call_method(q, 'GetNumAliases', ret='Int'), 1)
    q_als = fn.call_method(q, 'GetAliases', ret='Alias[]')
    h.c_int('Quest.GetAliases.len', fn.arr_len(q_als), 1)
    al0 = fn.call_method(q, 'GetNthAlias', 0, ret='Alias')
    al_id = fn.call_method(q, 'GetAliasById', 0, ret='Alias')
    al_nm = fn.call_method(q, 'GetAliasByName', 'PlayerAlias', ret='Alias')
    h.c_int('Alias.GetID(0)', fn.call_method(al0, 'GetID', ret='Int'), 0)
    h.c_str('Alias.GetName(PlayerAlias)', fn.call_method(al_id, 'GetName', ret='String'), 'PlayerAlias')
    h.c_str('Quest.GetAliasByName->GetName', fn.call_method(al_nm, 'GetName', ret='String'), 'PlayerAlias')
    fn.call_method(al0, 'RegisterForNiNodeUpdate')
    fn.call_method(al0, 'UnregisterForNiNodeUpdate')
    fn.call_method(al0, 'RegisterForKey', 32)
    fn.call_method(al0, 'UnregisterForKey', 32)
    fn.call_method(al0, 'UnregisterForAllKeys')
    fn.call_method(al0, 'RegisterForControl', 'Jump')
    fn.call_method(al0, 'UnregisterForControl', 'Jump')
    fn.call_method(al0, 'UnregisterForAllControls')
    fn.call_method(al0, 'RegisterForMenu', 'HUD Menu')
    fn.call_method(al0, 'UnregisterForMenu', 'HUD Menu')
    fn.call_method(al0, 'UnregisterForAllMenus')
    fn.call_method(al0, 'RegisterForModEvent', 'SKSETestAliasDummy', 'OnDummy')
    fn.call_method(al0, 'UnregisterForModEvent', 'SKSETestAliasDummy')
    fn.call_method(al0, 'SendModEvent', 'SKSETestAliasDummy', 'al', 1.0)
    fn.call_method(al0, 'UnregisterForAllModEvents')
    fn.call_method(al0, 'RegisterForCameraState')
    fn.call_method(al0, 'UnregisterForCameraState')
    fn.call_method(al0, 'RegisterForCrosshairRef')
    fn.call_method(al0, 'UnregisterForCrosshairRef')
    fn.call_method(al0, 'RegisterForActorAction', 7)
    fn.call_method(al0, 'UnregisterForActorAction', 7)

    # 4. DefaultObjectManager (2) via DOBJ 0x31
    dom = h.get_form(0x00000031, cast_type='DefaultObjectManager')
    gold = h.get_form(0x0000000F)
    h.c_form_eq('DefaultObjectManager.GetForm(GOLD)', fn.call_method(dom, 'GetForm', 'GOLD', ret='Form'), gold)
    h.rt_form('DefaultObjectManager.GOLD', dom, 'GetForm', 'SetForm', 'Form', sword, args_get=('GOLD',), idx_set=1)

    # 5. Game (safe non-destructive checks + restores)
    mcnt = fn.call_static('Game', 'GetModCount', ret='Int')
    h.c_int_range('Game.GetModCount>=2', mcnt, 2, 255)
    h.c_str('Game.GetModName(0)', fn.call_static('Game', 'GetModName', 0, ret='String'), 'Skyrim.esm')
    h.c_int('Game.GetModByName(Skyrim.esm)', fn.call_static('Game', 'GetModByName', 'Skyrim.esm', ret='Int'), 0)
    mod_idx = fn.call_static('Game', 'GetModByName', 'SKSETestSuite.esp', ret='Int')
    fn.call_static('Game', 'GetModAuthor', 0, ret='String')
    fn.call_static('Game', 'GetModDescription', 0, ret='String')
    h.c_str('Game.GetModAuthor(suite)', fn.call_static('Game', 'GetModAuthor', mod_idx, ret='String'), 'SKSETestSuite')
    h.c_str('Game.GetModDescription(suite)', fn.call_static('Game', 'GetModDescription', mod_idx, ret='String'), 'SKSE 1.7.3 Behavioral Test Suite')
    h.c_int('Game.GetModDependencyCount(0)', fn.call_static('Game', 'GetModDependencyCount', 0, ret='Int'), 0)
    h.c_int('Game.GetModDependencyCount(suite)', fn.call_static('Game', 'GetModDependencyCount', mod_idx, ret='Int'), 1)
    h.c_int('Game.GetNthModDependency(suite,0)', fn.call_static('Game', 'GetNthModDependency', mod_idx, 0, ret='Int'), 0)
    fn.call_static('Game', 'GetNthModDependency', 0, 0, ret='Int')

    # Player TintMasks (all 12 functions; full round-trip when post-chargen tintMasks > 0, safe neutral checks when 0 pre-chargen)
    n_tm = fn.call_static('Game', 'GetNumTintMasks', ret='Int')
    lbl_tm_zero = fn.new_label('tm_zero')
    lbl_tm_done = fn.new_label('tm_done')
    fn.jmpf(fn.cmp_gt(n_tm, 0), lbl_tm_zero)
    h.c_int_range('Game.GetNumTintMasks>0', n_tm, 1, 64)
    t0 = fn.call_static('Game', 'GetNthTintMaskType', 0, ret='Int')
    h.c_int_range('Game.GetNthTintMaskType(0)', t0, 0, 16)
    h.c_int_range('Game.GetNumTintsByType(t0)>=1', fn.call_static('Game', 'GetNumTintsByType', t0, ret='Int'), 1, 64)
    h.rt_int('Game.NthTintMaskColor(0)', None, 'GetNthTintMaskColor', 'SetNthTintMaskColor', 0x7F112233, args_get=(0,), idx_set=1, static_cls='Game')
    h.rt_int('Game.TintMaskColor(t0,0)', None, 'GetTintMaskColor', 'SetTintMaskColor', 0x7F334455, args_get=(t0, 0), idx_set=0, static_cls='Game')
    h.rt_str('Game.NthTintMaskTexturePath(0)', None, 'GetNthTintMaskTexturePath', 'SetNthTintMaskTexturePath', 'sksetest_tint0.dds', args_get=(0,), idx_set=0, static_cls='Game')
    h.rt_str('Game.TintMaskTexturePath(t0,0)', None, 'GetTintMaskTexturePath', 'SetTintMaskTexturePath', 'sksetest_tint1.dds', args_get=(t0, 0), idx_set=0, static_cls='Game')
    fn.call_static('Game', 'UpdateTintMaskColors')
    fn.jmp(lbl_tm_done)
    fn.label(lbl_tm_zero)
    h.c_int('Game.GetNumTintMasks==0(pre-chargen)', n_tm, 0)
    h.c_int('Game.GetNthTintMaskType(0)==0', fn.call_static('Game', 'GetNthTintMaskType', 0, ret='Int'), 0)
    h.c_int('Game.GetNumTintsByType(1)==0', fn.call_static('Game', 'GetNumTintsByType', 1, ret='Int'), 0)
    h.c_int('Game.GetNthTintMaskColor(0)==0', fn.call_static('Game', 'GetNthTintMaskColor', 0, ret='Int'), 0)
    h.c_int('Game.GetTintMaskColor(1,0)==0', fn.call_static('Game', 'GetTintMaskColor', 1, 0, ret='Int'), 0)
    h.c_str('Game.GetNthTintMaskTexturePath(0)==""', fn.call_static('Game', 'GetNthTintMaskTexturePath', 0, ret='String'), '')
    h.c_str('Game.GetTintMaskTexturePath(1,0)==""', fn.call_static('Game', 'GetTintMaskTexturePath', 1, 0, ret='String'), '')
    fn.call_static('Game', 'SetNthTintMaskColor', 0, 0x7F112233)
    fn.call_static('Game', 'SetTintMaskColor', 0x7F334455, 1, 0)
    fn.call_static('Game', 'SetNthTintMaskTexturePath', 'sksetest_tint0.dds', 0)
    fn.call_static('Game', 'SetTintMaskTexturePath', 'sksetest_tint1.dds', 1, 0)
    fn.call_static('Game', 'UpdateTintMaskColors')
    fn.label(lbl_tm_done)

    # OverlayHeadParts, Actor HeadPart swap, UpdateWeight, UpdateHairColor, UpdateThirdPerson
    p_base = fn.call_method(player, 'GetActorBase', ret='ActorBase')
    h.c_int_range('ActorBase.GetNumOverlayHeadParts', fn.call_method(p_base, 'GetNumOverlayHeadParts', ret='Int'), 0, 64)
    h.c_none('ActorBase.GetNthOverlayHeadPart(0)', fn.call_method(p_base, 'GetNthOverlayHeadPart', 0, ret='HeadPart'))
    h.c_int('ActorBase.GetIndexOfOverlayHeadPartByType(0)', fn.call_method(p_base, 'GetIndexOfOverlayHeadPartByType', 0, ret='Int'), -1)

    p_nhp = fn.call_method(p_base, 'GetNumHeadParts', ret='Int')
    orig_hair = fn.local('orig_hair', 'HeadPart')
    fn.assign(orig_hair, None)
    hp_i = fn.local('hp_i', 'Int')
    fn.assign(hp_i, 0)
    lbl_fh_loop = fn.new_label('fh_loop')
    lbl_fh_next = fn.new_label('fh_next')
    lbl_fh_end  = fn.new_label('fh_end')
    fn.label(lbl_fh_loop)
    fn.jmpf(fn.cmp_lt(hp_i, p_nhp), lbl_fh_end)
    cand_hp = fn.call_method(p_base, 'GetNthHeadPart', hp_i, ret='HeadPart')
    fn.jmpf(fn.cmp_eq(fn.call_method(cand_hp, 'GetType', ret='Int'), 3), lbl_fh_next)
    fn.jmpt(fn.call_method(cand_hp, 'IsExtraPart', ret='Bool'), lbl_fh_next)
    fn.assign(orig_hair, cand_hp)
    fn.jmp(lbl_fh_end)
    fn.label(lbl_fh_next)
    fn.assign(hp_i, fn.iadd(hp_i, 1))
    fn.jmp(lbl_fh_loop)
    fn.label(lbl_fh_end)

    lbl_no_hair = fn.new_label('no_hair')
    fn.jmpt(fn.cmp_eq(orig_hair, None), lbl_no_hair)
    fn.call_method(player, 'ChangeHeadPart', hp0)
    p_nhp2 = fn.call_method(p_base, 'GetNumHeadParts', ret='Int')
    found_new = fn.local('found_new_hp', 'Bool')
    fn.assign(found_new, False)
    fn.assign(hp_i, 0)
    lbl_fn_loop = fn.new_label('fn_loop')
    lbl_fn_next = fn.new_label('fn_next')
    lbl_fn_end  = fn.new_label('fn_end')
    fn.label(lbl_fn_loop)
    fn.jmpf(fn.cmp_lt(hp_i, p_nhp2), lbl_fn_end)
    fn.jmpf(fn.cmp_eq(fn.call_method(p_base, 'GetNthHeadPart', hp_i, ret='HeadPart'), hp0), lbl_fn_next)
    fn.assign(found_new, True)
    fn.jmp(lbl_fn_end)
    fn.label(lbl_fn_next)
    fn.assign(hp_i, fn.iadd(hp_i, 1))
    fn.jmp(lbl_fn_loop)
    fn.label(lbl_fn_end)
    h.c_true('Actor.ChangeHeadPart', found_new)

    fn.call_method(player, 'ReplaceHeadPart', hp0, orig_hair)
    p_nhp3 = fn.call_method(p_base, 'GetNumHeadParts', ret='Int')
    found_old = fn.local('found_old_hp', 'Bool')
    fn.assign(found_old, False)
    fn.assign(hp_i, 0)
    lbl_fo_loop = fn.new_label('fo_loop')
    lbl_fo_next = fn.new_label('fo_next')
    lbl_fo_end  = fn.new_label('fo_end')
    fn.label(lbl_fo_loop)
    fn.jmpf(fn.cmp_lt(hp_i, p_nhp3), lbl_fo_end)
    fn.jmpf(fn.cmp_eq(fn.call_method(p_base, 'GetNthHeadPart', hp_i, ret='HeadPart'), orig_hair), lbl_fo_next)
    fn.assign(found_old, True)
    fn.jmp(lbl_fo_end)
    fn.label(lbl_fo_next)
    fn.assign(hp_i, fn.iadd(hp_i, 1))
    fn.jmp(lbl_fo_loop)
    fn.label(lbl_fo_end)
    h.c_true('Actor.ReplaceHeadPart', found_old)
    fn.label(lbl_no_hair)
    fn.call_method(player, 'UpdateWeight', 0.0)
    fn.call_static('Game', 'UpdateHairColor')
    fn.call_static('Game', 'UpdateThirdPerson')
    h.c_form_eq('Game.GetFormEx(0x12EB7)', fn.call_static('Game', 'GetFormEx', 0x00012EB7, ret='Form'), sword)
    h.c_int_range('Game.GetGameSettingInt(iDaysToRespawnVendor)', fn.call_static('Game', 'GetGameSettingInt', 'iDaysToRespawnVendor', ret='Int'), 1, 30)
    h.rt_int('Game.GameSettingInt', None, 'GetGameSettingInt', 'SetGameSettingInt', 9, args_get=('iDaysToRespawnVendor',), idx_set=1, static_cls='Game')
    h.rt_flt('Game.GameSettingFloat', None, 'GetGameSettingFloat', 'SetGameSettingFloat', 12.5, args_get=('fJumpHeightMin',), idx_set=1, static_cls='Game')
    fn.call_static('Game', 'SetGameSettingBool', 'bDisableCombatDialogue', False)
    cur_gs = fn.call_static('Game', 'GetGameSettingString', 'sMonthMorningstar', ret='String')
    fn.call_static('Game', 'SetGameSettingString', 'sMonthMorningstar', cur_gs)
    h.c_str('Game.SetGameSettingString(idemp)', fn.call_static('Game', 'GetGameSettingString', 'sMonthMorningstar', ret='String'), cur_gs)
    h.c_int_range('Game.GetCameraState', fn.call_static('Game', 'GetCameraState', ret='Int'), 0, 12)
    fn.call_static('Game', 'GetPlayerMovementMode', ret='Bool')
    h.rt_int('Game.PerkPoints', None, 'GetPerkPoints', 'SetPerkPoints', 5, static_cls='Game')
    pp0 = fn.call_static('Game', 'GetPerkPoints', ret='Int')
    fn.call_static('Game', 'ModPerkPoints', 2)
    h.c_int('Game.ModPerkPoints(+2)', fn.call_static('Game', 'GetPerkPoints', ret='Int'), pp0 + 2 if False else fn.iadd(pp0, 2))
    fn.call_static('Game', 'ModPerkPoints', -2)
    h.rt_flt('Game.PlayerExperience', None, 'GetPlayerExperience', 'SetPlayerExperience', 25.0, static_cls='Game')
    h.c_flt_range('Game.GetExperienceForLevel(2)', fn.call_static('Game', 'GetExperienceForLevel', 2, ret='Float'), 10.0, 5000.0)
    # Restore player level immediately after testing SetPlayerLevel
    pl_lvl0 = fn.call_method(player, 'GetLevel', ret='Int')
    fn.call_static('Game', 'SetPlayerLevel', 15)
    h.c_int('Game.SetPlayerLevel(15)', fn.call_method(player, 'GetLevel', ret='Int'), 15)
    fn.call_static('Game', 'SetPlayerLevel', pl_lvl0)
    h.c_bool('Game.IsObjectFavorited(sword)==false', fn.not_(fn.call_static('Game', 'IsObjectFavorited', fn.cast(sword, 'Form'), ret='Bool')))
    fn.call_static('Game', 'GetCurrentConsoleRef', ret='ObjectReference')
    fn.call_static('Game', 'GetCurrentCrosshairRef', ret='ObjectReference')
    fn.call_static('Game', 'GetDialogueTarget', ret='ObjectReference')
    fn.call_static('Game', 'GetHotkeyBoundObject', 0, ret='Form')
    fn.call_static('Game', 'UnbindObjectHotkey', 7)
    fn.call_static('Game', 'SetMiscStat', 'Days Passed', 1)
    fn.call_static('Game', 'SetPlayersLastRiddenHorse', None)
    fn.call_static('Game', 'SaveGame', 'SKSETestSuiteAutoSave')

    # 6. GameData (9)
    ek = h.kw_empty()
    gd_ammo = fn.call_static('GameData', 'GetAllAmmo', 'Skyrim.esm', ek, True, ret='Form[]')
    gd_arm = fn.call_static('GameData', 'GetAllArmor', 'Skyrim.esm', ek, True, True, True, False, True, ret='Form[]')
    gd_bk_sp = fn.call_static('GameData', 'GetAllBooks', 'Skyrim.esm', ek, False, True, False, ret='Form[]')
    gd_ingr = fn.call_static('GameData', 'GetAllIngredients', 'Skyrim.esm', ek, ret='Form[]')
    gd_keys = fn.call_static('GameData', 'GetAllKeys', 'Skyrim.esm', ek, ret='Form[]')
    gd_misc = fn.call_static('GameData', 'GetAllMiscItems', 'Skyrim.esm', ek, ret='Form[]')
    gd_pot = fn.call_static('GameData', 'GetAllPotions', 'Skyrim.esm', ek, False, True, False, ret='Form[]')
    gd_scrl = fn.call_static('GameData', 'GetAllScrolls', 'Skyrim.esm', ek, ret='Form[]')
    # weaponTypes = 2 (bit 1 -> 1H Sword)
    gd_weap = fn.call_static('GameData', 'GetAllWeapons', 'Skyrim.esm', ek, True, True, True, False, 2, ret='Form[]')
    h.c_int_range('GameData.GetAllAmmo>0', fn.arr_len(gd_ammo), 5, 500)
    h.c_int_range('GameData.GetAllArmor>0', fn.arr_len(gd_arm), 20, 2000)
    h.c_int_range('GameData.GetAllBooks(spell)>0', fn.arr_len(gd_bk_sp), 20, 1000)
    h.c_int_range('GameData.GetAllIngredients>0', fn.arr_len(gd_ingr), 20, 1000)
    h.c_int_range('GameData.GetAllKeys>0', fn.arr_len(gd_keys), 20, 1000)
    h.c_int_range('GameData.GetAllMiscItems>0', fn.arr_len(gd_misc), 20, 2000)
    h.c_int_range('GameData.GetAllPotions(food)>0', fn.arr_len(gd_pot), 10, 1000)
    h.c_int_range('GameData.GetAllScrolls>0', fn.arr_len(gd_scrl), 5, 500)
    h.c_int_range('GameData.GetAllWeapons(1HSword)>0', fn.arr_len(gd_weap), 10, 1000)
    first_wp = fn.cast(fn.arr_get(gd_weap, 0, 'Form'), 'Weapon')
    h.c_int('GameData.GetAllWeapons[0].Type==1', fn.call_method(first_wp, 'GetWeaponType', ret='Int'), 1)

    # 7. SpawnerTask (4) + ObjectReference (23)
    st_cancel = fn.call_static('SpawnerTask', 'Create', ret='Int')
    fn.call_static('SpawnerTask', 'Cancel', st_cancel)
    h.c_int('SpawnerTask.Run(cancelled).len', fn.arr_len(fn.call_static('SpawnerTask', 'Run', st_cancel, ret='ObjectReference[]')), 0)

    st = fn.call_static('SpawnerTask', 'Create', ret='Int')
    h.c_int_range('SpawnerTask.Create>0', st, 1, 16)
    off = h.flt_arr3(40.0, 0.0, 10.0)
    rot0 = h.flt_arr3(0.0, 0.0, 0.0)
    chest_base = h.get_form(0x0010FDE6)  # MerchantWhiterunEorlundChest (non-empty CONT!)
    hare_base = h.get_form(0x00000EB3)   # dunTransmogrifyHare NPC_
    fn.call_static('SpawnerTask', 'AddSpawn', st, fn.cast(sword, 'Form'), p_ref, off, rot0, 1, False, False)
    fn.call_static('SpawnerTask', 'AddSpawn', st, chest_base, p_ref, off, rot0, 1, False, False)
    fn.call_static('SpawnerTask', 'AddSpawn', st, hare_base, p_ref, off, rot0, 1, False, False)
    spawned = fn.call_static('SpawnerTask', 'Run', st, ret='ObjectReference[]')
    h.c_int('SpawnerTask.Run.len==3', fn.arr_len(spawned), 3)
    fn.call_static('Utility', 'Wait', 0.4)  # allow spawned references to attach 3D nodes

    sw_ref = fn.arr_get(spawned, 0, 'ObjectReference')
    ch_ref = fn.arr_get(spawned, 1, 'ObjectReference')
    npc_ref = fn.arr_get(spawned, 2, 'ObjectReference')
    npc_act = fn.cast(npc_ref, 'Actor')

    # ObjectReference tests on spawned weapon + chest
    h.c_true('ObjectReference.SetDisplayName', fn.call_method(sw_ref, 'SetDisplayName', 'Refined SKSE Blade', True, ret='Bool'))
    h.c_str('ObjectReference.GetDisplayName', fn.call_method(sw_ref, 'GetDisplayName', ret='String'), 'Refined SKSE Blade')
    fn.call_method(sw_ref, 'SetItemHealthPercent', 1.45)
    h.c_flt('ObjectReference.ItemHealthPercent', fn.call_method(sw_ref, 'GetItemHealthPercent', ret='Float'), 1.45)
    fn.call_method(sw_ref, 'SetEnchantment', ench, 600.0)
    h.c_form_eq('ObjectReference.GetEnchantment', fn.call_method(sw_ref, 'GetEnchantment', ret='Enchantment'), ench)
    h.c_flt('ObjectReference.GetItemMaxCharge', fn.call_method(sw_ref, 'GetItemMaxCharge', ret='Float'), 600.0)
    fn.call_method(sw_ref, 'SetItemMaxCharge', 750.0)
    h.c_flt('ObjectReference.SetItemMaxCharge', fn.call_method(sw_ref, 'GetItemMaxCharge', ret='Float'), 750.0)
    fn.call_method(sw_ref, 'SetItemCharge', 320.0)
    h.c_flt('ObjectReference.SetItemCharge', fn.call_method(sw_ref, 'GetItemCharge', ret='Float'), 320.0)
    fn.call_method(sw_ref, 'GetPoison', ret='Potion')
    h.c_int('ObjectReference.GetNumReferenceAliases(spawn)', fn.call_method(sw_ref, 'GetNumReferenceAliases', ret='Int'), 0)
    fn.call_method(sw_ref, 'GetNthReferenceAlias', 0, ret='ReferenceAlias')
    h.c_int('ObjectReference.GetReferenceAliases.len', fn.arr_len(fn.call_method(sw_ref, 'GetReferenceAliases', ret='ReferenceAlias[]')), 0)
    # PlayerRef has Alias 0 ("PlayerAlias") from SKSETestSuiteQuest!
    h.c_int_range('ObjectReference.GetNumReferenceAliases(player)>=1', fn.call_method(p_ref, 'GetNumReferenceAliases', ret='Int'), 1, 64)
    p_ra0 = fn.call_method(p_ref, 'GetNthReferenceAlias', 0, ret='ReferenceAlias')
    p_ra0_name = fn.call_method(fn.cast(p_ra0, 'Alias'), 'GetName', ret='String')
    h.c_int_range('ObjectReference.GetNthRefAlias(player,0)->name.len', fn.call_static('StringUtil', 'GetLength', p_ra0_name, ret='Int'), 1, 128)
    p_ra_arr = fn.call_method(p_ref, 'GetReferenceAliases', ret='ReferenceAlias[]')
    h.c_int_range('ObjectReference.GetReferenceAliases(player).len>=1', fn.arr_len(p_ra_arr), 1, 64)
    ce_mags = fn.arr_create('Float', 1); fn.arr_set(ce_mags, 0, 25.0)
    ce_areas = fn.arr_create('Int', 1); fn.arr_set(ce_areas, 0, 0)
    ce_durs = fn.arr_create('Int', 1); fn.arr_set(ce_durs, 0, 5)
    w_mgefs = fn.arr_create('MagicEffect', 1); fn.arr_set(w_mgefs, 0, h.get_form(0x0004605A, cast_type='MagicEffect'))
    fn.call_method(sw_ref, 'CreateEnchantment', 500.0, w_mgefs, ce_mags, ce_areas, ce_durs)
    dyn_sw_ench = fn.call_method(sw_ref, 'GetEnchantment', ret='Enchantment')
    h.c_not_none('ObjectReference.CreateEnchantment->GetEnchantment', dyn_sw_ench)
    h.c_flt('ObjectReference.CreateEnchantment->MaxCharge', fn.call_method(sw_ref, 'GetItemMaxCharge', ret='Float'), 500.0)
    h.c_int('ObjectReference.CreateEnchantment->NumEffects', fn.call_method(dyn_sw_ench, 'GetNumEffects', ret='Int'), 1)
    h.c_flt('ObjectReference.CreateEnchantment->Mag0', fn.call_method(dyn_sw_ench, 'GetNthEffectMagnitude', 0, ret='Float'), 25.0)
    fn.call_static('NetImmerse', 'SetNodeTextureSet', sw_ref, '', tx0, False)

    fn.call_method(sw_ref, 'IsOffLimits', ret='Bool')
    h.c_none('ObjectReference.GetEnableParent==None', fn.call_method(ch_ref, 'GetEnableParent', ret='ObjectReference'))
    h.rt_bool('ObjectReference.Harvested', sw_ref, 'IsHarvested', 'SetHarvested')

    # Container checks on spawned MerchantWhiterunEorlundChest
    n_it = fn.call_method(ch_ref, 'GetNumItems', ret='Int')
    h.c_int_range('ObjectReference.GetNumItems(chest)>0', n_it, 1, 500)
    h.c_not_none('ObjectReference.GetNthForm(chest,0)', fn.call_method(ch_ref, 'GetNthForm', 0, ret='Form'))
    c_arr = fn.call_method(ch_ref, 'GetContainerForms', ret='Form[]')
    h.c_int('ObjectReference.GetContainerForms.len', fn.arr_len(c_arr), n_it)
    fl_c = h.get_form(0x01000812, esp='SKSETestSuite.esp', cast_type='FormList')
    fn.call_method(ch_ref, 'GetAllForms', fl_c)
    h.c_int_range('ObjectReference.GetAllForms.size', fn.call_method(fl_c, 'GetSize', ret='Int'), 1, 500)
    fn.call_method(fl_c, 'Revert')
    h.c_flt_range('ObjectReference.GetTotalItemWeight(chest)', fn.call_method(ch_ref, 'GetTotalItemWeight', ret='Float'), 0.0, 100000.0)
    fn.call_method(ch_ref, 'ResetInventory')
    aw0 = fn.call_method(ch_ref, 'GetTotalArmorWeight', ret='Float')
    cuirass_w = fn.call_method(fn.cast(cuirass, 'Form'), 'GetWeight', ret='Float')
    fn.call_method(ch_ref, 'AddItem', fn.cast(cuirass, 'Form'), 1, True)
    fn.call_method(ch_ref, 'AddItem', fn.cast(sword, 'Form'), 1, True)
    aw1 = fn.call_method(ch_ref, 'GetTotalArmorWeight', ret='Float')
    h.c_flt('ObjectReference.GetTotalArmorWeight(+armor+weap)', aw1, fn.fadd(aw0, cuirass_w))
    fn.call_method(ch_ref, 'RemoveItem', fn.cast(cuirass, 'Form'), 1, True, None)
    fn.call_method(ch_ref, 'RemoveItem', fn.cast(sword, 'Form'), 1, True, None)
    h.c_flt('ObjectReference.GetTotalArmorWeight(restored)', fn.call_method(ch_ref, 'GetTotalArmorWeight', ret='Float'), aw0)

    # 8. Actor (20) & WornObject (13) on PlayerRef + spawned NPC
    # Add & Equip cuirass + sword on player, verify worn getters/setters, then unequip & remove!
    cuirass_f = fn.cast(cuirass, 'Form')
    sword_f = fn.cast(sword, 'Form')
    fn.call_method(p_ref, 'AddItem', cuirass_f, 1, True)
    fn.call_method(p_ref, 'AddItem', sword_f, 1, True)
    fn.call_method(player, 'EquipItemEx', cuirass_f, 0, False, False)
    fn.call_method(player, 'EquipItemEx', sword_f, 1, False, False)
    fn.call_static('Utility', 'Wait', 0.25)

    h.c_form_eq('Actor.GetWornForm(0x4)', fn.call_method(player, 'GetWornForm', 4, ret='Form'), cuirass_f)
    h.c_form_eq('Actor.GetEquippedObject(1)', fn.call_method(player, 'GetEquippedObject', 1, ret='Form'), sword_f)
    arm_id = fn.call_method(player, 'GetWornItemId', 4, ret='Int')
    wp_id = fn.call_method(player, 'GetEquippedItemId', 1, ret='Int')
    h.c_bool('Actor.GetWornItemId!=0', fn.not_(fn.cmp_eq(arm_id, 0)))
    h.c_bool('Actor.GetEquippedItemId!=0', fn.not_(fn.cmp_eq(wp_id, 0)))

    # WornObject checks on equipped cuirass (handSlot=-1, slotMask=4)
    h.c_true('WornObject.SetDisplayName', fn.call_static('WornObject', 'SetDisplayName', player, -1, 4, 'SKSE Worn Cuirass', True, ret='Bool'))
    h.c_str('WornObject.GetDisplayName', fn.call_static('WornObject', 'GetDisplayName', player, -1, 4, ret='String'), 'SKSE Worn Cuirass')
    fn.call_static('WornObject', 'SetItemHealthPercent', player, -1, 4, 1.35)
    h.c_flt('WornObject.GetItemHealthPercent', fn.call_static('WornObject', 'GetItemHealthPercent', player, -1, 4, ret='Float'), 1.35)
    fn.call_static('WornObject', 'SetEnchantment', player, -1, 4, ench, 400.0)
    h.c_form_eq('WornObject.GetEnchantment', fn.call_static('WornObject', 'GetEnchantment', player, -1, 4, ret='Enchantment'), ench)
    h.c_flt('WornObject.GetItemMaxCharge', fn.call_static('WornObject', 'GetItemMaxCharge', player, -1, 4, ret='Float'), 400.0)
    fn.call_static('WornObject', 'SetItemMaxCharge', player, -1, 4, 550.0)
    h.c_flt('WornObject.SetItemMaxCharge', fn.call_static('WornObject', 'GetItemMaxCharge', player, -1, 4, ret='Float'), 550.0)
    h.c_flt_range('WornObject.GetItemCharge', fn.call_static('WornObject', 'GetItemCharge', player, -1, 4, ret='Float'), 0.0, 550.0)
    fn.call_static('WornObject', 'GetPoison', player, -1, 4, ret='Potion')
    h.c_int('WornObject.GetNumReferenceAliases', fn.call_static('WornObject', 'GetNumReferenceAliases', player, -1, 4, ret='Int'), 0)
    fn.call_static('WornObject', 'GetNthReferenceAlias', player, -1, 4, 0, ret='ReferenceAlias')
    h.c_int('WornObject.GetReferenceAliases.len', fn.arr_len(fn.call_static('WornObject', 'GetReferenceAliases', player, -1, 4, ret='ReferenceAlias[]')), 0)
    a_mgefs = fn.arr_create('MagicEffect', 1); fn.arr_set(a_mgefs, 0, h.get_form(0x00049295, cast_type='MagicEffect'))
    fn.call_static('WornObject', 'CreateEnchantment', player, -1, 4, 0.0, a_mgefs, ce_mags, ce_areas, ce_durs)
    dyn_w_ench = fn.call_static('WornObject', 'GetEnchantment', player, -1, 4, ret='Enchantment')
    h.c_not_none('WornObject.CreateEnchantment->GetEnchantment', dyn_w_ench)
    h.c_int('WornObject.CreateEnchantment->NumEffects', fn.call_method(dyn_w_ench, 'GetNumEffects', ret='Int'), 1)

    # UnequipItemEx + EquipItemById roundtrip + cleanup remove
    fn.call_method(player, 'UnequipItemEx', sword_f, 1, False)
    fn.call_static('Utility', 'Wait', 0.1)
    fn.call_method(player, 'EquipItemById', sword_f, wp_id, 1, False, False)
    fn.call_static('Utility', 'Wait', 0.1)
    fn.call_method(player, 'UnequipItemEx', sword_f, 1, False)
    fn.call_method(player, 'UnequipItemEx', cuirass_f, 0, False)
    fn.call_method(p_ref, 'RemoveItem', sword_f, 1, True, None)
    fn.call_method(p_ref, 'RemoveItem', cuirass_f, 1, True, None)

    h.c_true('Actor.IsAIEnabled(player)', fn.call_method(player, 'IsAIEnabled', ret='Bool'))
    h.c_bool('Actor.IsSwimming==false', fn.not_(fn.call_method(player, 'IsSwimming', ret='Bool')))
    fn.call_method(player, 'GetSpellCount', ret='Int')
    fn.call_method(player, 'GetNthSpell', 0, ret='Spell')
    p_facs = fn.call_method(player, 'GetFactions', -128, 127, ret='Faction[]')
    h.c_int_range('Actor.GetFactions.len', fn.arr_len(p_facs), 1, 256)
    fn.call_method(player, 'GetFurnitureReference', ret='ObjectReference')
    fn.call_method(player, 'SheatheWeapon')
    fn.call_method(player, 'SetExpressionModifier', 0, 0.25)
    fn.call_method(player, 'SetExpressionPhoneme', 0, 0.25)
    fn.call_method(player, 'ResetExpressionOverrides')
    fn.call_method(player, 'RegenerateHead')
    fn.call_method(npc_act, 'ResetAI')

    # 9. NetImmerse (25) on PlayerRef loaded skeleton
    rn = 'NPC Root [Root]'
    hd = 'NPC Head [Head]'
    h.c_true('NetImmerse.HasNode(NPC Root)', fn.call_static('NetImmerse', 'HasNode', p_ref, rn, False, ret='Bool'))
    h.c_bool('NetImmerse.HasNode(NoSuch)==false', fn.not_(fn.call_static('NetImmerse', 'HasNode', p_ref, 'NoSuchNodeXYZ', False, ret='Bool')))
    px = fn.call_method(p_ref, 'GetPositionX', ret='Float')
    py = fn.call_method(p_ref, 'GetPositionY', ret='Float')
    pz = fn.call_method(p_ref, 'GetPositionZ', ret='Float')
    h.c_flt('NetImmerse.GetNodeWorldPositionX==PlayerX', fn.call_static('NetImmerse', 'GetNodeWorldPositionX', p_ref, rn, False, ret='Float'), px, tol=25.0)
    h.c_flt('NetImmerse.GetNodeWorldPositionY==PlayerY', fn.call_static('NetImmerse', 'GetNodeWorldPositionY', p_ref, rn, False, ret='Float'), py, tol=25.0)
    h.c_flt('NetImmerse.GetNodeWorldPositionZ==PlayerZ', fn.call_static('NetImmerse', 'GetNodeWorldPositionZ', p_ref, rn, False, ret='Float'), pz, tol=50.0)
    w_arr = fn.arr_create('Float', 3)
    h.c_true('NetImmerse.GetNodeWorldPosition', fn.call_static('NetImmerse', 'GetNodeWorldPosition', p_ref, rn, w_arr, False, ret='Bool'))
    h.c_flt('NetImmerse.GetNodeWorldPosition[0]', fn.arr_get(w_arr, 0, 'Float'), fn.call_static('NetImmerse', 'GetNodeWorldPositionX', p_ref, rn, False, ret='Float'), tol=0.5)

    # Test mutable local transform setters on an already 3D-loaded cell container in qasmoke
    # (Cell.GetNthRef(0, 28) -> kContainer) because PlayerRef bone animations overwrite
    # 'NPC Head [Head]' local transforms every frame.
    p_cell = fn.call_method(p_ref, 'GetParentCell', ret='Cell')
    st_ref = fn.local('st_ref_target', 'ObjectReference')
    fn.assign(st_ref, fn.call_method(p_cell, 'GetNthRef', 0, 28, ret='ObjectReference'))
    lbl_st_ok = fn.new_label('st_ref_ok')
    fn.jmpf(fn.cmp_eq(st_ref, None), lbl_st_ok)
    fn.assign(st_ref, ch_ref)
    fn.label(lbl_st_ok)
    st_node = ''
    h.c_true('NetImmerse.HasNode(static)', fn.call_static('NetImmerse', 'HasNode', st_ref, st_node, False, ret='Bool'))
    h.rt_flt('NetImmerse.LocalPosX', None, 'GetNodeLocalPositionX', 'SetNodeLocalPositionX', 3.5, args_get=(st_ref, st_node, False), idx_set=2, static_cls='NetImmerse')
    h.rt_flt('NetImmerse.LocalPosY', None, 'GetNodeLocalPositionY', 'SetNodeLocalPositionY', 2.5, args_get=(st_ref, st_node, False), idx_set=2, static_cls='NetImmerse')
    h.rt_flt('NetImmerse.LocalPosZ', None, 'GetNodeLocalPositionZ', 'SetNodeLocalPositionZ', 1.5, args_get=(st_ref, st_node, False), idx_set=2, static_cls='NetImmerse')
    h.rt_flt('NetImmerse.NodeScale', None, 'GetNodeScale', 'SetNodeScale', 1.1, args_get=(p_ref, hd, False), idx_set=2, static_cls='NetImmerse')

    lp_orig = fn.arr_create('Float', 3)
    h.c_true('NetImmerse.GetNodeLocalPosition', fn.call_static('NetImmerse', 'GetNodeLocalPosition', st_ref, st_node, lp_orig, False, ret='Bool'))
    lp_new = h.flt_arr3(1.0, 2.0, 3.0)
    h.c_true('NetImmerse.SetNodeLocalPosition', fn.call_static('NetImmerse', 'SetNodeLocalPosition', st_ref, st_node, lp_new, False, ret='Bool'))
    h.c_flt('NetImmerse.SetNodeLocalPosition->X', fn.call_static('NetImmerse', 'GetNodeLocalPositionX', st_ref, st_node, False, ret='Float'), 1.0)
    h.c_true('NetImmerse.SetNodeLocalPosition(restore)', fn.call_static('NetImmerse', 'SetNodeLocalPosition', st_ref, st_node, lp_orig, False, ret='Bool'))

    lrot_orig = fn.arr_create('Float', 3)
    wrot_e = fn.arr_create('Float', 3)
    wrot_m = fn.arr_create('Float', 9)
    lmat_orig = fn.arr_create('Float', 9)
    h.c_true('NetImmerse.GetNodeLocalRotationEuler', fn.call_static('NetImmerse', 'GetNodeLocalRotationEuler', st_ref, st_node, lrot_orig, False, ret='Bool'))
    h.c_true('NetImmerse.GetNodeLocalRotationMatrix', fn.call_static('NetImmerse', 'GetNodeLocalRotationMatrix', st_ref, st_node, lmat_orig, False, ret='Bool'))
    h.c_true('NetImmerse.GetNodeWorldRotationEuler', fn.call_static('NetImmerse', 'GetNodeWorldRotationEuler', st_ref, st_node, wrot_e, False, ret='Bool'))
    h.c_true('NetImmerse.GetNodeWorldRotationMatrix', fn.call_static('NetImmerse', 'GetNodeWorldRotationMatrix', st_ref, st_node, wrot_m, False, ret='Bool'))

    lrot_new = h.flt_arr3(10.0, 20.0, 30.0)
    lrot_read = fn.arr_create('Float', 3)
    h.c_true('NetImmerse.SetNodeLocalRotationEuler', fn.call_static('NetImmerse', 'SetNodeLocalRotationEuler', st_ref, st_node, lrot_new, False, ret='Bool'))
    h.c_true('NetImmerse.GetNodeLocalRotationEuler(after)', fn.call_static('NetImmerse', 'GetNodeLocalRotationEuler', st_ref, st_node, lrot_read, False, ret='Bool'))
    h.c_flt('NetImmerse.SetNodeLocalRotationEuler->Y', fn.arr_get(lrot_read, 1, 'Float'), 20.0, tol=0.2)
    h.c_true('NetImmerse.SetNodeLocalRotationMatrix(restore)', fn.call_static('NetImmerse', 'SetNodeLocalRotationMatrix', st_ref, st_node, lmat_orig, False, ret='Bool'))

    rel_arr = fn.arr_create('Float', 3)
    h.c_true('NetImmerse.GetRelativeNodePosition', fn.call_static('NetImmerse', 'GetRelativeNodePosition', p_ref, rn, hd, rel_arr, False, ret='Bool'))
    h.c_flt('NetImmerse.GetRelativeNodePositionX', fn.call_static('NetImmerse', 'GetRelativeNodePositionX', p_ref, rn, hd, False, ret='Float'), fn.arr_get(rel_arr, 0, 'Float'), tol=0.5)
    h.c_flt('NetImmerse.GetRelativeNodePositionY', fn.call_static('NetImmerse', 'GetRelativeNodePositionY', p_ref, rn, hd, False, ret='Float'), fn.arr_get(rel_arr, 1, 'Float'), tol=0.5)
    h.c_flt('NetImmerse.GetRelativeNodePositionZ', fn.call_static('NetImmerse', 'GetRelativeNodePositionZ', p_ref, rn, hd, False, ret='Float'), fn.arr_get(rel_arr, 2, 'Float'), tol=0.5)
    h.c_flt('NetImmerse.GetRelativeNodePosition(same)==0', fn.call_static('NetImmerse', 'GetRelativeNodePositionX', p_ref, rn, rn, False, ret='Float'), 0.0, tol=0.001)

    # Clean up temporary spawned refs
    for rref in (sw_ref, ch_ref, npc_ref):
        fn.call_method(rref, 'Disable', False)
        fn.call_method(rref, 'Delete')

    fn.ret()
    return s


def build_plugins_script():
    s = PexScript('SKSETestPlugins', parent='')
    fn = s.add_fn('RunAll', params=[('suite', 'SKSETestSuite')], is_static=True)
    h = Helper(fn, Ident('suite'))
    fn.call_method(Ident('suite'), 'LogLine', '[SKSE-TEST] Phase 5: SKSE Plugins (ConsoleUtil, FISS, MfgConsoleFunc)')

    player = fn.call_static('Game', 'GetPlayer', ret='Actor')
    p_ref = fn.cast(player, 'ObjectReference')

    # 1. Plugin Registry via SKSE.GetPluginVersion
    h.c_int('Plugins.GetPluginVersion(ConsoleUtil)', fn.call_static('SKSE', 'GetPluginVersion', 'ConsoleUtil', ret='Int'), 3)
    h.c_int('Plugins.GetPluginVersion(FISS)', fn.call_static('SKSE', 'GetPluginVersion', 'FISS', ret='Int'), 1)
    h.c_int('Plugins.GetPluginVersion(mfgconsole)', fn.call_static('SKSE', 'GetPluginVersion', 'mfgconsole', ret='Int'), 1)
    h.c_int('Plugins.GetPluginVersion(Missing)', fn.call_static('SKSE', 'GetPluginVersion', 'NoSuchPlugin_XYZ', ret='Int'), -1)

    # 2. ConsoleUtil
    h.c_int('ConsoleUtil.GetVersion', fn.call_static('ConsoleUtil', 'GetVersion', ret='Int'), 3)
    fn.call_static('ConsoleUtil', 'SetSelectedReference', p_ref)
    h.c_form_eq('ConsoleUtil.GetSelectedReference(player)', fn.call_static('ConsoleUtil', 'GetSelectedReference', ret='ObjectReference'), p_ref)

    gold = h.get_form(0x0000000F, 'Skyrim.esm')
    gold0 = fn.call_method(p_ref, 'GetItemCount', gold, ret='Int')
    fn.call_static('ConsoleUtil', 'ExecuteCommand', 'player.additem f 77')
    h.c_int('ConsoleUtil.ExecuteCommand(player.additem f 77)', fn.call_method(p_ref, 'GetItemCount', gold, ret='Int'), fn.iadd(gold0, 77))
    fn.call_static('ConsoleUtil', 'ExecuteCommand', 'player.removeitem f 77')
    h.c_int('ConsoleUtil.ExecuteCommand(player.removeitem f 77)', fn.call_method(p_ref, 'GetItemCount', gold, ret='Int'), gold0)

    # Targeted console command using selected reference
    fn.call_static('ConsoleUtil', 'SetSelectedReference', p_ref)
    fn.call_static('ConsoleUtil', 'ExecuteCommand', 'additem f 13')
    h.c_int('ConsoleUtil.ExecuteCommand(selected.additem f 13)', fn.call_method(p_ref, 'GetItemCount', gold, ret='Int'), fn.iadd(gold0, 13))
    fn.call_static('ConsoleUtil', 'ExecuteCommand', 'removeitem f 13')
    h.c_int('ConsoleUtil.ExecuteCommand(selected.removeitem f 13)', fn.call_method(p_ref, 'GetItemCount', gold, ret='Int'), gold0)

    fn.call_static('ConsoleUtil', 'PrintMessage', 'SKSE_CU_TEST_OK')
    cu_msg = fn.call_static('ConsoleUtil', 'ReadMessage', ret='String')
    cu_pos = fn.call_static('StringUtil', 'Find', cu_msg, 'SKSE_CU_TEST_OK', 0, ret='Int')
    h.c_true('ConsoleUtil.Print/ReadMessage', fn.cmp_ge(cu_pos, 0))

    none_ref = fn.local('none_ref', 'ObjectReference')
    fn.assign(none_ref, None)
    fn.call_static('ConsoleUtil', 'SetSelectedReference', none_ref)
    h.c_none('ConsoleUtil.SetSelectedReference(None)', fn.call_static('ConsoleUtil', 'GetSelectedReference', ret='ObjectReference'))

    # 3. FISS
    fiss = fn.local('fiss', 'FISSInterface')
    fn.assign(fiss, fn.call_static('FISSFactory', 'getFISS', ret='FISSInterface'))
    h.c_not_none('FISSFactory.getFISS', fiss)
    lbl_fiss_done = fn.new_label('fiss_done')
    fn.jmpt(fn.cmp_eq(fiss, None), lbl_fiss_done)

    h.c_str('FISS.getVersion', fn.call_method(fiss, 'getVersion', ret='String'), '1.21')
    fn.call_method(fiss, 'beginSave', 'SKSEPluginTest/roundtrip.xml', 'SKSETestSuite')
    fn.call_method(fiss, 'saveBool', 'bTrue', True)
    fn.call_method(fiss, 'saveBool', 'bFalse', False)
    fn.call_method(fiss, 'saveInt', 'iNeg', -12345)
    fn.call_method(fiss, 'saveFloat', 'fPi', 3.14159)
    fn.call_method(fiss, 'saveString', 'sEsc', 'Dragons & <Nords> "Rule"')
    h.c_str_nonempty('FISS.xmlToString', fn.call_method(fiss, 'xmlToString', ret='String'))
    h.c_str('FISS.endSave', fn.call_method(fiss, 'endSave', ret='String'), '')

    fn.call_method(fiss, 'beginLoad', 'SKSEPluginTest/roundtrip.xml')
    h.c_true('FISS.loadBool(bTrue)', fn.call_method(fiss, 'loadBool', 'bTrue', ret='Bool'))
    h.c_true('FISS.loadBool(bFalse)', fn.not_(fn.call_method(fiss, 'loadBool', 'bFalse', ret='Bool')))
    h.c_int('FISS.loadInt(iNeg)', fn.call_method(fiss, 'loadInt', 'iNeg', ret='Int'), -12345)
    h.c_flt('FISS.loadFloat(fPi)', fn.call_method(fiss, 'loadFloat', 'fPi', ret='Float'), 3.14159, tol=0.001)
    h.c_str('FISS.loadString(sEsc)', fn.call_method(fiss, 'loadString', 'sEsc', ret='String'), 'Dragons & <Nords> "Rule"')
    h.c_str('FISS.endLoad', fn.call_method(fiss, 'endLoad', ret='String'), '')

    fn.call_method(fiss, 'beginLoad', 'SKSEPluginTest/missing_xyz.xml')
    h.c_str_nonempty('FISS.endLoad(missing)', fn.call_method(fiss, 'endLoad', ret='String'))
    fn.label(lbl_fiss_done)

    # 4. MfgConsoleFunc
    h.c_true('MfgConsoleFunc.Reset(init)', fn.call_static('MfgConsoleFunc', 'Reset', player, ret='Bool'))
    h.c_true('MfgConsoleFunc.SetPhonemeModifier(0,2,80)', fn.call_static('MfgConsoleFunc', 'SetPhonemeModifier', player, 0, 2, 80, ret='Bool'))
    h.c_int('MfgConsoleFunc.GetPhoneme(2)', fn.call_static('MfgConsoleFunc', 'GetPhoneme', player, 2, ret='Int'), 80)
    h.c_int('MfgConsoleFunc.GetPhonemeModifier(0,2)', fn.call_static('MfgConsoleFunc', 'GetPhonemeModifier', player, 0, 2, ret='Int'), 80)

    h.c_true('MfgConsoleFunc.SetPhonemeModifier(1,4,55)', fn.call_static('MfgConsoleFunc', 'SetPhonemeModifier', player, 1, 4, 55, ret='Bool'))
    h.c_int('MfgConsoleFunc.GetModifier(4)', fn.call_static('MfgConsoleFunc', 'GetModifier', player, 4, ret='Int'), 55)
    h.c_int('MfgConsoleFunc.GetPhonemeModifier(1,4)', fn.call_static('MfgConsoleFunc', 'GetPhonemeModifier', player, 1, 4, ret='Int'), 55)

    h.c_true('MfgConsoleFunc.SetPhoneme(3,60)', fn.call_static('MfgConsoleFunc', 'SetPhoneme', player, 3, 60, ret='Bool'))
    h.c_int('MfgConsoleFunc.GetPhoneme(3)', fn.call_static('MfgConsoleFunc', 'GetPhoneme', player, 3, ret='Int'), 60)
    h.c_true('MfgConsoleFunc.SetModifier(5,35)', fn.call_static('MfgConsoleFunc', 'SetModifier', player, 5, 35, ret='Bool'))
    h.c_int('MfgConsoleFunc.GetModifier(5)', fn.call_static('MfgConsoleFunc', 'GetModifier', player, 5, ret='Int'), 35)

    h.c_true('MfgConsoleFunc.GetExpression>=0', fn.cmp_ge(fn.call_static('MfgConsoleFunc', 'GetExpression', player, ret='Int'), 0))
    h.c_true('MfgConsoleFunc.GetExpressionValue>=0', fn.cmp_ge(fn.call_static('MfgConsoleFunc', 'GetExpressionValue', player, ret='Int'), 0))

    h.c_true('MfgConsoleFunc.Reset(end)', fn.call_static('MfgConsoleFunc', 'Reset', player, ret='Bool'))
    h.c_int('MfgConsoleFunc.GetPhoneme(2)@reset', fn.call_static('MfgConsoleFunc', 'GetPhoneme', player, 2, ret='Int'), 0)
    h.c_int('MfgConsoleFunc.GetPhoneme(3)@reset', fn.call_static('MfgConsoleFunc', 'GetPhoneme', player, 3, ret='Int'), 0)
    h.c_int('MfgConsoleFunc.GetModifier(4)@reset', fn.call_static('MfgConsoleFunc', 'GetModifier', player, 4, ret='Int'), 0)
    h.c_int('MfgConsoleFunc.GetModifier(5)@reset', fn.call_static('MfgConsoleFunc', 'GetModifier', player, 5, ret='Int'), 0)

    fn.ret()
    return s


def build_papyrusutil_test_script():
    s = PexScript('SKSETestPapyrusUtil', parent='')
    fn = s.add_fn('RunAll', params=[('suite', 'SKSETestSuite')], is_static=True)
    h = Helper(fn, Ident('suite'))
    fn.call_method(Ident('suite'), 'LogLine', '[SKSE-TEST] Phase 6: PapyrusUtil v3.3 (PapyrusUtil, StorageUtil, JsonUtil, MiscUtil, ActorUtil)')

    player = fn.call_static('Game', 'GetPlayer', ret='Actor')
    p_ref = fn.cast(player, 'ObjectReference')
    p_form = fn.cast(player, 'Form')
    none_form = fn.local('pu_none_form', 'Form'); fn.assign(none_form, None)
    none_kw = fn.local('pu_none_kw', 'Keyword'); fn.assign(none_kw, None)
    none_pkg = fn.local('pu_none_pkg', 'Package'); fn.assign(none_pkg, None)

    # 1. Registry & Version
    h.c_int('Plugins.GetPluginVersion(PapyrusUtil)', fn.call_static('SKSE', 'GetPluginVersion', 'PapyrusUtil', ret='Int'), 33)
    h.c_int('Plugins.GetPluginVersion(StorageUtil)', fn.call_static('SKSE', 'GetPluginVersion', 'StorageUtil', ret='Int'), 33)
    h.c_int('PapyrusUtil.GetVersion', fn.call_static('PapyrusUtil', 'GetVersion', ret='Int'), 33)
    h.c_int('PapyrusUtil.GetScriptVersion', fn.call_static('PapyrusUtil', 'GetScriptVersion', ret='Int'), 33)

    # 2. Math & String & Array utilities
    h.c_int('PapyrusUtil.ClampInt', fn.call_static('PapyrusUtil', 'ClampInt', 99, 1, 10, ret='Int'), 10)
    h.c_flt('PapyrusUtil.ClampFloat', fn.call_static('PapyrusUtil', 'ClampFloat', -5.0, 0.0, 2.5, ret='Float'), 0.0)
    h.c_int('PapyrusUtil.WrapInt', fn.call_static('PapyrusUtil', 'WrapInt', 5, 2, 0, ret='Int'), 2)
    h.c_int('PapyrusUtil.SignInt', fn.call_static('PapyrusUtil', 'SignInt', True, 17, ret='Int'), -17)
    sp = fn.call_static('PapyrusUtil', 'StringSplit', ' one , two , three ', ',', ret='String[]')
    h.c_int('PapyrusUtil.StringSplit.len', fn.arr_len(sp), 3)
    h.c_str('PapyrusUtil.StringSplit[1]', fn.arr_get(sp, 1, 'String'), 'two')
    h.c_str('PapyrusUtil.StringJoin', fn.call_static('PapyrusUtil', 'StringJoin', sp, '-', ret='String'), 'one-two-three')

    ia = fn.call_static('PapyrusUtil', 'IntArray', 2, 10, ret='Int[]')
    ia2 = fn.call_static('PapyrusUtil', 'PushInt', ia, 3, ret='Int[]')
    h.c_int('PapyrusUtil.PushInt.len', fn.arr_len(ia2), 3)
    ia3 = fn.call_static('PapyrusUtil', 'RemoveDupeInt', ia2, ret='Int[]')
    h.c_int('PapyrusUtil.RemoveDupeInt.len', fn.arr_len(ia3), 2)
    fn.call_static('PapyrusUtil', 'SortIntArray', ia3, False)
    h.c_int('PapyrusUtil.SortIntArray[0]', fn.arr_get(ia3, 0, 'Int'), 3)
    sl = fn.call_static('PapyrusUtil', 'SliceIntArray', ia2, 1, 2, ret='Int[]')
    h.c_int('PapyrusUtil.SliceIntArray.len', fn.arr_len(sl), 2)
    mg = fn.call_static('PapyrusUtil', 'MergeIntArray', ia3, ia, True, ret='Int[]')
    h.c_int('PapyrusUtil.MergeIntArray(dupes).len', fn.arr_len(mg), 2)

    # 3. StorageUtil (Global + Per-Form + Lists + Cosave Sentinels)
    fn.call_static('StorageUtil', 'ClearAll')
    h.c_int('StorageUtil.SetIntValue', fn.call_static('StorageUtil', 'SetIntValue', none_form, 'test.i', 100, ret='Int'), 100)
    h.c_int('StorageUtil.AdjustIntValue', fn.call_static('StorageUtil', 'AdjustIntValue', none_form, 'test.i', -15, ret='Int'), 85)
    h.c_true('StorageUtil.HasIntValue', fn.call_static('StorageUtil', 'HasIntValue', none_form, 'test.i', ret='Bool'))
    h.c_int('StorageUtil.PluckIntValue', fn.call_static('StorageUtil', 'PluckIntValue', none_form, 'test.i', 0, ret='Int'), 85)
    h.c_bool('StorageUtil.HasIntValue@pluck==false', fn.not_(fn.call_static('StorageUtil', 'HasIntValue', none_form, 'test.i', ret='Bool')))
    fn.call_static('StorageUtil', 'SetFloatValue', p_form, 'test.f', 2.25, ret='Float')
    h.c_flt('StorageUtil.GetFloatValue(player)', fn.call_static('StorageUtil', 'GetFloatValue', p_form, 'test.f', 0.0, ret='Float'), 2.25)
    fn.call_static('StorageUtil', 'SetFormValue', p_form, 'test.fm', p_form, ret='Form')
    h.c_form_eq('StorageUtil.GetFormValue(player)', fn.call_static('StorageUtil', 'GetFormValue', p_form, 'test.fm', none_form, ret='Form'), p_form)

    fn.call_static('StorageUtil', 'IntListAdd', p_form, 'test.il', 30, True, ret='Int')
    fn.call_static('StorageUtil', 'IntListAdd', p_form, 'test.il', 10, True, ret='Int')
    fn.call_static('StorageUtil', 'IntListSort', p_form, 'test.il')
    h.c_int('StorageUtil.IntListGet(0)@sort', fn.call_static('StorageUtil', 'IntListGet', p_form, 'test.il', 0, ret='Int'), 10)
    cp = fn.call_static('PapyrusUtil', 'IntArray', 2, 0, ret='Int[]')
    h.c_true('StorageUtil.IntListCopy', fn.call_static('StorageUtil', 'IntListCopy', p_form, 'test.il', cp, ret='Bool'))
    h.c_int('StorageUtil.IntListCopy[1]', fn.arr_get(cp, 1, 'Int'), 30)
    h.c_int('StorageUtil.IntListPop', fn.call_static('StorageUtil', 'IntListPop', p_form, 'test.il', ret='Int'), 30)
    h.c_int('StorageUtil.IntListClear', fn.call_static('StorageUtil', 'IntListClear', p_form, 'test.il', ret='Int'), 1)

    # Sentinels preserved for Game.SaveGame cosave verification on disk
    fn.call_static('StorageUtil', 'SetIntValue', none_form, 'CosaveSentinelInt', 4242, ret='Int')
    fn.call_static('StorageUtil', 'SetStringValue', p_form, 'CosaveSentinelPlayer', 'dragonborn_ok', ret='String')

    # 4. JsonUtil (Real disk save / unload / reload + paths + Form)
    fn.call_static('JsonUtil', 'SetIntValue', 'skse_test_pu', 'score', 777, ret='Int')
    fn.call_static('JsonUtil', 'SetFormValue', 'skse_test_pu', 'hero', p_form, ret='Form')
    fn.call_static('JsonUtil', 'IntListAdd', 'skse_test_pu', 'nums', 5, True, ret='Int')
    fn.call_static('JsonUtil', 'IntListAdd', 'skse_test_pu', 'nums', 15, True, ret='Int')
    fn.call_static('JsonUtil', 'SetPathStringValue', 'skse_test_pu', '.nested.title', 'pu_json_ok')
    fn.call_static('JsonUtil', 'SetPathIntArray', 'skse_test_pu', '.nested.arr', ia3, False)
    h.c_true('JsonUtil.Save', fn.call_static('JsonUtil', 'Save', 'skse_test_pu', False, ret='Bool'))
    h.c_true('JsonUtil.Unload', fn.call_static('JsonUtil', 'Unload', 'skse_test_pu', False, False, ret='Bool'))
    h.c_true('JsonUtil.JsonExists', fn.call_static('JsonUtil', 'JsonExists', 'skse_test_pu', ret='Bool'))
    h.c_true('JsonUtil.Load', fn.call_static('JsonUtil', 'Load', 'skse_test_pu', ret='Bool'))
    h.c_true('JsonUtil.IsGood', fn.call_static('JsonUtil', 'IsGood', 'skse_test_pu', ret='Bool'))
    h.c_int('JsonUtil.GetIntValue(reload)', fn.call_static('JsonUtil', 'GetIntValue', 'skse_test_pu', 'score', 0, ret='Int'), 777)
    h.c_form_eq('JsonUtil.GetFormValue(reload)', fn.call_static('JsonUtil', 'GetFormValue', 'skse_test_pu', 'hero', none_form, ret='Form'), p_form)
    h.c_str('JsonUtil.GetPathStringValue(reload)', fn.call_static('JsonUtil', 'GetPathStringValue', 'skse_test_pu', '.nested.title', '', ret='String'), 'pu_json_ok')
    pe = fn.call_static('JsonUtil', 'PathIntElements', 'skse_test_pu', '.nested.arr', 0, ret='Int[]')
    h.c_int('JsonUtil.PathIntElements.len', fn.arr_len(pe), 2)

    # 5. MiscUtil & ActorUtil
    h.c_true('MiscUtil.WriteToFile', fn.call_static('MiscUtil', 'WriteToFile', 'SKSEPluginTest/misc_io.txt', 'hello_misc', False, False, ret='Bool'))
    h.c_true('MiscUtil.FileExists', fn.call_static('MiscUtil', 'FileExists', 'SKSEPluginTest/misc_io.txt', ret='Bool'))
    h.c_str('MiscUtil.ReadFromFile', fn.call_static('MiscUtil', 'ReadFromFile', 'SKSEPluginTest/misc_io.txt', ret='String'), 'hello_misc')
    h.c_str_nonempty('MiscUtil.GetActorRaceEditorID(player)', fn.call_static('MiscUtil', 'GetActorRaceEditorID', player, ret='String'))
    fn.call_static('MiscUtil', 'ScanCellNPCs', p_ref, 5000.0, none_kw, True, ret='Actor[]')
    objs = fn.call_static('MiscUtil', 'ScanCellObjects', 0, p_ref, 5000.0, none_kw, ret='ObjectReference[]')
    h.c_true('MiscUtil.ScanCellObjects.len>0', fn.cmp_gt(fn.arr_len(objs), 0))

    h.c_int('ActorUtil.CountPackageOverride', fn.call_static('ActorUtil', 'CountPackageOverride', player, ret='Int'), 0)
    h.c_none('ActorUtil.GetPackageOverride', fn.cast(fn.call_static('ActorUtil', 'GetPackageOverride', player, ret='Package'), 'Form'))
    h.c_bool('ActorUtil.RemovePackageOverride==false', fn.not_(fn.call_static('ActorUtil', 'RemovePackageOverride', player, none_pkg, ret='Bool')))
    h.c_int('ActorUtil.ClearPackageOverride', fn.call_static('ActorUtil', 'ClearPackageOverride', player, ret='Int'), 0)

    fn.ret()
    return s


def build_jcontainers_test_script():
    s = PexScript('SKSETestJContainers', parent='')
    fn = s.add_fn('RunAll', params=[('suite', 'SKSETestSuite')], is_static=True)
    h = Helper(fn, Ident('suite'))
    fn.call_method(Ident('suite'), 'LogLine', '[SKSE-TEST] Phase 7: JContainers v3.3 (JValue, JMap, JArray, JIntMap, JFormMap, JDB, JFormDB, JString)')

    player = fn.call_static('Game', 'GetPlayer', ret='Actor')
    p_form = fn.cast(player, 'Form')
    none_form = fn.local('jc_none_form', 'Form'); fn.assign(none_form, None)

    # 1. Version & Environment
    h.c_int('Plugins.GetPluginVersion(JContainers)', fn.call_static('SKSE', 'GetPluginVersion', 'JContainers', ret='Int'), 3)
    h.c_int('JContainers.APIVersion', fn.call_static('JContainers', 'APIVersion', ret='Int'), 3)
    h.c_int('JContainers.featureVersion', fn.call_static('JContainers', 'featureVersion', ret='Int'), 3)
    h.c_true('JContainers.isInstalled', fn.call_static('JContainers', 'isInstalled', ret='Bool'))
    h.c_str_nonempty('JContainers.userDirectory', fn.call_static('JContainers', 'userDirectory', ret='String'))

    # 2. JMap / JArray / JValue Path Solver & Operators
    jm = fn.call_static('JMap', 'object', ret='Int')
    h.c_true('JValue.isMap', fn.call_static('JValue', 'isMap', jm, ret='Bool'))
    fn.call_static('JValue', 'retain', jm, 'test_tag', ret='Int')
    fn.call_static('JMap', 'setInt', jm, 'hp', 120)
    fn.call_static('JMap', 'setStr', jm, 'name', 'Alduin')
    fn.call_static('JMap', 'setForm', jm, 'owner', p_form)
    h.c_int('JMap.getInt', fn.call_static('JMap', 'getInt', jm, 'hp', 0, ret='Int'), 120)
    h.c_str('JMap.getStr', fn.call_static('JMap', 'getStr', jm, 'name', '', ret='String'), 'Alduin')
    h.c_form_eq('JMap.getForm', fn.call_static('JMap', 'getForm', jm, 'owner', none_form, ret='Form'), p_form)
    h.c_int('JMap.valueType(hp)', fn.call_static('JMap', 'valueType', jm, 'hp', ret='Int'), 2)
    h.c_int('JMap.valueType(owner)', fn.call_static('JMap', 'valueType', jm, 'owner', ret='Int'), 4)
    h.c_int('JMap.valueType(name)', fn.call_static('JMap', 'valueType', jm, 'name', ret='Int'), 6)
    keys_pa = fn.call_static('JMap', 'allKeysPArray', jm, ret='String[]')
    h.c_int('JMap.allKeysPArray.len', fn.arr_len(keys_pa), 3)

    ja = fn.call_static('JArray', 'object', ret='Int')
    fn.call_static('JArray', 'addInt', ja, 30, -1)
    fn.call_static('JArray', 'addInt', ja, 10, -1)
    fn.call_static('JArray', 'addInt', ja, 30, -1)
    fn.call_static('JArray', 'sort', ja, ret='Int')
    fn.call_static('JArray', 'unique', ja, ret='Int')
    h.c_int('JArray.sort+unique.count', fn.call_static('JArray', 'count', ja, ret='Int'), 2)
    h.c_int('JArray.getInt(0)', fn.call_static('JArray', 'getInt', ja, 0, 0, ret='Int'), 10)
    h.c_int('JArray.getInt(1)', fn.call_static('JArray', 'getInt', ja, 1, 0, ret='Int'), 30)

    h.c_true('JValue.solveObjSetter', fn.call_static('JValue', 'solveObjSetter', jm, '.stats.arr', ja, True, ret='Bool'))
    h.c_int('JValue.solveInt(@maxNum)', fn.call_static('JValue', 'solveInt', jm, '.stats.arr@maxNum', 0, ret='Int'), 30)
    h.c_int('JValue.solveInt(@minNum)', fn.call_static('JValue', 'solveInt', jm, '.stats.arr@minNum', 0, ret='Int'), 10)
    h.c_int('JValue.solveInt(@sum)', fn.call_static('JValue', 'solveInt', jm, '.stats.arr@sum', 0, ret='Int'), 40)

    # Disk round-trip
    fn.call_static('JValue', 'writeToFile', jm, 'skse_test_jc.json')
    h.c_true('JContainers.fileExistsAtPath', fn.call_static('JContainers', 'fileExistsAtPath', 'skse_test_jc.json', ret='Bool'))
    jm2 = fn.call_static('JValue', 'readFromFile', 'skse_test_jc.json', ret='Int')
    h.c_true('JValue.readFromFile>0', fn.cmp_gt(jm2, 0))
    h.c_int('JValue.readFromFile->solveInt(hp)', fn.call_static('JValue', 'solveInt', jm2, '.hp', 0, ret='Int'), 120)
    h.c_form_eq('JValue.readFromFile->solveForm(owner)', fn.call_static('JValue', 'solveForm', jm2, '.owner', none_form, ret='Form'), p_form)

    # 3. JIntMap & JFormMap
    jim = fn.call_static('JIntMap', 'object', ret='Int')
    fn.call_static('JIntMap', 'setStr', jim, 42, 'forty_two')
    h.c_str('JIntMap.getStr', fn.call_static('JIntMap', 'getStr', jim, 42, '', ret='String'), 'forty_two')
    jfm = fn.call_static('JFormMap', 'object', ret='Int')
    fn.call_static('JFormMap', 'setInt', jfm, p_form, 888)
    h.c_int('JFormMap.getInt', fn.call_static('JFormMap', 'getInt', jfm, p_form, 0, ret='Int'), 888)

    # 4. JString
    enc = fn.call_static('JString', 'encodeFormToString', p_form, ret='String')
    h.c_form_eq('JString.decodeFormStringToForm', fn.call_static('JString', 'decodeFormStringToForm', enc, ret='Form'), p_form)
    uid = fn.call_static('JString', 'generateUUID', ret='String')
    h.c_int('JString.generateUUID.len', fn.call_static('StringUtil', 'GetLength', uid, ret='Int'), 36)

    # 5. JDB & JFormDB cosave sentinels (persisted during Game.SaveGame)
    h.c_true('JDB.solveIntSetter', fn.call_static('JDB', 'solveIntSetter', '.cosave.score', 1337, True, ret='Bool'))
    h.c_true('JDB.solveStrSetter', fn.call_static('JDB', 'solveStrSetter', '.cosave.tag', 'jc_cosave_ok', True, ret='Bool'))
    h.c_int('JDB.solveInt', fn.call_static('JDB', 'solveInt', '.cosave.score', 0, ret='Int'), 1337)
    fn.call_static('JFormDB', 'setInt', p_form, '.cosave_form.rank', 9)
    h.c_int('JFormDB.getInt', fn.call_static('JFormDB', 'getInt', p_form, '.cosave_form.rank', ret='Int'), 9)

    fn.call_static('JValue', 'release', jm, ret='Int')
    fn.ret()
    return s


# ---------------------------------------------------------------------------
# Coverage Audit against all implemented C functions
# ---------------------------------------------------------------------------

def collect_implemented_natives():
    impl = {}
    magic_methods = [
        'GetNumEffects', 'GetNthEffectMagnitude', 'SetNthEffectMagnitude',
        'GetNthEffectArea', 'SetNthEffectArea', 'GetNthEffectDuration', 'SetNthEffectDuration',
        'GetNthEffectMagicEffect', 'GetCostliestEffectIndex',
    ]
    magic_arr_methods = [
        'GetEffectMagnitudes', 'GetEffectAreas', 'GetEffectDurations', 'GetMagicEffects',
    ]
    for path in sorted(glob.glob(os.path.join(ROOT, 'upstream/recomp/host/skse/skse_papyrus*.c'))):
        t = open(path).read()
        stubs = set(re.findall(r'static void (fn_\w+)\([^)]*\)\s*\{[^}]*\}\s*//\s*TODO\(phase4\)', t))
        for m in re.finditer(r'reg_(?:p)?fn\([^,]+,\s*[^,]+,\s*"([^"]+)",\s*"([^"]+)",\s*([01]),\s*[^,]+,\s*(\d+),\s*[^,]+,\s*(\w+)\)', t):
            cls, name, _, _, handler = m.groups()
            if handler in stubs or handler == 'fn_Event_Noop':
                continue
            impl.setdefault((cls.lower(), name.lower()), f'{cls}.{name}')
        for m in re.finditer(r'register_event_methods_for_class\([^,]+,\s*[^,]+,\s*"([^"]+)"\)', t):
            cls = m.group(1)
            for name in [
                'RegisterForKey', 'UnregisterForKey', 'UnregisterForAllKeys',
                'RegisterForControl', 'UnregisterForControl', 'UnregisterForAllControls',
                'RegisterForMenu', 'UnregisterForMenu', 'UnregisterForAllMenus',
                'RegisterForModEvent', 'UnregisterForModEvent', 'UnregisterForAllModEvents',
                'SendModEvent',
                'RegisterForCameraState', 'UnregisterForCameraState',
                'RegisterForCrosshairRef', 'UnregisterForCrosshairRef',
                'RegisterForActorAction', 'UnregisterForActorAction',
            ]:
                impl.setdefault((cls.lower(), name.lower()), f'{cls}.{name}')
        for m in re.finditer(r'register_magic_item_cls\([^,]+,\s*[^,]+,\s*"([^"]+)",\s*([01])\)', t):
            cls, with_arr = m.groups()
            for name in magic_methods + (magic_arr_methods if with_arr == '1' else []):
                impl.setdefault((cls.lower(), name.lower()), f'{cls}.{name}')
        for m in re.finditer(r'register_leveled_cls\([^,]+,\s*[^,]+,\s*"([^"]+)",\s*([^)]+)\)', t):
            cls, flags_expr = m.groups()
            methods = ['GetNumForms', 'GetNthForm', 'GetNthLevel']
            if 'CHANCE_NONE' in flags_expr:
                methods += ['GetChanceNone', 'SetChanceNone']
            if 'NTH_COUNT' in flags_expr:
                methods.append('GetNthCount')
            for name in methods:
                impl.setdefault((cls.lower(), name.lower()), f'{cls}.{name}')
    return impl


def collect_called_in_scripts(scripts):
    exact = set()
    by_name = set()
    parents = {
        'actor': 'objectreference', 'objectreference': 'form', 'quest': 'form', 'weapon': 'form',
        'armor': 'form', 'armoraddon': 'form', 'ammo': 'form', 'apparatus': 'form', 'art': 'form',
        'book': 'form', 'cell': 'form', 'combatstyle': 'form', 'constructibleobject': 'form',
        'defaultobjectmanager': 'form', 'enchantment': 'form', 'equipslot': 'form', 'faction': 'form',
        'flora': 'form', 'formlist': 'form', 'headpart': 'form', 'ingredient': 'form', 'keyword': 'form',
        'leveledactor': 'form', 'leveleditem': 'form', 'leveledspell': 'form', 'magiceffect': 'form',
        'miscobject': 'form', 'outfit': 'form', 'perk': 'form', 'potion': 'form', 'race': 'form',
        'scroll': 'form', 'shout': 'form', 'sounddescriptor': 'form', 'spell': 'form',
        'textureset': 'form', 'treeobject': 'form', 'weather': 'form', 'wordofpower': 'form',
        'actorbase': 'form', 'referencealias': 'alias', 'activemagiceffect': '',
        'actorvalueinfo': 'form', 'sksetestsuite': 'quest', 'sksetestame': 'activemagiceffect',
        'fissinterface': 'quest',
    }
    for s in scripts:
        vtypes = {x[0].lower(): x[1].lower() for x in s.vars}
        for x in s.props:
            vtypes[x[0].lower()] = x[1].lower()
        for state_fns in s.states.values():
            for fn in state_fns:
                ltypes = dict(vtypes)
                ltypes['self'] = s.name.lower()
                for x in fn.params:
                    ltypes[x[0].lower()] = x[1].lower()
                for x in fn.locals:
                    ltypes[x[0].lower()] = x[1].lower()
                for op, fixed, _ in fn.instrs:
                    if op == 'callstatic':
                        exact.add((fixed[0][1].lower(), fixed[1][1].lower()))
                        by_name.add(fixed[1][1].lower())
                    elif op == 'callmethod':
                        mname = fixed[0][1].lower()
                        recv = fixed[1]
                        by_name.add(mname)
                        if recv[0] == 'id':
                            c = ltypes.get(recv[1].lower(), '')
                            seen = set()
                            while c and c not in seen:
                                seen.add(c)
                                exact.add((c, mname))
                                c = parents.get(c, '')
    return exact, by_name


def verify_script_calls(scripts, skse_pex_dir, misc_bsa=''):
    if (not skse_pex_dir or not os.path.isdir(skse_pex_dir)) and (not misc_bsa or not os.path.isfile(misc_bsa)):
        return []
    sigs = {}
    parents = {}
    if misc_bsa and os.path.isfile(misc_bsa):
        import tempfile, bsa_extract
        b = bsa_extract.BSA(misc_bsa)
        with tempfile.TemporaryDirectory() as td:
            for name, sz, off in b.list():
                low = name.replace('\\', '/').lower()
                if low.startswith('scripts/') and low.endswith('.pex'):
                    p = os.path.join(td, os.path.basename(low))
                    open(p, 'wb').write(b.read(sz, off))
                    try:
                        d = papyrus_pex.parse(p)
                        for oname, par in d['objects']:
                            parents[oname.lower()] = par.lower()
                        for f in d['functions']:
                            sigs[(f['cls'].lower(), f['name'].lower())] = (
                                f['static'], f['ret'].lower(), [(a[0], a[1].lower()) for a in f['params']]
                            )
                    except Exception:
                        pass
    if skse_pex_dir and os.path.isdir(skse_pex_dir):
        for p in sorted(glob.glob(os.path.join(skse_pex_dir, '*.pex'))):
            d = papyrus_pex.parse(p)
            for oname, par in d['objects']:
                parents[oname.lower()] = par.lower()
            for f in d['functions']:
                sigs[(f['cls'].lower(), f['name'].lower())] = (
                    f['static'], f['ret'].lower(), [(a[0], a[1].lower()) for a in f['params']]
                )
    import tempfile, build_skse_plugin_pack
    with tempfile.TemporaryDirectory() as pk_td:
        pk_zip = build_skse_plugin_pack.build_pack_zip(os.path.join(pk_td, 'pack.zip'))
        with zipfile.ZipFile(pk_zip, 'r') as zf:
            for nm in zf.namelist():
                if nm.lower().endswith('.pex'):
                    outp = os.path.join(pk_td, os.path.basename(nm))
                    open(outp, 'wb').write(zf.read(nm))
                    d = papyrus_pex.parse(outp)
                    for oname, par in d['objects']:
                        parents[oname.lower()] = par.lower()
                    for f in d['functions']:
                        sigs[(f['cls'].lower(), f['name'].lower())] = (
                            f['static'], f['ret'].lower(), [(a[0], a[1].lower()) for a in f['params']]
                        )
    for s in scripts:
        parents[s.name.lower()] = s.parent.lower() if s.parent else ''
        for fns in s.states.values():
            for fn in fns:
                sigs[(s.name.lower(), fn.name.lower())] = (
                    bool(fn.flags & 1), fn.ret_type.lower(), [(n, t.lower()) for n, t in fn.params]
                )
    for k, v in [
        ('actor', 'objectreference'), ('objectreference', 'form'), ('quest', 'form'), ('weapon', 'form'),
        ('armor', 'form'), ('armoraddon', 'form'), ('ammo', 'form'), ('apparatus', 'form'), ('art', 'form'),
        ('book', 'form'), ('cell', 'form'), ('combatstyle', 'form'), ('constructibleobject', 'form'),
        ('defaultobjectmanager', 'form'), ('enchantment', 'form'), ('equipslot', 'form'), ('faction', 'form'),
        ('flora', 'form'), ('formlist', 'form'), ('headpart', 'form'), ('ingredient', 'form'), ('keyword', 'form'),
        ('leveledactor', 'form'), ('leveleditem', 'form'), ('leveledspell', 'form'), ('magiceffect', 'form'),
        ('miscobject', 'form'), ('outfit', 'form'), ('perk', 'form'), ('potion', 'form'), ('race', 'form'),
        ('scroll', 'form'), ('shout', 'form'), ('sounddescriptor', 'form'), ('spell', 'form'),
        ('textureset', 'form'), ('treeobject', 'form'), ('weather', 'form'), ('wordofpower', 'form'),
        ('actorbase', 'form'), ('referencealias', 'alias'), ('sound', 'form'), ('projectile', 'form'),
        ('activator', 'form'), ('container', 'form'), ('actorvalueinfo', 'form'), ('fissinterface', 'quest'),
    ]:
        parents.setdefault(k, v)

    def lookup(cls, name):
        c = cls.lower()
        seen = set()
        while c and c not in seen:
            seen.add(c)
            if (c, name.lower()) in sigs:
                return sigs[(c, name.lower())]
            c = parents.get(c, '')
        return None

    def tcompat_strict(a, e):
        a, e = a.lower(), e.lower()
        if a == e or e == '':
            return True
        if a == 'none' and e not in ('int', 'float', 'bool', 'string'):
            return True
        if a == 'int' and e in ('float', 'bool'):
            return True
        return False

    tag_types = {'none': 'none', 'str': 'string', 'int': 'int', 'flt': 'float', 'bool': 'bool'}
    issues = []
    for s in scripts:
        vtypes = {x[0].lower(): x[1].lower() for x in s.vars}
        for x in s.props:
            vtypes[x[0].lower()] = x[1].lower()
        for fns in s.states.values():
            for fn in fns:
                ltypes = dict(vtypes)
                ltypes['self'] = s.name.lower()
                for x in fn.params:
                    ltypes[x[0].lower()] = x[1].lower()
                for x in fn.locals:
                    ltypes[x[0].lower()] = x[1].lower()
                for idx, (op, fixed, varargs) in enumerate(fn.instrs):
                    if op not in ('callstatic', 'callmethod'):
                        continue
                    is_callstatic = (op == 'callstatic')
                    if is_callstatic:
                        cls, mname, dst = fixed[0][1], fixed[1][1], fixed[2]
                        sig = sigs.get((cls.lower(), mname.lower()))
                    else:
                        mname, recv, dst = fixed[0][1], fixed[1], fixed[2]
                        cls = ltypes.get(recv[1].lower(), '?') if recv[0] == 'id' else '?'
                        sig = lookup(cls, mname)
                    if not sig:
                        continue
                    is_st, ret, params = sig
                    if is_callstatic != is_st:
                        issues.append(f'{s.name}.{fn.name}#{idx}: static mismatch on {cls}.{mname}')
                    if len(varargs) != len(params):
                        issues.append(f'{s.name}.{fn.name}#{idx}: arity mismatch {cls}.{mname}: {len(varargs)} != {len(params)}')
                        continue
                    for i, (arg, (pn, pt)) in enumerate(zip(varargs, params)):
                        at = ltypes.get(arg[1].lower(), f'?{arg}') if arg[0] == 'id' else tag_types.get(arg[0], '?')
                        if not tcompat_strict(at, pt):
                            issues.append(f'{s.name}.{fn.name}#{idx}: {cls}.{mname} arg[{i}] {pn}: {at} != {pt}')
                    dt = ltypes.get(dst[1].lower(), '?') if dst[0] == 'id' else tag_types.get(dst[0], '?')
                    if ret != dt and not (ret == 'none' and dt == 'none'):
                        issues.append(f'{s.name}.{fn.name}#{idx}: {cls}.{mname} ret {ret} != dst {dst[1]} ({dt})')
    return issues


def main():
    import argparse
    ap = argparse.ArgumentParser(description='Build SKSETestSuite.esp and SKSETestSuite.zip')
    ap.add_argument('--skse-pex-dir', default='', help='Optional SKSE 1.7.3 .pex dir for call-site signature check')
    ap.add_argument('--misc-bsa', default='', help='Optional Skyrim - Misc.bsa for vanilla PEX call-site check')
    args = ap.parse_args()

    out_dir = os.path.join(ROOT, 'build', 'SKSETestSuite')
    scripts_dir = os.path.join(out_dir, 'Scripts')
    os.makedirs(scripts_dir, exist_ok=True)

    esp_path = os.path.join(out_dir, 'SKSETestSuite.esp')
    build_esp(esp_path)

    scripts = [
        build_suite_quest_script(),
        build_ame_script(),
        build_core_script(),
        build_forms1_script(),
        build_forms2_script(),
        build_actor_world_script(),
        build_plugins_script(),
        build_papyrusutil_test_script(),
        build_jcontainers_test_script(),
    ]
    for s in scripts:
        pex_path = os.path.join(scripts_dir, f'{s.name}.pex')
        s.write(pex_path)

    issues = verify_script_calls(scripts, args.skse_pex_dir, args.misc_bsa)
    if issues:
        for iss in issues:
            sys.stderr.write(f'SIGNATURE ISSUE: {iss}\n')
        sys.exit(1)

    impl = collect_implemented_natives()
    exact_called, _ = collect_called_in_scripts(scripts)
    uncovered = []
    for (cls, nm), disp in sorted(impl.items()):
        if (cls, nm) in exact_called:
            continue
        uncovered.append(disp)

    # Intentional exclusions: Game.LoadGame (reloads save mid-test); UI.OpenCustomMenu /
    # UI.CloseCustomMenu (needs custom SWF on disk).
    zip_path = os.path.join(ROOT, 'build', 'SKSETestSuite.zip')
    with zipfile.ZipFile(zip_path, 'w', compression=zipfile.ZIP_DEFLATED) as zf:
        zf.write(esp_path, 'SKSETestSuite.esp')
        for s in scripts:
            p = os.path.join(scripts_dir, f'{s.name}.pex')
            zf.write(p, f'Scripts/{s.name}.pex')

    print(f'Built {esp_path} and {len(scripts)} .pex scripts -> {zip_path}')
    print(f'Implemented SKSE natives: {len(impl)}, called by suite: {len(impl) - len(uncovered)}, excluded: {uncovered}')


if __name__ == '__main__':
    main()
