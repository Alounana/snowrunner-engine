# Resolve again under the same exclusive lease as the editor and package.
function Get-RegisteredHome([string]$Bin, [switch]$Locked) {
    $options = @()
    if ($Locked) { $options += '--locked' }
    $relative = & (Resolve-PythonExe) -B -W error (Join-Path $PSScriptRoot 'deploy_guard.py') $Bin @options
    if ($LASTEXITCODE -or !$relative) { throw 'No active registered layout. Check SRConfig.' }
    return Join-Path $Bin $relative
}
function Enter-RegisteredLayout([string]$Bin, [string]$Root) {
    if ((Get-RegisteredHome $Bin) -ne $Root) { throw 'Layout changed before locking.' }
    [void][IO.Directory]::CreateDirectory((Join-Path $Root 'Backups'))
    if ((Get-RegisteredHome $Bin) -ne $Root) { throw 'Layout changed before locking.' }
    $handle = [IO.FileStream]::new((Join-Path $Root 'Backups\busy'), [IO.FileMode]::CreateNew,
        [IO.FileAccess]::Write, [IO.FileShare]::None, 1, [IO.FileOptions]::DeleteOnClose)
    try {
        if ((Get-RegisteredHome $Bin -Locked) -ne $Root) { throw 'Registered layout changed.' }
        return $handle
    } catch {
        $handle.Dispose()
        throw
    }
}
