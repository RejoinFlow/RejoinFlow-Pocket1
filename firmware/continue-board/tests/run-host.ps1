param([string]$Gcc='C:/msys64/ucrt64/bin/gcc.exe',[string]$Idf='D:/esp-idf/.espressif/v5.5.4/esp-idf')
$ErrorActionPreference='Stop'
$firmware=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$repo=[IO.Path]::GetFullPath((Join-Path $firmware '../..'))
$build=Join-Path $firmware 'build/host'
[IO.Directory]::CreateDirectory($build)|Out-Null
$writingEdit=Join-Path $build 'writing-edit-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror "-I$firmware/main" "$firmware/main/writing_edit.c" "$PSScriptRoot/writing-edit-test.c" -o $writingEdit
if($LASTEXITCODE -ne 0){throw 'Writing editor compilation failed'}
& $writingEdit
if($LASTEXITCODE -ne 0){throw 'Writing editor tests failed'}
$localSparkView=Join-Path $build 'local-spark-view-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror -DCB_TEST_LOCKS=1 -DCB_BOARD_V3_NON_TOUCH=1 "-I$PSScriptRoot/stubs" "-I$firmware/main" "-I$Idf/components/json/cJSON" "$firmware/main/local_spark_view.c" "$PSScriptRoot/local-spark-view-test.c" -o $localSparkView
if($LASTEXITCODE -ne 0){throw 'Local Spark view compilation failed'}
& $localSparkView
if($LASTEXITCODE -ne 0){throw 'Local Spark view tests failed'}
$localSparkStorage=Join-Path $build 'local-sparks-storage-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror -DCB_BOARD_V3_NON_TOUCH=1 "-I$PSScriptRoot/stubs" "-I$firmware/main" "-I$repo/firmware/hardware-test/main" "-I$Idf/components/json/cJSON" "$PSScriptRoot/local-sparks-storage-test.c" "$firmware/main/policy.c" "$Idf/components/json/cJSON/cJSON.c" -o $localSparkStorage
if($LASTEXITCODE -ne 0){throw 'Local Spark storage compilation failed'}
& $localSparkStorage
if($LASTEXITCODE -ne 0){throw 'Local Spark storage tests failed'}
& "$PSScriptRoot/run-power-host.ps1" -Gcc $Gcc -Idf $Idf
if($LASTEXITCODE -ne 0){throw 'Power control tests failed'}
& "$PSScriptRoot/run-connection-host.ps1" -Gcc $Gcc -Idf $Idf
if($LASTEXITCODE -ne 0){throw 'Connection feedback tests failed'}
& "$PSScriptRoot/run-cache-writer-host.ps1" -Gcc $Gcc
if($LASTEXITCODE -ne 0){throw 'Cache sector tests failed'}
& "$PSScriptRoot/run-delivery-host.ps1" -Gcc $Gcc
if($LASTEXITCODE -ne 0){throw 'Delivery tests failed'}
& "$PSScriptRoot/run-wifi-host.ps1" -Gcc $Gcc -Idf $Idf
if($LASTEXITCODE -ne 0){throw 'WiFi diagnostics tests failed'}
& "$PSScriptRoot/run-cloud-host.ps1" -Gcc $Gcc -Idf $Idf
if($LASTEXITCODE -ne 0){throw 'Cloud safety tests failed'}
& "$PSScriptRoot/run-network-host.ps1" -Gcc $Gcc -Idf $Idf
if($LASTEXITCODE -ne 0){throw 'Network configuration tests failed'}
& "$PSScriptRoot/run-workflow-host.ps1" -Gcc $Gcc -Idf $Idf
if($LASTEXITCODE -ne 0){throw 'Workflow storage, reading and power tests failed'}
$imu=Join-Path $build 'imu-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror "-I$PSScriptRoot/stubs" "-I$firmware/main" "-I$repo/firmware/hardware-test/main" "-I$Idf/components/json/cJSON" "$PSScriptRoot/imu_test.c" "$Idf/components/json/cJSON/cJSON.c" -lm "$PSScriptRoot/workflow-fakes.c" -o $imu
if($LASTEXITCODE -ne 0){throw 'IMU compilation failed'}
& $imu
if($LASTEXITCODE -ne 0){throw 'IMU tests failed'}
$imuV3=Join-Path $build 'imu-v3-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror -DCB_BOARD_V3_NON_TOUCH=1 -DCB_REAL_IMU=1 "-I$PSScriptRoot/stubs" "-I$firmware/main" "-I$repo/firmware/hardware-test/main" "-I$Idf/components/json/cJSON" "$PSScriptRoot/imu_test.c" "$Idf/components/json/cJSON/cJSON.c" -lm "$PSScriptRoot/workflow-fakes.c" -o $imuV3
if($LASTEXITCODE -ne 0){throw 'V3 IMU compilation failed'}
& $imuV3
if($LASTEXITCODE -ne 0){throw 'V3 IMU tests failed'}
$indicator=Join-Path $build 'indicator-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror "-I$PSScriptRoot/indicator-stubs" "-I$PSScriptRoot/stubs" "-I$firmware/main" "-I$repo/firmware/hardware-test/main" "-I$Idf/components/json/cJSON" "$PSScriptRoot/indicator_test.c" "$PSScriptRoot/workflow-fakes.c" -o $indicator
if($LASTEXITCODE -ne 0){throw 'Indicator compilation failed'}
& $indicator
if($LASTEXITCODE -ne 0){throw 'Indicator tests failed'}
$ambient=Join-Path $build 'ambient-led-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror "-I$PSScriptRoot/stubs" "-I$firmware/main" "-I$repo/firmware/hardware-test/main" "-I$Idf/components/json/cJSON" "$PSScriptRoot/ambient-led-test.c" -o $ambient
if($LASTEXITCODE -ne 0){throw 'Ambient LED compilation failed'}
& $ambient
if($LASTEXITCODE -ne 0){throw 'Ambient LED patterns or timing failed'}
& "$PSScriptRoot/run-display-host.ps1" -Gcc $Gcc -Idf $Idf
if($LASTEXITCODE -ne 0){throw 'Display adapter tests failed'}
$audio=Join-Path $build 'audio-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror "-I$PSScriptRoot/stubs" "-I$firmware/main" "-I$repo/firmware/hardware-test/main" "-I$Idf/components/json/cJSON" "$firmware/main/indicator.c" "$PSScriptRoot/audio_test.c" "$Idf/components/json/cJSON/cJSON.c" -lm "$PSScriptRoot/workflow-fakes.c" -o $audio
if($LASTEXITCODE -ne 0){throw 'Audio compilation failed'}
& $audio
if($LASTEXITCODE -ne 0){throw 'Audio tests failed'}
$feedback=Join-Path $build 'feedback-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror "-I$firmware/main" "$firmware/main/policy.c" "$PSScriptRoot/feedback-test.c" -o $feedback
if($LASTEXITCODE -ne 0){throw 'Feedback compilation failed'}
& $feedback
if($LASTEXITCODE -ne 0){throw 'Feedback pixel verification failed'}
$menu=Join-Path $build 'item-menu-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror "-I$firmware/main" "$firmware/main/item_menu.c" "$PSScriptRoot/item-menu-test.c" -o $menu
if($LASTEXITCODE -ne 0){throw 'Item menu compilation failed'}
& $menu
if($LASTEXITCODE -ne 0){throw 'Item menu checks failed'}
$nav=Join-Path $build 'item-navigation-test.exe'
& $Gcc -DCB_TEST_NAV -std=c17 -Wall -Wextra -Werror "-I$PSScriptRoot/stubs" "-I$firmware/main" "-I$repo/firmware/hardware-test/main" "-I$Idf/components/json/cJSON" "$firmware/main/navigation.c" "$firmware/main/item_menu.c" "$firmware/main/policy.c" "$Idf/components/json/cJSON/cJSON.c" "$PSScriptRoot/item-navigation-test.c" "$PSScriptRoot/workflow-fakes.c" -o $nav
if($LASTEXITCODE -ne 0){throw 'Item navigation compilation failed'}
& $nav
if($LASTEXITCODE -ne 0){throw 'Item navigation checks failed'}
$policy=Join-Path $build 'policy-test.exe'
$storage=Join-Path $build 'storage-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror "-I$firmware/main" "-I$repo/firmware/bringup/main" "$firmware/main/policy.c" "$repo/firmware/bringup/main/key_state.c" "$PSScriptRoot/policy_test.c" -o $policy
if($LASTEXITCODE -ne 0){throw 'Policy compilation failed'}
& $policy
if($LASTEXITCODE -ne 0){throw 'Policy tests failed'}
$nativeHome=Join-Path $build 'native-bundle-home-test.exe'
& $Gcc -std=c17 -Wall -Wextra -Werror -DCB_BOARD_V3_NON_TOUCH=1 "-I$firmware/main" "$firmware/main/policy.c" "$PSScriptRoot/native-bundle-home-test.c" -o $nativeHome
if($LASTEXITCODE -ne 0){throw 'V3 native bundle compilation failed'}
& $nativeHome
if($LASTEXITCODE -ne 0){throw 'V3 native bundle navigation checks failed'}
& $Gcc -DCB_TEST_LOCKS -std=c17 -Wall -Wextra -Werror "-I$PSScriptRoot/stubs" "-I$firmware/main" "-I$repo/firmware/hardware-test/main" "-I$Idf/components/json/cJSON" "$firmware/main/policy.c" "$firmware/main/protocol.c" "$firmware/main/storage.c" "$firmware/main/reading_context.c" "$firmware/main/cache_writer.c" "$firmware/main/record_ui.c" "$Idf/components/json/cJSON/cJSON.c" "$PSScriptRoot/host_runtime.c" "$PSScriptRoot/storage_test.c" -lbcrypt -lcrypt32 "$PSScriptRoot/workflow-fakes.c" -o $storage
if($LASTEXITCODE -ne 0){throw 'Storage compilation failed'}
$session=Join-Path $build ([guid]::NewGuid().ToString('N'))
[IO.Directory]::CreateDirectory($session)|Out-Null
$blank=Join-Path $session 'blank.bin'
$bytes=New-Object byte[] 14614528
[Array]::Fill($bytes,[byte]255)
[IO.File]::WriteAllBytes($blank,$bytes)
$env:CB_TEST_IMAGE=Join-Path $session 'ota-cache.bin'
Copy-Item -LiteralPath $blank -Destination $env:CB_TEST_IMAGE
$env:CB_TEST_OTA_LAYOUT='1'
try {
    & $storage ota-cache
    if($LASTEXITCODE -ne 0){throw 'OTA single-bank cache test failed'}
} finally {
    Remove-Item Env:CB_TEST_OTA_LAYOUT -ErrorAction SilentlyContinue
}
$env:CB_TEST_IMAGE=Join-Path $session 'reading.bin'
Copy-Item -LiteralPath $blank -Destination $env:CB_TEST_IMAGE
& $storage initialize
if($LASTEXITCODE -ne 0){throw 'Reading initialize failed'}
$readingBlank=Join-Path $session 'reading-blank.bin'
Copy-Item -LiteralPath $env:CB_TEST_IMAGE -Destination $readingBlank
& $storage reading-write
if($LASTEXITCODE -ne 0){throw 'Reading commit failed'}
& $storage reading-recover
if($LASTEXITCODE -ne 0){throw 'Reading recovery failed'}
$data=[IO.File]::ReadAllBytes($env:CB_TEST_IMAGE);$data[65536+2097152-65536+100]=$data[65536+2097152-65536+100] -bxor 1
[IO.File]::WriteAllBytes($env:CB_TEST_IMAGE,$data)
& $storage reading-corrupt
if($LASTEXITCODE -ne 0){throw 'Reading corruption isolation failed'}
foreach($cut in @(1,65,66,81,82,83,84,85,86)){
    Copy-Item -LiteralPath $readingBlank -Destination $env:CB_TEST_IMAGE -Force
    & $storage reading-write "$cut"
    if($LASTEXITCODE -ne 0){throw "Reading interrupted commit failed: $cut"}
    & $storage reading-cut-recover
    if($LASTEXITCODE -ne 0){throw "Reading interrupted recovery failed: $cut"}
}
$env:CB_TEST_IMAGE=Join-Path $session 'queue.bin'
Copy-Item -LiteralPath $blank -Destination $env:CB_TEST_IMAGE
function Run([string[]]$Arguments){& $storage @Arguments;if($LASTEXITCODE -ne 0){throw "Storage test failed: $Arguments"}}
Run @('initialize')
Run @('write-two')
$two=Join-Path $session 'two.bin'
Copy-Item -LiteralPath $env:CB_TEST_IMAGE -Destination $two
Run @('write-third')
$three=Join-Path $session 'three.bin'
Copy-Item -LiteralPath $env:CB_TEST_IMAGE -Destination $three
Run @('handover-snapshot')
Run @('handover-discard')
Copy-Item -LiteralPath $three -Destination $env:CB_TEST_IMAGE -Force
Run @('handover-discard-cut')
Copy-Item -LiteralPath $three -Destination $env:CB_TEST_IMAGE -Force
Run @('owners-empty')
Run @('recover-three')
Run @('recover-acked')
Copy-Item -LiteralPath $two -Destination $env:CB_TEST_IMAGE -Force
Run @('owners-bound')
Run @('owners-recover')
foreach($cut in @(1,2,100,1876,1877,1878)){
    Copy-Item -LiteralPath $two -Destination $env:CB_TEST_IMAGE -Force
    Run @('cut-third',"$cut")
    Run @('recover-two')
}
Copy-Item -LiteralPath $three -Destination $env:CB_TEST_IMAGE -Force
Run @('cut-ack')
Run @('check-unacked')
Copy-Item -LiteralPath $three -Destination $env:CB_TEST_IMAGE -Force
$data=[IO.File]::ReadAllBytes($env:CB_TEST_IMAGE);$data[65536+200]=$data[65536+200] -bxor 1
[IO.File]::WriteAllBytes($env:CB_TEST_IMAGE,$data)
Run @('corrupt-context')
Copy-Item -LiteralPath $two -Destination $env:CB_TEST_IMAGE -Force
Run @('cache')
$cached=Join-Path $session 'cached.bin'
Copy-Item -LiteralPath $env:CB_TEST_IMAGE -Destination $cached
Run @('cache-delta')
Copy-Item -LiteralPath $cached -Destination $env:CB_TEST_IMAGE -Force
Run @('cache-theme')
Copy-Item -LiteralPath $cached -Destination $env:CB_TEST_IMAGE -Force
Run @('cache-cooperative')
Copy-Item -LiteralPath $cached -Destination $env:CB_TEST_IMAGE -Force
foreach($cut in @(1,10,25,50,75,99,100)){
    Copy-Item -LiteralPath $cached -Destination $env:CB_TEST_IMAGE -Force
    Run @('cache-cut',"$cut")
    Run @('cache-recover')
}
# Reuse an acknowledged full-length slot while two other recordings and both
# cache generations remain durable. All images here are synthetic host fixtures.
Copy-Item -LiteralPath $cached -Destination $env:CB_TEST_IMAGE -Force
Run @('write-third')
Run @('recover-three')
$ackedLong=Join-Path $session 'acked-long-with-cache.bin'
Copy-Item -LiteralPath $env:CB_TEST_IMAGE -Destination $ackedLong
Run @('reuse-short')
Run @('recover-short')
Run @('reuse-long')
Run @('recover-long')
foreach($cut in @(1,2,33,64,65,66)){
    Copy-Item -LiteralPath $ackedLong -Destination $env:CB_TEST_IMAGE -Force
    Run @('reuse-short-cut',"$cut")
    Run @('recover-short-cut',"$cut")
}
Copy-Item -LiteralPath $blank -Destination $env:CB_TEST_IMAGE -Force
$data=[IO.File]::ReadAllBytes($env:CB_TEST_IMAGE);$data[9000]=0
[IO.File]::WriteAllBytes($env:CB_TEST_IMAGE,$data)
Run @('nonblank')
Write-Output "All continue-board host tests passed. Evidence directory: $session"

& (Join-Path $PSScriptRoot "run-peripherals-host.ps1") -Gcc $Gcc -Idf $Idf
if($LASTEXITCODE -ne 0){throw "Peripheral tests failed"}

& (Join-Path $PSScriptRoot "run-settings-host.ps1") -Gcc $Gcc -Idf $Idf
if($LASTEXITCODE -ne 0){throw "Device settings tests failed"}
