The formats directory is a copy from Auto parts 0.1.12,
archive SHA-256 `d63d7dcf1e0166d0b8dd6b8ffc11acab289a55181c7973f5126017090a2236ff`,
with `wave.blood`, `decode.c` and `read_tests.blood` from 0.1.22 (see below).
One addition of our own: `Material.sharp` (`studio_dots`) says how a glTF file
wants its picture enlarged.
The format readers include ufbx (see [LICENSE](formats/vendor/LICENSE)),
cgltf, dr_mp3 and stb_vorbis (notices in the respective source files).

The look, wall, space, stage, audio and desktop directories, `../tools` and `../patches`
are copies from Auto parts 0.1.27, archive SHA-256
`e1ace4230b788e9fc71c98fc1212eef03406cba003feb142fe3d65acef011867`.
Three differences: the pictures of `look/guide` are left out, `tools/test` calls
`window/build`, and patches for the parts that aren’t here are left out.
