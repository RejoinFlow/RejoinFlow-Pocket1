param([string]$Gcc='C:/msys64/ucrt64/bin/gcc.exe',[string]$Idf='D:/esp-idf/.espressif/v5.5.4/esp-idf')
$ErrorActionPreference='Stop'
$fw=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$repo=[IO.Path]::GetFullPath((Join-Path $fw '../..'))
$build=Join-Path $fw 'build/host'
[IO.Directory]::CreateDirectory($build)|Out-Null
$common=@('-std=c17','-Wall','-Wextra','-Werror',"-I$PSScriptRoot/stubs","-I$PSScriptRoot/network-stubs","-I$PSScriptRoot/media-stubs","-I$fw/main","-I$repo/firmware/bringup/main","-I$repo/firmware/hardware-test/main","-I$Idf/components/json/cJSON","-I$fw/components/littlefs")
& $Gcc @common "$PSScriptRoot/action-gesture-test.c" -o "$build/action-gesture-test.exe"
if($LASTEXITCODE -ne 0){throw 'Action gesture compilation failed'}
& "$build/action-gesture-test.exe"
if($LASTEXITCODE -ne 0){throw 'Action gesture failed'}
& $Gcc @common "$PSScriptRoot/action-dictation-test.c" "$fw/main/action_dictation.c" "$Idf/components/json/cJSON/cJSON.c" -o "$build/action-dictation-test.exe"
if($LASTEXITCODE -ne 0){throw 'Action dictation compilation failed'}
& "$build/action-dictation-test.exe"
if($LASTEXITCODE -ne 0){throw 'Action dictation failed'}
& $Gcc @common '-DCB_BOARD_V3_NON_TOUCH=1' "$PSScriptRoot/action-dictation-test.c" "$fw/main/action_dictation.c" "$Idf/components/json/cJSON/cJSON.c" -o "$build/action-dictation-v3-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 Action dictation compilation failed'}
& "$build/action-dictation-v3-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 Action dictation failed'}
& $Gcc @common "$PSScriptRoot/device-tools-test.c" "$Idf/components/json/cJSON/cJSON.c" -lm -o "$build/device-tools-test.exe"
if($LASTEXITCODE -ne 0){throw 'Device tools compilation failed'}
& "$build/device-tools-test.exe"
if($LASTEXITCODE -ne 0){throw 'Device tools test failed'}
& $Gcc @common '-DCB_BOARD_V3_NON_TOUCH=1' "$PSScriptRoot/device-tools-test.c" "$Idf/components/json/cJSON/cJSON.c" -lm -o "$build/device-tools-v3-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 device tools compilation failed'}
& "$build/device-tools-v3-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 device tools test failed'}
& $Gcc @common "$PSScriptRoot/recorder-test.c" "$fw/main/policy.c" -o "$build/recorder-test.exe"
if($LASTEXITCODE -ne 0){throw 'Recorder bridge compilation failed'}
& "$build/recorder-test.exe"
if($LASTEXITCODE -ne 0){throw 'Recorder bridge test failed'}
& $Gcc @common '-DCB_BOARD_V3_NON_TOUCH=1' "$PSScriptRoot/recorder-test.c" "$fw/main/policy.c" -o "$build/recorder-v3-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 recorder bridge compilation failed'}
& "$build/recorder-v3-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 recorder bridge test failed'}
& $Gcc @common "$PSScriptRoot/media-test.c" "$fw/components/littlefs/lfs.c" "$fw/components/littlefs/lfs_util.c" "$Idf/components/json/cJSON/cJSON.c" -o "$build/media-test.exe"
if($LASTEXITCODE -ne 0){throw 'Media test compilation failed'}
foreach($case in @('blank','nonblank')){& "$build/media-test.exe" $case;if($LASTEXITCODE -ne 0){throw "Media test failed: $case"}}
& $Gcc @common "$PSScriptRoot/capture-routing-test.c" "$fw/main/policy.c" "$fw/components/littlefs/lfs.c" "$fw/components/littlefs/lfs_util.c" "$Idf/components/json/cJSON/cJSON.c" -lbcrypt -lcrypt32 -o "$build/capture-routing-test.exe"
if($LASTEXITCODE -ne 0){throw 'Capture routing test compilation failed'}
& "$build/capture-routing-test.exe"
if($LASTEXITCODE -ne 0){throw 'Capture routing test failed'}
& $Gcc "-I$PSScriptRoot/card-stubs" '-DCB_BOARD_V3_NON_TOUCH=1' @common "$PSScriptRoot/card-audio-test.c" "$fw/main/reading_context.c" "$fw/main/protocol.c" "$fw/main/policy.c" "$PSScriptRoot/host_runtime.c" "$Idf/components/json/cJSON/cJSON.c" -lbcrypt -lcrypt32 -o "$build/card-audio-test.exe"
if($LASTEXITCODE -ne 0){throw 'TF test compilation failed'}
& "$build/card-audio-test.exe"
if($LASTEXITCODE -ne 0){throw 'TF test failed'}
& $Gcc @common "$PSScriptRoot/flash-audio-test.c" "$fw/main/card_audio.c" "$fw/main/reading_context.c" "$fw/main/protocol.c" "$fw/main/policy.c" "$fw/components/littlefs/lfs.c" "$fw/components/littlefs/lfs_util.c" "$PSScriptRoot/host_runtime.c" "$Idf/components/json/cJSON/cJSON.c" -lbcrypt -lcrypt32 -o "$build/flash-audio-test.exe"
if($LASTEXITCODE -ne 0){throw 'Flash audio compilation failed'}
& "$build/flash-audio-test.exe" (Join-Path $build ("flash-audio-"+[guid]::NewGuid().ToString('N')+".bin"))
if($LASTEXITCODE -ne 0){throw 'Flash audio recovery failed'}

