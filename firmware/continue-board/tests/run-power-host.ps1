param([string]$Gcc='C:/msys64/ucrt64/bin/gcc.exe',[string]$Idf='D:/esp-idf/.espressif/v5.5.4/esp-idf')
$ErrorActionPreference='Stop'
$firmware=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$repo=[IO.Path]::GetFullPath((Join-Path $firmware '../..'))
$build=Join-Path $firmware 'build/host'
[IO.Directory]::CreateDirectory($build)|Out-Null
$power=Join-Path $build 'power-control-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror "-I$PSScriptRoot/indicator-stubs" "-I$PSScriptRoot/stubs" "-I$firmware/main" "-I$repo/firmware/hardware-test/main" "-I$Idf/components/json/cJSON" "$PSScriptRoot/power_control_test.c" "$PSScriptRoot/workflow-fakes.c" -o $power
if($LASTEXITCODE -ne 0){throw 'Power control compilation failed'}
& $power
if($LASTEXITCODE -ne 0){throw 'Power control tests failed'}
$v3Power=Join-Path $build 'power-control-v3-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror -DCB_BOARD_V3_NON_TOUCH=1 "-I$PSScriptRoot/indicator-stubs" "-I$PSScriptRoot/stubs" "-I$firmware/main" "-I$repo/firmware/hardware-test/main" "-I$Idf/components/json/cJSON" "$PSScriptRoot/power_control_test.c" "$PSScriptRoot/workflow-fakes.c" -o $v3Power
if($LASTEXITCODE -ne 0){throw 'V3 power control compilation failed'}
& $v3Power
if($LASTEXITCODE -ne 0){throw 'V3 power control tests failed'}
$adapter=Join-Path $build 'power-board-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror "-I$PSScriptRoot/power-stubs" "-I$PSScriptRoot/indicator-stubs" "-I$PSScriptRoot/stubs" "-I$firmware/main" "-I$repo/firmware/hardware-test/main" "-I$Idf/components/json/cJSON" "$PSScriptRoot/power_board_test.c" "$PSScriptRoot/workflow-fakes.c" -o $adapter
if($LASTEXITCODE -ne 0){throw 'Power board adapter compilation failed'}
& $adapter
if($LASTEXITCODE -ne 0){throw 'Power board adapter tests failed'}
$v3Adapter=Join-Path $build 'power-board-v3-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror -DCB_BOARD_V3_NON_TOUCH=1 "-I$PSScriptRoot/power-stubs" "-I$PSScriptRoot/indicator-stubs" "-I$PSScriptRoot/stubs" "-I$firmware/main" "-I$repo/firmware/hardware-test/main" "-I$Idf/components/json/cJSON" "$PSScriptRoot/power_board_test.c" "$PSScriptRoot/workflow-fakes.c" -o $v3Adapter
if($LASTEXITCODE -ne 0){throw 'V3 power board adapter compilation failed'}
& $v3Adapter
if($LASTEXITCODE -ne 0){throw 'V3 power board adapter tests failed'}
