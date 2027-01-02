#!/usr/bin/env python3
"""Make an AppImage, a setup.exe and the two files an updater reads, from a folder with both builds, or one of them for a
trial. See docs/packaging.md."""
import argparse, base64, hashlib, json, os, re, shutil, subprocess, sys, tempfile, uuid
from pathlib import Path
sys.dont_write_bytecode = True     # an app's copy of the kit stays as it came
import icons

here = Path(__file__).resolve().parent
cache = Path(os.environ.get('ELECTRON_BUILDER_CACHE', Path.home()/'.cache/electron-builder'))
ns = uuid.UUID('50e065bc-3134-11e6-9bab-38c9862bdaf3')

def tool(var, pattern):
    if var in os.environ:
        return Path(os.environ[var]).resolve()
    try:
        return next(cache.glob(pattern))
    except StopIteration:
        raise SystemExit(f'Set {var} to the unpacked {pattern} directory')

def checked(value, pattern=r'[A-Za-z][A-Za-z0-9_-]*'):
    if not re.fullmatch(pattern, value):
        raise SystemExit(f'Invalid package field {value!r}')
    return value

def run(*cmd, **kwargs):
    subprocess.run(cmd, check=True, **kwargs)

def digest(file):
    with file.open('rb') as f:
        return base64.b64encode(hashlib.file_digest(f,'sha512').digest()).decode()

