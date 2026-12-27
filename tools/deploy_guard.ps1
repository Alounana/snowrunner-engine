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
    $backupsDir = Join-Path $Root 'Backups'
    [void][IO.Directory]::CreateDirectory($backupsDir)
    if ((Get-RegisteredHome $Bin) -ne $Root) { throw 'Layout changed before locking.' }
    $busyPath = Join-Path $backupsDir 'busy'
    $waits = @(25, 50, 75)
    $handle = $null
    for ($attempt = 0; ; $attempt++) {
        try {
            $attr = [IO.File]::GetAttributes($busyPath)
            if ($attr -band ([IO.FileAttributes]::ReparsePoint -bor [IO.FileAttributes]::Directory)) {
                throw "Stage: AcquireBusyLease (Backups\busy) | Path: $busyPath | Reason: Invalid lock file type ($attr)"
            }
            if ([IO.FileInfo]::new($busyPath).Length -gt 0) {
                throw "Stage: AcquireBusyLease (Backups\busy) | Path: $busyPath | Reason: Non-empty busy lock file, inspect and remove manually"
            }
            if ($attr -band ([IO.FileAttributes]::ReadOnly -bor [IO.FileAttributes]::Hidden -bor [IO.FileAttributes]::System)) {
                try { [IO.File]::SetAttributes($busyPath, [IO.FileAttributes]::Normal) } catch {}
            }
        } catch [IO.FileNotFoundException] {
        } catch [IO.DirectoryNotFoundException] {}
        try {
            $handle = [IO.FileStream]::new($busyPath, [IO.FileMode]::OpenOrCreate,
                [IO.FileAccess]::Write, [IO.FileShare]::None, 1, [IO.FileOptions]::DeleteOnClose)
            break
        } catch [UnauthorizedAccessException] {
            if ($attempt -lt $waits.Count) {
                Start-Sleep -Milliseconds $waits[$attempt]
                continue
            }
            throw "Stage: AcquireBusyLease (Backups\busy) | Path: $busyPath | Reason: Access denied (check process integrity level, directory ACL, or delete-pending) | $($_.Exception.Message)"
        } catch [IO.IOException] {
            $hr = [uint32]([BitConverter]::ToUInt32([BitConverter]::GetBytes($_.Exception.HResult), 0))
            if (($hr -eq 0x80070020 -or $hr -eq 0x80070021) -and $attempt -lt $waits.Count) {
                Start-Sleep -Milliseconds $waits[$attempt]
                continue
            }
            throw "Stage: AcquireBusyLease (Backups\busy) | Path: $busyPath | Reason: Lock file is held or unwritable | $($_.Exception.Message)"
        }
    }
    try {
        if ((Get-RegisteredHome $Bin -Locked) -ne $Root) { throw 'Registered layout changed.' }
        return $handle
    } catch {
        $handle.Dispose()
        throw
    }
}
