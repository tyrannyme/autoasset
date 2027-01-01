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
import tempfile
import zipfile


def checked(value, pattern=r'[A-Za-z][A-Za-z0-9_-]*'):
    if not re.fullmatch(pattern, value):
        raise SystemExit(f'Invalid package field {value!r}')
    return value


def run(*args):
    subprocess.run(args, check=True, stdout=subprocess.DEVNULL)


def sign(path):
    run('codesign', '--force', '--timestamp=none', '--sign', '-', path)


def icon(source, target, temp):
    icons = temp / 'App.iconset'
    icons.mkdir()
    for size in (16, 32, 128, 256, 512):
        for scale, suffix in [(1, ''), (2, '@2x')]:
            edge = str(scale * size)
            run('sips', '-z', edge, edge, source, '--out', icons / f'icon_{size}x{size}{suffix}.png')
    run('iconutil', '-c', 'icns', icons, '-o', target)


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
        run('lipo', '-verify_arch', 'arm64', main)
        for path in binaries.rglob('*'):
            if path.is_file() and path != main:
                kind = subprocess.check_output(['file', '-b', path], text=True)
                if 'Mach-O' in kind:
                    run('lipo', '-verify_arch', 'arm64', path)
                    sign(path)
        icon(src / 'icon.png', resources / 'App.icns', tmp)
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
        sign(app)
        run('codesign', '--verify', '--strict', '--deep', app)
        stem = f'{files}-{version}-arm64'
        archive = tmp / (stem + '.zip')
        with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as z:
            for path in sorted(app.rglob('*')):
                if path.is_file():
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
        run('hdiutil', 'verify', '-quiet', dmg)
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
