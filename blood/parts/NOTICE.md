The directories here, `../patches/blood` and `../tools` are copies from Auto parts, under the MIT
license in [LICENSE](LICENSE). Nothing in them is changed. [VERSION](VERSION) says which version they
are, and [`../kit.lock`](../kit.lock) names its archive, with the commit and the SHA-256.
`../window/take` puts a newer one in, and `../tools/whole` checks the copy.

The format readers include ufbx (see [LICENSE](formats/vendor/LICENSE)), cgltf, dr_mp3 and
stb_vorbis (notices in the respective source files). The arm64 BLAKE3 implementation is from the
same crate and version as the [other backends](../c/blake3/NOTICE.md).
