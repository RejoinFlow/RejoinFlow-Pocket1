param([string]$Gcc='C:/msys64/ucrt64/bin/gcc.exe',[string]$Idf='D:/esp-idf/.espressif/v5.5.4/esp-idf')
$ErrorActionPreference='Stop'
$firmware=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$repo=[IO.Path]::GetFullPath((Join-Path $firmware '../..'))
$build=Join-Path $firmware 'build/host'
[IO.Directory]::CreateDirectory($build)|Out-Null
$network=Join-Path $build 'network-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror "-I$PSScriptRoot/network-stubs" "-I$PSScriptRoot/stubs" "-I$firmware/main" "-I$repo/firmware/hardware-test/main" "-I$Idf/components/json/cJSON" "$firmware/main/network_config.c" "$firmware/main/network_profiles.c" "$firmware/main/network_status.c" "$PSScriptRoot/host_runtime.c" "$PSScriptRoot/network_test.c" "$Idf/components/json/cJSON/cJSON.c" -lbcrypt -lcrypt32 "$PSScriptRoot/workflow-fakes.c" -o $network
if($LASTEXITCODE -ne 0){throw 'Network tests compilation failed'}
& $network
if($LASTEXITCODE -ne 0){throw 'Network tests failed'}

& $Gcc -std=c17 -Wall -Wextra -Werror "-I$firmware/main" "$firmware/main/wifi_profile_policy.c" "$PSScriptRoot/wifi-profile-policy-test.c" -o "$build/wifi-profile-policy-test.exe"
if($LASTEXITCODE -ne 0){throw 'Wi-Fi profile policy compilation failed'}
& "$build/wifi-profile-policy-test.exe"
if($LASTEXITCODE -ne 0){throw 'Wi-Fi profile policy tests failed'}

& $Gcc -std=c17 -Wall -Wextra -Werror "-I$firmware/main" "$PSScriptRoot/usb-command-line-test.c" -o "$build/usb-command-line-test.exe"
if($LASTEXITCODE -ne 0){throw 'USB command line compilation failed'}
& "$build/usb-command-line-test.exe"
if($LASTEXITCODE -ne 0){throw 'USB command line tests failed'}

$handover=Join-Path $build 'handover-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror "-I$PSScriptRoot/network-stubs" "-I$PSScriptRoot/stubs" "-I$firmware/main" "-I$repo/firmware/hardware-test/main" "-I$Idf/components/json/cJSON" "$firmware/main/receiver_handover.c" "$firmware/main/policy.c" "$PSScriptRoot/handover_test.c" "$PSScriptRoot/workflow-fakes.c" -o $handover
if($LASTEXITCODE -ne 0){throw 'Handover tests compilation failed'}
& $handover
if($LASTEXITCODE -ne 0){throw 'Handover tests failed'}
