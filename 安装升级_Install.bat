@echo off
setlocal DisableDelayedExpansion
rem Use Windows PowerShell's own modules even when launched from pwsh via Python or cmd.
set "PSModulePath=%SystemRoot%\System32\WindowsPowerShell\v1.0\Modules"
set "SR_INSTALL_BAT=%~f0"
set "SR_HAS_ARGS="
if "%~1"=="" goto :stage
set "SR_HAS_ARGS=1"
:scan
if "%~1"=="" goto :stage
if /i "%~1"=="-DryRun" goto :inspect
if /i "%~1"=="-LayoutAction" if /i "%~2"=="Status" goto :inspect
shift
goto :scan

:inspect
rem Read native argv as data. The trailing comment keeps arguments out of PowerShell code.
powershell -NoProfile -ExecutionPolicy Bypass -Command "$ErrorActionPreference='Stop'; $raw=[IO.File]::ReadAllText($env:SR_INSTALL_BAT); $parts=$raw.Split([string[]]@(('#'+'INSPECT#'),('#'+'PS_START#')),[StringSplitOptions]::None); if($parts.Count -ne 3){throw 'Invalid installer. Extract a trusted package again.'}; & ([scriptblock]::Create($parts[1])) $parts[2] ([Environment]::GetCommandLineArgs() | Select-Object -Skip 6); # " %*
exit /b %ERRORLEVEL%

:stage
if not defined TEMP goto :fallback
if not exist "%TEMP%\." goto :fallback
call :extract
if errorlevel 2 goto :fallback
if errorlevel 1 exit /b 1
goto :ready

:fallback
if not defined LOCALAPPDATA goto :no_temp
set "TEMP=%LOCALAPPDATA%\SnowRunner\PluginTools\Temp"
if not exist "%TEMP%\." mkdir "%TEMP%" 2>nul
if not exist "%TEMP%\." goto :no_temp
call :extract
if errorlevel 1 goto :no_temp
goto :ready

:no_temp
echo [FAIL] Check TEMP or LocalAppData permissions and free space. Use -DryRun for preview.
exit /b 1

:extract
set "TMP=%TEMP%"
rem Concurrent cmd processes can share the same RANDOM sequence.
set "SR_TMP_NAME="
for /f %%G in ('powershell -NoProfile -Command "[IO.Path]::GetRandomFileName()"') do set "SR_TMP_NAME=%%G"
if not defined SR_TMP_NAME exit /b 2
set "SR_TMP_PS1=%TEMP%\sr_i_%SR_TMP_NAME%.ps1"
powershell -NoProfile -ExecutionPolicy Bypass -Command "$tag='#'+'PS_START#'; $raw=[System.IO.File]::ReadAllText($env:SR_INSTALL_BAT,[System.Text.Encoding]::UTF8); $i=$raw.IndexOf($tag); if($i -lt 0){exit 1}; try { $f=[IO.File]::Open($env:SR_TMP_PS1,'CreateNew','Write','None') } catch { exit 2 }; try { try { $w=[IO.StreamWriter]::new($f,[Text.UTF8Encoding]::new($true),4096,$true); $w.Write($raw.Substring($i+$tag.Length)); $w.Dispose(); $f.Flush($true) } finally { $f.Dispose() } } catch { try { [IO.File]::Delete($env:SR_TMP_PS1) } catch {}; exit 2 }"
exit /b %ERRORLEVEL%

:ready
if not defined SR_HAS_ARGS goto :run_default
powershell -NoProfile -ExecutionPolicy Bypass -File "%SR_TMP_PS1%" %*
set "RC=%ERRORLEVEL%"
del /f /q "%SR_TMP_PS1%" >nul 2>&1
exit /b %RC%

:run_default
powershell -NoProfile -ExecutionPolicy Bypass -File "%SR_TMP_PS1%"
set "RC=%ERRORLEVEL%"
del /f /q "%SR_TMP_PS1%" >nul 2>&1
echo.
pause
exit /b %RC%
#INSPECT#
param([string]$body,[string[]]$tokens)
$options=@{}
for ($i=0;$i -lt $tokens.Count;$i++) {
    if ($tokens[$i] -notmatch '^-(GameBin|LayoutAction|Entry|HostFolder|ExpectedPlan|RecoverTestProfile|NonInteractive|DryRun)$') {
        throw "请使用完整参数名 $($tokens[$i])"
    }
    $key=$Matches[1]
    if ($options.ContainsKey($key)) { throw "重复参数 $key" }
    if ($key -in @('DryRun','NonInteractive')) { $options[$key]=$true }
    else {
        $i++
        if ($i -ge $tokens.Count -or $tokens[$i].StartsWith('-')) { throw "缺少参数值 $key" }
        $options[$key]=$tokens[$i]
    }
}
if (!$options.DryRun -and $options.LayoutAction -ne 'Status') { throw '请指定 -DryRun 或 -LayoutAction Status' }
& ([scriptblock]::Create($body)) @options
#PS_START#
param(
    [string]$GameBin = '',
    [switch]$DryRun,
    [switch]$NonInteractive,
    [ValidateSet('Withdraw','Restore','PreviewUninstall','Uninstall','UninstallEntry','RecoverUninstall','RecoverInstall','Status','Update','UpdateModified','RecoverUpdate','RepairPrograms')]
    [string]$LayoutAction,
    [ValidateSet('Auto','AutoCoexist','Universal','version','dinput8','hid','iphlpapi','HostedAsi','HostedDll','HostedRoot','NestedAsi','NestedDll','NestedRoot')]
    [string]$Entry = 'Auto',
    [string]$HostFolder = '',
    [string]$ExpectedPlan = '',
    [ValidateSet('','RestoreUser','ArchiveKeepCurrent')]
    [string]$RecoverTestProfile = ''
)

$ErrorActionPreference = 'Stop'

function Write-SrToolEnvelope {
    param(
        [string]$Tool = 'install',
        [string]$Mode = 'apply',
        [string]$Status = 'ok',
        [string]$Snapshot = '',
        [string]$ErrorText = ''
    )
    if ([string]::IsNullOrEmpty($env:SR_RESULT_NONCE)) { return }
    $payload = [ordered]@{
        protocol = 1
        tool     = $Tool
        mode     = $Mode
        status   = $Status
        snapshot = $Snapshot
        digest   = ''
        archive  = ''
        warnings = @()
        error    = $ErrorText
    }
    [Console]::Out.WriteLine(("[SR_RESULT_V1:{0}] {1}" -f $env:SR_RESULT_NONCE, ($payload | ConvertTo-Json -Depth 4 -Compress)))
}

function Join-PathSafe {
    param([string]$Base, [string]$Child)
    if ([string]::IsNullOrWhiteSpace($Base)) { return $Child }
    if ([string]::IsNullOrWhiteSpace($Child)) { return $Base }
    if ($Base.Length -eq 2 -and $Base[1] -eq ':') {
        $Base = $Base + '\'
    }
    return [System.IO.Path]::Combine($Base, $Child)
}

function Test-FileSafe {
    param([string]$Path)
    if ([string]::IsNullOrWhiteSpace($Path)) { return $false }
    try { return [System.IO.File]::Exists($Path) } catch { return $false }
}

function Test-DirSafe {
    param([string]$Path)
    if ([string]::IsNullOrWhiteSpace($Path)) { return $false }
    try { return [System.IO.Directory]::Exists($Path) } catch { return $false }
}

function Test-AvBlockedError {
    param($ErrRecord)
    $ex = if ($ErrRecord -is [System.Management.Automation.ErrorRecord]) { $ErrRecord.Exception } else { $ErrRecord }
    while ($ex) {
        if ($ex.HResult -eq -2147024671) { return $true }
        if ($ex -is [System.ComponentModel.Win32Exception] -and $ex.NativeErrorCode -eq 225) { return $true }
        $msg = [string]$ex.Message
        if ($msg -match '(?i)(病毒|垃圾软件|virus|potentially unwanted|unwanted software|0x800700E1)') { return $true }
        $ex = $ex.InnerException
    }
    return $false
}

function Test-AccessDeniedError {
    param($ErrRecord)
    $ex = if ($ErrRecord -is [System.Management.Automation.ErrorRecord]) { $ErrRecord.Exception } else { $ErrRecord }
    while ($ex) {
        if ($ex -is [System.UnauthorizedAccessException]) { return $true }
        if ($ex.HResult -eq -2147024891) { return $true }
        $msg = [string]$ex.Message
        if ($msg -match '(?i)(拒绝访问|access is denied|unauthorized)') { return $true }
        $ex = $ex.InnerException
    }
    return $false
}

function Write-AvExclusionHint {
    param([string]$TargetPath)
    Write-Host "  [提示] 文件可能被安全软件拦截，请先核实来源和安全提示。受阻文件 $TargetPath" -ForegroundColor Yellow
}

function Get-SafeUpperSha256 {
    param([string]$Path, [string]$ContextLabel)
    try {
        return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToUpperInvariant()
    } catch {
        if (Test-AvBlockedError $_) {
            Write-Host "[ABORT] 读取 $ContextLabel 被杀毒软件拦截: $Path" -ForegroundColor Red
            Write-AvExclusionHint -TargetPath $Path
        } else {
            Write-Host "[ABORT] 计算 $ContextLabel SHA-256 失败 ($Path): $($_.Exception.Message)" -ForegroundColor Red
        }
        throw
    }
}

function Get-FixedDriveRoots {
    $drives = New-Object System.Collections.Generic.List[string]
    try {
        foreach ($d in [System.IO.DriveInfo]::GetDrives()) {
            if ($d.DriveType -eq [System.IO.DriveType]::Fixed -and $d.IsReady) {
                $drives.Add($d.RootDirectory.FullName)
            }
        }
    } catch {}
    return @($drives)
}

function Resolve-PackageDir {
    if ($env:SR_INSTALL_BAT) {
        return (Split-Path -Parent $env:SR_INSTALL_BAT)
    }
    return $PSScriptRoot
}

