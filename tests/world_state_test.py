"""Builds and runs world_state_test.c against the real world_state.h and load_screen.h, then does it
again against a copy of each with one thing changed, and fails if any of those copies still passes.

A test that passes when a threshold, a direction or a condition in the code under test is wrong is
not a test, and the only way to know is to make it wrong. Each mutant below is one such change, with
the case it exists for named beside it; the changed text has to occur in the header exactly once, so
that a refactor which moves it fails here and says which mutant to rewrite, instead of leaving a
mutant that applies to nothing.

Two things are also checked from the source, because the test cannot see them: that the layout modes
the test switches on are the values FNVTouchLayout.h defines, and that the view calls the rules this
test replays (and calls them in the way the test models)."""
from native_test_toolchain import COMPILER, PLATFORM_FLAGS, LIBRARIES
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile
ROOT=Path(__file__).resolve().parents[1]
HOST=ROOT/'upstream/recomp/host'

def build(out,include_first=None):
    cmd=[*COMPILER,*PLATFORM_FLAGS,'-O1','-Wall','-Wextra']
    if include_first:cmd+=['-I',str(include_first)]
    cmd+=['-I',str(HOST),str(ROOT/'tests/world_state_test.c'),*LIBRARIES,'-o',str(out)]
    return subprocess.run(cmd,capture_output=True,text=True)

# ---- what the test cannot see ---------------------------------------------------------------------
layout=(ROOT/'ios/FNVTouchLayout.h').read_text(encoding='utf-8')
test=(ROOT/'tests/world_state_test.c').read_text(encoding='utf-8')
want={n:int(v) for n,v in re.findall(r'FNVMode(Menu|Frontend|Journal|Dialogue)\s*=\s*(\d+)',layout)}
have={n.capitalize():int(v) for n,v in re.findall(r'\bM_(MENU|FRONTEND|JOURNAL|DIALOGUE)\s*=\s*(\d+)',test)}
if want!=have or len(want)!=4:
    sys.exit(f'the layout modes in world_state_test.c ({have}) are not the ones in FNVTouchLayout.h ({want})')
view=(ROOT/'ios/FNVGameplayTouchView.m').read_text(encoding='utf-8')
for needle in ('fnv_load_screen(depth, world)',
               'fnv_layout_settle(&_gameMode, &_pendingMode, &_pendingTicks, mode, loading)',
               '#include "load_screen.h"'):
    if needle not in view:sys.exit(f'FNVGameplayTouchView.m no longer contains {needle!r}: the test models the view calling it exactly so')
# the hold has to be read before the mode is chosen and passed to the settle, which is what sim_tick does
if not view.index('fnv_load_screen(depth, world)')<view.index('fnv_layout_settle('):
    sys.exit('FNVGameplayTouchView.m settles the layout before asking whether a load is on')