& $Gcc @common "$PSScriptRoot/book-decoder-test.c" "$fw/main/book_decoder.c" "$PSScriptRoot/tinfl-host.c" -lz -o "$build/book-decoder-test.exe"
if($LASTEXITCODE -ne 0){throw 'Book decoder compilation failed'}
& "$build/book-decoder-test.exe"
if($LASTEXITCODE -ne 0){throw 'Book decoder test failed'}

$booksSources=@("$PSScriptRoot/books-test.c","$PSScriptRoot/raw-book-hooks.c","$fw/main/reading_context.c",
    "$fw/main/nearby_media.c","$fw/main/nearby_protocol.c","$repo/firmware/bringup/main/key_state.c",
    "$fw/main/book_decoder.c","$PSScriptRoot/tinfl-host.c","$fw/main/navigation.c","$fw/main/item_menu.c",
    "$fw/main/protocol.c","$fw/main/policy.c","$PSScriptRoot/host_runtime.c","$Idf/components/json/cJSON/cJSON.c")
& $Gcc -DCB_TEST_LOCKS @common @booksSources -lbcrypt -lcrypt32 -lz -o "$build/books-test.exe"
if($LASTEXITCODE -ne 0){throw 'Reading test compilation failed'}
& "$build/books-test.exe"
if($LASTEXITCODE -ne 0){throw 'Reading test failed'}
& $Gcc -DCB_TEST_LOCKS -DCB_BOARD_V3_NON_TOUCH=1 @common @booksSources -lbcrypt -lcrypt32 -lz -o "$build/books-v3-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 marker-open test compilation failed'}
& "$build/books-v3-test.exe" marker-open
if($LASTEXITCODE -ne 0){throw 'V3 marker-open test failed'}
& "$build/books-v3-test.exe" home-book
if($LASTEXITCODE -ne 0){throw 'V3 recent book dashboard test failed'}
& "$build/books-v3-test.exe" page-text-recovery
if($LASTEXITCODE -ne 0){throw 'V3 verified book page recovery failed'}

& $Gcc "-I$PSScriptRoot/power-idle-stubs" @common "$PSScriptRoot/power-idle-test.c" "$Idf/components/json/cJSON/cJSON.c" -o "$build/power-idle-test.exe"
if($LASTEXITCODE -ne 0){throw 'Power-idle test compilation failed'}
& "$build/power-idle-test.exe"
if($LASTEXITCODE -ne 0){throw 'Power-idle test failed'}
& $Gcc "-I$PSScriptRoot/power-idle-stubs" @common '-DCB_BOARD_V3_NON_TOUCH=1' "$PSScriptRoot/power-idle-test.c" "$Idf/components/json/cJSON/cJSON.c" -o "$build/power-idle-v3-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 power-idle compilation failed'}
& "$build/power-idle-v3-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 power-idle test failed'}

& $Gcc @common "-I$repo/firmware/hardware-test/tests/stubs" "$PSScriptRoot/shared-spi-test.c" -o "$build/shared-spi-test.exe"
if($LASTEXITCODE -ne 0){throw 'Shared SPI test compilation failed'}
& "$build/shared-spi-test.exe"
if($LASTEXITCODE -ne 0){throw 'Shared SPI test failed'}
& $Gcc @common '-DCB_BOARD_V3_NON_TOUCH=1' "-I$repo/firmware/hardware-test/tests/stubs" "$PSScriptRoot/shared-spi-test.c" -o "$build/shared-spi-v3-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 Shared SPI compilation failed'}
& "$build/shared-spi-v3-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 Shared SPI test failed'}
foreach($profile in @('CB_TEST_REMOVABLE_SD','CB_BOARD_V3_SD_NAND')){
 $spiStorage=Join-Path $build "spi-storage-$profile.exe"
 & $Gcc "-I$PSScriptRoot/storage-spi-stubs" @common '-DCB_BOARD_V3_NON_TOUCH=1' "-D$profile=1" "-I$repo/firmware/hardware-test/tests/stubs" "$PSScriptRoot/shared-spi-test.c" -o $spiStorage
 if($LASTEXITCODE -ne 0){throw "SPI storage compilation failed for $profile"}
 & $spiStorage
 if($LASTEXITCODE -ne 0){throw "SPI storage test failed for $profile"}
}

& $Gcc "-I$PSScriptRoot/storage-spi-stubs" @common "$PSScriptRoot/tf-disk-reserve-test.c" -o "$build/tf-disk-reserve-test.exe"
if($LASTEXITCODE -ne 0){throw 'TF DMA reserve test compilation failed'}
& "$build/tf-disk-reserve-test.exe"
if($LASTEXITCODE -ne 0){throw 'TF DMA reserve test failed'}

& "$PSScriptRoot/run-spi-dma-host.ps1" -Gcc $Gcc -Idf $Idf
if($LASTEXITCODE -ne 0){throw 'SPI DMA setup test failed'}

& $Gcc "-I$PSScriptRoot/key-wakeup-stubs" @common "$PSScriptRoot/key-wakeup-test.c" -o "$build/key-wakeup-test.exe"
if($LASTEXITCODE -ne 0){throw 'Key-wakeup test compilation failed'}
& "$build/key-wakeup-test.exe"
if($LASTEXITCODE -ne 0){throw 'Key-wakeup test failed'}
& "$PSScriptRoot/run-key-scanner-host.ps1" -Gcc $Gcc -Idf $Idf
if($LASTEXITCODE -ne 0){throw 'Key scanner adapter test failed'}
