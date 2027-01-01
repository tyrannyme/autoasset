The Windows test runtime uses gfx-rs/wgpu-native v29.0.1.1 at
6aed50955d934ac36049ba8d002034841633ae02. The one source change in
wgpu-blocks.patch requests 4 to 16 MiB suballocation blocks. Large
textures may still use dedicated allocations. The API and ABI stay the
same. Headers and the import library are from Blood's verified upstream
Windows x64 MSVC archive (7e67d7445c42aeb85e30f88930fd8d7d83ee769e3390aeb1ada75ebf3cf78132).
Only WGSL input, D3D12 and Vulkan are enabled.

To rebuild on Fedora 44 use ./wgpu-windows /path/to/mingw/usr. The test
build used rustc 1.100.0 with x86_64-pc-windows-gnu installed, clang,
llvm-dlltool and LLD 22.1.8, a MinGW GCC 16.0.1 prefix with headers, and
mingw64-crt 13.0.0-3.fc44 under /usr. See the two scripts for the locked
Cargo build and link. The rebuilt DLL is under the extracted source's
target/x86_64-pc-windows-gnu/release directory. Build paths are remapped at compile time. PE build dates and debug
paths can vary. Use SHA256SUMS to check the delivered build.

This runtime also works with the existing Vulkan path. Define
AUTO_STAGE_SHARED_DX12=1 when compiling stage.c for a Windows 3D
window to try the D3D12 device first. Keep the original runtime and flags
on Linux. Do not replace the library inside Blood's package cache.
