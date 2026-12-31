# Releasing Autoasset in Blood

1. **Flip the folder.** In [home.blood](home.blood), `FOLDER` changes from `autoasset-blood` to `autoasset`. That is where people have the catalog of 0.1.1, and the first start brings it along. `window/release` refuses to build or stage a release before that, also when a program from before is still in `build/`.
2. **Set the version** in `cli.blood`, `package.blood` and `window/package.blood`. Commit.
3. **Try it.** Everything in [STATUS.md](STATUS.md) and [window/STATUS.md](window/STATUS.md), and `tests/older.py` with the newest version that people have. Copies of catalogs only, never a real one.
4. **Build and stage.** Write a few lines of what is new to a file. People read them before they update.

   ```sh
   WINDOWS_HOST=host WINDOWS_DIR=folder AUTO_DEVICE_DIR=/path/to/device window/release /path/to/stage --notes /path/to/notes
   ```

5. **Check the parts**: `tools/whole kit.lock --archives FOLDER`, where FOLDER holds the archive `kit.lock` names. If it doesn't end with 0, nothing goes out.
6. **Package** with `tools/package/linux-windows.py STAGE OUT` of Auto parts (its version is in [parts/NOTICE.md](parts/NOTICE.md)). It refuses a Linux program that needs more than glibc 2.35, and `window/build` keeps to that. It makes the AppImage, the setup and the two files that installed programs look at.
7. **Try the update** before anyone gets it: `window/release STAGE --trial 0.2.0 --built`, the same with a higher version, and both through `tools/package/linux-windows.py --test-feed http://127.0.0.1:39721/asset`. The trial has a name and a place of its own. On Linux `tests/hands/update` then does it all on a desktop nobody sees: it fetches, restarts and looks whether the search, the library and the lists are still there.
8. **Publish** all four files under one tag `vVERSION`. The workflow `release.yml` still builds the Rust version for each `v*` tag, so replace it before the first tag from here.

People with 0.1.1 have no updater. They install this one by hand once, and the release notes say so.

## Apple silicon

From blood/, run `window/build` with Blood 0.0.28 and Xcode Command Line
Tools. Keep build/lib/libwgpu_native.dylib next to build/autoasset in its
lib subdirectory. The native archive pinned by parts/stage/package.blood
is wgpu-native v29.0.1.1. For an unpacked archive, set AUTO_WGPU_LIB to
the absolute path of its lib folder with include/ beside lib/.

Run `tools/test autoasset autoasset.window auto.look auto.stage auto.space auto.wall auto.formats auto.update`.
For a local trial, set AUTO_DEVICE_DIR to the directory containing the
matching LICENSE.MIT and LICENSE.APACHE and run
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
