param([string]$Gcc='C:/msys64/ucrt64/bin/gcc.exe',[string]$Idf='D:/esp-idf/.espressif/v5.5.4/esp-idf',[ValidateSet('zh-CN','en')][string]$UiLocale='zh-CN')
$ErrorActionPreference='Stop'
$firmware=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$repo=[IO.Path]::GetFullPath((Join-Path $firmware '../..'))
$build=Join-Path $firmware 'build/host'
[IO.Directory]::CreateDirectory($build)|Out-Null
$binary=Join-Path $build "connection-display-$UiLocale-test.exe"
$localeArgs=@()
if($UiLocale -eq 'en'){
    if(-not(Test-Path -LiteralPath "$firmware/build/ui/en/home.generated.h")){throw 'Generate English device UI before running this check'}
    $localeArgs=@("-I$firmware/build/ui/en",'-DCB_UI_LOCALE_EN=1')
}
$localeBinary=Join-Path $build "ui-locale-$UiLocale-test.exe"
& $Gcc -std=c17 -Wall -Wextra -Werror @localeArgs "-I$firmware/main" "$PSScriptRoot/ui-locale-test.c" -o $localeBinary
if($LASTEXITCODE -ne 0){throw 'Locale test compilation failed'}
& $localeBinary
if($LASTEXITCODE -ne 0){throw 'Locale cache test failed'}
& $Gcc -std=c17 -Wall -Wextra -Werror @localeArgs "-I$PSScriptRoot/display-stubs" "-I$PSScriptRoot/stubs" "-I$firmware/main" "-I$repo/firmware/hardware-test/main" "-I$Idf/components/json/cJSON" "-I$repo/firmware/hardware-test/tests/stubs" "-I$repo/firmware/bringup/main" "$PSScriptRoot/connection-display-test.c" "$firmware/main/policy.c" "$firmware/main/record_ui.c" "$firmware/main/connection_feedback.c" "$firmware/main/status_bar.c" "$PSScriptRoot/status-bar-fakes.c" "$Idf/components/json/cJSON/cJSON.c" "$PSScriptRoot/workflow-fakes.c" -o $binary
if($LASTEXITCODE -ne 0){throw 'Connection display test compilation failed'}
foreach($case in @('policy','startup','storage-unknown','debounce','recording-priority','preserve-canvas','navigation-priority','refresh-failure','full-recovery-home','return-home','offline-inspiration','offline-thinking','offline-preserve','offline-full-recovery','shutdown-before')){
    & $binary $case
    if($LASTEXITCODE -ne 0){throw "Connection display test failed: $case"}
}
Write-Output 'All 15 connection feedback checks passed (30 status variants and 12 builtin page variants); no hardware acceptance.'