# ---- the real thing -------------------------------------------------------------------------------
with tempfile.TemporaryDirectory() as temp:
    temp=Path(temp)
    built=build(temp/'world-state-test')
    if built.returncode:sys.exit(built.stdout+built.stderr)
    result=subprocess.run([str(temp/'world-state-test')],capture_output=True,text=True)
    if result.returncode:
        print(result.stdout[-6000:],end='')
        sys.exit('world_state_test.c failed against the real headers')
    print(result.stdout,end='',flush=True)

    # ---- the mutants ------------------------------------------------------------------------------
    D='{ 100u, 4u, 100u, 15000u }'            # load_screen.h's default: draws, frames, ms, longest hold
    W='{ 100u, 2000u, 100u, 20u }'            # world_state.h's default: hold, drop, up, down
    mutants=[
        # (header, text, replacement, what has to catch it)
        ('load_screen.h','int shows_world = draws >= (int64_t)c->world_draws;','int shows_world = draws <= (int64_t)c->world_draws;','a frame drawing a world taken for a load screen and the reverse'),
        ('load_screen.h',D,'{ 30u, 4u, 100u, 15000u }','the draw threshold under the loading screens (36): the load is a world'),
        ('load_screen.h',D,'{ 2000u, 4u, 100u, 15000u }','the draw threshold over the journal (1,700): a menu is a load'),
        ('load_screen.h',D,'{ 100u, 3u, 100u, 15000u }','one frame fewer: a loading screen two frames after a hitch is a menu'),
        ('load_screen.h',D,'{ 100u, 8u, 100u, 15000u }','twice the frames: the boundary the unit step pins'),
        ('load_screen.h',D,'{ 100u, 4u, 0u, 15000u }','no time to confirm: a loading screen after three fast frames is a menu'),
        ('load_screen.h',D,'{ 100u, 4u, 300u, 15000u }','a menu believed 0.3 s late'),
        ('load_screen.h',D,'{ 100u, 4u, 100u, 0u }','no hold at all, by the longest hold being nothing'),
        ('load_screen.h',D,'{ 100u, 4u, 100u, 120000u }','a menu that draws no world held for two minutes'),
        ('load_screen.h',D,'{ 100u, 4u, 100u, 5000u }','the longest hold under the longest load (6.6 s with the 1.3 s hitches)'),
        ('load_screen.h','int rise = s->known && up && !s->was_up;','int rise = s->known && !up && s->was_up;','the rising edge read as the falling one'),
        ('load_screen.h','int fall = s->known && !up && s->was_up;','int fall = s->known && up && !s->was_up;','the falling edge read as the rising one'),
        ('load_screen.h','if (!rise && !(fall && !shows_world)) return 0;','if (!rise) return 0;','no hold at the end of a load that began inside a menu: the dialogue layout shows'),
        ('load_screen.h','if (!rise && !(fall && !shows_world)) return 0;','if (!rise && !fall) return 0;','a hold on every menu closing'),
        ('load_screen.h','if (!shows_world || rise || fall) {','if (rise || fall) {','a frame that draws no world does not restart the count: one world frame ends a load'),
        ('load_screen.h','if (frames - s->mark_frames >= c->confirm_frames && now_ms - s->mark_ms >= c->confirm_ms) {','if (now_ms - s->mark_ms >= c->confirm_ms) {','frames not counted: a hitch is believed'),
        ('load_screen.h','if (frames - s->mark_frames >= c->confirm_frames && now_ms - s->mark_ms >= c->confirm_ms) {','if (frames - s->mark_frames >= c->confirm_frames) {','time not counted: fast frames are believed'),
        ('load_screen.h','if (now_ms - s->held_at >= c->max_ms) {','if (0) {','no longest hold'),
        ('load_screen.h','if (!c->confirm_frames || !world || draws < 0) { s->held = 0; return 0; }','if (!c->confirm_frames || draws < 0) { s->held = 0; return 0; }','the frontend held'),
        ('load_screen.h','if (!c->confirm_frames || !world || draws < 0) { s->held = 0; return 0; }','if (!c->confirm_frames || !world) { s->held = 0; return 0; }','a hold with no frame presented yet'),
        ('load_screen.h','if (!c->confirm_frames || !world || draws < 0) { s->held = 0; return 0; }','if (!world || draws < 0) { s->held = 0; return 0; }','the off switch ignored'),
        ('load_screen.h','if (depth < 0 || world < 0) { s->known = 0; return -1; }','if (depth < 0 || world < 0) { s->known = 0; return 0; }','an unreadable reading passed up as a menu'),
        ('load_screen.h','if (depth < 0 || world < 0) { s->known = 0; return -1; }','if (depth < 0 || world < 0) { return -1; }','a reading after an unreadable one taken for an edge'),
        ('load_screen.h','s->held = 0; s->ev_over = s->poor; s->ev_ms = now_ms - s->held_at;','s->held = 0; s->ev_over = 1; s->ev_ms = now_ms - s->held_at;','every menu opening reported as the end of a load'),
        ('load_screen.h','s->held = 0; s->ev_timeout = s->poor; s->ev_ms = now_ms - s->held_at;','s->held = 0; s->ev_timeout = 1; s->ev_ms = now_ms - s->held_at;','a timeout reported with no load screen seen'),
        ('load_screen.h','if (draws < s->lowest) s->lowest = draws;','if (draws > s->lowest) s->lowest = draws;','the lowest draw count of a hold kept the wrong way'),
        ('load_screen.h','if (hold) { *pending = *game; *ticks = 0; return 0; }','if (hold) { return 0; }','a mode counted before a hold finishing after it'),
        ('load_screen.h','if (hold) { *pending = *game; *ticks = 0; return 0; }','if (0) { return 0; }','the hold ignored by the settle'),
        ('load_screen.h','#define FNV_LAYOUT_SETTLE 3','#define FNV_LAYOUT_SETTLE 2','a settle shorter than the view\'s old 3 ticks'),
        ('load_screen.h','#define FNV_LAYOUT_SETTLE 3','#define FNV_LAYOUT_SETTLE 8','a settle longer than it was'),
        # item 2, which the same test carries: the world's own rule, wrong in each of its numbers and one direction
        ('world_state.h','if (draws >= (int64_t)c->up_draws)','if (draws <= (int64_t)c->up_draws)','the world taken as up by a frame that does not draw one'),
        ('world_state.h',W,'{ 100u, 2000u, 2000u, 20u }','a world that needs 2,000 draws to be one'),
        ('world_state.h',W,'{ 100u, 2000u, 100u, 300u }','a world given up in every loading screen'),
        ('world_state.h',W,'{ 100u, 2000u, 100u, 1u }','a world never given up on the main menu'),
        ('world_state.h',W,'{ 1000u, 2000u, 100u, 20u }','the world taken as up 0.9 s late'),
    ]
    def run(item):
        n,(header,old,new,why)=item
        source=(HOST/header).read_text(encoding='utf-8')
        if source.count(old)!=1:
            return n,header,why,f'the text to change occurs {source.count(old)} times in {header}: {old!r}'
        mdir=temp/f'm{n}'
        mdir.mkdir()
        (mdir/header).write_text(source.replace(old,new),encoding='utf-8')
        out=mdir/'test'
        built=build(out,mdir)
        if built.returncode:return n,header,why,'does not compile:\n'+built.stderr
        ran=subprocess.run([str(out)],capture_output=True,text=True,timeout=120)
        if ran.returncode==0:return n,header,why,'SURVIVED: the test still passes'
        return n,header,why,(None,ran.stdout.splitlines() or [f'exit {ran.returncode}'])
    problems=[]
    with ThreadPoolExecutor(max_workers=4) as pool:
        for n,header,why,bad in pool.map(run,enumerate(mutants)):
            if isinstance(bad,tuple):
                # WST_VERBOSE=1 shows which case caught each, to see that it is the one it was written for
                if os.environ.get('WST_VERBOSE'):
                    seen=[]
                    for line in bad[1]:
                        key=re.sub(r'\d+','#',line.split(': ',1)[-1])[:70]
                        if key not in seen:seen.append(key)
                    print(f'mutant {n:2} {why}: {len(bad[1])} failures, {len(seen)} kinds\n          '+'\n          '.join(seen[:6]))
            elif bad:problems.append(f'mutant {n} ({header}: {why}): {bad}')
    if problems:
        print('\n'.join(problems),file=sys.stderr)
        sys.exit(f'{len(problems)} of {len(mutants)} mutants were not caught')
    print(f'PASS: all {len(mutants)} mutants (a wrong threshold, direction, edge or condition in load_screen.h or world_state.h) fail the test')
