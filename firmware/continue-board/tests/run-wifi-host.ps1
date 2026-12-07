param([string]$Gcc='C:/msys64/ucrt64/bin/gcc.exe',[string]$Idf='D:/esp-idf/.espressif/v5.5.4/esp-idf')
$ErrorActionPreference='Stop'
$firmware=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$repo=[IO.Path]::GetFullPath((Join-Path $firmware '../..'))
$build=Join-Path $firmware 'build/host'
[IO.Directory]::CreateDirectory($build)|Out-Null
$binary=Join-Path $build 'wifi-diagnostics-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror "-I$PSScriptRoot/wifi-stubs" "-I$PSScriptRoot/stubs" "-I$firmware/main" "-I$repo/firmware/hardware-test/main" "-I$Idf/components/json/cJSON" "$firmware/main/wifi_diagnostics.c" "$PSScriptRoot/wifi_diagnostics_test.c" "$Idf/components/json/cJSON/cJSON.c" "$PSScriptRoot/workflow-fakes.c" -o $binary
if($LASTEXITCODE -ne 0){throw 'WiFi diagnostics tests compilation failed'}
& $binary
if($LASTEXITCODE -ne 0){throw 'WiFi diagnostics tests failed'}
$recovery=Join-Path $build 'wifi-recovery-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror "-I$PSScriptRoot/wifi-stubs" "-I$PSScriptRoot/stubs" "-I$firmware/main" "-I$repo/firmware/hardware-test/main" "-I$Idf/components/json/cJSON" "$firmware/main/wifi_diagnostics.c" "$PSScriptRoot/wifi_recovery_test.c" "$Idf/components/json/cJSON/cJSON.c" "$PSScriptRoot/workflow-fakes.c" -o $recovery
if($LASTEXITCODE -ne 0){throw 'WiFi recovery tests compilation failed'}
& $recovery
if($LASTEXITCODE -ne 0){throw 'WiFi recovery tests failed'}

$retry=Join-Path $build 'retry-policy-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror "-I$firmware/main" "$PSScriptRoot/retry-policy-test.c" -o $retry
if($LASTEXITCODE -ne 0){throw 'Retry policy compilation failed'}
& $retry
if($LASTEXITCODE -ne 0){throw 'Retry policy tests failed'}
