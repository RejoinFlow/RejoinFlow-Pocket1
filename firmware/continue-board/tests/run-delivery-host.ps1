param([string]$Gcc='C:/msys64/ucrt64/bin/gcc.exe')
$ErrorActionPreference='Stop'
$firmware=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$build=Join-Path $firmware 'build/host'
[IO.Directory]::CreateDirectory($build)|Out-Null
$binary=Join-Path $build 'delivery-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror "-I$firmware/main" "$firmware/main/delivery_policy.c" "$PSScriptRoot/delivery_test.c" -o $binary
if($LASTEXITCODE -ne 0){throw 'Delivery policy tests compilation failed'}
& $binary
if($LASTEXITCODE -ne 0){throw 'Delivery policy tests failed'}
