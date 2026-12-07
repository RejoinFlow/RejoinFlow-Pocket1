param(
    [string]$IdfPath = 'D:\esp-idf\.espressif\v5.5.4\esp-idf',
    [string]$ToolsPath = 'C:\Espressif\tools',
    [switch]$StartupTrace,
    [ValidateSet("zh-CN", "en")][string]$UiLocale = "zh-CN",
    [string]$LanTlsOrigin = "",
    [string]$LanDialAddress = "",
    [string]$UiPython = "python",
    [ValidateSet("legacy", "v3-non-touch", "v3-non-touch-sd-nand")][string]$Board = "legacy",
    [switch]$KeyboardWriting
)
$ErrorActionPreference = 'Stop'
if ($KeyboardWriting -and $Board -ne 'v3-non-touch') {
    throw 'Keyboard writing requires -Board v3-non-touch'
}
if ($LanTlsOrigin -or $LanDialAddress) {
    $ip = $null
    if ($LanTlsOrigin -notmatch '^https://[a-zA-Z0-9.-]+(:[0-9]+)?$' -or
        -not [Net.IPAddress]::TryParse($LanDialAddress, [ref]$ip) -or
        $ip.AddressFamily -ne [Net.Sockets.AddressFamily]::InterNetwork -or $ip.ToString() -cne $LanDialAddress) {
        throw 'Supply an HTTPS authority and a canonical private IPv4 address together'
    }
    $octets = $ip.GetAddressBytes()
    if (-not ($octets[0] -eq 10 -or ($octets[0] -eq 172 -and $octets[1] -ge 16 -and $octets[1] -le 31) -or ($octets[0] -eq 192 -and $octets[1] -eq 168))) {
        throw 'A LAN route requires an RFC 1918 destination'
    }
}
$repoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$pythonEnv = Join-Path $ToolsPath 'python/v5.5.4/venv'
$pythonExe = Join-Path $pythonEnv 'Scripts/python.exe'
$idfScript = Join-Path $IdfPath 'tools/idf.py'
$xtensaBin = Join-Path $ToolsPath 'xtensa-esp-elf/esp-14.2.0_20260121/xtensa-esp-elf/bin'
$cmakeBin = Join-Path $ToolsPath 'cmake/3.30.2/bin'
$ninjaBin = Join-Path $ToolsPath 'ninja/1.12.1'
foreach ($required in @($pythonExe, $idfScript, (Join-Path $xtensaBin 'xtensa-esp32s3-elf-gcc.exe'), (Join-Path $cmakeBin 'cmake.exe'), (Join-Path $ninjaBin 'ninja.exe'))) {
    if (-not (Test-Path -LiteralPath $required -PathType Leaf)) { throw "Existing ESP-IDF tool missing: $required. This script installs nothing." }
}
& node (Join-Path $repoRoot 'scripts/generate-contract.mjs') --check
if ($LASTEXITCODE -ne 0) { throw 'Shared contract or board configuration is stale' }
$env:IDF_PATH = $IdfPath
$env:IDF_TOOLS_PATH = $ToolsPath
$env:IDF_PYTHON_ENV_PATH = $pythonEnv
$env:ESP_ROM_ELF_DIR = Join-Path $ToolsPath 'esp-rom-elfs/20241011'
$env:PATH = "$xtensaBin;$cmakeBin;$ninjaBin;$(Join-Path $pythonEnv 'Scripts');$env:PATH"
. (Join-Path $repoRoot 'scripts/build-storage.ps1')
$taskBuildStorage = Set-ContinueBuildStorage -ProjectRoot $repoRoot
$previousLocation = Get-Location
try {
$uiGenerator = Join-Path $PSScriptRoot 'tools/generate-ui.py'
$uiArguments = @($uiGenerator, '--locale', $UiLocale)
if ($UiLocale -eq 'en') { $uiArguments += @('--out', (Join-Path $PSScriptRoot 'build/ui/en')) }
& $UiPython @uiArguments
if ($LASTEXITCODE -ne 0) { throw 'Device UI generation failed; UiPython must have Pillow installed' }
& $UiPython @uiArguments --check
if ($LASTEXITCODE -ne 0) { throw 'Device UI resource check failed' }
$v3Board = $Board -ne 'legacy'
$boardValue = if ($v3Board) { 'ON' } else { 'OFF' }
$fixedNand = if ($Board -eq 'v3-non-touch-sd-nand') { 'ON' } else { 'OFF' }
$localeBuild = if ($v3Board) { "build/idf-$Board" } else { 'build/idf' }
if ($KeyboardWriting) { $localeBuild += '-writing' }
if ($UiLocale -eq 'en') { $localeBuild += '-en' }
$configArguments = @()
if ($v3Board) {
    $boardConfig = "$localeBuild/sdkconfig"
    $boardConfigPath = Join-Path $PSScriptRoot $boardConfig
    $sourceConfig = if (Test-Path -LiteralPath $boardConfigPath) { $boardConfigPath } else { Join-Path $PSScriptRoot 'sdkconfig.defaults' }
    $configText = [IO.File]::ReadAllText($sourceConfig)
    $stackConfig = $configText -replace '(?m)^(?:# )?CONFIG_ESP_MAIN_TASK_STACK_SIZE(?:=.*| is not set)\r?$', 'CONFIG_ESP_MAIN_TASK_STACK_SIZE=16384'
    if ($stackConfig -notmatch '(?m)^CONFIG_ESP_MAIN_TASK_STACK_SIZE=16384\r?$') { $stackConfig += "`nCONFIG_ESP_MAIN_TASK_STACK_SIZE=16384`n" }
    $rxWindow = [regex]::Match($stackConfig, '(?m)^CONFIG_ESP_WIFI_RX_BA_WIN=(\d+)\r?$')
    if ($Board -eq 'v3-non-touch' -and (!$rxWindow.Success -or [int]$rxWindow.Groups[1].Value -le 8)) {
        $rxSetting = 'CONFIG_ESP_WIFI_STATIC_RX_BUFFER_NUM=8'
        $rxPattern = '(?m)^(?:# )?CONFIG_ESP_WIFI_STATIC_RX_BUFFER_NUM(?:=.*| is not set)\r?$'
        if ($stackConfig -match $rxPattern) { $stackConfig = $stackConfig -replace $rxPattern, $rxSetting }
        else { $stackConfig += [char]10 + $rxSetting + [char]10 }
    }
    if ($KeyboardWriting) {
        $overrides = @{
            CONFIG_BT_NIMBLE_ROLE_CENTRAL = 'y'
            CONFIG_BT_NIMBLE_ROLE_OBSERVER = 'y'
            CONFIG_BT_NIMBLE_GATT_CLIENT = 'y'
            CONFIG_BT_NIMBLE_SECURITY_ENABLE = 'y'
            CONFIG_BT_NIMBLE_NVS_PERSIST = 'y'
            CONFIG_PARTITION_TABLE_CUSTOM_FILENAME = '"partitions-writing-bench.csv"'
        }
        foreach ($option in $overrides.Keys) {
            $pattern = "(?m)^(?:# )?$option(?:=.*| is not set)\r?$"
            $setting = "$option=$($overrides[$option])"
            if ($stackConfig -match $pattern) { $stackConfig = $stackConfig -replace $pattern, $setting }
            else { $stackConfig += "`n$setting`n" }
        }
    }
    if ($sourceConfig -ne $boardConfigPath -or $stackConfig -cne $configText) {
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($boardConfigPath)) | Out-Null
        [IO.File]::WriteAllText($boardConfigPath, $stackConfig)
    }
    $configArguments += "-DSDKCONFIG=$boardConfig"
}
    Set-Location -LiteralPath $PSScriptRoot
    $traceValue=if($StartupTrace){'ON'}else{'OFF'}
    $writingValue = if ($KeyboardWriting) { 'ON' } else { 'OFF' }
    & $pythonExe $idfScript -B $localeBuild "-DCB_BOARD_V3_NON_TOUCH=$boardValue" "-DCB_BOARD_V3_SD_NAND=$fixedNand" "-DCB_KEYBOARD_WRITING=$writingValue" "-DCB_STARTUP_TRACE=$traceValue" "-DCB_UI_LOCALE=$UiLocale" "-DCB_LAN_TLS_ORIGIN=$LanTlsOrigin" "-DCB_LAN_DIAL_ADDRESS=$LanDialAddress" @configArguments build
    if ($LASTEXITCODE -ne 0) { throw 'ESP-IDF continue-board compilation failed' }
    $memoryReport = & $pythonExe -m esp_idf_size --format json "$localeBuild/continue_board.map"
    if ($LASTEXITCODE -ne 0) { throw 'ESP-IDF memory report failed' }
    [IO.File]::WriteAllText((Join-Path $PSScriptRoot "$localeBuild/memory-size.json"), ($memoryReport -join "`n"))
    & node (Join-Path $repoRoot 'scripts/check-board-memory.mjs') "$localeBuild/memory-size.json" --ble
    if ($LASTEXITCODE -ne 0) { throw 'Insufficient internal RAM for runtime tasks' }

} finally {
    Restore-ContinueBuildStorage $taskBuildStorage
    Set-Location -LiteralPath $previousLocation.Path
}
