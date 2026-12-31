The directories here, `../patches/blood`, `../tools` and `../tests/desktop` are copies from Auto
parts 0.4.3 at commit a5d8846, archive SHA-256
`c1bfe8fbeabbd4bd7cb59cea8d8d9cd0aa2895da66ee5c9728e6c4f430b2903c`, under the MIT license in
[LICENSE](LICENSE). `../tools/take` puts a newer kit in. `../tools/test` and `../tools/take` are
Autoasset's own.

`look/run.blood` differs from the kit's in `Opened.key`: the first letter typed with nothing focused goes into
the search. The change was offered to the kit. Once a kit has it, `take` replaces it.

The format readers include ufbx (see [LICENSE](formats/vendor/LICENSE)), cgltf, dr_mp3 and
stb_vorbis (notices in the respective source files). The arm64 BLAKE3 implementation is from the
same crate and version as the [other backends](../c/blake3/NOTICE.md).
