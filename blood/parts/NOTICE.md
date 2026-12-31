The directories here, `../patches/blood`, `../tools` and `../tests/desktop` are copies from Auto
parts 0.2.0 at commit b304d99, archive SHA-256
`a286233de443e538ba5d4eaba4968e2ec75868c10f4262d19d463d5f12804ebb`, under the MIT license in
[LICENSE](LICENSE). `../tools/take` puts a newer kit in. `../tools/test` and `../tools/take` are
Autoasset's own.

The format readers include ufbx (see [LICENSE](formats/vendor/LICENSE)), cgltf, dr_mp3 and
stb_vorbis (notices in the respective source files). The arm64 BLAKE3 implementation is from the
same crate and version as the [other backends](../c/blake3/NOTICE.md).
