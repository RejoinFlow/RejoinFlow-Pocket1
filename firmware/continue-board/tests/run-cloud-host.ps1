param([string]$Gcc='C:/msys64/ucrt64/bin/gcc.exe',[string]$Idf='D:/esp-idf/.espressif/v5.5.4/esp-idf')
$ErrorActionPreference='Stop'
$fw=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$repo=[IO.Path]::GetFullPath((Join-Path $fw '../..'))
$build=Join-Path $fw 'build/host'
[IO.Directory]::CreateDirectory($build)|Out-Null
$common=@('-std=c17','-Wall','-Wextra','-Werror',"-I$PSScriptRoot/network-stubs","-I$PSScriptRoot/stubs","-I$fw/main","-I$repo/firmware/hardware-test/main","-I$Idf/components/json/cJSON")
& $Gcc @common "$PSScriptRoot/ws-incremental-read-test.c" -o "$build/ws-incremental-read-test.exe"
if($LASTEXITCODE){throw 'WebSocket incremental read compilation failed'}
& "$build/ws-incremental-read-test.exe"
if($LASTEXITCODE){throw 'WebSocket incremental read regression failed'}
& $Gcc "-I$PSScriptRoot/live-stubs" @common "$PSScriptRoot/frame-fetch-test.c" "$fw/main/policy.c" "$Idf/components/json/cJSON/cJSON.c" -o "$build/frame-fetch-test.exe"
if($LASTEXITCODE){throw 'Frame fetch compilation failed'}
& "$build/frame-fetch-test.exe"
if($LASTEXITCODE){throw 'Frame fetch admission regression failed'}
& $Gcc "-I$PSScriptRoot/live-stubs" @common "$PSScriptRoot/radio-quiesce-test.c" "$fw/main/radio_quiesce.c" -o "$build/radio-quiesce-test.exe"
if($LASTEXITCODE -ne 0){throw 'Radio admission compilation failed'}
& "$build/radio-quiesce-test.exe"
if($LASTEXITCODE -ne 0){throw 'Radio admission tests failed'}
& $Gcc @common "$PSScriptRoot/live-queue-test.c" "$fw/main/live_queue.c" -o "$build/live-queue-test.exe"
if($LASTEXITCODE -ne 0){throw 'Live queue compilation failed'}
& "$build/live-queue-test.exe"
if($LASTEXITCODE -ne 0){throw 'Live queue test failed'}
& $Gcc @common "$PSScriptRoot/cloud-config-test.c" "$fw/main/policy.c" "$Idf/components/json/cJSON/cJSON.c" -lbcrypt -o "$build/cloud-config-test.exe"
if($LASTEXITCODE -ne 0){throw 'Cloud configuration compilation failed'}
& "$build/cloud-config-test.exe"
if($LASTEXITCODE -ne 0){throw 'Cloud configuration test failed'}
& $Gcc "-I$PSScriptRoot/live-stubs" @common "$PSScriptRoot/tls-session-test.c" -o "$build/tls-session-test.exe"
if($LASTEXITCODE -ne 0){throw 'TLS cache compilation failed'}
& "$build/tls-session-test.exe"
if($LASTEXITCODE -ne 0){throw 'TLS session test failed'}
& $Gcc "-I$PSScriptRoot/dial-stubs" "-I$PSScriptRoot/live-stubs" @common "$PSScriptRoot/cloud-dial-test.c" "$Idf/components/json/cJSON/cJSON.c" -lws2_32 -o "$build/cloud-dial-test.exe"
if($LASTEXITCODE -ne 0){throw 'Cloud dial compilation failed'}
& "$build/cloud-dial-test.exe"
if($LASTEXITCODE -ne 0){throw 'TLS cache test failed'}
& $Gcc "-I$PSScriptRoot/live-stubs" @common "$PSScriptRoot/live-pcm-test.c" "$fw/main/text_card.c" "$fw/main/mindshell_choice.c" "$fw/main/live_queue.c" "$fw/main/reading_context.c" "$fw/main/policy.c" "$Idf/components/json/cJSON/cJSON.c" -lbcrypt -lcrypt32 -o "$build/live-pcm-test.exe"
if($LASTEXITCODE -ne 0){throw 'Live PCM module compilation failed'}
& "$build/live-pcm-test.exe"
if($LASTEXITCODE -ne 0){throw 'Live PCM host tests failed'}
& $Gcc -DCB_BOARD_V3_NON_TOUCH=1 "-I$PSScriptRoot/live-stubs" @common "$PSScriptRoot/live-pcm-test.c" "$fw/main/text_card.c" "$fw/main/mindshell_choice.c" "$fw/main/live_queue.c" "$fw/main/reading_context.c" "$fw/main/policy.c" "$Idf/components/json/cJSON/cJSON.c" -lbcrypt -lcrypt32 -o "$build/live-pcm-v3-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 Live PCM fixture compilation failed'}
& "$build/live-pcm-v3-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 Live PCM host tests failed'}

