# Releasing Autoasset in Blood

1. **Flip the folder.** In [home.blood](home.blood), `FOLDER` changes from `autoasset-blood` to `autoasset`. That is where people have the catalog of 0.1.1, and the first start brings it along. `window/release` refuses to build or stage a release before that, also when a program from before is still in `build/`.
2. **Set the version** in `cli.blood`, `package.blood` and `window/package.blood`. Commit.
3. **Try it.** Everything in [STATUS.md](STATUS.md) and [window/STATUS.md](window/STATUS.md), and `tests/older.py` with the newest version that people have. Copies of catalogs only, never a real one.
4. **Build and stage.** Write a few lines of what is new to a file. People read them before they update.

   ```sh
   WINDOWS=host WINDOWS_DIR=C:/folder AUTO_DEVICE_DIR=/path/to/device window/release /path/to/stage --notes /path/to/notes
   ```

5. **Package** with `tools/distribute STAGE OUT` of Auto parts (its version is in [parts/NOTICE.md](parts/NOTICE.md)). It makes the AppImage, the setup and the two files that installed programs look at.
6. **Try the update** before anyone gets it: `window/release STAGE --trial 0.2.0 --built`, the same with a higher version, and both through `tools/distribute --test-feed http://127.0.0.1:39721/asset`. The trial has a name and a place of its own.
7. **Publish** all four files under one tag `vVERSION`. The workflow `release.yml` still builds the Rust version for each `v*` tag, so replace it before the first tag from here.

People with 0.1.1 have no updater. They install this one by hand once, and the release notes say so.
