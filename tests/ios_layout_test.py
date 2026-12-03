"""Builds and runs ios_layout_test.m for Mac Catalyst: the override layer, the shared resolver,
the movement stick (an entry in the control table: its defaults against what the overlay did before,
moving it, persisting it, reading a layout stored before it was an entry), the real overlay's touch
handling and the real layout editor driven with fake touches and a fake safe area, the settings model,
the iSize INI write and the game-graphics INI layer (preset detection, merge, backup, the starting
settings of a new install). No window is opened. Every INI it writes is a
copy in a temporary directory; if a real game root is at $SKYRIM_ROOT (or ~/Downloads/Skyrim) its
preset files are copied from there, read only, and checked as well.

Before that it reads the source of the files whose strings a player can read -- the settings screen,
the game-graphics layer, the layout editor -- and fails if one says "crash" or "out of memory". The running test checks every string the screen shows and every
alert it raises; this catches the ones no state of the test reaches, and a log line that someone
later moves onto the screen. The reasoning about crashes and memory belongs in comments and in
docs/, not in front of a player choosing a quality level."""
from pathlib import Path
import re,subprocess,sys,tempfile
root=Path(__file__).resolve().parents[1]

def string_literals(source):
    """The contents of every string literal in C/Objective-C source, comments and character
    literals skipped."""
    out,i,n=[],0,len(source)
    while i<n:
        c=source[i]
        if source.startswith('//',i):
            i=source.find('\n',i)
            i=n if i<0 else i
        elif source.startswith('/*',i):
            i=source.find('*/',i)
            i=n if i<0 else i+2
        elif c=="'":
            i+=1
            while i<n and source[i]!="'":
                i+=2 if source[i]=='\\' else 1
            i+=1
        elif c=='"':
            j=i+1
            while j<n and source[j]!='"':
                j+=2 if source[j]=='\\' else 1
            out.append(source[i+1:j])
            i=j+1
        else:
            i+=1
    return out

talk=re.compile(r'crash|out[- ]of[- ]memory',re.I)
bad=[(f,s) for f in ('ios/FNVSettingsViewController.m','ios/FNVGameGraphics.m','ios/FNVLayoutEditorController.m','ios/FNVSettingsCoordinator.m','ios/FNVLauncherViewController.m')
     for s in string_literals((root/f).read_text(encoding='utf-8')) if talk.search(s)]
if bad:
    for f,s in bad: print(f'{f}: player-facing string talks about crashes: {s!r}',file=sys.stderr)
    sys.exit(1)

# tools/device_layout.py reads the layout off a device's preferences and prints it as a profile. It
# cannot be run here (it needs a device on USB), but what it does with what it reads can: the
# movement stick is a control like the rest, so it has to survive the merge, come out in the order
# of the table, and come out in a shape the profile reader takes. That order is its own list of ids,
# which is how a control added to the table and not to the list would end up last in a pasted block.
import importlib.util,json
spec=importlib.util.spec_from_file_location('device_layout',root/'tools/device_layout.py')
dl=importlib.util.module_from_spec(spec); spec.loader.exec_module(dl)
table_ids=re.findall(r'^\s*\{ "(\w+)",\s+"[^"]*",\s+FNVControl',(root/'ios/FNVTouchLayout.h').read_text(encoding='utf-8'),re.M)
if dl.ORDER!=table_ids:
    sys.exit(f"tools/device_layout.py ORDER {dl.ORDER} is not the control table's order {table_ids}")
stored={'stick':{'play':{'x':0.8,'y':0.65,'size':1.2},'menu':{'x':0.5,'y':0.5}},'jump':{'play':{'x':0.7784,'y':0.6055}},'stats':{'menu':{'hide':True}}}
base={'stick':{'play':{'x':0.2,'y':0.2,'size':1.0}},'tabl':{'menu':{'x':0.1,'y':0.1}}}
merged=dl.merge(base,stored)
if merged['stick']['play']!={'x':0.8,'y':0.65,'size':1.2} or merged['stick']['menu']!={'x':0.5,'y':0.5} or merged['tabl']!=base['tabl']:
    sys.exit(f'tools/device_layout.py merge dropped or kept the wrong stick fields: {merged}')
block=dl.objc('iPadTest1,1','test',merged)
names=[n for n in re.findall(r'^\s+@"(\w+)":\s+@\{',block,re.M) if n!='layout']
if names!=[c for c in table_ids if c in merged]:
    sys.exit(f'tools/device_layout.py printed controls in the order {names}')
if '@"stick":' not in block or '@"size": @1.2' not in block:
    sys.exit('tools/device_layout.py printed the stick wrongly:\n'+block)
json.loads(json.dumps({'models':['iPadTest1,1'],'name':'test','layout':merged}))      # --json: nothing it cannot serialise

# The overlay has no gestures (the owner took them out): nothing in it may count the touches in an event
# or hang a recogniser on the view. The running test checks what three fingers do; this is the cheap
# half, for the day someone adds a "just a small one".
overlay=re.sub(r'//[^\n]*|/\*.*?\*/','',(root/'ios/FNVGameplayTouchView.m').read_text(encoding='utf-8'),flags=re.S)
for word in ('allTouches','GestureRecognizer','tapCount','numberOfTouches'):
    if word in overlay:
        sys.exit(f'ios/FNVGameplayTouchView.m uses {word}: the overlay has no gestures')

sdk=subprocess.check_output(['xcrun','--sdk','macosx','--show-sdk-path'],text=True).strip()
with tempfile.TemporaryDirectory() as temp:
    binary=Path(temp)/'ios-layout-test'
    subprocess.run(['xcrun','clang','-O1','-fobjc-arc','-target','arm64-apple-ios18.0-macabi','-isysroot',sdk,
        '-iframework',sdk+'/System/iOSSupport/System/Library/Frameworks','-isystem',sdk+'/System/iOSSupport/usr/include',
        '-I',str(root/'ios'),'-I',str(root/'upstream/recomp/host'),
        str(root/'tests/ios_layout_test.m'),str(root/'ios/FNVLayoutStore.m'),str(root/'ios/FNVLayoutProfiles.m'),
        str(root/'ios/FNVSettings.m'),str(root/'ios/FNVGameGraphics.m'),str(root/'ios/FNVSettingsViewController.m'),str(root/'ios/FNVDisplay.c'),
        str(root/'ios/FNVLayoutEditorController.m'),str(root/'ios/FNVGameplayTouchView.m'),
        # The overlay reads the game through a dozen fnv_* functions from onTick, which this test never runs;
        # the ones it has today are stubbed in the test, and a new one added there must not stop the
        # layout test from linking. It would only matter if the display link ran, and it does not.
        '-Wl,-undefined,dynamic_lookup',
        *[v for f in ['Foundation','UIKit','CoreGraphics','QuartzCore'] for v in ['-framework',f]],'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True,timeout=30)
