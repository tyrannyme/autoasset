# Releasing Autoasset in Blood

1. **Flip the folder.** In [home.blood](home.blood), `FOLDER` changes from `autoasset-blood` to `autoasset`. That is where people have the catalog of 0.1.1, and the first start brings it along. `window/release` refuses to build or stage a release before that, also when a program from before is still in `build/`.
2. **Set the version** in `cli.blood`, `package.blood` and `window/package.blood`. Take “Rust 0.1.1 remains the product” out of both STATUS files. Commit.
3. **Try it.** Everything in [STATUS.md](STATUS.md) and [window/STATUS.md](window/STATUS.md), and `tests/older.py` with the newest version that people have. Copies of catalogs only, never a real one.
4. **Write the notes** in `docs/releases/VERSION.md`. They are the page of the release, and what Autoasset shows before it updates.
5. **Check the parts**: `tools/whole kit.lock --archives FOLDER`, where FOLDER holds the archive `kit.lock` names. If it doesn't end with 0, nothing goes out.
6. **Try the workflow.** Run *Release* by hand on GitHub (Actions > Release > Run workflow). It builds, checks and packs all three systems under a made-up name, and publishes nothing. Its packages look for updates at `http://127.0.0.1:39721/asset`.
7. **Try the update** before anyone gets it, as below.
8. **Publish**: push the tag `vVERSION`, before `main`. The [workflow](../.github/workflows/release.yml) builds again and publishes the seven files together: a program that is installed finds an update through the three `latest` files. Push `main` once the release is there, because the site's links lead to the newest one.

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
`~/Library/Application Support/autoasset-blood` during trials. Give tests
their own directory with `--home`.
