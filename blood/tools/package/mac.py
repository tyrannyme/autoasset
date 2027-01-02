#!/usr/bin/env python3
"""Make an app in a disk image, a ZIP for the updater and the file it reads. Run it on Apple silicon. See docs/packaging.md."""
import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import sys
import tempfile
import time
import zipfile

sys.dont_write_bytecode = True     # an app's copy of the kit stays as it came
import icons


def checked(value, pattern=r'[A-Za-z][A-Za-z0-9_-]*'):
    if not re.fullmatch(pattern, value):
        raise SystemExit(f'Invalid package field {value!r}')
    return value


def run(*args):
    subprocess.run(args, check=True, stdout=subprocess.DEVNULL)


def sign(path):
    run('codesign', '--force', '--timestamp=none', '--sign', '-', path)


def copy_resources(src, resources):
    extra = src / 'resources'
    if extra.exists():
        if not extra.is_dir():
            raise SystemExit('Supply a directory for resources')
        for item in extra.iterdir():
            if item.name.casefold() in {'licenses', 'channel.json', 'app.icns'}:
                raise SystemExit(f'Package reserves resources/{item.name}')
        shutil.copytree(extra, resources)
    shutil.copytree(src / 'licenses', resources / 'licenses')


def permissions(app, programs, verify=False):
    for path in [app, *app.rglob('*')]:
        mode = 0o755 if path.is_dir() or path in programs else 0o644
        if path.is_symlink():
            raise SystemExit(f'Unexpected link in app: {path}')
        if not verify:
            path.chmod(mode)
        if path.stat().st_mode & 0o7777 != mode:
            raise SystemExit(f'Expected mode {mode:o} on {path}')


def build(src, out, feed):
    spec = json.loads((src / 'product.json').read_text())
    ident = checked(spec['id'], r'[A-Za-z][A-Za-z0-9.-]*')
    name = checked(spec['name'])
    old = checked(spec.get('legacy', name))
    files = checked(spec.get('files', old))
    repo = checked(spec['repository'], r'[A-Za-z0-9_-]+/[A-Za-z0-9_-]+')
    version = checked(spec['version'], r'(?:0|[1-9][0-9]{0,5})(?:\.(?:0|[1-9][0-9]{0,5})){2}')
    exts = [checked(x, r'[a-z0-9]{1,20}') for x in spec['extensions']]
    base = 'https://github.com/' + repo + '/releases'
    if feed:
        if not (ident.startswith('test.') and name.startswith('Trial') and old.startswith('Trial')):
            raise SystemExit('Use a disposable test identity')
        base = checked(feed, r'http://127\.0\.0\.1:[0-9]{1,5}/[A-Za-z0-9_-]+')
    if src == out or src in out.parents:
        raise SystemExit('Output must be outside staging')
    if not any(f.is_file() and f.stat().st_size for f in (src / 'licenses').rglob('*')):
        raise SystemExit('Supply license texts')
    if any(f.is_symlink() for f in src.rglob('*')):
        raise SystemExit('Stage files and directories only')
    out.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(dir=out) as folder:
        tmp = Path(folder)
        volume = tmp / 'volume'
        app = volume / (name + '.app')
        contents = app / 'Contents'
        binaries = contents / 'MacOS'
        resources = contents / 'Resources'
        shutil.copytree(src / 'macos', binaries)
        copy_resources(src, resources)
        main = binaries / 'window'
        if not main.is_file() or not os.access(main, os.X_OK):
            raise SystemExit('Supply an executable macos/window')
        run('lipo', main, '-verify_arch', 'arm64')
        programs = {main}
        nested = []
        for path in binaries.rglob('*'):
            if path.is_file() and path != main:
                kind = subprocess.check_output(['file', '-b', path], text=True)
                if 'Mach-O' in kind:
                    run('lipo', path, '-verify_arch', 'arm64')
                    nested.append(path)
                if 'executable' in kind or (path.stat().st_mode & 0o111 and 'script' in kind):
                    programs.add(path)
        icons.mac(src, resources / 'App.icns', tmp)
        plist = dict(CFBundleExecutable='window', CFBundleIdentifier=ident,
                     CFBundleName=name, CFBundleDisplayName=name, CFBundleIconFile='App.icns',
                     CFBundlePackageType='APPL', CFBundleInfoDictionaryVersion='6.0',
                     CFBundleVersion=version, CFBundleShortVersionString=version,
                     NSHighResolutionCapable=True, LSMinimumSystemVersion='15.0')
        if exts:
            plist['CFBundleDocumentTypes'] = [dict(CFBundleTypeExtensions=exts,
                CFBundleTypeName=name + ' Document', CFBundleTypeRole='Editor', LSHandlerRank='Alternate')]
        (contents / 'Info.plist').write_bytes(plistlib.dumps(plist))
        (resources / 'channel.json').write_text(json.dumps(dict(version=version, id=ident, base=base)))
        volume.chmod(0o755)
        permissions(app, programs)
        for path in nested:
            sign(path)
        sign(app)
        # codesign creates its own files under the packing account's umask.
        permissions(app, programs)
        run('codesign', '--verify', '--strict', '--deep', app)
        permissions(app, programs, verify=True)
        stem = f'{files}-{version}-arm64'
        archive = tmp / (stem + '.zip')
        # Files from an archive made to be repeatable are often dated 1970. A ZIP begins in 1980.
        with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED, strict_timestamps=False) as z:
            for path in [app, *sorted(app.rglob('*'))]:
                z.write(path, path.relative_to(volume))
        digest = hashlib.sha512()
        with archive.open('rb') as source:
            for block in iter(lambda: source.read(1024 * 1024), b''):
                digest.update(block)
        sha = base64.b64encode(digest.digest()).decode()
        info = dict(url=archive.name, sha512=sha, size=archive.stat().st_size)
        meta = dict(version=version, id=ident, files=[info], path=archive.name,
                    sha512=sha, releaseNotes=spec.get('notes', ''))
        manifest = tmp / 'latest-mac.yml'
        manifest.write_text(json.dumps(meta, ensure_ascii=False, indent=2) + '\n')
        if manifest.stat().st_size > 65536 or info['size'] > 2147483648 or len(archive.name) > 220:
            raise SystemExit('Release exceeds updater limits')
        (volume / 'Applications').symlink_to('/Applications')
        dmg = tmp / (stem + '.dmg')
        run('hdiutil', 'create', '-quiet', '-volname', name, '-fs', 'HFS+',
            '-format', 'UDZO', '-srcfolder', volume, dmg)
        try:
            run('hdiutil', 'verify', '-quiet', dmg)
        except subprocess.CalledProcessError:
            # A newly created image can still be busy. Verify the same bytes again.
            print('Disk image verification failed. Retrying once with diagnostics.', file=sys.stderr)
            time.sleep(1)
            subprocess.run(['hdiutil', 'verify', dmg], check=True, stdout=sys.stderr)
        for path in (dmg, archive, manifest):
            path.replace(out / path.name)
            print(path.name, (out / path.name).stat().st_size, flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('stage', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--test-feed')
    args = parser.parse_args()
    build(args.stage.resolve(), args.out.resolve(), args.test_feed)
