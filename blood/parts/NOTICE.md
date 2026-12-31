The directories here, `../patches/blood`, `../tools` and `../tests/desktop` are copies from Auto
parts 0.4.22 at commit 2cdbdc6, archive SHA-256
`91121512dd82347e3ed0dd8e269d89f30e7465cf20ec8f42ce90516bade785eb`, under the MIT license in
[LICENSE](LICENSE). `../tools/take` puts a newer kit in. `../tools/test` and `../tools/take` are
Autoasset's own.

The format readers include ufbx (see [LICENSE](formats/vendor/LICENSE)), cgltf, dr_mp3 and
stb_vorbis (notices in the respective source files). The arm64 BLAKE3 implementation is from the
same crate and version as the [other backends](../c/blake3/NOTICE.md).
