The directories here, `../patches/blood`, `../tools` and `../tests/desktop` are copies from Auto
parts 0.2.0 at commit be80b9f, archive SHA-256
`ea480c001b62ad27eaff0b74912985de596f610a552036344f27c9e921679744`, under the MIT license in
[LICENSE](LICENSE). `../tools/take` puts a newer kit in. `../tools/test` and `../tools/take` are
Autoasset's own.

The format readers include ufbx (see [LICENSE](formats/vendor/LICENSE)), cgltf, dr_mp3 and
stb_vorbis (notices in the respective source files). The arm64 BLAKE3 implementation is from the
same crate and version as the [other backends](../c/blake3/NOTICE.md).
