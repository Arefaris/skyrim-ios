"""Builds and runs ios_layout_test.m for Mac Catalyst: the override layer, the shared resolver,
the settings model, the iSize INI write and the game-graphics INI layer (preset detection, merge,
backup, the starting settings of a new install). No window is opened. Every INI it writes is a
copy in a temporary directory; if a real game root is at $SKYRIM_ROOT (or ~/Downloads/Skyrim) its
preset files are copied from there, read only, and checked as well.

Before that it reads the source of the two files whose strings a player can read and fails if one
says "crash" or "out of memory". The running test checks every string the screen shows and every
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
bad=[(f,s) for f in ('ios/FNVSettingsViewController.m','ios/FNVGameGraphics.m')
     for s in string_literals((root/f).read_text(encoding='utf-8')) if talk.search(s)]
if bad:
    for f,s in bad: print(f'{f}: player-facing string talks about crashes: {s!r}',file=sys.stderr)
    sys.exit(1)

sdk=subprocess.check_output(['xcrun','--sdk','macosx','--show-sdk-path'],text=True).strip()
with tempfile.TemporaryDirectory() as temp:
    binary=Path(temp)/'ios-layout-test'
    subprocess.run(['xcrun','clang','-O1','-fobjc-arc','-target','arm64-apple-ios18.0-macabi','-isysroot',sdk,
        '-iframework',sdk+'/System/iOSSupport/System/Library/Frameworks','-isystem',sdk+'/System/iOSSupport/usr/include',
        '-I',str(root/'ios'),str(root/'tests/ios_layout_test.m'),str(root/'ios/FNVLayoutStore.m'),str(root/'ios/FNVLayoutProfiles.m'),
        str(root/'ios/FNVSettings.m'),str(root/'ios/FNVGameGraphics.m'),str(root/'ios/FNVSettingsViewController.m'),str(root/'ios/FNVDisplay.c'),
        *[v for f in ['Foundation','UIKit','CoreGraphics'] for v in ['-framework',f]],'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True,timeout=30)
