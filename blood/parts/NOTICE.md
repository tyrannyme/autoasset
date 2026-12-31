The directories here, `../patches/blood`, `../tools` and `../tests/desktop` are copies from Auto
parts 0.3.1 at commit 5b1170a, archive SHA-256
`23174ad1ce6c858f4f1fbd27af2fc7991b67b6ed69ea954c2f0d5bb45b7785d6`, under the MIT license in
[LICENSE](LICENSE). `../tools/take` puts a newer kit in. `../tools/test` and `../tools/take` are
Autoasset's own.

The format readers include ufbx (see [LICENSE](formats/vendor/LICENSE)), cgltf, dr_mp3 and
stb_vorbis (notices in the respective source files). The arm64 BLAKE3 implementation is from the
same crate and version as the [other backends](../c/blake3/NOTICE.md).
