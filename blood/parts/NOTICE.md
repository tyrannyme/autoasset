The formats directory is a copy from Auto parts 0.1.12,
archive SHA-256 `d63d7dcf1e0166d0b8dd6b8ffc11acab289a55181c7973f5126017090a2236ff`,
with `wave.blood`, `decode.c` and `read_tests.blood` from 0.1.22 (see below).
The format readers include ufbx (see [LICENSE](formats/vendor/LICENSE)),
cgltf, dr_mp3 and stb_vorbis (notices in the respective source files).

The look, wall, space, stage, audio and desktop directories, `../tools` and `../patches`
are copies from Auto parts 0.1.26, archive SHA-256
`5cc594bda519996393b0dfd58eb2851ca3bbdb2f60d82db923cfcce59fb7adb2`.
Four differences: `look/base.blood` and `look/run.blood` let letters typed on the wall
go to the search (`Bar.types`), which the parts take over from 0.1.27 on; the pictures of `look/guide` are left out, `tools/test` calls
`window/build`, and patches for the parts that aren’t here are left out.
