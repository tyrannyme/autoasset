The directories here, `../patches/blood`, `../tools` and `../tests/desktop` are copies from Auto
parts 0.4.1 at commit f20b977, archive SHA-256
`3e8d2d3530c6df3387648d7c0cb8d3b66cbb67ad76d7070b53be92d025675d96`, under the MIT license in
[LICENSE](LICENSE). `../tools/take` puts a newer kit in. `../tools/test` and `../tools/take` are
Autoasset's own.

The format readers include ufbx (see [LICENSE](formats/vendor/LICENSE)), cgltf, dr_mp3 and
stb_vorbis (notices in the respective source files). The arm64 BLAKE3 implementation is from the
same crate and version as the [other backends](../c/blake3/NOTICE.md).
