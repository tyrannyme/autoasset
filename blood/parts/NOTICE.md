The directories here, `../patches/blood`, `../tools` and `../tests/desktop` are copies from Auto
parts 0.4.9 at commit 5095b1e, archive SHA-256
`590fdcebdb47e98276971db85f09e3a7cc670c30fa6c41208192662d3822ac1a`, under the MIT license in
[LICENSE](LICENSE). `../tools/take` puts a newer kit in. `../tools/test` and `../tools/take` are
Autoasset's own.

The format readers include ufbx (see [LICENSE](formats/vendor/LICENSE)), cgltf, dr_mp3 and
stb_vorbis (notices in the respective source files). The arm64 BLAKE3 implementation is from the
same crate and version as the [other backends](../c/blake3/NOTICE.md).
