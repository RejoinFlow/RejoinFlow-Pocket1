param(
    [string]$Gcc = 'C:/msys64/ucrt64/bin/gcc.exe',
    [string]$Idf = 'D:/esp-idf/.espressif/v5.5.4/esp-idf',
    [string]$CMake = 'cmake'
)
$ErrorActionPreference = 'Stop'
$firmware = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$source = [IO.Path]::GetFullPath((Join-Path $Idf 'components/esp_driver_spi/src/gpspi/spi_master.c'))
$work = Join-Path ([IO.Path]::GetTempPath()) ('continue-spi-dma-host-' + [guid]::NewGuid().ToString('N'))
$generator = Join-Path $work 'generate.cmake'
$patched = Join-Path $work 'spi_master.c'
$fixtureHeader = Join-Path $work 'spi-dma-setup-under-test.h'
$executable = Join-Path $work 'spi-dma-setup-test.exe'

[IO.Directory]::CreateDirectory($work) | Out-Null
try {
    $script = @'
include("${CB_TEST_PATCH}")
cb_patch_spi_dma_setup("${CB_TEST_SOURCE}" "${CB_TEST_OUTPUT}")
'@
    [IO.File]::WriteAllText($generator, $script)
    & $CMake "-DCB_TEST_PATCH=$firmware/cmake/spi-dma-setup.cmake" "-DCB_TEST_SOURCE=$source" "-DCB_TEST_OUTPUT=$patched" -P $generator
    if ($LASTEXITCODE -ne 0) { throw 'SPI DMA patch generation failed' }

    $driver = [IO.File]::ReadAllText($patched)
    $start = $driver.IndexOf('static SPI_MASTER_ISR_ATTR esp_err_t setup_priv_desc(', [StringComparison]::Ordinal)
    if ($start -lt 0) { throw 'Generated SPI DMA setup function was not found' }
    $end = $driver.IndexOf('esp_err_t SPI_MASTER_ATTR spi_device_queue_trans(', $start, [StringComparison]::Ordinal)
    if ($end -lt 0) { throw 'Generated SPI DMA setup function did not have the expected boundary' }
    [IO.File]::WriteAllText($fixtureHeader, $driver.Substring($start, $end - $start))

    & $Gcc '-std=c17' '-Wall' '-Wextra' '-Werror' "-I$work" "$PSScriptRoot/spi-dma-setup-test.c" -o $executable
    if ($LASTEXITCODE -ne 0) { throw 'SPI DMA setup fixture compilation failed' }
    & $executable
    if ($LASTEXITCODE -ne 0) { throw 'SPI DMA setup fixture failed' }
} finally {
    foreach ($path in @($generator, $patched, $fixtureHeader, $executable)) {
        [IO.File]::Delete($path)
    }
    [IO.Directory]::Delete($work)
}
