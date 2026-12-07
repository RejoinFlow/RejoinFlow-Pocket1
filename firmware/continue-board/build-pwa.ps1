param(
 [string]$IdfPath='D:/esp-idf/.espressif/v5.5.4/esp-idf',
 [string]$ToolsPath='C:/Espressif/tools',
 [switch]$Ota,
 [ValidateSet('legacy','v3-non-touch','v3-non-touch-sd-nand')][string]$Board='legacy',
 [string]$BuildDirectory='',
 [switch]$StartupTrace
)
$ErrorActionPreference='Stop'
if($BuildDirectory -and $BuildDirectory -notmatch '^(?:[A-Z]:[\\/]|[\\/]{2}[^\\/]+[\\/][^\\/]+)'){
 throw 'BuildDirectory must be an absolute path'
}
$fw=$PSScriptRoot
$repo=[IO.Path]::GetFullPath((Join-Path $fw '../..'))
$pyEnv=Join-Path $ToolsPath 'python/v5.5.4/venv'
$python=Join-Path $pyEnv 'Scripts/python.exe'
$xtensa=Join-Path $ToolsPath 'xtensa-esp-elf/esp-14.2.0_20260121/xtensa-esp-elf/bin'
$cmake=Join-Path $ToolsPath 'cmake/3.30.2/bin'
$ninja=Join-Path $ToolsPath 'ninja/1.12.1'
foreach($file in @($python,"$IdfPath/tools/idf.py","$xtensa/xtensa-esp32s3-elf-gcc.exe","$cmake/cmake.exe","$ninja/ninja.exe")){
 if(!(Test-Path -LiteralPath $file -PathType Leaf)){throw "Existing build tool missing: $file. Nothing is installed automatically."}
}
& node "$repo/scripts/generate-contract.mjs" --check
if($LASTEXITCODE -ne 0){throw 'Shared contract is stale'}
$env:IDF_PATH=$IdfPath;$env:IDF_TOOLS_PATH=$ToolsPath;$env:IDF_PYTHON_ENV_PATH=$pyEnv
$env:ESP_ROM_ELF_DIR=Join-Path $ToolsPath 'esp-rom-elfs/20241011'
$env:PATH="$xtensa;$cmake;$ninja;$(Join-Path $pyEnv 'Scripts');$env:PATH"
New-Item -ItemType Directory -Force -Path (Join-Path $fw 'build')|Out-Null
$build=if($Ota){'build/idf-ota'}else{'build/idf-pwa'}
$configName=if($Ota){'ota-sdkconfig'}else{'pwa-sdkconfig'}
$v3Board=$Board -ne 'legacy'
$boardValue=if($v3Board){'ON'}else{'OFF'}
$fixedNand=if($Board -eq 'v3-non-touch-sd-nand'){'ON'}else{'OFF'}
if($v3Board){
 $build+='-'+$Board
 $configName+='-'+$Board
}
$configFile='build/'+$configName
$cfg=Join-Path $fw $configFile
$output=Join-Path $fw $build
if($BuildDirectory){
 $output=[IO.Path]::GetFullPath($BuildDirectory)
 New-Item -ItemType Directory -Force -Path $output|Out-Null
 $build=$output
 $configFile=Join-Path $output $configName
 $cfg=$configFile
}
$source=Join-Path $fw 'sdkconfig';if(!(Test-Path -LiteralPath $source)){$source=Join-Path $fw 'sdkconfig.defaults'}
$text=[IO.File]::ReadAllText($source)
$set=@{CONFIG_COMPILER_OPTIMIZATION_DEBUG='n';CONFIG_COMPILER_OPTIMIZATION_SIZE='y';CONFIG_BT_ENABLED='y';CONFIG_BT_NIMBLE_ENABLED='y';CONFIG_BT_BLUEDROID_ENABLED='n';CONFIG_BT_NIMBLE_ROLE_CENTRAL='n';CONFIG_BT_NIMBLE_ROLE_OBSERVER='n';CONFIG_BT_NIMBLE_MAX_CONNECTIONS='1';CONFIG_BT_NIMBLE_ATT_PREFERRED_MTU='517';CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_INTERNAL='n';CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL='y';CONFIG_BT_NIMBLE_SECURITY_ENABLE='n';CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE='6144'}
$set['CONFIG_BT_CTRL_BLE_MAX_ACT']='2'
$rxWindow=[regex]::Match($text,'(?m)^CONFIG_ESP_WIFI_RX_BA_WIN=(\d+)\r?$')
if($Board -eq 'v3-non-touch' -and (!$rxWindow.Success -or [int]$rxWindow.Groups[1].Value -le 8)){
 # Leave internal DMA headroom for SPI/TF. Eight RX buffers still exceed the six-frame BA window.
 $set['CONFIG_ESP_WIFI_STATIC_RX_BUFFER_NUM']='8'
}
if($v3Board){
 $set['CONFIG_ESP_MAIN_TASK_STACK_SIZE']='16384'
 if($Ota){
  # Keep release assertions active without the verbose strings that exceed the V3 OTA slot.
  $set['CONFIG_COMPILER_OPTIMIZATION_ASSERTIONS_ENABLE']='n'
  $set['CONFIG_COMPILER_OPTIMIZATION_ASSERTIONS_SILENT']='y'
  $set['CONFIG_COMPILER_OPTIMIZATION_ASSERTIONS_DISABLE']='n'
  # The board makes outbound TLS connections. On-device provisioning uses BLE or HTTP.
  $set['CONFIG_MBEDTLS_TLS_SERVER_AND_CLIENT']='n'
  $set['CONFIG_MBEDTLS_TLS_CLIENT_ONLY']='y'
 }
}
$set['CONFIG_PARTITION_TABLE_CUSTOM_FILENAME']=if($Ota){'"partitions-ota.csv"'}else{'"partitions.csv"'}
$set['CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE']=if($Ota){'y'}else{'n'}
foreach($key in $set.Keys){$pattern='(?m)^(?:# )?'+[regex]::Escape($key)+'(?:=.*| is not set)\r?\n';$text=[regex]::Replace($text,$pattern,'');$text+="`n$key=$($set[$key])`n"}
[IO.File]::WriteAllText($cfg,$text)
$previous=Get-Location
try{
 Set-Location -LiteralPath $fw
 & $python "$IdfPath/tools/idf.py" -B $build "-DSDKCONFIG=$configFile" "-DCB_BOARD_V3_NON_TOUCH=$boardValue" "-DCB_BOARD_V3_SD_NAND=$fixedNand" "-DCB_STARTUP_TRACE=$StartupTrace" build
 if($LASTEXITCODE -ne 0){throw 'PWA firmware build failed'}
 $report=& $python -m esp_idf_size --format json (Join-Path $output 'continue_board.map')
 if($LASTEXITCODE -ne 0){throw 'Memory report failed'}
 $mem=Join-Path $output 'memory-size.json'
 [IO.File]::WriteAllText($mem,($report -join "`n"))
 & node "$repo/scripts/check-board-memory.mjs" $mem --ble
 if($LASTEXITCODE -ne 0){throw 'Board memory floor failed'}
}finally{Set-Location -LiteralPath $previous.Path}
