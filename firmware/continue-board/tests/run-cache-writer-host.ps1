param([string]$Gcc='C:/msys64/ucrt64/bin/gcc.exe')
$ErrorActionPreference='Stop'
$firmware=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$build=Join-Path $firmware 'build/host'
[IO.Directory]::CreateDirectory($build)|Out-Null
$binary=Join-Path $build 'cache-writer-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror "-I$firmware/main" "$firmware/main/cache_writer.c" "$PSScriptRoot/cache-writer-test.c" -o $binary
if($LASTEXITCODE -ne 0){throw 'Cache writer compilation failed'}
& $binary
if($LASTEXITCODE -ne 0){throw 'Cache writer tests failed'}
