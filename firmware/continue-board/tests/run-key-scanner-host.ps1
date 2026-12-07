param([string]$Gcc='C:/msys64/ucrt64/bin/gcc.exe',[string]$Idf='D:/esp-idf/.espressif/v5.5.4/esp-idf')
$ErrorActionPreference='Stop'
$fw=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$repo=[IO.Path]::GetFullPath((Join-Path $fw '../..'))
$build=Join-Path $fw 'build/host'
[IO.Directory]::CreateDirectory($build)|Out-Null
$common=@('-std=c17','-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',"-I$PSScriptRoot/key-scanner-stubs","-I$PSScriptRoot/stubs","-I$PSScriptRoot/network-stubs","-I$fw/main","-I$repo/firmware/bringup/main","-I$repo/firmware/hardware-test/main","-I$Idf/components/json/cJSON")
& $Gcc @common "$PSScriptRoot/key-scanner-test.c" "$fw/main/key_wakeup.c" "$fw/main/device_tools.c" "$repo/firmware/bringup/main/key_state.c" "$Idf/components/json/cJSON/cJSON.c" -o "$build/key-scanner-test.exe"
if($LASTEXITCODE){throw 'Key scanner compilation failed'}
& "$build/key-scanner-test.exe"
if($LASTEXITCODE){throw 'Key scanner tests failed'}
& $Gcc -DCB_BOARD_V3_NON_TOUCH=1 @common "$PSScriptRoot/key-scanner-standby-test.c" "$fw/main/key_wakeup.c" "$fw/main/policy.c" "$repo/firmware/bringup/main/key_state.c" -o "$build/key-scanner-standby-test.exe"
if($LASTEXITCODE){throw 'V3 standby key scanner compilation failed'}
& "$build/key-scanner-standby-test.exe"
if($LASTEXITCODE){throw 'V3 standby key scanner tests failed'}
