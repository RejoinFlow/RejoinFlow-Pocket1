param([string]$Gcc='C:/msys64/ucrt64/bin/gcc.exe',[string]$Idf='D:/esp-idf/.espressif/v5.5.4/esp-idf')
$ErrorActionPreference='Stop'
$fw=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$repo=[IO.Path]::GetFullPath((Join-Path $fw '../..'))
[IO.Directory]::CreateDirectory((Join-Path $fw 'build/host'))|Out-Null
$common=@('-std=c17','-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',"-I$PSScriptRoot/network-stubs","-I$PSScriptRoot/stubs","-I$fw/main","-I$repo/firmware/hardware-test/main","-I$Idf/components/json/cJSON")
& $Gcc @common "$PSScriptRoot/device-settings-test.c" "$Idf/components/json/cJSON/cJSON.c" -lbcrypt -o "$fw/build/host/device-settings-test.exe"
if($LASTEXITCODE){throw 'Device settings tests compilation failed'}
& "$fw/build/host/device-settings-test.exe"
if($LASTEXITCODE){throw 'Device settings tests failed'}

& $Gcc @common "-I$PSScriptRoot/live-stubs" "-I$PSScriptRoot/media-stubs" "-I$fw/components/qrcodegen" "$PSScriptRoot/panel-test.c" "$PSScriptRoot/tinfl-host.c" "$fw/main/policy.c" "$fw/main/phone_qr.c" "$fw/components/qrcodegen/qrcodegen.c" "$Idf/components/json/cJSON/cJSON.c" -lz -o "$fw/build/host/panel-test.exe"
if($LASTEXITCODE){throw 'Panel tests compilation failed'}
& "$fw/build/host/panel-test.exe" "$fw/build/host/handoff-settings-frame.bin"
if($LASTEXITCODE){throw 'Panel tests failed'}
& $Gcc @common "-I$PSScriptRoot/live-stubs" "-I$fw/components/qrcodegen" "$PSScriptRoot/phone-view-test.c" "$fw/main/record_ui.c" "$fw/main/policy.c" "$Idf/components/json/cJSON/cJSON.c" -o "$fw/build/host/phone-view-test.exe"
if($LASTEXITCODE){throw 'Phone view test compilation failed'}
& "$fw/build/host/phone-view-test.exe"
if($LASTEXITCODE){throw 'Phone view bounds/UTF8 confirmation tests failed'}
& "$PSScriptRoot/run-handoff-host.ps1" -Gcc $Gcc -Idf $Idf
