param([string]$Gcc='C:/msys64/ucrt64/bin/gcc.exe',[string]$Idf='D:/esp-idf/.espressif/v5.5.4/esp-idf')
$ErrorActionPreference='Stop'
$fw=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$repo=[IO.Path]::GetFullPath((Join-Path $fw '../..'))
$build=Join-Path $fw 'build/host'
[IO.Directory]::CreateDirectory($build)|Out-Null
$common=@('-std=c17','-Wall','-Wextra','-Werror',"-I$PSScriptRoot/phone-stubs","-I$PSScriptRoot/nearby-stubs","-I$PSScriptRoot/stubs","-I$PSScriptRoot/network-stubs","-I$PSScriptRoot/media-stubs","-I$fw/main","-I$fw/components/qrcodegen","-I$repo/firmware/bringup/main","-I$repo/firmware/hardware-test/main","-I$Idf/components/json/cJSON")
& $Gcc @common "$PSScriptRoot/phone-boot-trace-test.c" -o "$build/phone-boot-trace-test.exe"
if($LASTEXITCODE -ne 0){throw 'RTC diagnostic compilation failed'}
& "$build/phone-boot-trace-test.exe"
if($LASTEXITCODE -ne 0){throw 'RTC diagnostic checks failed'}
& $Gcc @common "$PSScriptRoot/phone-setup-test.c" "$Idf/components/json/cJSON/cJSON.c" -o "$build/phone-setup-test.exe"
if($LASTEXITCODE -ne 0){throw 'Phone provisioning controller compilation failed'}
& "$build/phone-setup-test.exe"
if($LASTEXITCODE -ne 0){throw 'Phone provisioning controller test failed'}
& $Gcc @common '-DCB_BOARD_V3_NON_TOUCH' "$PSScriptRoot/phone-setup-test.c" "$Idf/components/json/cJSON/cJSON.c" -o "$build/phone-setup-v3-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 phone provisioning controller compilation failed'}
& "$build/phone-setup-v3-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 phone provisioning controller test failed'}
& $Gcc @common "$PSScriptRoot/phone-qr-test.c" "$fw/main/phone_qr.c" "$fw/components/qrcodegen/qrcodegen.c" -o "$build/phone-qr-test.exe"
if($LASTEXITCODE -ne 0){throw 'Phone QR compilation failed'}
& "$build/phone-qr-test.exe"
if($LASTEXITCODE -ne 0){throw 'Phone QR frame test failed'}
