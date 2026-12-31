The directories here, `../patches/blood`, `../tools` and `../tests/desktop` are copies from Auto
parts 0.3.0 at commit 2e7cf1f, archive SHA-256
`ecd86987f7b8afe2440d198389cf4aba88a6608fcb82fe5d2534c6011564f1ea`, under the MIT license in
[LICENSE](LICENSE). `../tools/take` puts a newer kit in. `../tools/test` and `../tools/take` are
Autoasset's own.

The format readers include ufbx (see [LICENSE](formats/vendor/LICENSE)), cgltf, dr_mp3 and
stb_vorbis (notices in the respective source files). The arm64 BLAKE3 implementation is from the
same crate and version as the [other backends](../c/blake3/NOTICE.md).
