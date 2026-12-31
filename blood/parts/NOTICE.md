The formats directory is a copy from Auto parts 0.1.12,
archive SHA-256 `d63d7dcf1e0166d0b8dd6b8ffc11acab289a55181c7973f5126017090a2236ff`,
with `wave.blood` and `decode.c` from 0.1.22 (see below), and `read.blood`,
`scene.blood`, `scene.c` and `read_tests.blood` from 0.1.29, archive SHA-256
`2cfb94ed5a42065627bc5185c9845cfbee3a807a9b03cdd00c346d07fd37f1ae`.
The format readers include ufbx (see [LICENSE](formats/vendor/LICENSE)),
cgltf, dr_mp3 and stb_vorbis (notices in the respective source files).

The look, wall, space, stage, audio, desktop and update directories, `../tools` and `../patches`
are copies from Auto parts 0.1.36, archive SHA-256
`0e54ff64a927fe5dc809fb6b1412c0fe3f3b49291cedbaa2436308e33f182457`.
Three differences: the pictures of `look/guide` are left out, `tools/test` calls
`window/build`, and patches for the parts that aren’t here are left out.