& $Gcc -DCB_UI_LOCALE_EN=1 @common "$PSScriptRoot/mindshell-choice-test.c" "$fw/main/mindshell_choice.c" "$fw/main/text_card.c" "$fw/main/policy.c" "$Idf/components/json/cJSON/cJSON.c" -o "$build/mindshell-choice-test.exe"
if($LASTEXITCODE -ne 0){throw 'MindShell choice compilation failed'}
& "$build/mindshell-choice-test.exe"
if($LASTEXITCODE -ne 0){throw 'MindShell choice test failed'}

& $Gcc @common "$PSScriptRoot/cloud-events-test.c" "$fw/main/policy.c" "$Idf/components/json/cJSON/cJSON.c" -o "$build/cloud-events-test.exe"
if($LASTEXITCODE -ne 0){throw 'Cloud events compilation failed'}
& "$build/cloud-events-test.exe"
if($LASTEXITCODE -ne 0){throw 'Cloud events test failed'}

& $Gcc "-I$PSScriptRoot/http-stubs" "-I$PSScriptRoot/live-stubs" @common "$PSScriptRoot/cloud-http-priority-test.c" "$fw/main/policy.c" "$Idf/components/json/cJSON/cJSON.c" -o "$build/cloud-http-priority-test.exe"
if($LASTEXITCODE -ne 0){throw 'HTTP priority compilation failed'}
& "$build/cloud-http-priority-test.exe"
if($LASTEXITCODE -ne 0){throw 'HTTP priority regression failed'}
& $Gcc -DCB_BOARD_V3_NON_TOUCH=1 "-I$PSScriptRoot/http-stubs" "-I$PSScriptRoot/live-stubs" @common "$PSScriptRoot/cloud-http-priority-test.c" "$fw/main/policy.c" "$Idf/components/json/cJSON/cJSON.c" -o "$build/cloud-http-priority-v3-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 HTTP priority compilation failed'}
& "$build/cloud-http-priority-v3-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 HTTP priority regression failed'}

& $Gcc "-I$PSScriptRoot/live-stubs" @common "$PSScriptRoot/tls-upgrade-test.c" "$fw/main/tls_upgrade.c" -o "$build/tls-upgrade-test.exe"
if($LASTEXITCODE -ne 0){throw 'TLS upgrade compilation failed'}
& "$build/tls-upgrade-test.exe"
if($LASTEXITCODE -ne 0){throw 'TLS upgrade tests failed'}

& $Gcc @common "$PSScriptRoot/text-card-test.c" "$fw/main/text_card.c" "$Idf/components/json/cJSON/cJSON.c" -o "$build/text-card-test.exe"
if($LASTEXITCODE -ne 0){throw 'Native text renderer compilation failed'}
& "$build/text-card-test.exe"
if($LASTEXITCODE -ne 0){throw 'Native text renderer regression failed'}
& $Gcc -DCB_BOARD_V3_NON_TOUCH=1 @common "$PSScriptRoot/text-card-test.c" "$fw/main/text_card.c" "$Idf/components/json/cJSON/cJSON.c" -o "$build/text-card-v3-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 native text renderer compilation failed'}
& "$build/text-card-v3-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 native text renderer regression failed'}

& $Gcc @common "$PSScriptRoot/upload-audio-proof-test.c" "$fw/main/policy.c" "$Idf/components/json/cJSON/cJSON.c" -o "$build/upload-audio-proof-test.exe"
if($LASTEXITCODE -ne 0){throw 'Original audio proof compilation failed'}
& "$build/upload-audio-proof-test.exe"
if($LASTEXITCODE -ne 0){throw 'Original audio proof regression failed'}

& $Gcc @common "$PSScriptRoot/text-card-memory-test.c" "$Idf/components/json/cJSON/cJSON.c" -o "$build/text-card-memory-test.exe"
if($LASTEXITCODE -ne 0){throw 'Glyph memory test compilation failed'}
& "$build/text-card-memory-test.exe"
if($LASTEXITCODE -ne 0){throw 'Glyph memory tests failed'}

& $Gcc @common '-DCB_BOARD_V3_NON_TOUCH=1' '-ffunction-sections' '-fdata-sections' '-Wl,--gc-sections' "$PSScriptRoot/reader-typography-sync-test.c" "$fw/main/policy.c" "$Idf/components/json/cJSON/cJSON.c" -o "$build/reader-typography-sync-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 reader settings compilation failed'}
& "$build/reader-typography-sync-test.exe"
if($LASTEXITCODE -ne 0){throw 'V3 reader settings regression failed'}
