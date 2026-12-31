The directories here, `../patches/blood`, `../tools` and `../tests/desktop` are copies from Auto
parts 0.4.21 at commit c6cf0d6, archive SHA-256
`71a178d1c10e59f9ed24c12968699518e88cd0710e2976918b83977cc4d4aa5d`, under the MIT license in
[LICENSE](LICENSE). `../tools/take` puts a newer kit in. `../tools/test` and `../tools/take` are
Autoasset's own.

The format readers include ufbx (see [LICENSE](formats/vendor/LICENSE)), cgltf, dr_mp3 and
stb_vorbis (notices in the respective source files). The arm64 BLAKE3 implementation is from the
same crate and version as the [other backends](../c/blake3/NOTICE.md).
