param([string]$Gcc='C:/msys64/ucrt64/bin/gcc.exe',[string]$Idf='D:/esp-idf/.espressif/v5.5.4/esp-idf')
$ErrorActionPreference='Stop'
$fw=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$repo=[IO.Path]::GetFullPath((Join-Path $fw '../..'))
$build=Join-Path $fw 'build/host'
[IO.Directory]::CreateDirectory($build)|Out-Null
$common=@('-std=c17','-Wall','-Wextra','-Werror',"-I$PSScriptRoot/stubs","-I$PSScriptRoot/network-stubs","-I$PSScriptRoot/media-stubs","-I$fw/main","-I$repo/firmware/bringup/main","-I$repo/firmware/hardware-test/main","-I$Idf/components/json/cJSON")
& $Gcc @common "$PSScriptRoot/nearby-test.c" "$fw/main/nearby_protocol.c" "$fw/main/nearby_media.c" "$fw/main/book_decoder.c" "$PSScriptRoot/tinfl-host.c" "$fw/main/protocol.c" "$fw/main/policy.c" "$PSScriptRoot/host_runtime.c" "$Idf/components/json/cJSON/cJSON.c" -lbcrypt -lcrypt32 -lz -o "$build/nearby-test.exe"
if($LASTEXITCODE -ne 0){throw 'Nearby protocol/media compilation failed'}
& "$build/nearby-test.exe"
if($LASTEXITCODE -ne 0){throw 'Nearby protocol/media failed'}

& $Gcc "-I$PSScriptRoot/nearby-stubs" @common "$PSScriptRoot/nearby-radio-test.c" -o "$build/nearby-radio-test.exe"
if($LASTEXITCODE -ne 0){throw 'Nearby radio compilation failed'}
& "$build/nearby-radio-test.exe"
if($LASTEXITCODE -ne 0){throw 'Nearby radio lifecycle failed'}

& $Gcc -D_GNU_SOURCE "-I$PSScriptRoot/nearby-stubs" @common "$PSScriptRoot/wifi-scan-test.c" "$Idf/components/json/cJSON/cJSON.c" -o "$build/wifi-scan-test.exe"
if($LASTEXITCODE -ne 0){throw 'Wi-Fi scanner test compilation failed'}
& "$build/wifi-scan-test.exe"
if($LASTEXITCODE -ne 0){throw 'Wi-Fi scanner lifecycle tests failed'}