function Get-SteamLibraryPaths {
    $roots = New-Object System.Collections.Generic.List[string]
    foreach ($regPath in @('HKCU:\Software\Valve\Steam', 'HKLM:\SOFTWARE\WOW6432Node\Valve\Steam', 'HKLM:\SOFTWARE\Valve\Steam')) {
        try {
            if (Test-Path $regPath) {
                $props = Get-ItemProperty -Path $regPath -ErrorAction SilentlyContinue
                foreach ($propName in @('SteamPath', 'InstallPath')) {
                    $val = $props.$propName
                    if ($val) {
                        $norm = ([string]$val).Replace('/', '\')
                        if (Test-DirSafe $norm) { $roots.Add($norm) }
                    }
                }
            }
        } catch {}
    }
    foreach ($drv in (Get-FixedDriveRoots)) {
        foreach ($sub in @('Program Files (x86)\Steam', 'Steam', 'SteamLibrary')) {
            $fallback = Join-PathSafe $drv $sub
            if (Test-DirSafe $fallback) { $roots.Add($fallback) }
        }
    }
    $libs = New-Object System.Collections.Generic.List[string]
    foreach ($r in ($roots | Select-Object -Unique)) {
        $libs.Add($r)
        $vdf = Join-PathSafe $r 'steamapps\libraryfolders.vdf'
        if (Test-FileSafe $vdf) {
            try {
                $content = [System.IO.File]::ReadAllText($vdf, [System.Text.Encoding]::UTF8)
                $matches = [regex]::Matches($content, '"path"\s+"([^"]+)"')
                foreach ($m in $matches) {
                    $p = $m.Groups[1].Value.Replace('\\', '\')
                    if (Test-DirSafe $p) { $libs.Add($p) }
                }
            } catch {}
        }
    }
    return @($libs | Select-Object -Unique)
}

function Get-SteamAppInstallDirs {
    param([string[]]$Libraries, [string]$AppId = '1465360')
    $dirs = New-Object System.Collections.Generic.List[string]
    foreach ($lib in @($Libraries)) {
        if ([string]::IsNullOrWhiteSpace($lib)) { continue }
        $acf = Join-PathSafe $lib ("steamapps\appmanifest_{0}.acf" -f $AppId)
        if (-not (Test-FileSafe $acf)) { continue }
        try {
            $raw = [System.IO.File]::ReadAllText($acf, [System.Text.Encoding]::UTF8)
            $m = [regex]::Match($raw, '(?i)"installdir"\s+"([^"]+)"')
            if ($m.Success) {
                $installDir = $m.Groups[1].Value.Trim()
                if ($installDir -and $installDir -notmatch '[\\/:\*\?"<>\|]' -and $installDir -ne '.' -and $installDir -ne '..') {
                    $dirs.Add((Join-PathSafe $lib ("steamapps\common\{0}\Sources\Bin" -f $installDir)))
                }
            }
        } catch {}
    }
    return @($dirs | Select-Object -Unique)
}

function Get-EpicInstallPaths {
    $epicRoots = New-Object System.Collections.Generic.List[string]
    $progData = $env:ProgramData
    if (-not [string]::IsNullOrWhiteSpace($progData)) {
        $manifestsDir = Join-PathSafe $progData 'Epic\EpicGamesLauncher\Data\Manifests'
        if (Test-DirSafe $manifestsDir) {
            try {
                foreach ($itemPath in [System.IO.Directory]::GetFiles($manifestsDir, '*.item')) {
                    try {
                        $raw = [System.IO.File]::ReadAllText($itemPath, [System.Text.Encoding]::UTF8)
                        $obj = $raw | ConvertFrom-Json
                        $loc = [string]$obj.InstallLocation
                        $dname = [string]$obj.DisplayName
                        $aname = [string]$obj.AppName
                        if ($loc -and ($dname -match '(?i)SnowRunner' -or $aname -match '(?i)SnowRunner' -or $loc -match '(?i)SnowRunner')) {
                            if (Test-DirSafe $loc) { $epicRoots.Add($loc) }
                        }
                    } catch {}
                }
            } catch {}
        }
        $datPath = Join-PathSafe $progData 'Epic\UnrealEngineLauncher\LauncherInstalled.dat'
        if (Test-FileSafe $datPath) {
            try {
                $raw = [System.IO.File]::ReadAllText($datPath, [System.Text.Encoding]::UTF8)
                $dat = $raw | ConvertFrom-Json
                foreach ($entry in @($dat.InstallationList)) {
                    $loc = [string]$entry.InstallLocation
                    $app = [string]$entry.AppName
                    if ($loc -and ($app -match '(?i)SnowRunner' -or $loc -match '(?i)SnowRunner')) {
                        if (Test-DirSafe $loc) { $epicRoots.Add($loc) }
                    }
                }
            } catch {}
        }
    }
    foreach ($drv in (Get-FixedDriveRoots)) {
        foreach ($sub in @('Program Files\Epic Games\SnowRunner', 'Epic Games\SnowRunner', 'SnowRunner')) {
            $candRoot = Join-PathSafe $drv $sub
            if (Test-DirSafe $candRoot) { $epicRoots.Add($candRoot) }
        }
    }
    $epicBins = New-Object System.Collections.Generic.List[string]
    foreach ($er in ($epicRoots | Select-Object -Unique)) {
        foreach ($rel in @('en_us\Sources\Bin', 'Sources\Bin')) {
            $b = Join-PathSafe $er $rel
            if (Test-FileSafe (Join-PathSafe $b 'SnowRunner.exe')) {
                $isEg = ($rel -ieq 'en_us\Sources\Bin') -or ($er -match '(?i)Epic Games') -or (Test-DirSafe (Join-PathSafe $er '.egstore')) -or (Test-FileSafe (Join-PathSafe $b 'EOSSDK-Win64-Shipping.dll') -and -not (Test-FileSafe (Join-PathSafe $b 'steam_api64.dll')))
                if ($isEg) { $epicBins.Add($b) }
            }
        }
    }
    return @($epicBins | Select-Object -Unique)
}

function Normalize-UserBinInput {
    param([string]$RawPath)
    if ([string]::IsNullOrWhiteSpace($RawPath)) { return $null }
    $p = $RawPath.Trim()
    if ($p.Length -ge 2 -and $p[0] -in @([char]34,[char]39) -and $p[0] -eq $p[-1]) {
        $p = $p.Substring(1,$p.Length-2)
    }
    if ([string]::IsNullOrWhiteSpace($p)) { return $null }
    if (Test-FileSafe $p) {
        if ([System.IO.Path]::GetFileName($p) -ieq 'SnowRunner.exe') {
            $p = [System.IO.Path]::GetDirectoryName($p)
        } else {
            return $null
        }
    }
    if (-not (Test-DirSafe $p)) { return $null }
    if (Test-FileSafe (Join-PathSafe $p 'SnowRunner.exe')) { return [IO.Path]::GetFullPath($p).TrimEnd('\') }
    $hits = @(foreach ($sub in @('Sources\Bin', 'en_us\Sources\Bin', 'Content\Sources\Bin', 'Bin')) {
        $cand = Join-PathSafe $p $sub
        if (Test-FileSafe (Join-PathSafe $cand 'SnowRunner.exe')) { [IO.Path]::GetFullPath($cand) }
    })
    if ($hits.Count -gt 1) { throw "存在多个游戏目录，请用 -GameBin 指定其中一个 Bin：$($hits -join '、')" }
    if ($hits.Count) { return $hits[0] }
    return $null
}

function Get-Pe64ImportSummary([string]$path) {
    $empty = [pscustomobject]@{ IsValidPe64 = $false; HasSteamApi = $false; HasEosSdk = $false; HasXGameRuntime = $false; Imports = @() }
    if ([string]::IsNullOrWhiteSpace($path)) { return $empty }
    try {
        $r = [IO.BinaryReader]::new([IO.File]::OpenRead($path))
        try {
            $f = $r.BaseStream
            if ($f.Length -lt 64 -or $r.ReadUInt16() -ne 0x5A4D) { return $empty }
            $f.Position = 60
            $nt = [long]$r.ReadUInt32()
            if ($nt -lt 64 -or $nt -gt ($f.Length - 26)) { return $empty }
            $f.Position = $nt
            if ($r.ReadUInt32() -ne 0x00004550 -or $r.ReadUInt16() -ne 0x8664) { return $empty }
            $nsec = [int]$r.ReadUInt16()
            if ($nsec -lt 1 -or $nsec -gt 96) { return $empty }
            $f.Position = $nt + 20
            $optSize = [long]$r.ReadUInt16()
            $chars = $r.ReadUInt16()
            if (($chars -band 0x0002) -eq 0 -or ($chars -band 0x2000) -ne 0) { return $empty }
            $optStart = $nt + 24
            if ($optSize -lt 2 -or ($optStart + $optSize) -gt $f.Length) { return $empty }
            if ($r.ReadUInt16() -ne 0x020B) { return $empty }

            $imports = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
            $secStart = $optStart + $optSize
            if ($optSize -ge 112 -and ($secStart + ($nsec * 40)) -le $f.Length) {
                $f.Position = $optStart + 24
                $imageBase = $r.ReadUInt64()
                $f.Position = $optStart + 108
                $numDirs = [int]$r.ReadUInt32()
                $impRva = [uint32]0; $impSize = [uint32]0
                $delayRva = [uint32]0; $delaySize = [uint32]0
                if ($numDirs -gt 1 -and $optSize -ge 128) {
                    $f.Position = $optStart + 120
                    $impRva = $r.ReadUInt32(); $impSize = $r.ReadUInt32()
                }
                if ($numDirs -gt 13 -and $optSize -ge 224) {
                    $f.Position = $optStart + 216
                    $delayRva = $r.ReadUInt32(); $delaySize = $r.ReadUInt32()
                }
                $sections = [Collections.ArrayList]::new()
                for ($i = 0; $i -lt $nsec; $i++) {
                    $f.Position = $secStart + ($i * 40) + 8
                    $vsz = $r.ReadUInt32()
                    $vrva = $r.ReadUInt32()
                    $rsz = $r.ReadUInt32()
                    $rptr = $r.ReadUInt32()
                    [void]$sections.Add([pscustomobject]@{ VSz = $vsz; VRva = $vrva; RSz = $rsz; RPtr = $rptr })
                }
                $rvaToOff = {
                    param([uint32]$rva)
                    foreach ($s in $sections) {
                        $span = if ($s.VSz -gt $s.RSz) { $s.VSz } else { $s.RSz }
                        if ($rva -ge $s.VRva -and ($rva - $s.VRva) -lt $span) {
                            $delta = [long]($rva - $s.VRva)
                            if ($delta -ge [long]$s.RSz) { return [long]-1 }
                            $off = [long]$s.RPtr + $delta
                            if ($off -lt 0 -or $off -ge $f.Length) { return [long]-1 }
                            return $off
                        }
                    }
                    return [long]-1
                }
                $readAscii = {
                    param([long]$off)
                    if ($off -lt 0 -or $off -ge $f.Length) { return '' }
                    $f.Position = $off
                    $maxLen = [Math]::Min(128, [int]($f.Length - $off))
                    $raw = $r.ReadBytes($maxLen)
                    $len = [Array]::IndexOf($raw, [byte]0)
                    if ($len -lt 0) { $len = $raw.Length }
                    if ($len -le 0) { return '' }
                    return [Text.Encoding]::ASCII.GetString($raw, 0, $len)
                }
                if ($impRva -gt 0 -and $impSize -ge 20) {
                    $off = & $rvaToOff $impRva
                    if ($off -ge 0) {
                        for ($i = 0; $i -lt 256; $i++) {
                            $descOff = $off + ($i * 20)
                            if (($descOff + 20) -gt $f.Length) { break }
                            $f.Position = $descOff
                            $oft = $r.ReadUInt32(); $ts = $r.ReadUInt32(); $fc = $r.ReadUInt32(); $nameRva = $r.ReadUInt32(); $ft = $r.ReadUInt32()
                            if ($oft -eq 0 -and $ts -eq 0 -and $fc -eq 0 -and $nameRva -eq 0 -and $ft -eq 0) { break }
                            if ($nameRva -eq 0) { continue }
                            $nameOff = & $rvaToOff $nameRva
                            $dll = & $readAscii $nameOff
                            if ($dll) { [void]$imports.Add($dll) }
                        }
                    }
                }
                if ($delayRva -gt 0 -and $delaySize -ge 32) {
                    $off = & $rvaToOff $delayRva
                    if ($off -ge 0) {
                        for ($i = 0; $i -lt 256; $i++) {
                            $descOff = $off + ($i * 32)
                            if (($descOff + 32) -gt $f.Length) { break }
                            $f.Position = $descOff
                            $attrs = $r.ReadUInt32(); $nameField = $r.ReadUInt32()
                            $hmod = $r.ReadUInt32(); $iat = $r.ReadUInt32(); $int = $r.ReadUInt32()
                            $biat = $r.ReadUInt32(); $uiat = $r.ReadUInt32(); $dts = $r.ReadUInt32()
                            if ($attrs -eq 0 -and $nameField -eq 0 -and $hmod -eq 0 -and $iat -eq 0 -and $int -eq 0 -and $biat -eq 0 -and $uiat -eq 0 -and $dts -eq 0) { break }
                            if ($nameField -eq 0) { continue }
                            $nameRva = [uint32]0
                            if (($attrs -band 1) -ne 0) {
                                $nameRva = $nameField
                            } elseif ([uint64]$nameField -ge $imageBase -and ([uint64]$nameField - $imageBase) -le [uint32]::MaxValue) {
                                $nameRva = [uint32]([uint64]$nameField - $imageBase)
                            }
                            if ($nameRva -eq 0) { continue }
                            $nameOff = & $rvaToOff $nameRva
                            $dll = & $readAscii $nameOff
                            if ($dll) { [void]$imports.Add($dll) }
                        }
                    }
                }
            }
            $list = @($imports)
            return [pscustomobject]@{
                IsValidPe64     = $true
                HasSteamApi     = $imports.Contains('steam_api64.dll')
                HasEosSdk       = $imports.Contains('EOSSDK-Win64-Shipping.dll')
                HasXGameRuntime = ($imports.Contains('XGameRuntime.dll') -or $imports.Contains('XGameRuntime.Thunks.dll'))
                Imports         = $list
            }
        } finally { $r.Dispose() }
    } catch {
        return $empty
    }
}

function Test-Pe64Executable([string]$path) {
    return [bool](Get-Pe64ImportSummary $path).IsValidPe64
}

function Get-PlatformHint {
    param([string]$BinPath, [string[]]$EpicBins, [string]$ExePath = '')
    if ([string]::IsNullOrWhiteSpace($BinPath)) { return 'Unknown' }
    if ($BinPath -match '(?i)[\\/]Epic Games[\\/]') {
        return 'Epic'
    }
    foreach ($eb in @($EpicBins)) {
        if ($eb -and ($eb -ieq $BinPath)) { return 'Epic' }
    }
    $cur = $BinPath
    for ($i = 0; $i -lt 3; $i++) {
        if (Test-DirSafe (Join-PathSafe $cur '.egstore')) { return 'Epic' }
        if (Test-FileSafe (Join-PathSafe $cur 'AppXManifest.xml')) { return 'MSStore' }
        $parent = try { [System.IO.Path]::GetDirectoryName($cur) } catch { $null }
        if ([string]::IsNullOrWhiteSpace($parent) -or $parent -eq $cur) { break }
        $cur = $parent
    }
    if ((Test-FileSafe (Join-PathSafe $BinPath 'XGameRuntime.dll')) -or
        (Test-FileSafe (Join-PathSafe $BinPath 'XGameRuntime.Thunks.dll'))) {
        return 'MSStore'
    }
    $targetExe = if (-not [string]::IsNullOrWhiteSpace($ExePath)) { $ExePath } else { Join-PathSafe $BinPath 'SnowRunner.exe' }
    if (Test-FileSafe $targetExe) {
        $pe = Get-Pe64ImportSummary $targetExe
        if ($pe.IsValidPe64) {
            if ($pe.HasSteamApi) { return 'Steam' }
            if ($pe.HasXGameRuntime) { return 'MSStore' }
        }
    }
    $hasSteamApi = Test-FileSafe (Join-PathSafe $BinPath 'steam_api64.dll')
    if ($hasSteamApi) { return 'Steam' }
    if ($BinPath -match '(?i)[\\/]en_us[\\/]Sources[\\/]Bin$') { return 'Epic' }
    $hasEos = Test-FileSafe (Join-PathSafe $BinPath 'EOSSDK-Win64-Shipping.dll')
    if ($hasEos) { return 'Epic' }
    if ($BinPath -match '(?i)[\\/]steamapps[\\/]common[\\/]') { return 'Steam' }
    return 'Unknown'
}

function Resolve-GameBin {
    param([string]$Hint, [string]$PkgDir, [switch]$NoPrompt, [string[]]$EpicBins)
    if (-not [string]::IsNullOrWhiteSpace($Hint)) {
        $norm = Normalize-UserBinInput -RawPath $Hint
        if ($norm) { return $norm }
        Write-Host "[ABORT] 指定的目录中未找到 SnowRunner.exe: $Hint" -ForegroundColor Red
        exit 1
    }
    $candidates = New-Object System.Collections.Generic.List[string]
    if ($PkgDir) {
        $candidates.Add($PkgDir)
        $parent = Split-Path -Parent $PkgDir
        if ($parent) { $candidates.Add($parent) }
    }
    $steamLibs = @(Get-SteamLibraryPaths)
    foreach ($appBin in (Get-SteamAppInstallDirs -Libraries $steamLibs -AppId '1465360')) {
        $candidates.Add($appBin)
    }
    foreach ($lib in $steamLibs) {
        $candidates.Add((Join-PathSafe $lib 'steamapps\common\SnowRunner\Sources\Bin'))
        $candidates.Add((Join-PathSafe $lib 'SnowRunner\Sources\Bin'))
    }
    foreach ($eb in @($EpicBins)) {
        if ($eb) { $candidates.Add($eb) }
    }
    $found = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach ($cand in $candidates) {
        if ($cand -and (Test-FileSafe (Join-PathSafe $cand 'SnowRunner.exe'))) {
            [void]$found.Add([IO.Path]::GetFullPath($cand).TrimEnd('\'))
        }
    }
    if ($found.Count -eq 1) { return @($found)[0] }
    if ($found.Count -gt 1) {
        $message = "存在多个游戏目录，请用 -GameBin 指定其中一个 Bin：$($found -join '、')"
        if ($NoPrompt) { throw $message }
        Write-Host $message
    }
    if (-not $NoPrompt) {
        $entered = Read-Host '请拖入或输入 SnowRunner.exe / 游戏根目录 / Sources\Bin 路径'
        $normEntered = Normalize-UserBinInput -RawPath $entered
        if ($normEntered) {
            return $normEntered
        }
    }
    Write-Host '[ABORT] 未能定位 SnowRunner\Sources\Bin\SnowRunner.exe，请将本安装包解压后传入 -GameBin 或手动指定路径。' -ForegroundColor Red
    exit 1
}

$PkgDir = Resolve-PackageDir
function Read-ManagementReport($process) {
    $report = $process.StandardOutput.ReadToEnd()
    $process.WaitForExit()
    if ([string]::IsNullOrWhiteSpace($report)) {
        throw "包内 SRConfig.exe 未返回结果（退出码 $($process.ExitCode)）。请保留现场，按安装说明检查单文件解压目录，再用可信终端查看中断状态，勿重复执行。"
    }
    Write-Host $report
    if ($process.ExitCode -ne 0) { throw '操作未完成，保留现场' }
    return $report
}

function Invoke-ProgramManagement {
        $manager = Join-PathSafe $PkgDir 'SRConfig.exe'
        if (!(Test-FileSafe $manager)) { throw '包内 SRConfig.exe 缺失或不可读，管理操作依赖此终端。请保留游戏目录，从游戏外完整解压可信发行包后重试。' }
        $manifest = Join-PathSafe $PkgDir 'RELEASE_MANIFEST.json'
        if ($LayoutAction -in @('Update','UpdateModified') -or
            ($LayoutAction -eq 'RepairPrograms' -and (Test-FileSafe $manifest))) {
            $release = Get-Content -LiteralPath $manifest -Raw -Encoding UTF8 | ConvertFrom-Json
            if ((Get-SafeUpperSha256 $manager 'SRConfig.exe') -cne [string]$release.frontend.sha256) {
                throw 'SRConfig.exe 与所选发行包不符，请重新核对来源'
            }
        }
        $metadata = [Diagnostics.FileVersionInfo]::GetVersionInfo($manager)
        if ($metadata.ProductName -cne 'SRConfig' -or $metadata.OriginalFilename -cne 'SRConfig.dll' -or
            ([IO.File]::GetAttributes($manager) -band [IO.FileAttributes]::ReparsePoint)) {
            throw '请使用可信的 SRConfig.exe 管理终端'
        }
        if ($LayoutAction -eq 'PreviewUninstall' -and (!$DryRun -or $ExpectedPlan)) { throw '请用 -DryRun 只读预演' }
        if ($ExpectedPlan -and $ExpectedPlan -notmatch '^[0-9A-F]{64}\z') { throw '无效快照' }
        $execute = !$DryRun -and $NonInteractive -and $LayoutAction -ne 'Status'
        if ($execute -and !$ExpectedPlan) { throw '请先预演，再传入 -ExpectedPlan' }
        $info = [Diagnostics.ProcessStartInfo]::new()
        $info.FileName = $manager
        $actionName = @('Status','Withdraw','Restore','PreviewUninstall','Uninstall','UninstallEntry','RecoverUninstall','Update','UpdateModified','RepairPrograms','RecoverUpdate') | Where-Object { $_ -eq $LayoutAction }
        $info.Arguments = '--manage "' + $ResolvedBin + '" ' + $actionName
        if ($execute) { $info.Arguments += " $ExpectedPlan" }
        $info.WorkingDirectory = $PkgDir
        $info.UseShellExecute = $false
        $info.RedirectStandardOutput = $true
        $info.StandardOutputEncoding = [Text.Encoding]::UTF8
        try { $process = [Diagnostics.Process]::Start($info) }
        catch { throw "无法启动包内 SRConfig.exe，请检查占用、权限和发行包完整性，按安装说明从游戏外打开可信终端。$_" }
        try {
            $report = Read-ManagementReport $process
            if (!$execute -and $LayoutAction -ne 'Status') {
                if ($report -notmatch '\[SNAPSHOT\] ([A-F0-9]{64})\s*\z') { throw '未取得预演' }
                $token = $Matches[1]
                if (!$DryRun -and (Read-Host "输入 YES 确认 $LayoutAction") -eq 'YES') {
                    & $PSCommandPath -GameBin $ResolvedBin -LayoutAction $LayoutAction -NonInteractive -ExpectedPlan $token
                    exit $LASTEXITCODE
                }
            }
        } finally { $process.Dispose() }
        exit 0
}
if ($LayoutAction -and $LayoutAction -ne 'RecoverInstall') {
    if ($Entry -ne 'Auto' -or $HostFolder -or !$GameBin) { throw '请单独指定 -GameBin 和管理操作' }
    $ResolvedBin = [IO.Path]::GetFullPath($GameBin).TrimEnd('\')
    if ($LayoutAction -in @('Update','UpdateModified','RepairPrograms') -and
        (Get-PlatformHint -BinPath $ResolvedBin -EpicBins (Get-EpicInstallPaths)) -in @('Epic','MSStore')) {
        throw '[BLOCKED] 仅支持 Steam 版，请核对游戏目录'
    }
    Invoke-ProgramManagement
}
# Select the game before deciding whether the installer is needed.
$epicBins = Get-EpicInstallPaths
$ResolvedBin = Resolve-GameBin -Hint $GameBin -PkgDir $PkgDir -NoPrompt:$NonInteractive -EpicBins $epicBins
$ResolvedBin = [IO.Path]::GetFullPath($ResolvedBin).TrimEnd('\')
$PlatformHint = Get-PlatformHint -BinPath $ResolvedBin -EpicBins $epicBins

if ($PlatformHint -eq 'Epic' -or $PlatformHint -eq 'MSStore') {
    $platLabel = if ($PlatformHint -eq 'Epic') { 'Epic Games' } else { 'Microsoft Store / Xbox Game Pass' }
    Write-Host ""
    Write-Host "================================================================" -ForegroundColor Red
    Write-Host ("[BLOCKED] 检测到 {0} 版 SnowRunner 目录: {1}" -f $platLabel, $ResolvedBin) -ForegroundColor Red
    Write-Host "当前 SR_Engine 插件组（240Hz / SR_Tweaks / SR_Coop）仅支持 Steam 版本！" -ForegroundColor Yellow
    Write-Host "非 Steam 版可执行文件镜像布局与 Steam 版不同，强行安装无法生效且易触发杀软误报。" -ForegroundColor Yellow
    Write-Host "安装向导已安全中止，未修改任何游戏文件。" -ForegroundColor Red
    Write-Host "（若本机同时安装了 Steam 版，请从游戏目录外运行并传入 -GameBin `"<Steam路径>`"）" -ForegroundColor Cyan
    Write-Host "================================================================" -ForegroundColor Red
    exit 1
}

$procs = Get-Process -Name 'SnowRunner' -ErrorAction SilentlyContinue
if (!$DryRun -and $procs) {
    $pids = ($procs | ForEach-Object { $_.Id }) -join ', '
    Write-Host "[ABORT] 检测到 SnowRunner.exe 正在运行 (PID: $pids)，请先关闭游戏再安装或升级。" -ForegroundColor Red
    exit 1
}
$exe = Join-PathSafe $ResolvedBin 'SnowRunner.exe'
function Test-PlainPath([string]$path, [bool]$directory) {
    try { $a = [IO.File]::GetAttributes($path) }
    catch [IO.FileNotFoundException] { return $false }
    catch [IO.DirectoryNotFoundException] { return $false }
    if (($a -band [IO.FileAttributes]::ReparsePoint) -or
        ([bool]($a -band [IO.FileAttributes]::Directory) -ne $directory)) {
        throw "[BLOCKED] 不安全的路径或类型冲突 $path"
    }
    return $true
}

function Find-PluginHomes {
    if (Test-PlainPath (Join-PathSafe $ResolvedBin 'SR_Plugin') $true) { 'SR_Plugin' }
    foreach ($sub in @('plugins','scripts','mods')) {
        if ((Test-PlainPath (Join-PathSafe $ResolvedBin $sub) $true) -and
            (Test-PlainPath (Join-PathSafe $ResolvedBin "$sub\SR_Plugin") $true)) { "$sub\SR_Plugin" }
    }
}
if (!$LayoutAction -and $Entry -eq 'Auto' -and !$HostFolder -and @(Find-PluginHomes).Count) {
    $LayoutAction = 'Update'
    Invoke-ProgramManagement
}
$manifestPath = Join-PathSafe $PkgDir 'RELEASE_MANIFEST.json'
if (-not (Test-FileSafe $manifestPath)) {
    Write-Host "[ABORT] 未找到 RELEASE_MANIFEST.json，请完整解压发行压缩包后再运行。" -ForegroundColor Red
    exit 1
}
$relManifest = Get-Content -LiteralPath $manifestPath -Raw -Encoding UTF8 | ConvertFrom-Json
$conflicts = @{}
foreach ($table in @($relManifest.standalone_hashes, $relManifest.blocked_binaries)) {
    if ($table -isnot [pscustomobject] -or !@($table.PSObject.Properties).Count) { throw '缺少冲突指纹表' }
    foreach ($row in $table.PSObject.Properties) {
        if ($row.Name -cnotmatch '^[A-F0-9]{64}$' -or
            $row.Value -notin @('SR_Engine.asi','winmm.dll','240Hz.asi','SR_Tweaks.asi','SR_Coop.asi')) {
            throw '冲突指纹表无效'
        }
        $conflicts[$row.Name] = $row.Value
    }
}
if ((@($relManifest.standalone_hashes.PSObject.Properties.Value | Sort-Object) -join ',') -ne '240Hz.asi,SR_Coop.asi,SR_Tweaks.asi') {
    throw '当前独立模块指纹不完整'
}
$relBuildId = [string]$relManifest.build_id

Write-Host ("=== SnowRunner SR_Engine 首装与恢复 (build={0}) ===" -f $relBuildId) -ForegroundColor Cyan

# First install and its recovery: verify package payload SHA-256 before modifying anything
$proxySources = @{'version.dll'='winmm.dll';'dinput8.dll'='winmm.dll';'winmm.dll'='winmm.dll'
                  'hid.dll'='candidates\hid.dll';'iphlpapi.dll'='candidates\iphlpapi.dll'}
$payload = @('SR_Engine.asi','winmm.dll','candidates\hid.dll','candidates\iphlpapi.dll','安装升级_Install.bat','收集日志_CollectLogs.bat',
             'defaults\240Hz.default.ini','defaults\SR_Tweaks.default.ini','defaults\SR_Coop.default.ini')
$pkgMap = @{}
foreach ($f in @($relManifest.files)) {
    $arcPath = ([string]$f.arc_path).Replace('/', '\')
    if ($arcPath -notin $payload -or $pkgMap.ContainsKey($arcPath)) {
        throw "发行清单包含不支持或重复的文件 $arcPath"
    }
    $pkgFile = Join-PathSafe $PkgDir $arcPath
    if (-not (Test-FileSafe $pkgFile)) {
        Write-Host "[ABORT] 安装包内缺少文件: $arcPath，请确认是否完整解压。" -ForegroundColor Red
        exit 1
    }
    $actual = Get-SafeUpperSha256 -Path $pkgFile -ContextLabel ("安装包文件 " + $arcPath)
    $expected = ([string]$f.sha256).ToUpperInvariant()
    if ($actual -ne $expected) {
        Write-Host "[ABORT] 安装包文件 SHA-256 校验失败: $arcPath (预期 $expected，实际 $actual)" -ForegroundColor Red
        exit 1
    }
    $pkgMap[$arcPath] = $f
}
if ($pkgMap.Count -ne $payload.Count) { throw "发行清单缺少安装文件" }
Write-Host "[OK] 安装包完整性与 SHA-256 校验通过。" -ForegroundColor Green

# Dedicated first installation only. No existing destination is ever replaced.
function Assert-Bundle {
    $bundle = $relManifest.asi_loader
    $pinned = @{
        'dinput8.dll'='BADC560E509EB3DC416B9C0AA9D17541AB297FB38D2FDFAE52D9699D8C8AED1B'
        'LICENSE.txt'='CECA73C504E39084B0B80D2A437AEA9988313D1915418D3C629C3E4A8313F5A1'
        'NOTICES.txt'='56418A101EF8B1D49E78A09422EE1225CF45D578C1FFAEA034035E7F66AA3B56'
        'SOURCE.txt'='CC69A3C8858A83026027DFC2149E5A2184AC4E0C5BB9B9F1A6045B8DB5F1A802'
    }
    if ($relManifest.layout_version -ne 2 -or $bundle.version -cne '10.1.4' -or
        $bundle.architecture -cne 'x64' -or $bundle.entry -cne 'dinput8.dll' -or
        $bundle.source -cne 'https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases/download/v10.1.4/Ultimate-ASI-Loader-NoPDB_x64.zip' -or $bundle.archive_sha256 -ne 'D16E0FCCF13B92C07BAF41EF5B3394A085A03027F07186A1FC44085C574CA461' -or
        @($bundle.files.PSObject.Properties).Count -ne $pinned.Count) { throw '[BLOCKED] 通用加载器版本、来源或架构不符' }
    foreach ($dir in @('ThirdParty','ThirdParty\ASI-Loader','defaults','candidates')) {
        if (!(Test-PlainPath (Join-PathSafe $PkgDir $dir) $true)) { throw "缺少发行目录 $dir" }
    }
    foreach ($name in $pinned.Keys) {
        if ($bundle.files.$name -ne $pinned[$name]) { throw "[BLOCKED] 通用加载器清单不符 $name" }
        $bundleHashes["ThirdParty\ASI-Loader\$name"] = $pinned[$name]
    }
    $bundleHashes['SRConfig.exe'] = $relManifest.frontend.sha256
    $bundleHashes['README_安装说明.txt'] = $relManifest.readme_sha256
    foreach ($key in $bundleHashes.Keys) {
        $path = Join-PathSafe $PkgDir $key
        if (!(Test-PlainPath $path $false) -or $bundleHashes[$key] -notmatch '^[A-F0-9]{64}$' -or
            (Get-SafeUpperSha256 $path '发行文件') -ne $bundleHashes[$key]) { throw "[BLOCKED] 发行包损坏或不完整 $key" }
    }
    Write-Host '[PACKAGE] Ultimate ASI Loader v10.1.4 x64 · dinput8.dll · 文件和许可已核对'
}

# Windows PowerShell Add-Type starts a compiler that writes temporary files.
# Bind the two read APIs in memory. The rename helper is loaded only for execution.
function New-InstallReader {
    $name=[Reflection.AssemblyName]::new('InstallRead')
    $assembly=[Reflection.Emit.AssemblyBuilder]::DefineDynamicAssembly($name,[Reflection.Emit.AssemblyBuilderAccess]::Run)
    $type=$assembly.DefineDynamicModule('Read').DefineType('ReadFileInfo','Public')
    $handle=[Microsoft.Win32.SafeHandles.SafeFileHandle]
    foreach ($api in @(
        @{Name='CreateFileW'; Result=$handle; Params=[type[]]@([string],[uint32],[uint32],[IntPtr],[uint32],[uint32],[IntPtr])},
        @{Name='GetFileInformationByHandle'; Result=[int]; Params=[type[]]@($handle,[uint32[]])}
    )) {
        $method=$type.DefinePInvokeMethod($api.Name,'kernel32.dll','Public,Static,PinvokeImpl',
            'Standard',$api.Result,$api.Params,'Winapi','Unicode')
        $method.SetImplementationFlags('PreserveSig')
    }
    return $type.CreateType()
}

function Get-InstallIdentity([string]$path,[string]$hash,[string]$expected='') {
    if (!$DryRun) { return [InstallFile]::Check($path,$hash,$expected,'') }
    $h=$readerType::CreateFileW($path,[uint32]2147483648,1,[IntPtr]::Zero,3,0x00200000,[IntPtr]::Zero)
    try {
        $info=[uint32[]]::new(13) # BY_HANDLE_FILE_INFORMATION
        if ($h.IsInvalid -or !$readerType::GetFileInformationByHandle($h,$info)) {
            throw "无法核对文件，请检查权限和占用 $path"
        }
        if ($info[10] -ne 1 -or ($info[0] -band 0x410) -or !($info[11] -bor $info[12])) {
            throw "[BLOCKED] 硬链接或文件身份不明 $path"
        }
        $id=$info[7,11,12] -join '-'
        if ($expected -and $id -ne $expected) { throw "文件已换 $path" }
        $stream=[IO.FileStream]::new($h,[IO.FileAccess]::Read)
        try {
            if ((Get-FileHash -InputStream $stream -Algorithm SHA256).Hash -ne $hash) { throw "内容变化 $path" }
        } finally { $stream.Dispose() }
        return $id
    } finally { $h.Dispose() }
}

function Assert-GameCompatibility {
    param(
        [string]$BinPath,
        [string]$ExePath,
        [string]$PlatformHint,
        [string]$ExpectedHash
    )
    if (!(Test-PlainPath $ExePath $false)) {
        throw "[BLOCKED] 游戏主程序缺失或不安全。检测目录=$BinPath；目标文件=$ExePath"
    }
    $actual = Get-SafeUpperSha256 -Path $ExePath -ContextLabel '游戏主程序 SnowRunner.exe'
    $expected = ([string]$ExpectedHash).Trim().ToUpperInvariant()
    if ($PlatformHint -eq 'Epic') {
        Write-Host "[BLOCKED] 检测到 Epic Games 版 SnowRunner，当前仅支持 Steam 版本。" -ForegroundColor Red
        Write-Host "[BLOCKED] 检测目录: $BinPath" -ForegroundColor Red
        Write-Host "[BLOCKED] 平台判定: $PlatformHint" -ForegroundColor Red
        Write-Host "[BLOCKED] 实际哈希: $actual" -ForegroundColor Red
        Write-Host "[BLOCKED] 期望哈希: $expected" -ForegroundColor Red
        Write-Host "[BLOCKED] 阻断原因: 不支持 Epic 平台" -ForegroundColor Red
        throw "[BLOCKED] 检测到 Epic Games 版 SnowRunner，当前仅支持 Steam 版本。检测目录=$BinPath；平台=$PlatformHint；实际哈希=$actual；期望哈希=$expected；原因=不支持 Epic 平台"
    }
    if ($PlatformHint -eq 'MSStore') {
        Write-Host "[BLOCKED] 检测到 Microsoft Store / Xbox 版 SnowRunner，当前仅支持 Steam 版本。" -ForegroundColor Red
        Write-Host "[BLOCKED] 检测目录: $BinPath" -ForegroundColor Red
        Write-Host "[BLOCKED] 平台判定: $PlatformHint" -ForegroundColor Red
        Write-Host "[BLOCKED] 实际哈希: $actual" -ForegroundColor Red
        Write-Host "[BLOCKED] 期望哈希: $expected" -ForegroundColor Red
        Write-Host "[BLOCKED] 阻断原因: 不支持 Microsoft Store / Xbox 平台" -ForegroundColor Red
        throw "[BLOCKED] 检测到 Microsoft Store / Xbox 版 SnowRunner，当前仅支持 Steam 版本。检测目录=$BinPath；平台=$PlatformHint；实际哈希=$actual；期望哈希=$expected；原因=不支持 Microsoft Store / Xbox 平台"
    }
    if ($PlatformHint -ne 'Steam') {
        Write-Host "[BLOCKED] 无法确认为受支持的 Steam 版本。" -ForegroundColor Red
        Write-Host "[BLOCKED] 检测目录: $BinPath" -ForegroundColor Red
        Write-Host "[BLOCKED] 平台判定: $PlatformHint" -ForegroundColor Red
        Write-Host "[BLOCKED] 实际哈希: $actual" -ForegroundColor Red
        Write-Host "[BLOCKED] 期望哈希: $expected" -ForegroundColor Red
        Write-Host "[BLOCKED] 阻断原因: 未检测到 steam_api64.dll、steamapps\common 特征或 SnowRunner.exe PE 导入表中的 steam_api64.dll" -ForegroundColor Red
        throw "[BLOCKED] 无法确认为受支持的 Steam 版本。检测目录=$BinPath；平台=$PlatformHint；实际哈希=$actual；期望哈希=$expected；原因=未检测到 steam_api64.dll、steamapps\common 特征或 PE 导入表中的 steam_api64.dll"
    }
    $hasSteamDll = Test-FileSafe (Join-PathSafe $BinPath 'steam_api64.dll')
    $inSteamApps = $BinPath -match '(?i)[\\/]steamapps[\\/]common[\\/]'
    if (-not $hasSteamDll -and -not $inSteamApps) {
        $peInfo = Get-Pe64ImportSummary $ExePath
        if ($peInfo.HasSteamApi) {
            Write-Host "[WARN] 目录不在 steamapps\common 且缺少 steam_api64.dll，已凭 SnowRunner.exe PE 导入表确认为移动后的 Steam 版；实际启动游戏仍需完整 Steam 运行库。" -ForegroundColor Yellow
        }
    }
    if ($expected -and $actual -eq $expected) {
        Write-Host "[OK] Steam 游戏版本与发行包基准匹配（SHA-256: $actual）。" -ForegroundColor Green
        return [pscustomobject]@{ Verified = $true; ActualHash = $actual; ExpectedHash = $expected }
    }
    if (!(Test-Pe64Executable $ExePath)) {
        Write-Host "[BLOCKED] 目标 SnowRunner.exe 不是有效的 64 位 PE32+ 可执行文件。" -ForegroundColor Red
        Write-Host "[BLOCKED] 检测目录: $BinPath" -ForegroundColor Red
        Write-Host "[BLOCKED] 平台判定: $PlatformHint" -ForegroundColor Red
        Write-Host "[BLOCKED] 实际哈希: $actual" -ForegroundColor Red
        Write-Host "[BLOCKED] 期望哈希: $expected" -ForegroundColor Red
        Write-Host "[BLOCKED] 阻断原因: PE64 校验失败" -ForegroundColor Red
        throw "[BLOCKED] 目标 SnowRunner.exe 不是有效的 64 位 PE32+ 可执行文件。检测目录=$BinPath；平台=$PlatformHint；实际哈希=$actual；期望哈希=$expected；原因=PE64 校验失败"
    }
    Write-Host "[WARN] 检测到未在发行包基准清单中的 Steam 版 SnowRunner.exe，已通过 64 位 PE 校验并放行自动安装。" -ForegroundColor Yellow
    Write-Host "[WARN] 检测目录: $BinPath" -ForegroundColor Yellow
    Write-Host "[WARN] 实际哈希: $actual" -ForegroundColor Yellow
    Write-Host "[WARN] 期望哈希: $expected" -ForegroundColor Yellow
    Write-Host "[WARN] 说明: 该版本未经本包基准哈希核验（可能为游戏更新或不同测试环境）；游戏启动时 SR_Engine 仍会对各 Hook 站点执行动态签名校验并安全跳过不兼容项。" -ForegroundColor Yellow
    return [pscustomobject]@{ Verified = $false; ActualHash = $actual; ExpectedHash = $expected }
}

# A section name is a collision candidate, never proof of ownership.
function Test-EngineCandidate([string]$path) {
    $r=[IO.BinaryReader]::new([IO.File]::OpenRead($path))
    try {
        $f=$r.BaseStream
        if ($f.Length -lt 64 -or $r.ReadUInt16() -ne 0x5a4d) { return $false }
        $f.Position=60
        $nt=[long]$r.ReadUInt32()
        if ($nt -gt $f.Length-26) { return $false }
        $f.Position=$nt
        if ($r.ReadUInt32() -ne 0x4550 -or $r.ReadUInt16() -ne 0x8664) { return $false }
        $count=$r.ReadUInt16()
        $f.Position=$nt+20
        $section=$nt+24+$r.ReadUInt16()
        if (!($r.ReadUInt16() -band 0x2000) -or $r.ReadUInt16() -ne 0x20b) { return $false }
        for ($i=0;$i -lt $count -and $section -le $f.Length-40;$i++) {
            $f.Position=$section
            if ($r.ReadUInt64() -eq 0x000067666372732eL) { return $true } # .srcfg
            $section+=40
        }
        return $false
    } finally { $r.Dispose() }
}

function Assert-NoAdjacentData([string]$base) {
    $adjacentHome = Join-PathSafe $base 'SR_Plugin'
    if (!(Test-PlainPath $adjacentHome $true)) { return }
    foreach ($dir in @($adjacentHome,(Join-PathSafe $adjacentHome 'Config'),(Join-PathSafe $adjacentHome 'Runtime'))) {
        if (!(Test-PlainPath $dir $true)) { continue }
        foreach ($item in [IO.Directory]::EnumerateFileSystemEntries($dir)) {
            if ([IO.Path]::GetFileName($item) -match '(\.pending$|^(SR_Engine\.(asi|dll|disabled)|(240Hz|SR_Tweaks|SR_Coop)\.ini|SR_(Defaults|Switch)\.v2|(removed|layout|installed)\.json)$)') {
                throw "[BLOCKED] 非标准数据位置，保留原件，请先在 SRConfig 核对 $item"
            }
        }
    }
}

function Get-FreeCoexistProxies([string]$BinPath) {
    $free = New-Object System.Collections.Generic.List[string]
    foreach ($slot in @('version','hid','iphlpapi','dinput8')) {
        $p = Join-PathSafe $BinPath ($slot + '.dll')
        $exists = $true
        try { [void][IO.File]::GetAttributes($p) }
        catch [IO.FileNotFoundException] { $exists = $false }
        catch [IO.DirectoryNotFoundException] { $exists = $false }
        catch { $exists = $true }
        if (-not $exists) { $free.Add($slot) }
    }
    return @($free)
}

function Find-ActiveTestProfiles([string]$BinPath) {
    $found = [Collections.ArrayList]::new()
    $roots = @(
        @{ Dir = (Join-PathSafe $BinPath '_backups\ini_user_profile'); Legacy = $true }
        @{ Dir = (Join-PathSafe $BinPath 'SR_Plugin\Backups\ini_user_profile'); Legacy = $false }
        @{ Dir = (Join-PathSafe $BinPath 'plugins\SR_Plugin\Backups\ini_user_profile'); Legacy = $false }
        @{ Dir = (Join-PathSafe $BinPath 'scripts\SR_Plugin\Backups\ini_user_profile'); Legacy = $false }
        @{ Dir = (Join-PathSafe $BinPath 'mods\SR_Plugin\Backups\ini_user_profile'); Legacy = $false }
    )
    foreach ($entry in $roots) {
        $dir = $entry.Dir
        if (!(Test-PlainPath $dir $true)) { continue }
        foreach ($marker in @('ACTIVE_DEFAULT_PROFILE.json','ACTIVE_POWER_TEST.json')) {
            $mp = Join-PathSafe $dir $marker
            if (Test-PlainPath $mp $false) {
                $kind = if ($marker -eq 'ACTIVE_DEFAULT_PROFILE.json') { 'DEFAULT_TEST' } else { 'POWER_TEST' }
                [void]$found.Add([pscustomobject]@{
                    MarkerPath   = $mp
                    ProfileDir   = $dir
                    MarkerName   = $marker
                    Kind         = $kind
                    IsLegacyRoot = [bool]$entry.Legacy
                })
            }
        }
    }
    return @($found)
}

function Test-LegacyBackupsOnlyTestProfile([string]$BinPath) {
    $base = Join-PathSafe $BinPath '_backups'
    if (!(Test-PlainPath $base $true)) { return $false }
    if (Test-PlainPath (Join-PathSafe $base 'last_deploy.json') $false) { return $false }
    $items = @([IO.Directory]::GetFileSystemEntries($base))
    if ($items.Count -ne 1) { return $false }
    if ([IO.Path]::GetFileName($items[0]) -ine 'ini_user_profile') { return $false }
    $profileDir = Join-PathSafe $base 'ini_user_profile'
    if (!(Test-PlainPath $profileDir $true)) { return $false }
    return (Test-PlainPath (Join-PathSafe $profileDir 'ACTIVE_DEFAULT_PROFILE.json') $false) -or
           (Test-PlainPath (Join-PathSafe $profileDir 'ACTIVE_POWER_TEST.json') $false)
}

function Inspect-TestProfilePlan([object[]]$Profiles, [string]$Mode) {
    $iniWhitelist = @('240Hz.ini','SR_Tweaks.ini','SR_Coop.ini')
    $byDir = $Profiles | Group-Object -Property ProfileDir
    foreach ($g in $byDir) {
        if ($g.Count -gt 1) {
            throw "[BLOCKED] 同一目录同时存在多个测试配置标记，请人工核对 $($g.Name)"
        }
    }
    $restoreItems = [Collections.ArrayList]::new()
    $archiveFiles = [Collections.ArrayList]::new()
    $fingerprint = New-Object System.Collections.Generic.List[string]
    $fingerprint.Add("test_profile_mode=$Mode")
    foreach ($p in $Profiles) {
        $markerHash = Get-SafeUpperSha256 $p.MarkerPath '测试配置标记'
        $fingerprint.Add("tp_marker=$($p.MarkerPath)=$markerHash")
        [void]$archiveFiles.Add([pscustomobject]@{ Source = $p.MarkerPath; Name = $p.MarkerName; Hash = $markerHash; ProfileDir = $p.ProfileDir })
        $knownBackups = if ($p.Kind -eq 'POWER_TEST') { @('240Hz.before_power.ini') } else { $iniWhitelist }
        foreach ($bn in $knownBackups) {
            $bp = Join-PathSafe $p.ProfileDir $bn
            if (Test-PlainPath $bp $false) {
                $bh = Get-SafeUpperSha256 $bp "测试配置备份 $bn"
                $fingerprint.Add("tp_backup=$bp=$bh")
                [void]$archiveFiles.Add([pscustomobject]@{ Source = $bp; Name = $bn; Hash = $bh; ProfileDir = $p.ProfileDir })
            }
        }
        if ($Mode -eq 'RestoreUser') {
            $mk = $null
            try { $mk = [IO.File]::ReadAllText($p.MarkerPath, [Text.Encoding]::UTF8) | ConvertFrom-Json }
            catch { throw "[BLOCKED] 测试配置标记 JSON 损坏，无法安全恢复，请保留现场 $($p.MarkerPath)" }
            if ($p.Kind -eq 'POWER_TEST') {
                $origHash = ([string]$mk.orig_sha256).Trim().ToUpperInvariant()
                if ($origHash -notmatch '^[0-9A-F]{64}\z') { throw "[BLOCKED] 测试配置标记缺少有效原始哈希 $($p.MarkerPath)" }
                $bp = Join-PathSafe $p.ProfileDir '240Hz.before_power.ini'
                if (!(Test-PlainPath $bp $false)) { throw "[BLOCKED] 缺少个人配置备份 $bp，无法执行 RestoreUser；如确认放弃旧备份可改用 -RecoverTestProfile ArchiveKeepCurrent。" }
                $actual = Get-SafeUpperSha256 $bp '240Hz.before_power.ini'
                if ($actual -ne $origHash) { throw "[BLOCKED] 个人配置备份哈希不匹配 ($bp)，期望=$origHash，实际=$actual。已保留原件，未修改配置。" }
                [void]$restoreItems.Add([pscustomobject]@{ Name = '240Hz.ini'; Source = $bp; ExpectedHash = $origHash })
            } else {
                $seen = @{}
                foreach ($entry in @($mk.files)) {
                    $iname = [string]$entry.name
                    if ($iname -notin $iniWhitelist -or $seen.ContainsKey($iname) -or $entry.existed -isnot [bool]) {
                        throw "[BLOCKED] 测试配置标记条目无效 ($iname)：$($p.MarkerPath)"
                    }
                    $seen[$iname] = $true
                    if ($entry.existed) {
                        $origHash = ([string]$entry.orig_sha256).Trim().ToUpperInvariant()
                        if ($origHash -notmatch '^[0-9A-F]{64}\z') { throw "[BLOCKED] 测试配置标记缺少有效原始哈希 ($iname)：$($p.MarkerPath)" }
                        $bp = Join-PathSafe $p.ProfileDir $iname
                        if (!(Test-PlainPath $bp $false)) { throw "[BLOCKED] 缺少个人配置备份 $bp，无法执行 RestoreUser；如确认放弃旧备份可改用 -RecoverTestProfile ArchiveKeepCurrent。" }
                        $actual = Get-SafeUpperSha256 $bp "个人配置备份 $iname"
                        if ($actual -ne $origHash) { throw "[BLOCKED] 个人配置备份哈希不匹配 ($bp)，期望=$origHash，实际=$actual。已保留原件，未修改配置。" }
                        [void]$restoreItems.Add([pscustomobject]@{ Name = $iname; Source = $bp; ExpectedHash = $origHash })
                    } elseif (-not [string]::IsNullOrEmpty([string]$entry.orig_sha256)) {
                        throw "[BLOCKED] 测试配置标记条目冲突 ($iname)：$($p.MarkerPath)"
                    }
                }
                if ($seen.Count -eq 0) { throw "[BLOCKED] 测试配置标记缺少 files 记录：$($p.MarkerPath)" }
            }
        }
    }
    return [pscustomobject]@{
        Mode            = $Mode
        Profiles        = @($Profiles)
        RestoreItems    = @($restoreItems)
        ArchiveFiles    = @($archiveFiles)
        FingerprintRows = @($fingerprint)
    }
}

function Complete-TestProfileRecovery([string]$HomeDir, $Plan) {
    if ($null -eq $Plan -or !@($Plan.Profiles).Count) { return }
    $backupsDir = Join-PathSafe $HomeDir 'Backups'
    if (!(Test-PlainPath $backupsDir $true)) { throw "归档目录不可用 $backupsDir" }
    $stamp = (Get-Date).ToUniversalTime().ToString('yyyyMMddHHmmss') + '-' + ([guid]::NewGuid().ToString('N').Substring(0, 8))
    $destDir = Join-PathSafe $backupsDir ("recovered-test-profile-$stamp")
    [void][IO.Directory]::CreateDirectory($destDir)
    [void](Test-PlainPath $destDir $true)
    $archivedSources = New-Object System.Collections.Generic.List[string]
    foreach ($af in @($Plan.ArchiveFiles)) {
        if (!(Test-PlainPath $af.Source $false)) { continue }
        $target = Join-PathSafe $destDir $af.Name
        if (Test-PlainPath $target $false) {
            $target = Join-PathSafe $destDir (([guid]::NewGuid().ToString('N').Substring(0, 6)) + '-' + $af.Name)
        }
        [IO.File]::Copy($af.Source, $target, $false)
        $copiedHash = Get-SafeUpperSha256 $target "归档副本 $($af.Name)"
        if ($copiedHash -ne $af.Hash) { throw "归档校验失败 $target" }
        $archivedSources.Add($af.Source)
    }
    if ($Plan.Mode -eq 'RestoreUser') {
        $configDir = Join-PathSafe $HomeDir 'Config'
        if (!(Test-PlainPath $configDir $true)) { throw "配置目录不可用 $configDir" }
        foreach ($item in @($Plan.RestoreItems)) {
            $dst = Join-PathSafe $configDir $item.Name
            $tmp = Join-PathSafe $configDir ($item.Name + '.restore.tmp')
            [IO.File]::Copy($item.Source, $tmp, $true)
            $tmpHash = Get-SafeUpperSha256 $tmp "恢复临时文件 $($item.Name)"
            if ($tmpHash -ne $item.ExpectedHash) {
                try { [IO.File]::Delete($tmp) } catch {}
                throw "恢复个人配置校验失败 $($item.Name)"
            }
            if (Test-PlainPath $dst $false) { [IO.File]::Delete($dst) }
            [IO.File]::Move($tmp, $dst)
            $finalHash = Get-SafeUpperSha256 $dst "个人配置 $($item.Name)"
            if ($finalHash -ne $item.ExpectedHash) { throw "写入个人配置后复核失败 $($item.Name)" }
            Write-Host "[RESTORED] 已恢复个人配置 $dst（SHA256=$($finalHash.Substring(0,12))）" -ForegroundColor Green
        }
    }
    foreach ($src in ($archivedSources | Select-Object -Unique)) {
        if (Test-PlainPath $src $false) { [IO.File]::Delete($src) }
    }
    foreach ($p in @($Plan.Profiles)) {
        try {
            if ((Test-PlainPath $p.ProfileDir $true) -and [IO.Directory]::GetFileSystemEntries($p.ProfileDir).Length -eq 0) {
                [IO.Directory]::Delete($p.ProfileDir, $false)
            }
            if ($p.IsLegacyRoot) {
                $legacyBase = Join-PathSafe $ResolvedBin '_backups'
                if ((Test-PlainPath $legacyBase $true) -and [IO.Directory]::GetFileSystemEntries($legacyBase).Length -eq 0) {
                    [IO.Directory]::Delete($legacyBase, $false)
                }
            }
        } catch {}
    }
    Write-Host "[OK] 已归档旧测试配置标记至 $destDir（模式：$($Plan.Mode)）。" -ForegroundColor Green
}

function Get-FirstInstallSnapshot([string[]]$lifecycleRows = @(), [hashtable]$summary = @{}) {
    if (!$lifecycleRows.Count) { Assert-EmptyLayout }
    if (!$DryRun -and (Get-Process -Name SnowRunner -ErrorAction SilentlyContinue)) { throw '请先退出游戏' }
    foreach ($node in @($ResolvedBin,$PkgDir)) {
        for ($d=[IO.DirectoryInfo]::new($node); $d; $d=$d.Parent) {
            if (!(Test-PlainPath $d.FullName $true)) { throw "路径已变化 $d" }
        }
    }
    if (Test-PlainPath (Join-PathSafe $ResolvedBin '.sr-trial.json') $false) { throw '[BLOCKED] 存在进行中的试加载' }
    if (Test-PlainPath (Join-PathSafe $ResolvedBin '.SRConfig\busy') $false) { throw '另有配置操作进行中' }
    $rows = [Collections.Generic.List[string]]::new()
    foreach ($line in $lifecycleRows) { $rows.Add($line) }
    if ($script:testProfilePlan) {
        $liveProfiles = @(Find-ActiveTestProfiles $ResolvedBin)
        if (!$liveProfiles.Count) { throw '测试配置现场已变化，请重新预演' }
        $freshTp = Inspect-TestProfilePlan -Profiles $liveProfiles -Mode $script:ActiveRecoverTestProfile
        foreach ($fp in @($freshTp.FingerprintRows)) { $rows.Add($fp) }
    }
    $risks = [Collections.Generic.List[string]]::new()
    $manualProxy = !$lifecycleRows.Count -and $Entry -in @('version','dinput8','hid','iphlpapi','AutoCoexist')
    if ($manualProxy -and (Test-PlainPath (Join-PathSafe $ResolvedBin $loader) $false)) {
        throw "[BLOCKED] $loader 已占用，保留原件，请另选入口"
    }
    foreach ($path in @($manifestPath,$exe)) {
        if (!(Test-PlainPath $path $false)) { throw "文件已变化 $path" }
        $hash = Get-SafeUpperSha256 $path '安装输入'
        if ($path -eq $exe -and $actualExeHash -and $hash -ne $actualExeHash) { throw '游戏已变化' }
        $rows.Add("$path=$hash@" + (Get-InstallIdentity $path $hash))
    }
    $extraRoots = @('modloader')
    if (Test-PlainPath (Join-PathSafe $ResolvedBin 'OptiScaler') $true) { $extraRoots += 'OptiScaler\plugins' }
    foreach ($folder in (@($folders) + $extraRoots | Sort-Object -Unique)) {
        $dir = Join-PathSafe $ResolvedBin $folder
        if (!(Test-PlainPath $dir $true)) { continue }
        $rows.Add("dir=$dir")
        if ($folder -eq 'update' -and [IO.Directory]::GetFileSystemEntries($dir).Length) { $risks.Add($dir) }
        $scan = @($dir)
        if ($folder -in @('plugins','scripts','update')) {
            foreach ($sub in [IO.Directory]::EnumerateDirectories($dir)) {
                [void](Test-PlainPath $sub $true)
                $rows.Add("sub=$sub")
                $scan += $sub
            }
        }
        foreach ($base in $scan) {
            if (($folder -in $extraRoots -or $folder -eq 'update' -or $base -ne $dir) -and
                [IO.Path]::GetFileName($base) -notin @('SR_Plugin','bak','backup','backups','.cache','log','temp','tmp','withdraw','撤回','_backups','cache','logs','SR_Logs','rescue','recovery','stage','staging','pending','withdrawn','removed','disabled','rollback','备份','缓存','日志','救援','暂存','已撤回') -and
                [IO.Path]::GetFileName($base) -notlike '.sr-new-*' -and
                !($folder -eq 'update' -and $base -match '\.(pending|tmp|new|part)$')) {
                Assert-NoAdjacentData $base
            }
            foreach ($file in [IO.Directory]::EnumerateFiles($base)) {
                $name = [IO.Path]::GetFileName($file)
                $ext = [IO.Path]::GetExtension($name)
                if ($name -match '^SR_Probe_[ABCDEFGH]_[0-9a-f]{32}\.(asi|dll)$') { throw "[BLOCKED] 存在未清理的试加载文件 $file" }
                if ($lifecycleRows.Count -and ($file -eq $livePath -or $file -eq $entryPath)) { continue }
                $config = $name -in @('powrprof.ini','dinput8.ini','global.ini','winmm.ini','version.ini')
                if ($name -in @('SR_Coop.ini','SR_Tweaks.ini','240Hz.ini','SR_Defaults.v2','SR_GuestSix.once','SR_GuestSix.used') -or
                    $name -match '^(SR_Engine|240Hz|SR_Tweaks|SR_Coop)\.(asi|dll)$') { throw "[BLOCKED] 请先核对旧安装 $file" }
                $backupEntry = !$folder -and $name -eq 'dinput8.dll.spotter-backup'
                if ($ext -notin @('.asi','.dll','.cxx') -and !$config -and !$backupEntry -and $folder -ne 'update') { continue }
                $hash = Get-SafeUpperSha256 $file '加载候选'
                $rows.Add("$file=$hash@" + (Get-InstallIdentity $file $hash))
                if ($manualProxy -and !$folder -and $ext -eq '.dll' -and $name -in ($choices + @('winmm.dll'))) {
                    # Also reject locally rebuilt or renamed copies of our loader.
                    $info = [IO.FileInfo]::new($file)
                    if ($info.Length -gt 128MB) { throw "[BLOCKED] 入口过大，无法核实是否为本套代理 $file" }
                    $image = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($file))
                    if ($image.Contains('SR_Engine.asi')) { throw "[BLOCKED] 疑似本套入口，先核对 $file" }
                }
                if ($hash -in $proxyHashes -or $conflicts[$hash] -eq 'winmm.dll') {
                    throw "[BLOCKED] 已有自有代理，不能判断其他宿主能否独立加载 $file"
                }
                if ($hash -eq $engineHash -or $conflicts.ContainsKey($hash) -or
                    ($ext -in @('.dll','.asi') -and (Test-EngineCandidate $file))) { throw "[BLOCKED] 发现其他引擎或独立模块 $file" }
                if ($folder -or $ext -ne '.dll' -or $name -match '^(winmm|version|dinput8|powrprof|wintrust|dxgi|d3d9|d3d10|d3d11|d3d12|dsound|wininet|winhttp|binkw64|bink2w64|xinput.*|openal32|x3daudio1_7|xapofx1_5|dbghelp|cryptbase|msacm32|winspool|hid|iphlpapi|xidi\.64)\.dll$' -or
                    $hash -eq $relManifest.asi_loader.files.'dinput8.dll') {
                    $risks.Add($file)
                }
            }
        }
    }
    foreach ($file in $risks) { Write-Host "[KEEP] 可能影响加载，保留 $file" }
    $freeCoexist = @(Get-FreeCoexistProxies $ResolvedBin)
    $coexistHint = if ($freeCoexist.Count) {
        "可用空闲自有入口：$($freeCoexist -join ' / ')。如需保留原宿主独立共存，可改用 -Entry AutoCoexist 或 -Entry $($freeCoexist[0])。"
    } else {
        '当前所有自有入口槽位均已占用，请先核对已有宿主。'
    }
    if (!$manualProxy -and !$lifecycleRows.Count -and $risks -contains (Join-PathSafe $ResolvedBin 'powrprof.dll')) {
        $otherHosts = @($risks | Where-Object {
            [IO.Path]::GetDirectoryName($_) -eq $ResolvedBin -and [IO.Path]::GetExtension($_) -eq '.dll' -and
            [IO.Path]::GetFileName($_) -ne 'powrprof.dll'
        })
        Write-Host '[KEEP] powrprof.dll 暂不作为加载入口，保留原件。仅可复用其他已确认的宿主，或选用空闲自有入口独立共存。'
        if (!$otherHosts.Count) { throw "[BLOCKED] powrprof.dll 可能被系统同名库抢先加载。$coexistHint" }
    }
    if ($manualProxy -and $risks.Count) {
        $summary.coexist = $true
        Write-Host "[WARN] 独立共存 · 保留已有宿主原件不动，仅新增 $loader。其他宿主也可能扫描引擎，启动异常时先停用本套引擎并核对加载位置。"
    }
    if (!$manualProxy -and !$lifecycleRows.Count -and !$reuse -and $risks.Count) { throw "[BLOCKED] 不能叠加入口。请先核对宿主和插件 $($risks -join '、')。$coexistHint" }
    if (!$lifecycleRows.Count -and $reuse -and $Entry -notin @('HostedRoot','NestedRoot') -and !(Resolve-HostFolder $HostFolder)) { throw '托管目录丢失' }
    if (Test-PlainPath (Join-PathSafe $ResolvedBin '_backups\last_deploy.json') $false) { throw '旧版部署记录出现' }
    $rows.Add("$ResolvedBin")
    foreach ($name in $choices) {
        if ([IO.Directory]::Exists((Join-PathSafe $ResolvedBin $name))) { $rows.Add("occupied=$name") }
    }
    $sha = [Security.Cryptography.SHA256]::Create()
    try {
        $envHash = [BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes((($rows | Sort-Object) -join '|')))).Replace('-','')
        if ($DryRun) { Write-Host "[ENV] $envHash" }
        return [BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes("$envHash|$Entry|$engine|$loader"))).Replace('-','')
    }
    finally { $sha.Dispose() }
}


# v2 suspension is one no-replace rename. The original layout and file ID survive either
# side of a process interruption. No path supplied by a files[] row is ever executed.
# Cache only our own programs, after the commit rename. Never execute the package frontend here.
function Save-RecoveryPayload([string]$homeDir,[bool]$own) {
    try {
        Add-Type -AssemblyName System.IO.Compression
        $cache = Join-PathSafe $homeDir '.Recovery'
        if (!(Test-PlainPath $homeDir $true)) { throw $homeDir }
        if (!(Test-PlainPath $cache $true)) {
            [void][IO.Directory]::CreateDirectory($cache)
            [void](Test-PlainPath $cache $true)
            [IO.File]::SetAttributes($cache,([IO.File]::GetAttributes($cache) -bor [IO.FileAttributes]::Hidden))
        }
        $sources = @{'SR_Engine.asi'=$engineHash;'SRConfig.exe'=$bundleHashes['SRConfig.exe']}
        if ($own) { $sourceName=$proxySources[$loader]; $sources[$sourceName]=$pkgMap[$sourceName].sha256 }
    } catch { Write-Host "[WARN] 恢复目录不可用，请保留发行包 $_"; return }
    foreach ($name in $sources.Keys) {
        try {
            $digest = $sources[$name]
            $path = Join-PathSafe $cache ($digest+'.zip')
            if (Test-PlainPath $path $false) { continue }
            $tmp = Join-PathSafe $cache ([guid]::NewGuid().ToString('N')+'.part')
            $inputFile = [IO.File]::OpenRead((Join-PathSafe $PkgDir $name))
            try {
                $sha = [Security.Cryptography.SHA256]::Create()
                try { if ([BitConverter]::ToString($sha.ComputeHash($inputFile)).Replace('-','') -ne $digest) { throw $name } }
                finally { $sha.Dispose() }
                $inputFile.Position=0
                $file = [IO.File]::Open($tmp,'CreateNew','Write','None')
                try {
                    $zip = [IO.Compression.ZipArchive]::new($file,'Create',$true)
                    try {
                        $outStream = $zip.CreateEntry('sha256').Open()
                        try { $outStream.Write([Text.Encoding]::ASCII.GetBytes($digest),0,64) } finally { $outStream.Dispose() }
                        $outStream = $zip.CreateEntry('payload').Open()
                        try { $inputFile.CopyTo($outStream) } finally { $outStream.Dispose() }
                    } finally { $zip.Dispose() }
                    $file.Flush($true)
                } finally { $file.Dispose() }
            } finally { $inputFile.Dispose() }
            [IO.File]::Move($tmp,$path)
        } catch { Write-Host "[WARN] 恢复包未写入 $name，请保留发行包 $_" }
    }
}

function Assert-InstallPaths([string]$bin, [string]$data, [string]$stagePath, [bool]$bundled) {
    # Windows PowerShell uses legacy directory creation and native file handles.
    $homeDir = Join-PathSafe $bin $data
    $dir = Join-PathSafe $stagePath $(if ($bundled) { 'ThirdParty\ASI-Loader' } else { 'Diagnostics' })
    $leaf = Join-PathSafe $stagePath $(if ($bundled) { 'ThirdParty\ASI-Loader\LICENSE.txt' } else { 'Diagnostics\install.txt' })
    $guard = Join-PathSafe $homeDir 'Runtime\SR_Engine.disabled'
    foreach ($path in @($guard,$leaf,$dir)) {
        $limit = if ($path -eq $dir) { 247 } else { 259 }
        if ($path.Length -gt $limit) {
            throw "路径过长，请移至较短的 Steam 库并重新指定 Bin，至少缩短 $($path.Length-$limit) 个字符。受限路径 $path"
        }
    }
    $cache = Join-PathSafe $homeDir ('.Recovery\' + ('0'*64) + '.zip')
    if ($cache.Length -ge 260) { Write-Host "[WARN] 恢复缓存路径过长，请保留发行包或使用较短的 Steam 库 $cache" }
}

function Assert-InstallState([string]$homeDir) {
    foreach ($dir in @('Runtime','Backups')) {
        if (!(Test-PlainPath (Join-PathSafe $homeDir $dir) $true)) { throw "首装目录变化 $homeDir\$dir" }
    }
    foreach ($item in @('Backups\busy','Runtime\SR_Engine.disabled','Runtime\SR_Switch.v2','Runtime\SR_Defaults.v2',
            'Runtime\removed.json','Runtime\installed.json')) {
        if (Test-PlainPath (Join-PathSafe $homeDir $item) $false) { throw "首装状态冲突，请保留现场 $homeDir\$item" }
    }
    foreach ($file in [IO.Directory]::GetFileSystemEntries((Join-PathSafe $homeDir 'Runtime'),'*.pending')) {
        if ([IO.Path]::GetFileName($file) -notmatch '^(install|[0-9]+)\.pending\z') { throw "另有未完成操作 $file" }
    }
}

function Complete-FirstInstall($homeDir,$rows,$hash,$recordId,$intentId) {
    Assert-InstallState $homeDir
    foreach ($pending in [IO.Directory]::GetFileSystemEntries((Join-PathSafe $homeDir 'Runtime'),'*.pending')) {
        if ([IO.Path]::GetFileName($pending) -ne 'install.pending') { throw "仍有未发布的文件 $pending" }
    }
    foreach ($row in $rows) {
        $live=Join-PathSafe $ResolvedBin $row.rel_dest
        for ($node=[IO.Directory]::GetParent($live); $node; $node=$node.Parent) { [void](Test-PlainPath $node.FullName $true) }
        [void][InstallFile]::Check($live,$row.sha256,$row.file_id,'')
    }
    [void][InstallFile]::Check((Join-PathSafe $homeDir 'Runtime\layout.json'),$hash,$recordId,'')
    if (Get-Process SnowRunner -ErrorAction SilentlyContinue) { throw '游戏运行中' }
    [void][InstallFile]::Check((Join-PathSafe $homeDir 'Runtime\install.pending'),$hash,$intentId,(Join-PathSafe $homeDir 'Runtime\installed.json'))
}

function Install-FirstLayout {
    if ($blocked.Count -or $unchecked.Count -or
        $PkgDir.StartsWith($ResolvedBin + '\',[StringComparison]::OrdinalIgnoreCase) -or $PkgDir -eq $ResolvedBin) {
        throw '[BLOCKED] 请核对冲突并在游戏目录外解压'
    }
    $freeSlots = @(Get-FreeCoexistProxies $ResolvedBin)
    if ($Entry -eq 'Auto' -and !$NonInteractive -and !$DryRun) {
        $existingHosts = @([IO.Directory]::EnumerateFiles($ResolvedBin) | Where-Object {
            [IO.Path]::GetFileName($_) -match '^(winmm|version|dinput8|powrprof|wintrust|dxgi|d3d9|d3d10|d3d11|d3d12|dsound|wininet|winhttp|binkw64|bink2w64|xinput.*|openal32|x3daudio1_7|xapofx1_5|dbghelp|cryptbase|msacm32|winspool|hid|iphlpapi|xidi\.64)\.dll$'
        })
        if ($existingHosts.Count) {
            if (!$freeSlots.Count) {
                throw "[BLOCKED] 检测到已有宿主/代理（$((@($existingHosts | ForEach-Object { [IO.Path]::GetFileName($_) })) -join '、')），且全部自有入口槽位均已占用，保留原件。"
            }
            $recommended = $freeSlots[0]
            Write-Host ("[INFO] 检测到已有宿主/代理：{0}（保留原件不改动）" -f ((@($existingHosts | ForEach-Object { [IO.Path]::GetFileName($_) })) -join '、')) -ForegroundColor Yellow
            $answer = Read-Host ("可用空闲自有共存入口：{0}。直接回车使用推荐入口 {1}，或输入上述任一入口名独立共存安装，输入其他取消" -f (($freeSlots | ForEach-Object { $_.ToUpperInvariant() }) -join ' / '), $recommended.ToUpperInvariant())
            if ([string]::IsNullOrWhiteSpace($answer)) { $Entry = $recommended }
            elseif ($answer.ToLowerInvariant() -in $freeSlots) { $Entry = $answer.ToLowerInvariant() }
            else { throw '已取消' }
        } elseif (!$occupied.Count -and !$shared) {
            $answer = Read-Host '建议先用 SRConfig.exe 试加载。已确认无可用宿主，直接回车或输入 VERSION（默认）、DINPUT8、HID 或 IPHLPAPI 安装单个自有入口，或 UAL 安装通用入口，其他输入取消'
            if ([string]::IsNullOrWhiteSpace($answer)) { $Entry = 'version' } elseif ($answer -eq 'UAL') { $Entry = 'Universal' } elseif ($answer -in @('version','dinput8','hid','iphlpapi')) { $Entry=$answer.ToLowerInvariant() } else { throw '已取消' }
        }
    }
    $resolvedCoexistSlot = ''
    if ($Entry -eq 'AutoCoexist') {
        if (!$freeSlots.Count) {
            throw '[BLOCKED] 所有自有代理槽位（version/hid/iphlpapi/dinput8）均已占用，保留原件，无法自动共存。'
        }
        $resolvedCoexistSlot = $freeSlots[0]
        Write-Host "[PLAN] 自动共存选位 · 选中首个空闲自有入口 $resolvedCoexistSlot.dll（候选空闲：$($freeSlots -join ' / ')）" -ForegroundColor Cyan
    }
    $universal = $Entry -eq 'Universal'
    $reuse = $Entry -in @('HostedAsi','HostedDll','HostedRoot','NestedAsi','NestedDll','NestedRoot')
    $hosted = $reuse -or $universal
    $manualProxyMode = $Entry -in @('version','dinput8','hid','iphlpapi','AutoCoexist')
    $loader = if ($universal) { 'dinput8.dll' } elseif ($Entry -eq 'AutoCoexist') { $resolvedCoexistSlot + '.dll' } elseif (!$reuse) { if ($Entry -eq 'Auto') { 'version.dll' } else { $Entry.ToLowerInvariant()+'.dll' } }
    $parentDir = if ($universal) { 'plugins' } elseif ($reuse) { $HostFolder } else { '' }
    if ($parentDir -and $parentDir -notin @('plugins','scripts','mods')) {
        throw '新首装只支持已核验的 plugins、scripts、mods 和 Bin，保留其他目录现场'
    }
    $dataDir = if ($parentDir) { "$parentDir\SR_Plugin" } else { 'SR_Plugin' }
    $stage = Join-PathSafe $ResolvedBin ('.sr-new-' + [guid]::NewGuid().ToString('N'))
    Assert-InstallPaths $ResolvedBin $dataDir $stage $universal
    $leaf = if ($Entry -in @('HostedDll','NestedDll')) { 'SR_Engine.dll' } else { 'SR_Engine.asi' }
    $engine = if (!$reuse -or $Entry -like 'Nested*') { "$dataDir\$leaf" }
              elseif ($HostFolder) { "$HostFolder\$leaf" } else { $leaf }
    if (!$reuse -and !$manualProxyMode -and $occupied.Count) { throw "[BLOCKED] 已有入口或同名目录，禁止叠加 $($occupied.Keys -join '、')" }
    if ($manualProxyMode -and $occupied.ContainsKey($loader)) { throw "[BLOCKED] $loader 已存在同名目录，保留原件，请另选入口" }
    $summary = @{}
    $token = Get-FirstInstallSnapshot -summary $summary
    if ($ExpectedPlan -and $ExpectedPlan -ne $token) { throw '[BLOCKED] 现场已变化，请重新预演' }
    Write-Host "[TARGET] $ResolvedBin"
    Write-Host "[PLAN] 首装 v2 · 引擎 $engine · 设置 $dataDir\Config · 日志 $dataDir\Logs · 终端 $dataDir\SRConfig.exe"
    if ($loader) { Write-Host "[PLAN] 唯一新增入口 $loader" }
    if ($universal) { Write-Host "[PLAN] 通用入口还会加载其他 ASI，可能启用脚本及 update 覆盖。随附许可保存在 $dataDir\ThirdParty\ASI-Loader。" }
    if ($reuse) { Write-Host '[PLAN] 沿用已有宿主，须自行确认扫描范围。保留原入口和配置。' }
    if ($hosted) { Write-Host '[PLAN] 同时创建 Bin\SR_Hosted.v2，防止目录丢失后误建旧配置。' }
    if ($script:testProfilePlan) {
        Write-Host ("[PLAN] 测试配置处理（{0}）· 提交后将归档原标记并{1}" -f $script:testProfilePlan.Mode, $(if ($script:testProfilePlan.Mode -eq 'RestoreUser') { "恢复 $(@($script:testProfilePlan.RestoreItems).Count) 份个人 INI 备份" } else { '保留现行/默认配置' }))
    }
    if ($DryRun) {
        Write-Host "[SNAPSHOT] $token"
        Write-SrToolEnvelope -Tool 'install' -Mode 'preview' -Status 'ok' -Snapshot $token
        return
    }
    if (!$NonInteractive) {
        if ((Read-Host '核对以上文件，输入 YES 安装') -ne 'YES') { return }
        $invokeParams = @{
            GameBin        = $ResolvedBin
            NonInteractive = $true
            ExpectedPlan   = $token
            Entry          = $Entry
            HostFolder     = $HostFolder
        }
        if ($script:ActiveRecoverTestProfile) { $invokeParams['RecoverTestProfile'] = $script:ActiveRecoverTestProfile }
        & $PSCommandPath @invokeParams
        exit $LASTEXITCODE
    }
    if (!$ExpectedPlan) { throw '请先用 -DryRun 预演，再传入 -ExpectedPlan 快照' }
    $targets = [ordered]@{
        "$dataDir\SRConfig.exe"='SRConfig.exe'
        "$dataDir\README.txt"='README_安装说明.txt'
    }
    foreach ($name in @('240Hz','SR_Tweaks','SR_Coop')) { $targets["$dataDir\Config\$name.ini"]="defaults\$name.default.ini" }
    if ($universal) {
        foreach ($name in @('LICENSE.txt','NOTICES.txt','SOURCE.txt')) { $targets["$dataDir\ThirdParty\ASI-Loader\$name"]="ThirdParty\ASI-Loader\$name" }
    }
    if ($hosted) { $targets['SR_Hosted.v2']='' }
    $targets[$engine]='SR_Engine.asi'
    if ($loader) { $targets[$loader] = if ($universal) { 'ThirdParty\ASI-Loader\dinput8.dll' } else { $proxySources[$loader] } }
    $size = 1MB
    foreach ($src in $targets.Values) { if ($src) { $size += [IO.FileInfo]::new((Join-PathSafe $PkgDir $src)).Length } }
    if ([IO.DriveInfo]::new([IO.Path]::GetPathRoot($ResolvedBin)).AvailableFreeSpace -lt $size) { throw '可用空间不足' }
    $pluginRoot = Join-PathSafe $ResolvedBin $dataDir
    $intentId = $null
    $dirs = [Collections.Generic.List[string]]::new()
    $ops = [Collections.Generic.List[object]]::new()
    $published = $false
    $committed = $false
    try {
        [void][IO.Directory]::CreateDirectory($stage)
        [void](Test-PlainPath $stage $true)
        $subdirs = @('Config','Logs','Runtime','Backups','Diagnostics','Feedback')
        if ($universal) { $subdirs += @('ThirdParty','ThirdParty\ASI-Loader') }
        foreach ($sub in $subdirs) {
            $path = Join-PathSafe $stage $sub
            [void][IO.Directory]::CreateDirectory($path)
            [void](Test-PlainPath $path $true)
        }
        foreach ($rel in $targets.Keys) {
            $src = $targets[$rel]
            $internal = $rel.StartsWith("$dataDir\") -and !($hosted -and $rel -eq $engine)
            $temp = if ($internal) { Join-PathSafe $stage $rel.Substring($dataDir.Length + 1) } else { Join-PathSafe $stage ("Runtime\" + $ops.Count + ".pending") }
            $hash = if (!$src) { 'E3B0C44298FC1C149AFBF4C8996FB92427AE41E4649B934CA495991B7852B855' }
                    elseif ($pkgMap[$src]) { $pkgMap[$src].sha256 } else { $bundleHashes[$src] }
            if ($src) { [IO.File]::Copy((Join-PathSafe $PkgDir $src),$temp,$false) }
            else { [IO.File]::WriteAllBytes($temp,[byte[]]@()) }
            $id = [InstallFile]::Check($temp,$hash,'','')
            $ops.Add([pscustomobject]@{rel=$rel;hash=$hash;id=$id;temp=$temp;internal=$internal;live=$false})
        }
        $data = [ordered]@{
            layout_version=2; state='complete'; game_bin=$ResolvedBin; engine_path=$engine; engine_sha256=$engineHash
            build_id=$relBuildId; mode=$(if ($hosted) {'hosted'} else {'proxy'}); proxy_entry=$(if ($reuse) {''} else {$loader})
            manual_proxy=([bool]$summary.coexist)
            loader_origin=$(if ($reuse) {'existing'} elseif ($universal) {'bundled'} else {'own'})
            loader_version=$(if ($universal) {$relManifest.asi_loader.version} else {''})
            files=@(foreach ($op in $ops) { @{rel_dest=$op.rel;sha256=$op.hash;file_id=$op.id;owned=$true} })
        }
        [IO.File]::WriteAllLines((Join-PathSafe $stage 'Diagnostics\install.txt'),[string[]]@(
            [DateTimeOffset]::Now.ToString('o'),"build=$relBuildId","entry=$Entry","engine=$engine","home=$dataDir","plan=$token"
        ),[Text.Encoding]::UTF8)
        $layoutPath = Join-PathSafe $stage 'Runtime\layout.json'
        $json = $data | ConvertTo-Json -Depth 6
        [IO.File]::WriteAllText($layoutPath,$json,[Text.UTF8Encoding]::new($false))
        if ([IO.File]::ReadAllText($layoutPath) -cne $json) { throw '记录校验失败' }
        $layoutHash = Get-SafeUpperSha256 $layoutPath '布局记录'
        $intent = Join-PathSafe $stage 'Runtime\install.pending'
        [IO.File]::Copy($layoutPath,$intent,$false)
        $intentId = [InstallFile]::Check($intent,$layoutHash,'','')
        $layoutId = [InstallFile]::Check($layoutPath,$layoutHash,'','')
        if ((Get-FirstInstallSnapshot) -ne $token) { throw '安装期间候选发生变化' }
        if ($universal -and !(Test-PlainPath (Join-PathSafe $ResolvedBin 'plugins') $true)) {
            $plugins = Join-PathSafe $ResolvedBin 'plugins'
            [void][IO.Directory]::CreateDirectory($plugins)
            [void](Test-PlainPath $plugins $true)
            $dirs.Add($plugins)
        }
        [void](Test-PlainPath $stage $true)
        foreach ($sub in $subdirs) { [void](Test-PlainPath (Join-PathSafe $stage $sub) $true) }
        if ($parentDir) { [void](Resolve-HostFolder $parentDir) }
        Assert-InstallState $stage
        [IO.Directory]::Move($stage,$pluginRoot)
        $published = $true
        foreach ($op in $ops) {
            if (Get-Process -Name SnowRunner -ErrorAction SilentlyContinue) { throw '安装期间游戏启动' }
            [void](Test-PlainPath $pluginRoot $true)
            $dst = Join-PathSafe $ResolvedBin $op.rel
            for ($node=[IO.Directory]::GetParent($dst); $node; $node=$node.Parent) { [void](Test-PlainPath $node.FullName $true) }
            if (!$op.internal) {
                [void](Test-PlainPath (Join-PathSafe $pluginRoot 'Runtime') $true)
                [void][InstallFile]::Check((Join-PathSafe $pluginRoot 'Runtime\layout.json'),$layoutHash,$layoutId,'')
                $pending = $pluginRoot + $op.temp.Substring($stage.Length)
                [void][InstallFile]::Check($pending,$op.hash,$op.id,$dst)
                $op.live = $true
            }
            [void][InstallFile]::Check($dst,$op.hash,$op.id,'')
        }
        Complete-FirstInstall $pluginRoot $data.files $layoutHash $layoutId $intentId
        $committed = $true
        Save-RecoveryPayload $pluginRoot (!$reuse -and !$universal -and !!$loader)
        if ($script:testProfilePlan) {
            Complete-TestProfileRecovery $pluginRoot $script:testProfilePlan
        }
        Write-Host "[OK] 已安装到 $pluginRoot。确认游戏重启后再核对插件是否生效。"
        Write-SrToolEnvelope -Tool 'install' -Mode 'apply' -Status 'ok' -Snapshot $token
    } catch {
        $failure=$_
        if ($committed) { throw $failure }
        try {
            if (Get-Process -Name SnowRunner -ErrorAction SilentlyContinue) { throw '游戏运行中，保留现场' }
            if ($published) {
                Assert-InstallState $pluginRoot
                [void][InstallFile]::Check((Join-PathSafe $pluginRoot 'Runtime\install.pending'),$layoutHash,$intentId,'')
                [void](Test-PlainPath $pluginRoot $true)
                foreach ($sub in $subdirs) { [void](Test-PlainPath (Join-PathSafe $pluginRoot $sub) $true) }
                [void][InstallFile]::Check((Join-PathSafe $pluginRoot 'Runtime\layout.json'),$layoutHash,$layoutId,'')
                for ($i=$ops.Count-1; $i -ge 0; $i--) {
                    $op=$ops[$i]
                    if (!$op.live) { continue }
                    $dst=Join-PathSafe $ResolvedBin $op.rel
                    for ($node=[IO.Directory]::GetParent($dst); $node; $node=$node.Parent) { [void](Test-PlainPath $node.FullName $true) }
                    [void][InstallFile]::Check($dst,$op.hash,$op.id,($pluginRoot + $op.temp.Substring($stage.Length)))
                }
                foreach ($op in $ops) {
                    [void][InstallFile]::Check(($pluginRoot + $op.temp.Substring($stage.Length)),$op.hash,$op.id,'')
                }
                $expected = @($ops | ForEach-Object { $pluginRoot + $_.temp.Substring($stage.Length) }) + @((Join-PathSafe $pluginRoot 'Diagnostics\install.txt'),(Join-PathSafe $pluginRoot 'Runtime\layout.json'),(Join-PathSafe $pluginRoot 'Runtime\install.pending'))
                $allowed = @($subdirs | ForEach-Object { Join-PathSafe $pluginRoot $_ })
                foreach ($dir in @($pluginRoot) + $allowed) {
                    foreach ($file in [IO.Directory]::GetFileSystemEntries($dir)) {
                        if ($file -notin $expected -and $file -notin $allowed) { throw "发现新文件，保留现场 $file" }
                    }
                }
                [IO.Directory]::Move($pluginRoot,$stage)
            }
            foreach ($op in $ops) {
                if ($op.temp.EndsWith('.asi')) { [void][InstallFile]::Check($op.temp,$op.hash,$op.id,($op.temp + '.pending')) }
            }
            foreach ($dir in $dirs) { [IO.Directory]::Delete($dir,$false) }
            Write-Host "[ROLLBACK] 已停用本次安装，暂存现场 $stage"
        } catch { Write-Host "[ROLLBACK FAILED] 保留现场 $pluginRoot $stage · $($_.Exception.Message)" }
        throw $failure
    }
}

# The directory move and engine rename can be interrupted independently.
function Get-InternalPart([string]$root,[string]$part,[bool]$isEngine) {
    if ($isEngine -and (Test-PlainPath (Join-PathSafe $root ($part+'.pending')) $false)) {
        return $part+'.pending'
    }
    return $part
}

function Invoke-Rescue {
    $homes = @(Find-PluginHomes)
    $stages = @([IO.Directory]::GetDirectories($ResolvedBin,'.sr-new-*'))
    if ($homes.Count + $stages.Count -gt 1) { throw "多份现场 $homes $stages" }
    if (!$homes.Count -and !$stages.Count) {
        throw '没有可恢复的事务'
    }
    $root = if ($stages.Count) { $stages[0] } else { Join-PathSafe $ResolvedBin $homes[0] }
    $runtime = Join-PathSafe $root 'Runtime'
    foreach ($dir in @($root,$runtime)) {
        if (!(Test-PlainPath $dir $true)) { throw "暂存未完成，保留现场 $dir" }
    }
    $intent = Join-PathSafe $runtime 'install.pending'
    $layout = Join-PathSafe $runtime 'layout.json'
    $removed = Join-PathSafe $runtime 'removed.json'
    if (!(Test-PlainPath $intent $false)) {
        throw '无首装恢复凭据，请保留现场'
    }
    if (!(Test-PlainPath $layout $false) -or (Test-PlainPath $removed $false)) { throw '首装登记不完整' }
    Assert-InstallState $root
    $hash = Get-SafeUpperSha256 $layout '首装记录'
    $intentId = (Get-InstallIdentity $intent $hash)
    $recordId = (Get-InstallIdentity $layout $hash)
    $r = [IO.File]::ReadAllText($layout) | ConvertFrom-Json
    $engine = $r.engine_path
    if ($r.game_bin -ne $ResolvedBin -or $r.build_id -ne $relBuildId -or $r.layout_version -ne 2 -or
        $r.state -cne 'complete' -or $r.engine_sha256 -ne $engineHash -or
        $engine -cnotmatch '^(?:(plugins|mods|scripts)\\)?(?:SR_Plugin\\)?SR_Engine\.(asi|dll)\z') { throw '非配套记录' }
    $parent = $Matches[1]
    $dataDir = if ($parent) { "$parent\SR_Plugin" } else { 'SR_Plugin' }
    $dest = Join-PathSafe $ResolvedBin $dataDir
    $missingParent = $parent -eq 'plugins' -and $stages.Count -and $r.loader_origin -ceq 'bundled' -and !(Test-PlainPath (Join-PathSafe $ResolvedBin 'plugins') $true)
    if ($parent -and !$missingParent) { [void](Resolve-HostFolder $parent) }
    if ($homes.Count -and $root -ne $dest) { throw '登记目录不符' }
    if ($stages.Count -and (Test-PlainPath $dest $true)) { throw '目标已占用' }
    if ((Join-PathSafe $dest 'Runtime\SR_Engine.disabled').Length -ge 260) {
        throw "无法核对停用状态，请保留暂存并缩短游戏路径 $dest\Runtime\SR_Engine.disabled"
    }
    $loader = $r.proxy_entry
    $own = $r.loader_origin -ceq 'own'
    $ual = $r.loader_origin -ceq 'bundled'
    if ($own) {
        if ($r.mode -cne 'proxy' -or $loader -cnotin $choices -or $engine -cne 'SR_Plugin\SR_Engine.asi') { throw '入口异常' }
    } elseif ($r.mode -cne 'hosted' -or ($ual -and ($engine -cne 'plugins\SR_Plugin\SR_Engine.asi' -or $loader -cne 'dinput8.dll')) -or
        (!$ual -and ($r.loader_origin -cne 'existing' -or $loader -or (!$parent -and $engine.EndsWith('.dll'))))) { throw '宿主异常' }
    foreach ($dir in 'Config','Logs','Diagnostics','Backups','Feedback') {
        if (!(Test-PlainPath (Join-PathSafe $root $dir) $true)) { throw "缺少目录 $dir" }
    }
    $expected = [ordered]@{"$dataDir\SRConfig.exe"=$bundleHashes['SRConfig.exe'];"$dataDir\README.txt"=$bundleHashes['README_安装说明.txt']}
    foreach ($name in '240Hz','SR_Tweaks','SR_Coop') { $expected["$dataDir\Config\$name.ini"]=$pkgMap["defaults\$name.default.ini"].sha256 }
    if ($ual) {
        foreach ($dir in 'ThirdParty','ThirdParty\ASI-Loader') { if (!(Test-PlainPath (Join-PathSafe $root $dir) $true)) { throw '缺少许可目录' } }
        foreach ($name in 'LICENSE.txt','NOTICES.txt','SOURCE.txt') { $expected["$dataDir\ThirdParty\ASI-Loader\$name"]=$bundleHashes["ThirdParty\ASI-Loader\$name"] }
    }
    if (!$own) { $expected['SR_Hosted.v2']='E3B0C44298FC1C149AFBF4C8996FB92427AE41E4649B934CA495991B7852B855' }
    $expected[$engine]=$engineHash
    if ($loader) { $expected[$loader]=if ($ual) { $bundleHashes['ThirdParty\ASI-Loader\dinput8.dll'] } else { $pkgMap[$proxySources[$loader]].sha256 } }
    $steps = @()
    $extra = @("install=$hash@$recordId","intent=$intentId",$root)
    $i=0
    foreach ($key in $expected.Keys) {
        $row=$r.files[$i]
        if ($row.rel_dest -cne $key -or $row.sha256 -ne $expected[$key] -or !$row.owned -or $row.file_id -notmatch '^\d+-\d+-\d+$') { throw "登记不符 $key" }
        $internal=$key.StartsWith("$dataDir\") -and ($own -or $key -ne $engine)
        $part=if ($internal) { $key.Substring($dataDir.Length+1) } else { "Runtime\$i.pending" }
        if ($internal) {
            $part=Get-InternalPart $root $part ($key -eq $engine)
            $internal=!$part.EndsWith('.pending')
        }
        $source=Join-PathSafe $root $part
        $live=Join-PathSafe $ResolvedBin $key
        if (!$internal) {
            if (Test-PlainPath $source $false) {
                if (Test-PlainPath $live $false) { throw "目标占用 $live" }
                $steps+=@{part=$part;live=$live;hash=$row.sha256;id=$row.file_id}
            } else { $source=$live }
        }
        [void](Get-InstallIdentity $source $row.sha256 $row.file_id)
        Write-Host "[STATE] $source -> $live"
        $extra+=$source
        $i++
    }
    if ($r.files.Count -ne $i) { throw '额外登记项' }
    $livePath=Join-PathSafe $ResolvedBin $engine
    $entryPath=if ($loader) { Join-PathSafe $ResolvedBin $loader } else { '' }
    $folders+=$dataDir
    $token=Get-FirstInstallSnapshot $extra
    Write-Host "[SNAPSHOT] $token"
    if ($DryRun) {
        Write-SrToolEnvelope -Tool 'install' -Mode 'preview' -Status 'ok' -Snapshot $token
        return
    }
    if (!$NonInteractive) {
        if ((Read-Host '输入 YES 继续发布本次首装原件') -eq 'YES') {
            & $PSCommandPath -GameBin $ResolvedBin -LayoutAction RecoverInstall -NonInteractive -ExpectedPlan $token
            exit $LASTEXITCODE
        }
        return
    }
    if ($ExpectedPlan -ne $token) { throw '需要匹配的预演' }
    if ((Get-FirstInstallSnapshot $extra) -ne $token) { throw '恢复期间候选发生变化，请重新预演' }
    $script:rescueTarget=$dest
    $script:rescueStep='检查父目录及游戏占用'
    if ($missingParent) {
        [void][IO.Directory]::CreateDirectory((Join-PathSafe $ResolvedBin 'plugins'))
        [void](Resolve-HostFolder 'plugins')
    }
    if (Get-Process SnowRunner -ErrorAction SilentlyContinue) { throw '游戏运行中' }
    if ($stages.Count) {
        if ([IO.Path]::GetFileName($root) -cnotmatch '^\.sr-new-[a-f0-9]{32}\z') { throw '未知暂存目录' }
        $known=@('Diagnostics\install.txt','Runtime\layout.json','Runtime\install.pending')
        foreach ($row in $r.files) {
            if ($row.rel_dest.StartsWith("$dataDir\")) { $known += $row.rel_dest.Substring($dataDir.Length+1) }
        }
        foreach ($step in $steps) { $known+=$step.part }
        $dirs=@('','Runtime','Config','Logs','Backups','Diagnostics','Feedback')
        if ($ual) { $dirs+=@('ThirdParty','ThirdParty\ASI-Loader') }
        foreach ($dir in $dirs) {
            foreach ($file in [IO.Directory]::GetFileSystemEntries((Join-PathSafe $root $dir))) {
                $relative=$file.Substring($root.Length+1)
                if ($relative -notin $known -and $relative -notin $dirs) { throw "未知暂存文件 $relative" }
            }
        }
        $script:rescueStep="发布专用目录"
        [IO.Directory]::Move($root,$dest)
    }
    foreach ($step in $steps) {
        if (Get-Process SnowRunner -ErrorAction SilentlyContinue) { throw '游戏运行中' }
        [void](Test-PlainPath $dest $true)
        [void](Test-PlainPath (Join-PathSafe $dest 'Runtime') $true)
        Assert-InstallState $dest
        [void][InstallFile]::Check((Join-PathSafe $dest 'Runtime\install.pending'),$hash,$intentId,'')
        $script:rescueStep="发布 "+[IO.Path]::GetFileName($step.live)
        [void][InstallFile]::Check((Join-PathSafe $dest $step.part),$step.hash,$step.id,$step.live)
    }
    $script:rescueStep='核验完成凭据'
    Complete-FirstInstall $dest $r.files $hash $recordId $intentId
    Save-RecoveryPayload $dest ($r.loader_origin -eq 'own')
    Write-Host "[OK] 首装恢复 $dest"
    Write-SrToolEnvelope -Tool 'install' -Mode 'apply' -Status 'ok' -Snapshot $token
}

function Assert-EmptyLayout {
    if (@([IO.Directory]::GetFileSystemEntries($ResolvedBin,'.sr-new-*') | Where-Object { $_ -ne $stage }).Count) { throw '首装暂存尚在，请使用 -LayoutAction Status' }
    foreach ($old in @('SR_Logs','.SRConfig','_backups')) {
        if (Test-PlainPath (Join-PathSafe $ResolvedBin $old) $true) {
            if ($old -eq '_backups' -and (Test-LegacyBackupsOnlyTestProfile $ResolvedBin)) { continue }
            throw "发现开发期数据 $old，保留现场"
        }
    }
    if (@(Find-PluginHomes).Count) { throw '[BLOCKED] 现场已变化，请取消指定入口后重新核对安装位置' }
    foreach ($name in @('SR_Plugin','SR_Hosted.v2')) {
        $homePath = Join-PathSafe $ResolvedBin $name
        try { [void][IO.File]::GetAttributes($homePath) }
        catch [IO.FileNotFoundException] { continue }
        catch [IO.DirectoryNotFoundException] { continue }
        throw "[BLOCKED] 检测到 $name，已暂停。请用配套 SRConfig 核对布局，勿手动搬移。"
    }
}
$gameCheck = Assert-GameCompatibility -BinPath $ResolvedBin -ExePath $exe -PlatformHint $PlatformHint -ExpectedHash $relManifest.steam_exe_sha256
$actualExeHash = $gameCheck.ActualHash
if (!$LayoutAction) { Assert-EmptyLayout }
elseif ($Entry -ne 'Auto' -or $HostFolder -or $RecoverTestProfile -or !$GameBin) {
    throw '独立目录操作须单独指定 -GameBin，不可同时指定安装选项'
}
$bundleHashes = @{}
    Assert-Bundle
    if (Test-PlainPath (Join-PathSafe $ResolvedBin '_backups\last_deploy.json') $false) { throw '[BLOCKED] 存在开发部署记录，首次发行不执行原位升级' }
    if (Test-PlainPath (Join-PathSafe $ResolvedBin '.sr-trial.json') $false) { throw '[BLOCKED] 请先在 SRConfig 完成试加载清理' }
function Resolve-HostFolder([string]$relative, [bool]$allowMissing = $false) {
    $missing = $false
    $dir = $ResolvedBin
    foreach ($part in $relative.Split('\')) {
        if ($part -notmatch '^[\p{L}\p{N}_-][\p{L}\p{N}_. -]*\z' -or $part -match '[. ]\z|backup|备份|^(SR_Logs|SR_Plugin)$|^(con|prn|aux|nul|com\d|lpt\d)(\.|$)') {
            throw "[BLOCKED] 请选择 Bin 内现有托管子目录，不能选备份、日志或特殊路径 $relative"
        }
        $dir = Join-PathSafe $dir $part
        if (!$missing -and !(Test-PlainPath $dir $true)) {
            if (!$allowMissing) { throw "[BLOCKED] 目录不存在 $dir" }
            $missing = $true
        }
    }
    if ($dir.Length + 16 -ge 260) { throw "[BLOCKED] 托管路径过长 $dir" }
    if (!$missing) { return $relative }
}

$script:testProfilePlan = $null
$script:ActiveRecoverTestProfile = $RecoverTestProfile
function Assert-NoTestProfile {
    $profiles = @(Find-ActiveTestProfiles $ResolvedBin)
    if (!$profiles.Count) { return }
    $mode = $script:ActiveRecoverTestProfile
    if ([string]::IsNullOrWhiteSpace($mode)) {
        if (!$NonInteractive -and !$DryRun) {
            $desc = ($profiles | ForEach-Object { "$($_.MarkerName) ($($_.ProfileDir))" }) -join '、'
            Write-Host "[WARN] 检测到开发测试配置标记：$desc" -ForegroundColor Yellow
            $ans = Read-Host '输入 RESTORE（默认，核验并恢复个人 INI 备份后归档继续）、KEEP（保留现行/默认配置仅归档标记后继续），或输入其他取消'
            if ([string]::IsNullOrWhiteSpace($ans) -or $ans -ieq 'RESTORE' -or $ans -eq '1') { $mode = 'RestoreUser' }
            elseif ($ans -ieq 'KEEP' -or $ans -eq '2') { $mode = 'ArchiveKeepCurrent' }
            else { throw '已取消，保留原测试配置现场。' }
            $script:ActiveRecoverTestProfile = $mode
        } else {
            $names = ($profiles | ForEach-Object { $_.MarkerName }) -join '、'
            throw "[BLOCKED] 开发测试配置仍有效 $names。可传入 -RecoverTestProfile RestoreUser（校验备份并恢复个人 INI 后继续）或 -RecoverTestProfile ArchiveKeepCurrent（归档标记后继续），无需仓库内 tools\ini_profile.ps1。"
        }
    }
    $script:testProfilePlan = Inspect-TestProfilePlan -Profiles $profiles -Mode $mode
}
if (!(Test-PlainPath $exe $false)) { throw '游戏文件不存在' }
# The preview token covers the actual candidates, including unselected entries.
# Use the same exclusive lease as SaveStore, including for a nested interactive confirmation.
$archive = Join-PathSafe $ResolvedBin '.SRConfig'
$lease = $null
try {
    [void](Test-PlainPath $archive $true)
    if ($NonInteractive -and !$DryRun) {
        $sha = [Security.Cryptography.SHA256]::Create()
        try { $lockId = [BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::Unicode.GetBytes($ResolvedBin.ToUpperInvariant()))) }
        finally { $sha.Dispose() }
        $mutex = [Threading.Mutex]::new($false,"Global\SR_FirstLayout_$lockId")
        try { $owned = $mutex.WaitOne(0) } catch [Threading.AbandonedMutexException] { $owned = $true }
        if (!$owned) { throw '另有安装事务' }
        $lease = [IO.File]::Open($exe,"Open","Read","Read")
    }
    Assert-NoTestProfile
    foreach ($base in @($archive,(Join-PathSafe $ResolvedBin '_backups'))) {
        if (!(Test-PlainPath $base $true)) { continue }
        $filter = if ($base -eq $archive) { '*' } else { 'INI-layout-*' }
        foreach ($dir in [IO.Directory]::EnumerateDirectories($base,$filter)) {
            [void](Test-PlainPath $dir $true)
            if (Test-PlainPath (Join-PathSafe $dir 'pending.json') $false) {
                throw "[BLOCKED] 请先处理未完成的保存或整理 $dir"
            }
        }
    }
# Rename by the verified open handle. Never replace a destination that appeared meanwhile.
if ($DryRun) { $readerType=New-InstallReader }
elseif (!('InstallFile' -as [type])) {
Add-Type -TypeDefinition @"
using System;
using System.IO;
using System.Text;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using Microsoft.Win32.SafeHandles;
public static class InstallFile {
    [StructLayout(LayoutKind.Sequential)]
    struct Info {
        public uint Attributes, CreatedLo, CreatedHi, AccessLo, AccessHi, WriteLo, WriteHi,
                    Volume, SizeHi, SizeLo, Links, IndexHi, IndexLo;
    }
    [DllImport("kernel32", CharSet=CharSet.Unicode, SetLastError=true)]
    static extern SafeFileHandle CreateFile(string path, uint access, uint share, IntPtr sa,
                                            uint mode, uint flags, IntPtr template);
    [DllImport("kernel32", SetLastError=true)]
    static extern bool GetFileInformationByHandle(SafeFileHandle h, out Info info);
    [DllImport("kernel32", SetLastError=true)]
    static extern bool SetFileInformationByHandle(SafeFileHandle h, int kind, byte[] data, int length);

    public static string Check(string path, string hash, string expected, string to) {
        bool move = !String.IsNullOrEmpty(to);
        using (var h = CreateFile(path, move ? 0x80010000u : 0x80000000u, 1, IntPtr.Zero, 3, 0x00200000, IntPtr.Zero)) {
            if (h.IsInvalid) throw new Win32Exception();
            Info i;
            if (!GetFileInformationByHandle(h, out i)) throw new Win32Exception();
            if (i.Links != 1 || (i.Attributes & 0x410) != 0 || (i.IndexHi | i.IndexLo) == 0)
                throw new IOException("[BLOCKED] 硬链接或文件身份不明 " + path);
            string id = String.Join("-", i.Volume, i.IndexHi, i.IndexLo);
            if (!String.IsNullOrEmpty(expected) && expected != id) throw new IOException("文件已换 " + path);
            using (var stream = new FileStream(h, FileAccess.Read))
            using (var sha = SHA256.Create()) {
                if (!String.Equals(hash, BitConverter.ToString(sha.ComputeHash(stream)).Replace("-", ""),
                                   StringComparison.OrdinalIgnoreCase)) throw new IOException("内容变化 " + path);
                if (move) {
                    // FILE_RENAME_INFO: ReplaceIfExists=false, RootDirectory=NULL, byte length, UTF-16 path.
                    byte[] name = Encoding.Unicode.GetBytes(to);
                    int offset = 2 * IntPtr.Size;
                    byte[] buffer = new byte[offset + 4 + name.Length + 2];
                    BitConverter.GetBytes(name.Length).CopyTo(buffer, offset);
                    name.CopyTo(buffer, offset + 4);
                    if (!SetFileInformationByHandle(h, 3, buffer, buffer.Length)) throw new Win32Exception();
                }
            }
            return id;
        }
    }
}
"@
}
$identities = @{}
$folders = @('', 'plugins', 'scripts', 'mods')
$folders += 'update'
$unchecked = [Collections.Generic.List[string]]::new()
if ($Entry -in @('HostedAsi','HostedDll','NestedAsi','NestedDll')) {
    if ($HostFolder -notin @('plugins','scripts','mods')) {
        $freeHint = @(Get-FreeCoexistProxies $ResolvedBin)
        $alt = if ($freeHint.Count) { "也可改用 -Entry AutoCoexist（或 -Entry $($freeHint[0])）走独立共存自动安装，保留原宿主不动。" } else { '' }
        throw "[BLOCKED] $HostFolder 不支持自动托管写入。请核对宿主扫描目录，手放唯一的 SR_Engine.asi 或 SR_Engine.dll（引擎与 SRConfig 将自动复用 Bin\SR_Plugin）；$alt"
    }
    try { $HostFolder = (Resolve-HostFolder $HostFolder).ToLowerInvariant() }
    catch { $unchecked.Add("所选目录 $HostFolder · $($_.Exception.Message)"); $HostFolder = '' }
    if ($HostFolder -and $HostFolder -notin $folders) { $folders += $HostFolder }
} elseif ($HostFolder) { throw '仅托管模式可指定子目录' }
$inputs = @{}
$occupied = @{}
$choices = @($proxySources.Keys)
$otherEntries = @('wintrust.dll','dxgi.dll','d3d11.dll','xinput1_3.dll','powrprof.dll','dinput8.dll.spotter-backup')
$blocked = New-Object System.Collections.Generic.List[string]
$engineHash = $pkgMap['SR_Engine.asi'].sha256
$proxyHashes = @($proxySources.Values | ForEach-Object { $pkgMap[$_].sha256 })
if ($LayoutAction -eq 'RecoverInstall') {
    $script:rescueTarget=$null
    $script:rescueStep='核对首装凭据'
    $outcome='未完成，保留双方原件并重新预演 RecoverInstall'
    try { Invoke-Rescue; $outcome='完成，保留配置与备份，重启核对引擎' }
    finally {
        if (!$DryRun -and $NonInteractive -and $ExpectedPlan) {
            $detail="首装中断 · $script:rescueStep · $outcome"
            try {
                if (!$script:rescueTarget) { throw '未授权写入' }
                $reports=Join-PathSafe $script:rescueTarget 'Diagnostics'
                for ($parent=[IO.DirectoryInfo]::new($reports);$parent;$parent=$parent.Parent) {
                    if (!(Test-PlainPath $parent.FullName $true)) { throw '无安全报告目录' }
                }
                $name='recovery-'+(Get-Date).ToUniversalTime().ToString('yyyyMMddHHmmssfff')+'-'+[guid]::NewGuid().ToString('N')+'.json'
                $bytes=[Text.Encoding]::UTF8.GetBytes((@{format=1;operation='recovery';time=[DateTimeOffset]::Now.ToString('o');detail=$detail}|ConvertTo-Json))
                $stream=[IO.File]::Open((Join-PathSafe $reports $name),'CreateNew','Write','None')
                try { $stream.Write($bytes,0,$bytes.Length);$stream.Flush($true) } finally { $stream.Dispose() }
                Write-Host "Diagnostics\$name"
            } catch { Write-Warning "报告未写入，请复制 $detail" }
        }
    }
    exit 0
}
foreach ($name in $choices) {
    if ([IO.Directory]::Exists((Join-PathSafe $ResolvedBin $name))) { $occupied[$name]=$true }
}
Install-FirstLayout
} finally {
    if ($saveLease) { $saveLease.Dispose() }
    if ($lease) { $lease.Dispose() }
    if ($owned) { $mutex.ReleaseMutex(); $mutex.Dispose() }
}
exit 0
