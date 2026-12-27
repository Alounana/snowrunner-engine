$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$dirs = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'zig_dirs.json') -Raw | ConvertFrom-Json

# Zig cc runs during the assembly audit, before build.ps1 starts.
$tempDir = Join-Path $root $dirs.temp
$globalCache = Join-Path $root $dirs.global_cache
$localCache = Join-Path $root $dirs.local_cache
foreach ($dir in @($tempDir, $globalCache, $localCache)) {
    [System.IO.Directory]::CreateDirectory($dir) | Out-Null
}

$env:TMP = $tempDir
$env:TEMP = $tempDir
$env:TMPDIR = $tempDir
$env:ZIG_GLOBAL_CACHE_DIR = $globalCache
$env:ZIG_LOCAL_CACHE_DIR = $localCache
