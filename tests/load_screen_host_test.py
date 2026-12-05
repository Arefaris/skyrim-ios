"""Builds host/input.c as it is, against a fake guest image, and runs load_screen_host_test.c twice:
with the defaults, and with FNV_LOAD_HOLD_FRAMES=0, which has to be the behaviour before the hold
existed. It also reads what the run wrote to stderr, because the [overlay] lines are what the next
device run is read by: the load screen is announced once and its end once, a menu opening is not
announced at all, and the off switch is silent."""
from native_test_toolchain import COMPILER, PLATFORM_FLAGS, LIBRARIES
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile
ROOT=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as temp:
    out=Path(temp)/'load-screen-host-test'
    subprocess.run([*COMPILER,*PLATFORM_FLAGS,'-O1','-Wall','-Wextra','-I',str(ROOT/'upstream/recomp/host'),
                    str(ROOT/'tests/load_screen_host_test.c'),str(ROOT/'upstream/recomp/host/input.c'),*LIBRARIES,'-o',str(out)],check=True)
    env={k:v for k,v in os.environ.items() if not k.startswith('FNV_')}
    # The knobs are read the first time the function is called and kept, so each setting is a run.
    ran=subprocess.run([str(out)],capture_output=True,text=True,env=env,timeout=60)
    print(ran.stdout,end='',flush=True)
    if ran.returncode:sys.exit(ran.stderr[-3000:])
    held=re.findall(r'\[overlay\] f=\d+ load screen: (\d+) draws a frame \(< 100\) with menu depth (\d+), layout held',ran.stderr)
    over=re.findall(r'\[overlay\] f=\d+ load screen over after ([\d.]+) s',ran.stderr)
    if len(held)!=1 or held[0][0]!='36':sys.exit(f'expected one "load screen: 36 draws a frame" line, found {held}:\n'+ran.stderr[-2000:])
    if len(over)!=1:sys.exit(f'expected one "load screen over" line, found {over}:\n'+ran.stderr[-2000:])
    if 'taken as a menu' in ran.stderr:sys.exit('a hold timed out in a run that lasted seconds:\n'+ran.stderr[-2000:])
    off=subprocess.run([str(out),'off'],capture_output=True,text=True,env={**env,'FNV_LOAD_HOLD_FRAMES':'0'},timeout=60)
    print(off.stdout,end='',flush=True)
    if off.returncode:sys.exit(off.stderr[-3000:])
    if 'load screen' in off.stderr:sys.exit('the off switch was not silent:\n'+off.stderr[-2000:])
    modded=subprocess.run([str(out),'modded'],capture_output=True,text=True,env=env,timeout=60)
    print(modded.stdout,end='',flush=True)
    if modded.returncode:sys.exit(modded.stderr[-3000:])
    if 'world flag not 0/1: using draw count' not in modded.stderr:
        sys.exit('expected fallback note in modded run stderr:\n'+modded.stderr[-2000:])
    if 'not a plausible value' in modded.stderr:
        sys.exit('unexpected implausible-value lock in modded run stderr:\n'+modded.stderr[-2000:])
