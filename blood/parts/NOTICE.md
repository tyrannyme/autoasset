The directories here, `../patches/blood`, `../tools` and `../tests/desktop` are copies from Auto
parts 0.4.23 at commit 1ee6af5, archive SHA-256
`f5e589165a176ce8fd477a1e5b3c6c8dcc3762f712411fd887354cc57e22dd61`, under the MIT license in
[LICENSE](LICENSE). `../tools/take` puts a newer kit in. `../tools/test` and `../tools/take` are
Autoasset's own.

The format readers include ufbx (see [LICENSE](formats/vendor/LICENSE)), cgltf, dr_mp3 and
stb_vorbis (notices in the respective source files). The arm64 BLAKE3 implementation is from the
same crate and version as the [other backends](../c/blake3/NOTICE.md).
