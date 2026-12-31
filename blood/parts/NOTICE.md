The formats directory is a copy from Auto parts 0.1.12,
archive SHA-256 `d63d7dcf1e0166d0b8dd6b8ffc11acab289a55181c7973f5126017090a2236ff`.
The format readers include ufbx (see [LICENSE](formats/vendor/LICENSE)),
cgltf, dr_mp3 and stb_vorbis (notices in the respective source files).

The look, wall, space, stage, audio and desktop directories, `../tools` and `../patches`
are copies from Auto parts 0.1.20, archive SHA-256
`5b9c1717158446d62a43c3784e2068c8cb71640b9ccea36dc85e1b1f18927356`.
Three differences: the pictures of `look/guide` are left out, a window at rest no
longer draws 60 times a second (`look/run.blood`: `beat` and the check before `present`), and `../tools/inject.c`
can turn a mouse wheel.
