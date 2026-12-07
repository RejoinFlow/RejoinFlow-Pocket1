param([string]$Gcc='C:/msys64/ucrt64/bin/gcc.exe',[string]$Idf='D:/esp-idf/.espressif/v5.5.4/esp-idf')
$ErrorActionPreference='Stop'
$fw=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$repo=[IO.Path]::GetFullPath((Join-Path $fw '../..'))
$build=Join-Path $fw 'build/host'
[IO.Directory]::CreateDirectory($build)|Out-Null
$common=@('-std=c17','-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',"-I$PSScriptRoot/network-stubs","-I$PSScriptRoot/stubs","-I$PSScriptRoot/live-stubs","-I$PSScriptRoot/media-stubs","-I$fw/main","-I$repo/firmware/hardware-test/main","-I$repo/firmware/bringup/main","-I$Idf/components/json/cJSON")
$sources=@("$PSScriptRoot/handoff-navigation-test.c","$PSScriptRoot/tinfl-host.c","$fw/main/policy.c","$fw/main/item_menu.c","$repo/firmware/bringup/main/key_state.c","$Idf/components/json/cJSON/cJSON.c")
& $Gcc @common @sources -lbcrypt -lcrypt32 -o "$build/handoff-navigation-test.exe"
if($LASTEXITCODE){throw 'Handoff dispatch tests compilation failed'}
foreach($case in @('resume-home','resume-detail','resume-native','recover-preview','recover-confirm','oc-new','recording-back')){
 & "$build/handoff-navigation-test.exe" $case
 if($LASTEXITCODE){throw "One-press resume test failed: $case"}
 Write-Output "PASS one-press resume: $case"
}
foreach($case in @('overlay','loading','long-exit','failure','menu','home-feed','stale','stale-new','back','cancel-fallback','empty','foreign','frame-retry','targets','late-page','completed','result-deadline','task-preheat','projection-preheat','local-projection-preheat','spark-preheat','prefix-preheat','preheat-cooldown','scope','home-open','home-settings','home-busy','home-pending','home-unreadable','home-no-detail','home-eight','home-seven','home-books','home-books-no-original','home-overlay','home-pixels','home-input','home-pause','home-storage','home-six-long','home-missing','home-exact','home-task-read','home-long','home-back','home-standby')){
 & "$build/handoff-navigation-test.exe" $case
 if($LASTEXITCODE){throw "Handoff dispatch test failed: $case"}
}
$v3=Join-Path $build 'handoff-navigation-v3-test.exe'
$qr=Join-Path $fw 'components/qrcodegen'
& $Gcc -DCB_BOARD_V3_NON_TOUCH=1 "-I$qr" @common @sources "$repo/firmware/bringup/main/uc8279_driver.c" "$fw/main/book_decoder.c" "$fw/main/phone_qr.c" "$qr/qrcodegen.c" -lbcrypt -lcrypt32 -o $v3
if($LASTEXITCODE){throw 'V3 Home navigation test compilation failed'}
foreach($case in @('v3-home-dashboard-routes','v3-power-content','v3-power-home-remap','v3-power-guards','v3-power-saving-spark-back','v3-home-multifunction','v3-home-settings-books','v3-quick-menu-rapid','v3-upload-policy','v3-sync-count','v3-settings-cursor','v3-settings-cursor-original','v3-home-diagnostics','v3-home-key-guide','v3-detail-menu','resume-native','oc-new','oc-history','kanshan-cached-open','recording-back')){
 & $v3 $case
 if($LASTEXITCODE){throw "V3 Home navigation test failed: $case"}
 Write-Output "PASS V3 navigation: $case"
}
