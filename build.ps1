$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'tools\powershell_compat.ps1')
Push-Location $PSScriptRoot
try {
    & (Join-Path $PSScriptRoot 'tools\init_zig_env.ps1')

    $buildArgs = @($args)
    $hasBuildIdArg = $false
    foreach ($a in $buildArgs) {
        if ($a -like '-Dbuild-id*') {
            $hasBuildIdArg = $true
            break
        }
    }
    if (-not $hasBuildIdArg) {
        . (Join-Path $PSScriptRoot 'tools\resolve_python.ps1')
        $pythonExe = Resolve-PythonExe
        $buildId = (& $pythonExe -W error (Join-Path $PSScriptRoot 'tools\gen_manifest.py') --print-build-id).Trim()
        if ($LASTEXITCODE -ne 0 -or [string]::IsNullOrWhiteSpace($buildId)) {
            Write-Host "[ABORT] Failed to compute SR_BUILD_ID via tools\gen_manifest.py --print-build-id" -ForegroundColor Red
            exit 1
        }
        $buildArgs += "-Dbuild-id=$buildId"
    }

    $zig = Join-Path $PSScriptRoot 'build\zig\zig-x86_64-windows-0.14.1\zig.exe'
    & $zig build --cache-dir $env:ZIG_LOCAL_CACHE_DIR --global-cache-dir $env:ZIG_GLOBAL_CACHE_DIR --prefix (Join-Path $PSScriptRoot 'build') @buildArgs
    $rc = $LASTEXITCODE
    if ($rc -ne 0) {
        exit $rc
    }

    if ($args.Count -eq 0 -or ($args[0] -ne 'test')) {
        $artifacts = @('build\winmm.dll', 'build\candidates\hid.dll', 'build\candidates\iphlpapi.dll', 'build\SR_Engine.asi', 'build\240Hz.asi', 'build\SR_Tweaks.asi', 'build\SR_Coop.asi')
        Write-Host "`n=== Build Artifacts ==="
        foreach ($rel in $artifacts) {
            if (Test-Path $rel) {
                $fi = Get-Item $rel
                $hash = (Get-FileHash $rel -Algorithm SHA256).Hash
                Write-Host ("{0,-24} {1,10:N0} B  SHA256={2}" -f $rel, $fi.Length, $hash)
            }
        }
    }
    exit 0
} finally {
    Pop-Location
}