def associations(exts, ident, command, lab):
    root = ('Software\\'+ident+'\\TestClasses') if lab else 'Software\\Classes'
    reg = root+'\\'+ident
    add = [f'''WriteRegStr HKCU "{reg}\\shell\\open\\command" "" '"$INSTDIR\\{command}.exe" "%1"' ''']
    remove = [f'DeleteRegKey HKCU "{reg}"']
    for ext in exts:
        key = root+'\\.'+ext+'\\OpenWithProgids'
        add.append(f'WriteRegStr HKCU "{key}" "{ident}" ""')
        remove += [f'DeleteRegValue HKCU "{key}" "{ident}"', f'DeleteRegKey /ifempty HKCU "{key}"']
    return '\n'.join(['!macro Associations', *add, '!macroend','!macro RemoveAssociations',*remove,'!macroend',''])

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('stage', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--test-feed')
    args = parser.parse_args()
    src, out = args.stage.resolve(), args.out.resolve()
    spec = json.loads((src/'product.json').read_text())
    ident = checked(spec['id'],r'[A-Za-z][A-Za-z0-9_.-]*')
    name = checked(spec['name'])
    cmd = checked(spec['command'])
    old = checked(spec.get('legacy', name))
    files = checked(spec.get('files', old))
    if 'updater' in spec:
        if 'legacy' not in spec or spec['updater'] != old.lower()+'-updater':
            raise SystemExit('updater must be the lower-case legacy name followed by -updater')
    alias = checked(spec.get('alias', cmd))
    repo = checked(spec['repository'],r'[A-Za-z0-9_-]+/[A-Za-z0-9_-]+')
    v = checked(spec['version'],r'(?:0|[1-9]\d{0,5})(?:\.(?:0|[1-9]\d{0,5})){2}')
    exts = [checked(x,r'[a-z0-9]{1,20}') for x in spec['extensions']]
    guid = str(uuid.uuid5(ns,ident))
    if args.test_feed:
        if not ident.startswith('test.') or not name.startswith('Trial') or not old.startswith('Trial'):
            raise SystemExit('Use a disposable test identity')
        base = checked(args.test_feed, r'http://127\.0\.0\.1:[0-9]{1,5}/[A-Za-z0-9_-]+')
    else:
        base = 'https://github.com/'+repo+'/releases'
    if not any(f.is_file() and f.stat().st_size for f in (src/'licenses').rglob('*')):
        raise SystemExit('Supply license texts')
    out.mkdir(exist_ok=True, parents=True)
    if src == out or src in out.parents:
        raise SystemExit('Output must be outside staging')
    # A release needs both, or the other half never hears of it. A trial may do with one.
    systems = [p for p in ('linux','windows') if (src/p).is_dir()]
    if not systems:
        raise SystemExit('Supply linux, windows or both')
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        t = Path(tmp)
        root = t/'AppDir'
        root.mkdir()
        made = []
        for platform, target, binary in [('linux',root/'usr/bin','window'), ('windows',t/'windows','window.exe')]:
            if platform not in systems: continue
            shutil.copytree(src/platform,target)
            if platform == 'linux':
                if subprocess.run([here/'linux/verify-glibc',target]).returncode:
                    raise SystemExit(1)
            if not (target/binary).is_file():
                raise SystemExit('Missing '+binary)
            shutil.copytree(src/'licenses',target/'licenses')
            (target/'channel.json').write_text(json.dumps(dict(version=v,id=ident,base=base)))
        icons.linux(src,root/'icons')
        shutil.copyfile(root/'icons/256.png',root/(cmd+'.png'))
        icons.windows(src,root/'icons/256.png',t/'icon.ico')
        if len(json.dumps(dict(version=v,id=ident,base=base)))>=2048 or len(base)>1500:
            raise SystemExit('Channel exceeds updater limits')
        if 'linux' in systems:
            (root/'.DirIcon').symlink_to(cmd+'.png')
            types = [f'application/x-{cmd}-{x}' for x in exts]
            mime = 'MimeType='+';'.join(types)+';\n' if types else ''
            (root/(cmd+'.desktop')).write_text(f'[Desktop Entry]\nName={name}\nType=Application\nExec={cmd} %F\nIcon={cmd}\nTerminal=false\nCategories=Graphics;AudioVideo;\n{mime}')
            (root/(cmd+'.xml')).write_text('<mime-info xmlns="http://www.freedesktop.org/standards/shared-mime-info">'+
                  ''.join(f'<mime-type type="{mime}"><glob pattern="*.{x}"/></mime-type>' for x,mime in zip(exts,types))+'</mime-info>')
            (root/'AppRun').write_text((here/'linux/AppRun').read_text().replace('@COMMAND@',cmd).replace('@ALIASES@',' '.join(dict.fromkeys([cmd,alias]))))
            shutil.copyfile(here/'linux/cli',root/'cli')
            (root/'AppRun').chmod(0o755)
            (root/'usr/bin/window').chmod(0o755)
            # SquashFS preserves permissions, including a builder's private umask.
            for path in [root, *root.rglob('*')]:
                if not path.is_symlink():
                    path.chmod(0o755 if path.is_dir() or path.stat().st_mode & 0o111 else 0o644)
            tools = tool('APPIMAGE_TOOLS','appimage@1.0.3/appimage-tools-runtime-20251108-*/')
            runtime = tools/'runtimes/runtime-x64'
            image = t/(f'{files}-{v}.AppImage' if spec.get('versioned',False) else f'{files}-x86_64.AppImage')
            shutil.copyfile(runtime,image)
            run(tools/'linux/x64/mksquashfs',root,image,'-offset',str(runtime.stat().st_size),'-noappend',
                '-all-root','-no-progress','-processors','4','-comp','gzip',stdout=subprocess.DEVNULL)
            with image.open("r+b") as image_file:
                image_file.write(runtime.read_bytes())
            image.chmod(0o755)
            made.append((image,'latest-linux.yml'))
        if 'windows' in systems:
            icons.into_program(t/'windows/window.exe',t/'icon.ico')
            nsis = tool('NSIS_DIR','nsis-3.0.4.1/nsis-3.0.4.1-*/')
            definitions = dict(NAME=name,COMMAND=cmd,LEGACY=old,GUID=guid,VER=v,ENV='Environment')
            if 'updater' in spec:
                if (t/'windows/finish-migration.exe').exists():
                    raise SystemExit('finish-migration.exe is reserved for Windows setup')
                definitions['UPDATER'] = spec['updater']
            if cmd != alias:
                definitions['ALIAS'] = alias
            if spec.get('legacyCli'):
                if alias==cmd:
                    raise SystemExit('legacyCli needs a separate old command name')
                definitions['BRIDGE']='1'
                (t/'bridge.cmd').write_bytes(('@echo off\r\n"%~dp0..\\..\\'+alias+'.exe" %*\r\nexit /b %errorlevel%\r\n').encode())
                (t/'bridge.mjs').write_text(
                    'import {spawnSync} from "node:child_process"\n'
                    'import {fileURLToPath} from "node:url"\n'
                    'const exe=fileURLToPath(new URL("../../'+alias+'.exe",import.meta.url))\n'
                    'const child=spawnSync(exe,process.argv.slice(2),{stdio:"inherit",windowsHide:true})\n'
                    'process.exitCode=child.status ?? 1\n')
            if args.test_feed:
                definitions.update(ID=ident,LAB='1',ENV='Software\\'+ident+'\\TestEnvironment')
            (t/'recipe.nsh').write_text(''.join(f'!define {k} "{s}"\n' for k,s in definitions.items())+associations(exts,ident,cmd,args.test_feed))
            shutil.copyfile(here/'windows/setup.nsi',t/'setup.nsi')
            (t/'icon.rc').write_text('1 ICON "icon.ico"\n')
            run('llvm-windres','icon.rc','-O','coff','-o','icon.o',cwd=t)
            mingw = Path('/usr/x86_64-w64-mingw32/sys-root/mingw')
            include = Path(os.environ.get('MINGW_INCLUDE',mingw/'include')).resolve()
            programs=[('launch',['icon.o']),('path',['-ladvapi32','-lshell32'])]
            if 'UPDATER' in definitions:
                flags = ['-lshell32', '-DUPDATER=L"'+definitions['UPDATER']+'"']
                if args.test_feed:
                    flags.append('-DLAB')
                programs.append(('finish-migration', flags))
            if 'BRIDGE' in definitions:
                programs.append(('bridge',['-ladvapi32','-lshell32',f'-DINSTALL_KEY=L"Software\\\\{guid}"',
                                           f'-DCOMMAND=L"{cmd}"',f'-DALIAS=L"{alias}"']))
            for name_c,extra in programs:
                run('clang','--target=x86_64-w64-windows-gnu','-fuse-ld=lld','-nostdlib','-Os','-isystem',include,
                    '-L'+str(mingw/'lib'),'-Wl,-e,entry','-mwindows','-o',name_c+'.exe',here/'windows'/(name_c+'.c'),*extra,'-lkernel32',cwd=t)
            # cmd.exe resolves .com first and waits for this console subsystem
            # image. The GUI shortcut points explicitly to .exe.
            run('clang','--target=x86_64-w64-windows-gnu','-fuse-ld=lld','-nostdlib','-Os','-isystem',include,
                '-L'+str(mingw/'lib'),'-Wl,-e,entry','-mconsole','-DCONSOLE_ENTRY','-o','launch.com',here/'windows/launch.c','-lkernel32',cwd=t)
            run(nsis/'linux/makensis','-V2','-WX','setup.nsi',cwd=t,env=dict(os.environ,NSISDIR=str(nsis)))
            setup = t/(f'{files}-{v}-Setup.exe' if spec.get('versioned',False) else f'{files}-Setup.exe')
            (t/'payload.exe').rename(setup)
            made.append((setup,'latest.yml'))
        for artifact, manifest in made:
            info = dict(url=artifact.name,sha512=digest(artifact),size=artifact.stat().st_size)
            # JSON is a subset of YAML. Include both modern and legacy keys.
            meta = dict(version=v,id=ident,files=[info],path=info['url'],sha512=info['sha512'],releaseNotes=spec.get('notes',''))
            encoded = (json.dumps(meta,ensure_ascii=False,indent=2)+'\n').encode()
            if len(encoded)>65536 or info['size']>2147483648 or len(artifact.name)>220:
                raise SystemExit('Release exceeds updater limits')
            (t/manifest).write_bytes(encoded)
            artifact.replace(out/artifact.name)
            (t/manifest).replace(out/manifest)
            print(artifact.name,info['size'],flush=True)

if __name__ == '__main__':
    main()
