param([string]$Gcc='C:/msys64/ucrt64/bin/gcc.exe',[string]$Idf='D:/esp-idf/.espressif/v5.5.4/esp-idf')
$ErrorActionPreference='Stop'
$fw=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$build=Join-Path $fw 'build/host'
[IO.Directory]::CreateDirectory($build)|Out-Null
$common=@('-std=c17','-Wall','-Wextra','-Werror',"-I$PSScriptRoot/stubs","-I$PSScriptRoot/network-stubs","-I$fw/main","-I$fw/../hardware-test/main","-I$Idf/components/json/cJSON")
foreach($name in @('clock','haptic','haptic-standby','haptic-sequence','network-clock')){
 & $Gcc @common "$PSScriptRoot/$name-test.c" "$Idf/components/json/cJSON/cJSON.c" -o "$build/$name-test.exe"
 if($LASTEXITCODE -ne 0){throw "$name compilation failed"}
 & "$build/$name-test.exe"
 if($LASTEXITCODE -ne 0){throw "$name test failed"}
}
foreach($name in @('clock','haptic-sequence')){
 & $Gcc @common '-DCB_BOARD_V3_NON_TOUCH=1' "$PSScriptRoot/$name-test.c" "$Idf/components/json/cJSON/cJSON.c" -o "$build/$name-v3-test.exe"
 if($LASTEXITCODE -ne 0){throw "V3 $name compilation failed"}
 & "$build/$name-v3-test.exe"
 if($LASTEXITCODE -ne 0){throw "V3 $name test failed"}
}
& $Gcc @common "$PSScriptRoot/ota-wire-test.c" -o "$build/ota-wire-test.exe"
if($LASTEXITCODE -ne 0){throw 'OTA wire compilation failed'}
& "$build/ota-wire-test.exe"
if($LASTEXITCODE -ne 0){throw 'OTA wire test failed'}
& $Gcc @common '-DCB_BOARD_V3_NON_TOUCH=1' '-DCB_STARTUP_TRACE=1' "-I$PSScriptRoot/ota-trial-stubs" "$PSScriptRoot/ota-trial-test.c" -o "$build/ota-trial-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 OTA trial compilation failed'}
& "$build/ota-trial-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 OTA trial test failed'}
