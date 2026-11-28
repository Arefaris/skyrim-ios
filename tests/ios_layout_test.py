"""Builds and runs ios_layout_test.m for Mac Catalyst: the override layer, the shared resolver,
the settings model and the iSize INI write. No window is opened."""
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[1]
sdk=subprocess.check_output(['xcrun','--sdk','macosx','--show-sdk-path'],text=True).strip()
with tempfile.TemporaryDirectory() as temp:
    binary=Path(temp)/'ios-layout-test'
    subprocess.run(['xcrun','clang','-O1','-fobjc-arc','-target','arm64-apple-ios18.0-macabi','-isysroot',sdk,
        '-iframework',sdk+'/System/iOSSupport/System/Library/Frameworks','-isystem',sdk+'/System/iOSSupport/usr/include',
        '-I',str(root/'ios'),str(root/'tests/ios_layout_test.m'),str(root/'ios/FNVLayoutStore.m'),str(root/'ios/FNVLayoutProfiles.m'),
        str(root/'ios/FNVSettings.m'),str(root/'ios/FNVDisplay.c'),
        *[v for f in ['Foundation','UIKit','CoreGraphics'] for v in ['-framework',f]],'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True,timeout=30)
