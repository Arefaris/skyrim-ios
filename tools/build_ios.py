#!/usr/bin/env python3
"""Build an unsigned device IPA with the installed Xcode iPhoneOS SDK."""
import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile
import zipfile
from state_probes import normalize,instrument
from native_codecs import validate as validate_codecs
import hybrid_input

ROOT = Path(__file__).resolve().parents[1]
R = ROOT / 'upstream/recomp'
H = R / 'host'
I = ROOT / 'ios'
def run(cmd):
    subprocess.run(cmd, check=True)
def digest(path):
    h = hashlib.sha256()
    with path.open('rb') as f:
        for block in iter(lambda: f.read(1<<20), b''):
            h.update(block)
    return h.hexdigest()

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('target', choices=['probe','game','host-check'])
    p.add_argument('--generated', type=Path, help='full-game emit.py output')
    p.add_argument('--exe', type=Path, help='exact executable used to generate these units')
    p.add_argument('--out', type=Path, default=Path('build'))
    p.add_argument('--jobs', type=int, default=min(os.cpu_count() or 2, 6))
    p.add_argument('--cache',type=Path,help='private verified object cache; compiler, SDK, flags, headers and content keyed')
    p.add_argument('--state-probes',default='[]',help='bounded numeric entry/receiver-field diagnostic specification')
    p.add_argument('--codec-prefix',type=Path,help='verified pinned iOS Ogg/Vorbis static libraries')
    p.add_argument('--ffmpeg-prefix',type=Path,help='static iOS FFmpeg for xWMA decoding (default: deps/ffmpeg-ios)')
    p.add_argument('--catalyst',action='store_true',
                   help='build the same UIKit app for macOS (Mac Catalyst) so the touch layout can be\n'
                        'tried in a window without reinstalling on the device; trackpad clicks arrive as touches')
    p.add_argument('--hybrid-input',default='[]',help='verified camera-only call-site profile')
    args = p.parse_args()
    probes=normalize(args.state_probes)
    hybrid=hybrid_input.normalize(args.hybrid_input,args.exe)
    matched_hybrid=set()
    matched_probes=set()
    probe = args.target == 'probe'
    host_check = args.target == 'host-check'
    codec=validate_codecs(args.codec_prefix,'catalyst' if args.catalyst else 'ios') if args.codec_prefix else None
    # Skyrim keeps music and much of its voice audio in xWMA, which needs a real decoder;
    # without it those voices submit and fail, and the game plays silent.
    ffmpeg=args.ffmpeg_prefix or (ROOT/'deps/ffmpeg-ios')
    if not (ffmpeg/'lib/libavcodec.a').is_file():
        ffmpeg=None
        if args.target=='game': print('WARNING: no iOS FFmpeg - xWMA music and voices will be silent',flush=True)
    else:
        print(f'FFmpeg xWMA decoding enabled: {ffmpeg}',flush=True)
    if args.target=='game' and not codec:p.error('game requires --codec-prefix for native sound decoding')
    if args.target == 'game' and not (args.exe and args.exe.is_file() and args.generated and (args.generated/'table.c').is_file()
                          and (args.generated/'stubs.c').is_file() and any(args.generated.glob('tu_*.c'))):
        p.error('game requires --exe and --generated with full translated C sources')
    if not shutil.which('xcrun'): p.exit(1,'Apple build required: install Xcode and select it with xcode-select.\n')
    host_sdk = 'macosx' if args.catalyst else 'iphoneos'
    sdk = subprocess.check_output(['xcrun','--sdk',host_sdk,'--show-sdk-path'],text=True).strip()
    cc = subprocess.check_output(['xcrun','--sdk',host_sdk,'--find','clang'],text=True).strip()
    signature=hashlib.sha256(subprocess.check_output([cc,'--version'])+sdk.encode())
    for header in sorted({p for directory in [R,I] for p in directory.rglob('*.h')}):
        signature.update(str(header.relative_to(ROOT)).encode()+header.read_bytes())
    config=signature.digest();old_manifest={}
    if args.cache:
        args.cache.mkdir(parents=True,exist_ok=True)
        if (args.cache/'manifest.json').exists():old_manifest=json.loads((args.cache/'manifest.json').read_text())
    name = 'FNVShimProbe' if probe else 'FNVGame'
    sources = [I/'FNVApp.m',I/'FNVGameplayTouchView.m',I/'FNVPad.c',I/'FNVDisplay.c',H/'d3d9_metal.m']
    sources += [I/f for f in ('FNVSettings.m','FNVSettingsCoordinator.m','FNVSettingsViewController.m','FNVLayoutStore.m','FNVLayoutEditorController.m')]
    if probe:
        sources += [I/'FNVProbe.c', I/'ProbeRuntime.c']
        sources += [H/(s+'.c') for s in ['d3d9','dinput','com','gheap','input','sm2msl']]
    else:
        sources += [I/'FNVAudioMixer.c',I/'FNVNativeMedia.m',I/'FNVNativeVideo.m']
        # fallback.c is the Unicorn-based interpreter for functions the static recompiler
        # could not translate. Unicorn is a dynamic translator and needs JIT memory, which
        # iOS does not grant, so it is left out; rt_dispatch.c's weak rt_fallback traps instead.
        sources += [f for f in H.glob('*.c') if f.name not in ('d3d9_null.c', 'fallback.c')]
        sources += [H/'dshow.m',R/'rt_dispatch.c']
        if not host_check:
            sources += [args.generated/'table.c',args.generated/'stubs.c']
            sources += sorted(args.generated.glob('tu_*.c'))
    args.out.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.out) as temp:
        tmp=Path(temp)
        # Catalyst keeps UIKit in the SDK's iOSSupport tree while everything else comes from the
        # ordinary macOS frameworks, so both search paths are needed.
        if args.catalyst:
            app=tmp/(name+'.app'); bindir=app/'Contents'/'MacOS'; plist=app/'Contents'/'Info.plist'
            bindir.mkdir(parents=True)
            base=[cc,'-target','arm64-apple-ios18.0-macabi','-isysroot',sdk,
                  '-iframework',sdk+'/System/iOSSupport/System/Library/Frameworks',
                  '-isystem',sdk+'/System/iOSSupport/usr/include']
        else:
            app=tmp/'Payload'/(name+'.app'); bindir=app; plist=app/'Info.plist'
            app.mkdir(parents=True)
            base=[cc,'-target','arm64-apple-ios18.0','-isysroot',sdk]
        def compile_one(item):
            idx,source=item
            out=tmp/f'{idx}.o'
            content=source.read_bytes();matched=set()
            if probes and args.generated and source.parent.resolve()==args.generated.resolve():
                content,matched=instrument(content,probes)
                matched_probes.update(matched)
            if hybrid and args.generated and source.parent.resolve()==args.generated.resolve():
                content,found=hybrid_input.instrument(content,hybrid);matched.update(found);matched_hybrid.update(found)
            compiled_source=source
            if matched:
                compiled_source=tmp/('probe-'+source.name);compiled_source.write_bytes(content)
            flags=['-O1','-I',str(H),'-I',str(R),'-I',str(I)]
            if codec:flags+=['-DFNV_HAVE_VORBIS','-I',str(codec/'include')]
            if ffmpeg and source.name=='xaudio2.c':flags+=['-DSKYRIM_HAVE_FFMPEG','-I',str(ffmpeg/'include')]
            if source.suffix=='.m': flags.append('-fobjc-arc')
            if probe: flags.append('-DFNV_PROBE')
            elif not host_check: flags.append('-DRT_CALLTRACE')
            key=hashlib.sha256(config+json.dumps(base+flags).encode()+source.name.encode()+content).hexdigest()
            stored=args.cache/(key+'.o') if args.cache else None
            if stored and stored.exists() and digest(stored)==old_manifest.get(stored.name):return str(stored),True
            run(base + flags + ['-c',str(compiled_source),'-o',str(out)])
            if stored:os.replace(out,stored);out=stored
            return str(out),False
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
            compiled=list(pool.map(compile_one, enumerate(sources)))
        objects=[path for path,_ in compiled]
        if probes and set(probes)!=matched_probes:raise ValueError('Requested diagnostic entries absent from generated source')
        if set(hybrid)!=matched_hybrid:raise ValueError('Requested hybrid camera sites absent from generated source')
        print(f'iOS objects: {sum(reused for _,reused in compiled)} reused, {sum(not reused for _,reused in compiled)} compiled',flush=True)
        if args.cache:
            (args.cache/'manifest.json').write_text(json.dumps({Path(path).name:digest(Path(path)) for path in objects},indent=2))
        if host_check:
            print(f'PASS: compiled {len(objects)} public game-host sources; no game inputs or package')
            return
        frameworks=['Foundation','UIKit','Metal','MetalFX','QuartzCore','CoreGraphics','AVFoundation','CoreVideo','CoreMedia','ImageIO','UniformTypeIdentifiers']
        libraries=[str(codec/'lib'/('lib'+n+'.a')) for n in ['vorbisfile','vorbis','ogg']] if codec else []
        if ffmpeg:libraries+=[str(ffmpeg/'lib'/('lib'+n+'.a')) for n in ['avcodec','swresample','avutil']]
        run(base+objects+libraries+[v for f in frameworks for v in ('-framework',f)]+['-o',str(bindir/name)])
        if codec:shutil.copytree(codec/'licenses',app/'Licenses')
        info=dict(CFBundleDevelopmentRegion='en',CFBundleExecutable=name,CFBundleName=name,CFBundleDisplayName=name,
                  CFBundleIdentifier='dev.fnvshim.'+args.target,CFBundlePackageType='APPL',CFBundleVersion=os.environ.get('GITHUB_RUN_NUMBER','1'),
                  CFBundleShortVersionString='0.1',CFBundleInfoDictionaryVersion='6.0',MinimumOSVersion='18.0',
                  CFBundleSupportedPlatforms=['iPhoneOS'],UIDeviceFamily=[1,2],LSRequiresIPhoneOS=True,
                  UIFileSharingEnabled=True,LSSupportsOpeningDocumentsInPlace=True,UILaunchScreen={},
                  UISupportedInterfaceOrientations=['UIInterfaceOrientationLandscapeLeft','UIInterfaceOrientationLandscapeRight'],
                  # iPadOS 26+ traps apps that use the pre-scene UIApplicationDelegate lifecycle
                  # without a scene manifest (EXC_BREAKPOINT in
                  # ___UIApplicationEvaluateRuntimeIssueForNoSceneLifecycleAdoption). A minimal
                  # manifest gives UIKit a default scene while the delegate keeps owning the window.
                  UIApplicationSceneManifest={'UIApplicationSupportsMultipleScenes': False,
                      'UISceneConfigurations': {'UIWindowSceneSessionRoleApplication': [
                          {'UISceneConfigurationName': 'Default Configuration',
                           'UISceneDelegateClassName': 'App'}]}})
        if not probe: info['FNVExecutableSHA256']=digest(args.exe)
        info['FNVHybridCameraSites']=[hex(site) for site in sorted(hybrid)]
        try:
            info['FNVBuildSourceCommit']=subprocess.check_output(['git','rev-parse','HEAD'],cwd=ROOT,text=True,stderr=subprocess.DEVNULL).strip()
        except (OSError, subprocess.CalledProcessError):
            pass
        if args.catalyst:
            info['CFBundleSupportedPlatforms']=['MacOSX']
            info['LSMinimumSystemVersion']='14.0'
            info.pop('LSRequiresIPhoneOS',None)
        plist.write_bytes(plistlib.dumps(info))
        if args.catalyst:
            out_app=args.out/(name+'.app')
            shutil.rmtree(out_app,ignore_errors=True)
            shutil.copytree(app,out_app,symlinks=True)
            subprocess.run(['codesign','--force','--sign','-','--deep',str(out_app)],check=False)
            print(out_app.resolve())
            return
        ipa=args.out/(name+'.ipa')
        with zipfile.ZipFile(tmp/ipa.name,'w',zipfile.ZIP_DEFLATED) as z:
            for f in app.rglob('*'):
                if f.is_file():z.write(f,f.relative_to(tmp))
        os.replace(tmp/ipa.name,ipa)
        print(ipa.resolve())
if __name__=='__main__': main()
