param([string]$Gcc='C:/msys64/ucrt64/bin/gcc.exe',[string]$Idf='D:/esp-idf/.espressif/v5.5.4/esp-idf')
$ErrorActionPreference='Stop'
$firmware=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$repo=[IO.Path]::GetFullPath((Join-Path $firmware '../..'))
$build=Join-Path $firmware 'build/host/display'
[IO.Directory]::CreateDirectory($build)|Out-Null
$common=@('-std=c17','-Wall','-Wextra','-Werror',"-I$PSScriptRoot/display-stubs","-I$PSScriptRoot/stubs","-I$firmware/main","-I$repo/firmware/hardware-test/main","-I$Idf/components/json/cJSON","-I$repo/firmware/hardware-test/tests/stubs","-I$repo/firmware/bringup/main")
$v3Headers=@("-I$PSScriptRoot/network-stubs","-I$PSScriptRoot/media-stubs","-I$firmware/components/qrcodegen")
$v3Qr=@("$firmware/main/phone_qr.c","$firmware/components/qrcodegen/qrcodegen.c")
$v3Ink=@("$firmware/main/book_decoder.c","$PSScriptRoot/tinfl-host.c")
$cancel=Join-Path $build 'display-cancellation-test.exe'
& $Gcc @common "$PSScriptRoot/display-cancellation-test.c" "$firmware/main/policy.c" "$firmware/main/record_ui.c" "$firmware/main/connection_feedback.c" "$firmware/main/status_bar.c" "$PSScriptRoot/status-bar-fakes.c" "$Idf/components/json/cJSON/cJSON.c" "$PSScriptRoot/workflow-fakes.c" -o $cancel
if($LASTEXITCODE -ne 0){throw 'Display cancellation test compilation failed'}
foreach($case in @('cancel-fast','cancel-active','io-failure','deadline-failure','busy-failure','cancel-cleanup-failure','io-cleanup-failure','shutdown-fast','shutdown-active')){
    & $cancel $case
    if($LASTEXITCODE -ne 0){throw "Display cancellation failed: $case"}
}
$orientation=Join-Path $build 'display-orientation-test.exe'
$orientationSources=@("$PSScriptRoot/display-orientation-test.c","$firmware/main/navigation.c","$firmware/main/item_menu.c","$firmware/main/policy.c","$firmware/main/record_ui.c","$firmware/main/connection_feedback.c","$firmware/main/status_bar.c","$PSScriptRoot/status-bar-fakes.c","$repo/firmware/bringup/main/uc8279_driver.c","$Idf/components/json/cJSON/cJSON.c","$PSScriptRoot/workflow-fakes.c")
& $Gcc @common @orientationSources -o $orientation
if($LASTEXITCODE -ne 0){throw 'Display orientation test compilation failed'}
foreach($case in @('ai-late-offline','ai-late-receiver','ai-late-oc','ai-late-cached','ai-late-back-before','ai-late-back','ai-late-left','ai-late-right','ai-late-home','ai-late-new-record','ai-late-failed')){
    & $orientation $case
    if($LASTEXITCODE -ne 0){throw "AI answer recovery failed: $case"}
}
foreach($case in @('offline-return-home','offline-return-append','receiver-return','online-return','home-spark-wait','stale-capture-failure','home-image','thread-text','legacy-tab-strip','local-notice','page-notice','action-notice','repeat-frame','read-failure','refresh-failure','offline-inspiration','offline-thinking','offline-oc','gc-limit-du','gc-limit-unchanged','total-limit-unchanged','gc-limit-gc','total-limit-du','idle-restart','recording-restart','warm-read-failure','recording-feedback','saved-feedback','navigation-hint','sparse-change','clock-idle','quiet-release','release-write','action-release-write','action-feedback','dictation-feedback','save-during-release','prepare-idle','prepare-first-during','prepare-segment','prepare-segment-release','prepare-segment-error','prepare-newturn','prepare-warm','prepare-cold','prepare-cancel','prepare-power','prepare-shutdown','prepare-failure','prepare-error','prepare-release','prepare-compose-race','prepare-lan','retain-content','retain-action','retain-record','retain-preview','retain-menu','retain-background','retain-cleanup-race','retain-record-cleanup','standby-network','standby-cover','standby-home','standby-broken-cover','standby-left','standby-right','standby-action','standby-back','standby-power','standby-race','standby-record','standby-special','standby-failure','standby-cleanup-race')){
    & $orientation $case
    if($LASTEXITCODE -ne 0){throw "Display orientation failed: $case"}
}
$v3Orientation=Join-Path $build 'display-orientation-v3-test.exe'
& $Gcc -DCB_BOARD_V3_NON_TOUCH=1 -DCB_REAL_LOCAL_SPARK_VIEW=1 -DCB_TEST_EXPLORE_NVS @common @v3Headers @orientationSources @v3Qr @v3Ink "$firmware/main/local_spark_view.c" -lz -o $v3Orientation
if($LASTEXITCODE -ne 0){throw 'V3 display orientation test compilation failed'}
& $v3Orientation list-refresh-surfaces
if($LASTEXITCODE -ne 0){throw 'V3 list refresh policy regression failed'}
& $v3Orientation v3-explore-recording
if($LASTEXITCODE -ne 0){throw 'V3 Explore recording context and split review failed'}
& $v3Orientation v3-home-reminder
if($LASTEXITCODE -ne 0){throw 'V3 Home Sparks reminder rotation regression failed'}
& $v3Orientation v3-home-dashboard
if($LASTEXITCODE -ne 0){throw 'V3 Home dashboard layout and navigation regression failed'}
& $v3Orientation v3-home-discovery
if($LASTEXITCODE -ne 0){throw 'V3 Home shake and Zhihu confirmation regression failed'}
& $v3Orientation v3-home-spark-detail
if($LASTEXITCODE -ne 0){throw 'V3 Home Spark detail regression failed'}
& $v3Orientation home-cover-motion-wake
if($LASTEXITCODE -ne 0){throw 'V3 display motion wake regression failed'}
& $v3Orientation v3-pocket-home
if($LASTEXITCODE -ne 0){throw 'V3 battery Home standby regression failed'}
& $v3Orientation workspace-latest-request
if($LASTEXITCODE -ne 0){throw 'V3 latest workspace display request regression failed'}
& $v3Orientation workspace-rotate
if($LASTEXITCODE -ne 0){throw 'V3 stable workspace rotation regression failed'}
& $v3Orientation workspace-rotate-retry
if($LASTEXITCODE -ne 0){throw 'V3 workspace rotation allocation retry failed'}
$v3Landscape=Join-Path $build 'display-landscape-v3-test.exe'
& $Gcc @common "$PSScriptRoot/display-landscape-test.c" -o $v3Landscape
if($LASTEXITCODE -ne 0){throw 'V3 landscape compositor test compilation failed'}
& $v3Landscape
if($LASTEXITCODE -ne 0){throw 'V3 landscape workspace layout regression failed'}
& $v3Orientation recording-header
if($LASTEXITCODE -ne 0){throw 'V3 recording header regression failed'}
& $v3Orientation recording-manual-lock
if($LASTEXITCODE -ne 0){throw 'V3 locked recording display regression failed'}
& $v3Orientation action-capture-lock
if($LASTEXITCODE -ne 0){throw 'V3 Action capture-lock display regression failed'}
& $v3Orientation wake-tf
if($LASTEXITCODE -ne 0){throw 'V3 mounted-TF warm wake regression failed'}
& $v3Orientation wake-tf-hint
if($LASTEXITCODE -ne 0){throw 'V3 mounted-TF same-page wake indication regression failed'}
foreach($case in @('wake-tf-long','wake-tf-expiry-key')){
    & $v3Orientation $case
    if($LASTEXITCODE -ne 0){throw "V3 mounted-TF delayed park regression failed: $case"}
}
& $v3Orientation local-spark-deferred-result
if($LASTEXITCODE -ne 0){throw 'V3 deferred Spark result redraw regression failed'}
& $v3Orientation local-spark-busy-tab
if($LASTEXITCODE -ne 0){throw 'V3 local Spark storage contention regression failed'}
& $v3Orientation v3-spark-result-preview (Join-Path $build 'v3-spark-result-preview.pgm')
if($LASTEXITCODE -ne 0){throw 'V3 numbered Spark list regression failed'}
foreach($case in @('home-image','home-cover','home-cover-power-back','home-cover-power-repaint','home-cover-power-home','home-cover-short-left','home-cover-short-right','home-cover-wake-rec','home-cover-clock-budget','home-save-offline','home-save-paused','home-save-online','home-save-transient','home-save-late-text','home-save-failed','home-save-unverified','home-save-text','home-save-silent','home-save-provider-error','home-save-browse','home-save-sparks','home-save-sparks-local','home-save-sparks-discard','thread-text','gc-limit-du','offline-return-append','repeat-frame','read-failure','refresh-failure','first-ota-refresh','first-ota-failure','usb-complete-back','usb-complete-early-back','usb-complete-early-failure','usb-prepare-back','wake-clean','busy-recover','spi-recover-mounted','busy-stuck','activation-fail','recovery-replaced','fault-key-retry','fault-key-retry-fail','wake-rec-status')){
    & $v3Orientation $case
    if($LASTEXITCODE -ne 0){throw "V3 display orientation failed: $case"}
}
$rejection=Join-Path $build 'dictation-rejection-test.exe'
$rejectionSources=@("$PSScriptRoot/dictation-rejection-display-test.c","$firmware/main/navigation.c","$firmware/main/item_menu.c","$firmware/main/policy.c","$firmware/main/record_ui.c","$firmware/main/connection_feedback.c","$firmware/main/status_bar.c","$PSScriptRoot/status-bar-fakes.c","$repo/firmware/bringup/main/uc8279_driver.c","$Idf/components/json/cJSON/cJSON.c","$PSScriptRoot/rejection-display-fakes.c")
& $Gcc @common @rejectionSources -o $rejection
if($LASTEXITCODE -ne 0){throw 'Dictation rejection display compilation failed'}
& $rejection dictation-rejected
if($LASTEXITCODE -ne 0){throw 'Dictation rejection display failed'}
$rejectionV3=Join-Path $build 'dictation-rejection-v3-test.exe'
& $Gcc -DCB_BOARD_V3_NON_TOUCH=1 -DCB_TEST_EXPLORE_NVS @common @v3Headers @rejectionSources @v3Qr @v3Ink -lz -o $rejectionV3
if($LASTEXITCODE -ne 0){throw 'V3 dictation rejection display compilation failed'}
foreach($case in @('dictation-rejected','dictation-rejected-wake')){
    & $rejectionV3 $case
    if($LASTEXITCODE -ne 0){throw "V3 dictation rejection display failed: $case"}
}
$reader=Join-Path $build 'reader-display-test.exe'
$readerSources=@("$firmware/main/books.c","$PSScriptRoot/raw-book-hooks.c","$firmware/main/reading_context.c","$PSScriptRoot/decoder-display-adapter.c","$PSScriptRoot/tinfl-host.c")+ $orientationSources
& $Gcc -DCB_REAL_READER @common "-I$PSScriptRoot/media-stubs" @readerSources -o $reader
if($LASTEXITCODE -ne 0){throw 'Reader display integration compilation failed'}
& $reader home-image
if($LASTEXITCODE -ne 0){throw 'Reader display integration failed'}
& $reader offline-home
if($LASTEXITCODE -ne 0){throw 'Offline home/reader display integration failed'}
$env:CB_READER_FAIL_DECODE='1'
try { & $reader home-image;if($LASTEXITCODE -ne 0){throw 'Reader error display integration failed'} }
finally { Remove-Item Env:CB_READER_FAIL_DECODE -ErrorAction SilentlyContinue }
$v3Reader=Join-Path $build 'reader-display-v3-test.exe'
& $Gcc -DCB_REAL_READER -DCB_BOARD_V3_NON_TOUCH=1 -DCB_REAL_LOCAL_SPARK_VIEW=1 -DCB_TEST_LOCKS -DCB_TEST_EXPLORE_NVS @common @v3Headers @readerSources @v3Qr "$firmware/main/local_spark_view.c" -lz -o $v3Reader
if($LASTEXITCODE -ne 0){throw 'V3 reader display integration compilation failed'}
& $v3Reader home-image
if($LASTEXITCODE -ne 0){throw 'V3 reader without a receiver failed'}
$env:CB_READER_SHELF_LOADING='1'
try { & $v3Reader home-image;if($LASTEXITCODE -ne 0){throw 'V3 shelf loading while storage is busy failed'} }
finally { Remove-Item Env:CB_READER_SHELF_LOADING -ErrorAction SilentlyContinue }
$env:CB_READER_SHELF_RACE='1'
try { & $v3Reader home-image;if($LASTEXITCODE -ne 0){throw 'V3 shelf rapid navigation failed'} }
finally { Remove-Item Env:CB_READER_SHELF_RACE -ErrorAction SilentlyContinue }
$env:CB_READER_FULLSCREEN='1'
try { & $v3Reader home-image;if($LASTEXITCODE -ne 0){throw 'V3 full screen reader integration failed'} }
finally { Remove-Item Env:CB_READER_FULLSCREEN -ErrorAction SilentlyContinue }
$env:CB_READER_IMMERSIVE='1'
try { & $v3Reader home-image;if($LASTEXITCODE -ne 0){throw 'V3 automatic immersive reading integration failed'} }
finally { Remove-Item Env:CB_READER_IMMERSIVE -ErrorAction SilentlyContinue }
$env:CB_READER_FULLSCREEN='1'
$env:CB_READER_LANDSCAPE='1'
try { & $v3Reader home-image;if($LASTEXITCODE -ne 0){throw 'V3 IMU landscape integration failed'} }
finally { Remove-Item Env:CB_READER_FULLSCREEN,Env:CB_READER_LANDSCAPE -ErrorAction SilentlyContinue }
try {
    foreach($case in @('busy-storage','in-flight')){
        $env:CB_READER_BACK_CASE=$case
        & $v3Reader home-image
        if($LASTEXITCODE -ne 0){throw "V3 read-to-shelf Back failed: $case"}
    }
} finally { Remove-Item Env:CB_READER_BACK_CASE -ErrorAction SilentlyContinue }
try {
    foreach($key in @('action','back','late','preview','expand','shelf-refresh','repeat-back','repeat-excluded','repeat-navigation')){
        $env:CB_READER_REVIEW=$key
        & $v3Reader home-image
        if($LASTEXITCODE -ne 0){throw "V3 reading transcript review failed: $key"}
    }
} finally { Remove-Item Env:CB_READER_REVIEW -ErrorAction SilentlyContinue }

