# Process-only build caches. Never changes Windows user/machine environment.
function Set-ContinueBuildStorage {
    param([Parameter(Mandatory=$true)][string]$ProjectRoot)
    $taskRoot = [IO.Path]::GetFullPath($ProjectRoot)
    if (-not (Test-Path -LiteralPath (Join-Path $taskRoot 'firmware/continue-board/CMakeLists.txt'))) { throw 'Expected the Pocket1 repository root' }
    $taskStorageRoot = Join-Path $taskRoot '.toolchains/build-storage'
    $taskPaths = @{
        TEMP = (Join-Path $taskStorageRoot 'tmp')
        TMP = (Join-Path $taskStorageRoot 'tmp')
        TMPDIR = (Join-Path $taskStorageRoot 'tmp')
        npm_config_cache = (Join-Path $taskStorageRoot 'npm-cache')
        PIP_CACHE_DIR = (Join-Path $taskStorageRoot 'pip-cache')
        PYINSTALLER_CONFIG_DIR = (Join-Path $taskStorageRoot 'pyinstaller-cache')
    }
    foreach ($taskPath in $taskPaths.Values) { New-Item -ItemType Directory -Path $taskPath -Force | Out-Null }
    $taskPrevious = @{}
    foreach ($taskName in $taskPaths.Keys) {
        $taskPrevious[$taskName] = [Environment]::GetEnvironmentVariable($taskName, 'Process')
        [Environment]::SetEnvironmentVariable($taskName, $taskPaths[$taskName], 'Process')
    }
    return [pscustomobject]@{ Root = $taskStorageRoot; Previous = $taskPrevious }
}
function Restore-ContinueBuildStorage {
    param([AllowNull()]$State)
    if ($null -eq $State) { return }
    foreach ($taskName in $State.Previous.Keys) {
        [Environment]::SetEnvironmentVariable($taskName, $State.Previous[$taskName], 'Process')
    }
}
