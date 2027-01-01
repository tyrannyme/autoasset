# Releasing Autoasset in Blood

1. **Look at the folder.** `FOLDER` in [home.blood](home.blood) is `autoasset`, where people have their catalog. `window/release` refuses to build or stage a release with another one, also when a program from before is still in `build/`. Every try below gets its own folder with `--home` or `$AUTOASSET_HOME`.
2. **Set the version** in `cli.blood`, `package.blood` and `window/package.blood`. Commit.
3. **Try it.** Everything in [STATUS.md](STATUS.md) and [window/STATUS.md](window/STATUS.md), and `tests/older.py` with the newest version that people have. Copies of catalogs only, never a real one.
4. **Write the notes** in `docs/releases/VERSION.md`. They are the page of the release, and what Autoasset shows before it updates.
5. **Check the parts**: `tools/whole kit.lock --archives FOLDER`, where FOLDER holds the archive `kit.lock` names. If it doesn't end with 0, nothing goes out.
6. **Try the workflow.** Run *Release* by hand on GitHub (Actions > Release > Run workflow). It builds, checks and packs all three systems under a made-up name, and publishes nothing. Its packages look for updates at `http://127.0.0.1:39721/asset`.
7. **Try the update** before anyone gets it, as below.
8. **Put it up**: push the tag `vVERSION`, before `main`. The [workflow](../.github/workflows/release.yml) builds again and puts the seven files up together as a draft, which nobody else sees. When GitHub's computers can't build it, pack by hand as below from the three programs that passed, and put the same seven files up with `gh release create vVERSION FILE… --draft --verify-tag --title "Autoasset VERSION" --notes-file ../docs/releases/VERSION.md`. 0.2.0 went out that way: clang 20 and Xcode 16.4 there were too old for it.
9. **Publish**: download the draft's files, look into them as below, and compare the programs with the `sha512` and sizes in the three `latest` files: an installed program finds an update through those. Then `gh release edit vVERSION --draft=false --latest`. Push `main` once the release is there, because the site's links lead to the newest one. Last, install the published files over the version before.

**Look into every finished file** before it goes anywhere: `tools/check-package --names NAMES FILE…` reads all of it, programs and libraries too, for paths of a home folder, mail addresses and the words in NAMES. That list is yours and stays out of the repository, and so does what `--report` writes.

People with 0.1.1 have no updater. They install this one by hand once, and the notes say so.

## By hand

```sh
WINDOWS_HOST=host WINDOWS_DIR=folder window/release STAGE --notes ../docs/releases/VERSION.md     # BLOOD_CPU=generic, as the workflow does
python3 tools/package/linux-windows.py STAGE OUT
```

`device/` holds the graphics library for Windows with its checksums, and how it was made. The packager is the one of Auto parts. It needs ImageMagick 7, clang, lld, `llvm-windres`, MinGW's headers and libraries where Fedora has them, and what `.github/packing-tools.sh` fetches. It refuses a Linux program that needs more than glibc 2.35, and `window/build` keeps to that.

## Trying the update

`window/release STAGE --trial 0.2.0 --built`, the same with a higher version, and both through the packager with `--test-feed http://127.0.0.1:39721/asset`. The trial has a name and a place of its own.

- **Linux:** `tests/hands/update` does it all on a desktop nobody sees. It fetches, restarts and looks whether the search, the library and the lists are still there.
- **Windows:** the trial's setup goes into the folder that `AUTO_TEST_ROOT` names, with no Start menu entry and its own stand-in for the PATH. It writes two keys of its own under `HKCU\Software`, and its uninstaller takes them out.
- **Mac:** the app lies in any folder you can write to, and the update swaps it there.

## Apple silicon

From blood/, run `window/build` with the Blood that [install-blood.sh](../.github/install-blood.sh) names and Xcode Command Line
Tools. Keep build/lib/libwgpu_native.dylib next to build/autoasset in its
lib subdirectory. The native archive pinned by parts/stage/package.blood
is wgpu-native v29.0.1.1. For an unpacked archive, set AUTO_WGPU_LIB to
the absolute path of its lib folder with include/ beside lib/.

Run `tools/test autoasset autoasset.window auto.look auto.stage auto.space auto.wall auto.formats auto.update`.
For a local trial run
`window/release STAGE --trial 0.2.0 --built`. BLOOD_TOOLCHAIN_DIR can
supply the directory containing the compiler's three license and notice
files. The usual catalog and version checks still apply to releases.

The Apple silicon packager of Auto parts (0.2.0 or newer) takes that stage as
input. For a trial use `tools/package/mac.py STAGE OUT --test-feed http://127.0.0.1:39721/asset`.
It builds an ad hoc signed app in a disk image, the update ZIP and
latest-mac.yml. Use the same installed executable inside Contents/MacOS/window
for the window, command line and MCP. The Mac default catalog is in
`~/Library/Application Support/autoasset`. Give tests their own directory with `--home`.