$power=Join-Path $build 'display-power-test.exe'
& $Gcc @common "$PSScriptRoot/display-power-test.c" "$firmware/main/policy.c" "$firmware/main/record_ui.c" "$firmware/main/connection_feedback.c" "$firmware/main/status_bar.c" "$PSScriptRoot/status-bar-fakes.c" "$repo/firmware/bringup/main/uc8279_driver.c" "$Idf/components/json/cJSON/cJSON.c" "$PSScriptRoot/workflow-fakes.c" -o $power
if($LASTEXITCODE -ne 0){throw 'Display power test compilation failed'}
foreach($case in @('park','shutdown-active','shutdown-idle','pof-failure','pof-timeout','pon-failure','sleep-failure','sleep-timeout','turnover-slow','deadline-pof','update-prepare','update-complete','update-failure')){
    & $power $case
    if($LASTEXITCODE -ne 0){throw "Display power sequence failed: $case"}
}
$v3Power=Join-Path $build 'display-power-v3-test.exe'
& $Gcc -DCB_BOARD_V3_NON_TOUCH=1 -DCB_TEST_EXPLORE_NO_NAV @common @v3Headers "$PSScriptRoot/display-power-test.c" "$firmware/main/policy.c" "$firmware/main/record_ui.c" "$firmware/main/connection_feedback.c" "$firmware/main/status_bar.c" "$PSScriptRoot/status-bar-fakes.c" @v3Qr @v3Ink "$repo/firmware/bringup/main/uc8279_driver.c" "$Idf/components/json/cJSON/cJSON.c" "$PSScriptRoot/workflow-fakes.c" -lz -o $v3Power
if($LASTEXITCODE -ne 0){throw 'V3 display power test compilation failed'}
foreach($case in @('hardware-refresh','shutdown-frame','shutdown-frame-timeout','shutdown-frame-restore','shutdown-frame-custom','shutdown-frame-custom-bad','shutdown-frame-generic','shutdown-frame-unpaired','shutdown-frame-wrong-role','startup-frame','startup-frame-input','startup-frame-spi-fail','idle-sleep-recover','idle-sleep-busy','idle-sleep-unsafe-park','idle-sleep-recovery-wave-fail','idle-sleep-newer-wake')){
    & $v3Power $case
    if($LASTEXITCODE -ne 0){throw "V3 display power sequence failed: $case"}
}
$portable=Join-Path $build 'uc8279-driver-test.exe'
& $Gcc @common "$repo/firmware/bringup/main/uc8279_driver.c" "$repo/firmware/bringup/tests/uc8279_driver_test.c" "$PSScriptRoot/workflow-fakes.c" -o $portable
if($LASTEXITCODE -ne 0){throw 'Portable UC8279 test compilation failed'}
& $portable
if($LASTEXITCODE -ne 0){throw 'Portable UC8279 tests failed'}
$ui=Join-Path $build 'record-ui-test.exe'
& $Gcc @common "$PSScriptRoot/record-ui-test.c" "$firmware/main/policy.c" "$firmware/main/record_ui.c" "$Idf/components/json/cJSON/cJSON.c" "$PSScriptRoot/workflow-fakes.c" -o $ui
if($LASTEXITCODE -ne 0){throw 'Recording UI compilation failed'}
& $ui
if($LASTEXITCODE -ne 0){throw 'Recording UI tests failed'}
$header=Join-Path $build 'status-bar-test.exe'
$statusSources=@("$PSScriptRoot/status-bar-test.c","$firmware/main/policy.c","$firmware/main/record_ui.c","$firmware/main/connection_feedback.c","$Idf/components/json/cJSON/cJSON.c","$PSScriptRoot/workflow-fakes.c")
& $Gcc @common @statusSources -o $header
if($LASTEXITCODE -ne 0){throw 'Status bar test compilation failed'}
& $header
if($LASTEXITCODE -ne 0){throw 'Status bar tests failed'}
$v3Header=Join-Path $build 'status-bar-v3-test.exe'
& $Gcc -DCB_BOARD_V3_NON_TOUCH=1 -DCB_TEST_EXPLORE_NO_NAV @common @v3Headers @statusSources @v3Qr @v3Ink -lz -o $v3Header
if($LASTEXITCODE -ne 0){throw 'V3 status bar test compilation failed'}
& $v3Header
if($LASTEXITCODE -ne 0){throw 'V3 status bar tests failed'}
Write-Output 'All display adapter, power-sequence and portable driver checks passed; no COM access or physical display acceptance.'
