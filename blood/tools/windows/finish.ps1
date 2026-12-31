# The part of tools/windows/build that runs on the Windows PC, in the folder with the program's source.
$ErrorActionPreference = 'Stop'
$own = Join-Path (Split-Path $PWD) 'llvm\bin\clang.exe'
$clang = if (Test-Path $own) { $own } else { (Get-Command clang -ErrorAction SilentlyContinue).Source }
if (!$clang) { Write-Output "clang is missing on the Windows PC. Put LLVM in $(Split-Path (Split-Path $own)) or on the PATH."; exit 1 }
$env:CC = $clang
$env:PATH = "$(Split-Path $clang);$env:PATH"
if (!$env:BLOOD_JOBS) { $env:BLOOD_JOBS = '10' }
cmd.exe /c 'powershell -NoProfile -ExecutionPolicy Bypass -File bootstrap.ps1 > build.log 2>&1'
$code = $LASTEXITCODE
Get-Content build.log -Tail 24
exit $code
