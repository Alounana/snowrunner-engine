function Resolve-SnowRunnerBin {
    param([string]$GameBin, [string]$PythonExe)
    $resolver = Join-Path $PSScriptRoot 'game_bin.py'
    $arguments = @('-B', '-W', 'error', $resolver)
    if ($GameBin) { $arguments += $GameBin }
    $json = & $PythonExe @arguments
    $code = $LASTEXITCODE
    $result = $json | ConvertFrom-Json
    if ($code -ne 0 -or -not $result.path) {
        Write-Host "[ABORT] Cannot select Steam game directory. $($result.error)" -ForegroundColor Red
        exit 1
    }
    return $result.path
}

function Get-UpperSha256 {
    param([string]$Path)
    try {
        $sha = [System.Security.Cryptography.SHA256]::Create()
        $inputStream = [System.IO.File]::OpenRead($Path)
        return [BitConverter]::ToString($sha.ComputeHash($inputStream)).Replace('-', '')
    } catch {
        throw "Unable to verify SHA-256 for $Path. $($_.Exception.Message)"
    } finally {
        if ($inputStream) { $inputStream.Dispose() }
        if ($sha) { $sha.Dispose() }
    }
}
