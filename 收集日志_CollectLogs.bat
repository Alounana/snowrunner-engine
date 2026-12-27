@echo off
setlocal DisableDelayedExpansion
rem Use Windows PowerShell's own modules even when launched from pwsh via Python or cmd.
set "PSModulePath=%SystemRoot%\System32\WindowsPowerShell\v1.0\Modules"
set "SR_COLLECT_BAT=%~f0"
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
echo [FAIL] Cannot write temporary files in TEMP or LocalAppData.
exit /b 1

:extract
set "TMP=%TEMP%"
rem Concurrent cmd processes can share the same RANDOM sequence.
set "SR_TMP_NAME="
for /f %%G in ('powershell -NoProfile -Command "[IO.Path]::GetRandomFileName()"') do set "SR_TMP_NAME=%%G"
if not defined SR_TMP_NAME exit /b 2
set "SR_TMP_PS1=%TEMP%\sr_c_%SR_TMP_NAME%.ps1"
powershell -NoProfile -ExecutionPolicy Bypass -Command "$tag='#'+'PS_START#'; $raw=[System.IO.File]::ReadAllText($env:SR_COLLECT_BAT,[System.Text.Encoding]::UTF8); $i=$raw.IndexOf($tag); if($i -lt 0){exit 1}; try { $f=[IO.File]::Open($env:SR_TMP_PS1,'CreateNew','Write','None') } catch { exit 2 }; try { try { $w=[IO.StreamWriter]::new($f,[Text.UTF8Encoding]::new($true),4096,$true); $w.Write($raw.Substring($i+$tag.Length)); $w.Dispose(); $f.Flush($true) } finally { $f.Dispose() } } catch { try { [IO.File]::Delete($env:SR_TMP_PS1) } catch {}; exit 2 }"
exit /b %ERRORLEVEL%

:ready
if "%~1"=="" goto :run_default
powershell -NoProfile -ExecutionPolicy Bypass -File "%SR_TMP_PS1%" %*
set "RC=%ERRORLEVEL%"
del /f /q "%SR_TMP_PS1%" >nul 2>&1
exit /b %RC%

:run_default
powershell -NoProfile -ExecutionPolicy Bypass -File "%SR_TMP_PS1%" -IncludePrev -IncludeHistory -AskDescription -SignalWarnExit
set "RC=%ERRORLEVEL%"
del /f /q "%SR_TMP_PS1%" >nul 2>&1
if "%RC%"=="0" (
    ping -n 3 127.0.0.1 >nul 2>&1
    exit /b 0
)
if "%RC%"=="2" (
    echo.
    pause
    exit /b 0
)
echo.
pause
exit /b %RC%
#PS_START#
param(
    [string]$GameBin = '',
    [string]$OutDir = '',
    [string]$Note = '',
    [switch]$AskDescription,
    [switch]$IncludePrev,
    [switch]$IncludeHistory,
    [switch]$NonInteractive,
    [string]$RescueId = '',
    [switch]$WithNotes,
    [switch]$WithEvidence,
    [string]$ExpectedRescue = '',
    [switch]$SignalWarnExit
)

$ErrorActionPreference = 'Stop'

$script:SrCancelHandle = $null
function Test-SrCancelRequested {
    if ([string]::IsNullOrEmpty($env:SR_CANCEL_EVENT)) { return }
    if ($null -eq $script:SrCancelHandle) {
        try {
            $script:SrCancelHandle = [System.Threading.EventWaitHandle]::OpenExisting($env:SR_CANCEL_EVENT)
        } catch {
            return
        }
    }
    if ($script:SrCancelHandle.WaitOne(0)) {
        throw [System.OperationCanceledException]::new('SR_TOOL_CANCELED')
    }
}

function Write-SrToolEnvelope {
    param(
        [string]$Tool = 'collect',
        [string]$Mode = 'apply',
        [string]$Status = 'ok',
        [string]$Digest = '',
        [string]$ArchivePath = '',
        [string[]]$WarnList = @(),
        [string]$ErrorText = ''
    )
    if ([string]::IsNullOrEmpty($env:SR_RESULT_NONCE)) { return }
    $payload = [ordered]@{
        protocol = 1
        tool     = $Tool
        mode     = $Mode
        status   = $Status
        snapshot = ''
        digest   = $Digest
        archive  = $ArchivePath
        warnings = @($WarnList)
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

function Test-WritableDir {
    param([string]$DirPath)
    if ([string]::IsNullOrWhiteSpace($DirPath)) { return $false }
    try {
        if (-not (Test-DirSafe $DirPath)) {
            New-Item -ItemType Directory -Path $DirPath -Force | Out-Null
        }
        $probe = Join-PathSafe $DirPath (".sr_write_probe_{0}.tmp" -f [System.Diagnostics.Process]::GetCurrentProcess().Id)
        [System.IO.File]::WriteAllText($probe, '')
        [System.IO.File]::Delete($probe)
        return $true
    } catch {
        return $false
    }
}

function Write-AvExclusionHint {
    param([string]$TargetPath)
    Write-Host "  [提示] Windows Defender / 杀毒软件误报拦截了未签名代理加载器 (如 winmm.dll)。" -ForegroundColor Yellow
    if (-not [string]::IsNullOrWhiteSpace($TargetPath)) {
        Write-Host "         受阻文件: $TargetPath" -ForegroundColor Yellow
    }
    Write-Host "  [处理] 请打开「Windows 安全中心 -> 病毒和威胁防护 -> 管理设置 -> 排除项」，" -ForegroundColor Yellow
    Write-Host "         将游戏 Sources\Bin 目录及安装包解压目录加入排除项后重试。" -ForegroundColor Yellow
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

function Resolve-ScriptDir {
    if ($env:SR_COLLECT_BAT) {
        return (Split-Path -Parent $env:SR_COLLECT_BAT)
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

function Get-PlatformHint {
    param([string]$BinPath, [string[]]$EpicBins)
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
        $parent = try { [System.IO.Path]::GetDirectoryName($cur) } catch { $null }
        if ([string]::IsNullOrWhiteSpace($parent) -or $parent -eq $cur) { break }
        $cur = $parent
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
    param([string]$Hint, [switch]$NoPrompt, [string[]]$EpicBins)
    if (-not [string]::IsNullOrWhiteSpace($Hint)) {
        $norm = Normalize-UserBinInput -RawPath $Hint
        if ($norm) { return $norm }
        return ''
    }
    $scriptDir = Resolve-ScriptDir
    $candidates = New-Object System.Collections.Generic.List[string]
    if ($scriptDir) {
        $candidates.Add($scriptDir)
        $parent = Split-Path -Parent $scriptDir
        if ($parent) { $candidates.Add($parent) }
    }
    foreach ($lib in (Get-SteamLibraryPaths)) {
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
        if ($normEntered) { return $normEntered }
    }
    return ''
}

function Get-ExePeInfo {
    param([string]$ExePath)
    if (-not (Test-FileSafe $ExePath)) { return $null }
    $info = [ordered]@{
        size             = $null
        last_write_time  = $null
        pe_timestamp     = $null
        pe_size_of_image = $null
    }
    try {
        $fi = Get-Item -LiteralPath $ExePath
        $info.size = $fi.Length
        $info.last_write_time = $fi.LastWriteTime.ToString('yyyy-MM-ddTHH:mm:ssK')
    } catch {}
    $fs = $null
    $br = $null
    try {
        $fs = [CollectionFile]::Open($ExePath,$true)
        if ($fs.Length -ge 64) {
            $br = New-Object System.IO.BinaryReader($fs)
            $mz = $br.ReadUInt16()
            if ($mz -eq 0x5A4D) {
                $fs.Position = 0x3C
                $eLfanew = $br.ReadUInt32()
                if ($eLfanew -gt 0 -and ($eLfanew + 24) -le $fs.Length) {
                    $fs.Position = $eLfanew
                    $peSig = $br.ReadUInt32()
                    if ($peSig -eq 0x00004550) {
                        $fs.Position = $eLfanew + 8
                        $ts = $br.ReadUInt32()
                        $info.pe_timestamp = ('0x{0:X8}' -f $ts)
                        $fs.Position = $eLfanew + 20
                        $optSize = $br.ReadUInt16()
                        if ($optSize -ge 60 -and ($eLfanew + 24 + 60) -le $fs.Length) {
                            $fs.Position = $eLfanew + 24 + 56
                            $soi = $br.ReadUInt32()
                            $info.pe_size_of_image = ('0x{0:X}' -f $soi)
                        }
                    }
                }
            }
        }
    } catch { $warnings.Add("无法核验游戏程序 $($_.Exception.Message)") } finally {
        if ($br) { $br.Dispose() }
        elseif ($fs) { $fs.Dispose() }
    }
    return $info
}

$ScriptDir = Resolve-ScriptDir
$epicBins = Get-EpicInstallPaths
$ResolvedBin = Resolve-GameBin -Hint $GameBin -NoPrompt:$NonInteractive -EpicBins $epicBins
if ([string]::IsNullOrWhiteSpace($ResolvedBin) -or -not (Test-FileSafe (Join-PathSafe $ResolvedBin 'SnowRunner.exe'))) {
    Write-Host "[ABORT] 未能定位 SnowRunner 游戏目录（SnowRunner.exe）。请将本脚本放入游戏 Sources\Bin\ 目录或传入 -GameBin '<路径>'。" -ForegroundColor Red
    exit 1
}

$warnings = New-Object System.Collections.Generic.List[string]
$PlatformHint = Get-PlatformHint -BinPath $ResolvedBin -EpicBins $epicBins
if ($PlatformHint -eq 'Epic') {
    $w = "检测到 Epic Games 版 SnowRunner 目录（当前 SR_Engine 插件组仅支持 Steam 版本）。"
    $warnings.Add($w)
    Write-Host "[WARN] $w" -ForegroundColor Yellow
}

# Validate and consume the same handle. Fail closed even if GetFileInformation fails.
Add-Type -TypeDefinition @"
using System;
using System.IO;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using Microsoft.Win32.SafeHandles;
public static class CollectionFile {
    [StructLayout(LayoutKind.Sequential)]
    struct Info {
        public uint Attributes, C1, C2, A1, A2, W1, W2, Volume, SizeHi, SizeLo, Links, IndexHi, IndexLo;
    }
    [DllImport("kernel32", CharSet=CharSet.Unicode, SetLastError=true)]
    static extern SafeFileHandle CreateFile(string path, uint access, uint share, IntPtr sa,
                                            uint mode, uint flags, IntPtr template);
    [DllImport("kernel32", SetLastError=true)]
    static extern bool GetFileInformationByHandle(SafeFileHandle h, out Info info);
    public static FileStream Open(string path, bool active) {
        var h = CreateFile(path, 0x80000000u, active ? 3u : 1u, IntPtr.Zero, 3, 0x00200000, IntPtr.Zero);
        try {
            Info i;
            if (h.IsInvalid || !GetFileInformationByHandle(h, out i)) throw new Win32Exception();
            if (i.Links != 1 || (i.Attributes & 0x410) != 0 || (i.IndexHi | i.IndexLo) == 0)
                throw new IOException("硬链接、重定向或文件身份不明 " + path);
            return new FileStream(h, FileAccess.Read);
        } catch { h.Dispose(); throw; }
    }
    public static string Hash(string path) {
        using (var input = Open(path, false))
        using (var sha = SHA256.Create())
            return BitConverter.ToString(sha.ComputeHash(input)).Replace("-", "");
    }
    public static string Text(string path, int limit) {
        using (var input = Open(path, false))
        using (var reader = new StreamReader(input)) {
            if (input.Length > limit) throw new IOException("文件超限 " + path);
            return reader.ReadToEnd();
        }
    }
    public static void Copy(string path, string target, bool active) {
        using (var input = Open(path, active)) {
            var output = new FileStream(target, FileMode.CreateNew, FileAccess.Write);
            try {
                using (output) { input.CopyTo(output); }
            } catch { File.Delete(target); throw; }
        }
    }
}
"@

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

for ($dir = [IO.DirectoryInfo]::new($ResolvedBin); $dir; $dir = $dir.Parent) {
    if (!(Test-PlainPath $dir.FullName $true)) { throw "无法检查目录 $dir" }
}
# Inspect each entry before descending. Never recurse through a directory link.
function Copy-LogTree([string]$src, [string]$dst) {
    Test-SrCancelRequested
    if (!(Test-PlainPath $src $true)) { return }
    [void][IO.Directory]::CreateDirectory($dst)
    foreach ($item in [IO.DirectoryInfo]::new($src).EnumerateFileSystemInfos()) {
        Test-SrCancelRequested
        try {
            if ($item.Name -eq ".sr-session") { continue }
            $target = Join-PathSafe $dst $item.Name
            if ($item -is [IO.DirectoryInfo]) {
                Copy-LogTree $item.FullName $target
            } elseif (Test-PlainPath $item.FullName $false) {
                [CollectionFile]::Copy($item.FullName, $target,$true)
            }
        } catch [System.OperationCanceledException] { throw }
        catch { $warnings.Add("已跳过 $($item.FullName) $($_.Exception.Message)") }
    }
}

$homes = @()
foreach ($parent in @('','plugins','scripts','mods')) {
    $base=Join-PathSafe $ResolvedBin $parent
    if (!(Test-PlainPath $base $true)) { continue }
    $root=Join-PathSafe $base 'SR_Plugin'
    if (Test-PlainPath $root $true) { $homes+=$root }
}
$root=$null
$status='未确认本局引擎启动'
if ($homes.Count -eq 1) {
    try {
        $runtime=Join-PathSafe $homes[0] 'Runtime'
        if (!(Test-PlainPath $runtime $true)) { throw '缺少 Runtime' }
        $records=@(foreach ($name in @('layout.json','installed.json')) {
            $path=Join-PathSafe $runtime $name
            if (Test-PlainPath $path $false) { $path }
        })
        if (!$records.Count) { throw '缺少两份安装记录，无法绑定日志局次' }
        if ($records.Count -eq 2 -and [CollectionFile]::Hash($records[0]) -ne [CollectionFile]::Hash($records[1])) { throw '安装记录冲突，请保留双方' }
        $record=[CollectionFile]::Text($records[0],4194304) | ConvertFrom-Json
        if ($record.layout_version -ne 2 -or $record.state -cne 'complete') { throw '登记不匹配' }
        if ($record.game_bin -ne $ResolvedBin) { $warnings.Add('安装目录已变化，只收集当前选择目录内的资料') }
        $allowed=@()
        $parent=[IO.Path]::GetDirectoryName($homes[0])
        $prefix=if ($parent -eq $ResolvedBin) { '' } else { [IO.Path]::GetFileName($parent)+'\' }
        if ($record.loader_origin -ceq 'existing' -and $record.mode -ceq 'hosted') {
            foreach ($part in @('','SR_Plugin\')) {
                $allowed+=($prefix+$part+'SR_Engine.asi')
                if ($prefix) { $allowed+=($prefix+$part+'SR_Engine.dll') }
            }
        } elseif ($record.loader_origin -ceq 'own' -and !$prefix -and $record.mode -ceq 'proxy') { $allowed+='SR_Plugin\SR_Engine.asi' }
        elseif ($record.loader_origin -ceq 'bundled' -and $prefix -eq 'plugins\' -and $record.mode -ceq 'hosted') { $allowed+='plugins\SR_Plugin\SR_Engine.asi' }
        if ($record.engine_path -cnotin $allowed) { throw '登记路径异常' }
        $status="磁盘登记 $($record.loader_origin) $($record.engine_path)"
        if (Test-PlainPath (Join-PathSafe $runtime 'removed.json') $false) { $status='卸载中断或保留数据' }
        elseif (Test-PlainPath (Join-PathSafe $runtime 'install.pending') $false) { $status='首装中断' }
        elseif (Test-PlainPath (Join-PathSafe $runtime 'SR_Engine.disabled') $false) { $status='已撤回' }
        $root=$homes[0]
    } catch { $warnings.Add("无法核验布局，仅记录环境 · $($_.Exception.Message)") }
} else { $warnings.Add('登记目录缺失或重复，仅记录环境') }
if (!$OutDir) {
    if ($root) { $OutDir=Join-PathSafe $root 'Feedback' }
    else { $OutDir=[Environment]::GetFolderPath('DesktopDirectory') }
}
$OutDir=[IO.Path]::GetFullPath($OutDir)
for ($dir=[IO.DirectoryInfo]::new($OutDir);$dir;$dir=$dir.Parent) {
    if (!(Test-PlainPath $dir.FullName $true)) { throw "输出目录不可用 $dir" }
}
if ($OutDir -eq $ResolvedBin -or ($OutDir.StartsWith($ResolvedBin+'\',[StringComparison]::OrdinalIgnoreCase) -and
    (!$root -or $OutDir -ne (Join-PathSafe $root 'Feedback')))) { throw '游戏目录内只能写入专用 Feedback' }
$stamp=(Get-Date).ToString('yyyyMMdd_HHmmss')+'_'+[guid]::NewGuid().ToString('N')
$stage=Join-PathSafe ([IO.Path]::GetTempPath()) "sr_collect_$stamp"
$zip=Join-PathSafe $OutDir "SR_Logs_$stamp.zip"
Add-Type -AssemblyName System.IO.Compression.FileSystem
if ($AskDescription -and !$NonInteractive -and !$RescueId) {
    $RescueId=Read-Host '生成紧急救援报告请输入救援编号，直接回车继续常规日志打包'
}
# Rescue exports use a separate allowlist and never fall through to general collection.
if ($RescueId) {
    try {
    Test-SrCancelRequested
    Add-Type -AssemblyName System.IO.Compression
    $key=([guid]::Parse($RescueId)).ToString('N')
    $events=@()
    $visits=@()
    $files=@()
    $missing=@()
    $parts=@{}
    $utf=[Text.UTF8Encoding]::new($false)
    function Fingerprint([byte[]]$bytes) {
        $sha=[Security.Cryptography.SHA256]::Create()
        try { return [BitConverter]::ToString($sha.ComputeHash($bytes)).Replace('-','') }
        finally { $sha.Dispose() }
    }
    function Read-Record($path,$hash) {
        $text=[CollectionFile]::Text($path,4194304)
        if ((Fingerprint $utf.GetBytes($text)) -cne $hash) { throw '记录校验失败' }
        return ($text | ConvertFrom-Json)
    }
    $total=0
    $proof=$null
    $restore='恢复状态未知'
    if ($root -and $key -ne ('0'*32)) {
        $diag=Join-PathSafe $root 'Diagnostics'
        $backup=Join-PathSafe $root 'Backups'
        if (Test-PlainPath $diag $true) {
            foreach ($path in ([IO.Directory]::GetFiles($diag,'Rescue-*.json') | Sort-Object)) {
                Test-SrCancelRequested
                try {
                    if ([IO.Path]::GetFileName($path) -cnotmatch '^Rescue-(\d{10})-([A-F0-9]{64})\.json\z') { throw '事件名异常' }
                    $seq=[int]$Matches[1]
                    $e=Read-Record $path $Matches[2]
                    $c=$e.Case
                    if (([guid]$c.Id).ToString('N') -cne $key) { continue }
                    if ($e.Sequence -ne $seq -or $c.Round -lt 1 -or $c.Policy -cnotin @('standard','cautious','normal') -or
                        $e.Stage -notin (0..6) -or !$c.Build -or !$c.Installation) { throw '字段异常' }
                    $restore=@('安排中','已安排，待核实','切换中','恢复中','已解除，下次重读个人设置','已观察启动','未证实生效')[$e.Stage]
                    $events+=[ordered]@{sequence=$seq;time=$e.Time;round=$c.Round;attempt=$c.Attempt;planned=$c.Policy
                        build=$c.Build;installation=(Fingerprint $utf.GetBytes($c.Installation));engine=$c.EngineHash;state=$restore
                        enhancedUntil=$c.DetailUntil;baseline=$c.Proofs;launch=$e.Launch;gap=$e.Gap}
                } catch { $missing+='事件损坏、超限或不可读，轮次可能不完整' }
            }
            foreach ($path in ([IO.Directory]::GetFiles($diag,"visit-$key-*.json") | Sort-Object)) {
                Test-SrCancelRequested
                try {
                    if ([IO.Path]::GetFileName($path) -cnotmatch "^visit-$key-(\d{8})-([A-F0-9]{64})\.json\z") { throw '回访名异常' }
                    $rev=[int]$Matches[1]
                    $v=Read-Record $path $Matches[2]
                    $r=$v.Result
                    if (([guid]$v.Id).ToString('N') -cne $key -or $rev -ne $v.Revision -or
                        !($events | Where-Object { $_.round -eq $v.Number -and $_.attempt -ceq $v.Attempt -and $_.planned -ceq $r.Expected }) -or
                        $r.Action -cnotin @('启动异常','操控','画面','联机','性能','存档','其他') -or
                        $r.Conclusion -cnotin @('正常了','有改善','没变化','出现新问题','暂时无法判断') -or
                        $r.Role -cnotin @('单人','房主','客机','未知') -or $r.Config -cnotin @('standard','cautious','normal','未证实','未绑定') -or
                        $r.Session -cnotmatch '^(?:\d+-[0-9a-f]{16})?\z' -or $r.Reproduced -lt 0 -or $r.Reproduced -gt $r.Attempts) { throw '字段异常' }
                    if ($rev -ne $visits.Count+1) { $missing+='回访序号不连续' }
                    $row=[ordered]@{revision=$rev;round=$v.Number;attempt=$v.Attempt;time=$r.Time;session=$r.Session
                        symptom=$r.Action;answer=$r.Conclusion;actual=$r.Config;modules=$r.Combination;flags=$v.Flags
                        role=$r.Role;hits=$r.Reproduced;tries=$r.Attempts;next=$v.Next}
                    if ($WithNotes) { $row['scene']=$r.Scene; $row['note']=$r.Actual }
                    $visits+=$row
                } catch { $missing+='回访缺少匹配事件或字段校验失败' }
            }
            $path=[IO.Directory]::GetFiles($diag,"proof-$key-*.json") | Sort-Object -Descending | Select-Object -First 1
            if ($path) {
                try {
                    if ([IO.Path]::GetFileName($path) -cnotmatch "^proof-$key-(\d{8})-([A-F0-9]{64})\.json\z") { throw '现场名异常' }
                    $rev=[int]$Matches[1]
                    $candidate=Read-Record $path $Matches[2]
                    if (([guid]$candidate.Target.Id).ToString('N') -cne $key -or $candidate.Revision -ne $rev -or
                        ($events.Count -and (Fingerprint $utf.GetBytes($candidate.Target.Installation)) -cne $events[0].installation)) { throw '身份不符' }
                    $proof=$candidate
                } catch { $missing+='现场索引损坏或超限' }
            }
        }
    }
    if (!$proof) { $missing+='缺原始现场' }
    else {
        if ($proof.Waiting) { $missing+='待退游补齐' }
        foreach ($gap in $proof.Gaps) {
            if ($gap -match '^(没有启动凭据|尚无同局退出观测|抓拍缺少同局落盘凭据|进程可能仍在写入|抓拍|启动凭据|自动现场|观测|日志|240Hz\.ini|SR_Coop\.ini|SR_Tweaks\.ini)') {
                $missing+="现场缺证 · $($Matches[1])"
            } elseif ($gap -match '超限') { $missing+='现场文件超限，可能仅保留前段' }
            else { $missing+='现场文件未完整保全，详细路径留在本机' }
        }
        foreach ($f in $proof.Files) {
            Test-SrCancelRequested
            if ($f.Name -isnot [string] -or $f.Hash -isnot [string] -or
                ($f.Bytes -isnot [int] -and $f.Bytes -isnot [long]) -or $f.Name -cnotmatch '^(?:240Hz\.ini|SR_Tweaks\.ini|SR_Coop\.ini|latest/(?:(?:boot|240hz|tweaks|coop|trace|crash)\.log|plugin_conflicts\.jsonl|offroad_(?:prof|steps|ruts|soil)\.csv))\z' -or
                $f.Hash -cnotmatch '^[A-F0-9]{64}\z') { continue }
            $row=[ordered]@{name=$f.Name;hash=$f.Hash;bytes=$f.Bytes;included=$false}
            $files+=$row
            if (!$WithEvidence -or !$f.Name.StartsWith('latest/')) { continue }
            try {
                if ($f.Archive) { throw '引用自动现场，仅摘要' }
                if ($f.Bytes -gt 16MB -or $f.Bytes -lt 0) { throw '单项超限' }
                if (!$parts.ContainsKey($f.Hash)) {
                    if (($total+$f.Bytes) -gt 64MB) { throw '总量超限' }
                    if (!(Test-PlainPath $backup $true)) { throw '缺原件' }
                    $stream=[CollectionFile]::Open((Join-PathSafe $backup "proof-$($f.Hash).bin"),$false)
                    try {
                        if ($stream.Length -ne $f.Bytes) { throw '长度变化' }
                        $data=[IO.BinaryReader]::new($stream).ReadBytes([int]$stream.Length)
                        if ((Fingerprint $data) -cne $f.Hash) { throw '校验失败' }
                        $parts[$f.Hash]=$data
                        $total+=$data.Length
                    } finally { $stream.Dispose() }
                }
                if ($parts[$f.Hash].Length -ne $f.Bytes) { throw '长度变化' }
                $row.included=$true
            } catch {
                $why=if ($_.Exception.Message -in @('引用自动现场，仅摘要','单项超限','总量超限','缺原件','长度变化','校验失败')) { $_.Exception.Message } else { '无法安全读取' }
                $missing+="$($f.Name) · $why"
            }
        }
    }
    if ($events.Count -and $events[-1].state -eq '已解除，下次重读个人设置') { $restore+='（历史记录，当前状态须另核）' }
    if ($events.Count -and ($events[0].round -ne 1 -or $events[0].state -ne '安排中' -or
        ($events[-1].sequence-$events[0].sequence+1) -ne $events.Count)) { $missing+='救援事件序号不连续，不能确认完整轮次' }
    if (!$events.Count) { $missing+='未找到对应启动安排' }
    if (!$visits.Count) { $missing+='尚无玩家回访' }
    $current=@{}
    foreach ($v in $visits) { $current["$($v.attempt)/$($v.session)/$($v.symptom)"]=$v }
    # Windows PowerShell 5.1 needs explicit key access for ordered dictionaries.
    $rows=@($current.Values | Sort-Object { [int]$_['round'] }, { [int]$_['revision'] })
    $symptoms=@($rows | ForEach-Object { "第 $($_.round) 轮 $($_.symptom) $($_.answer) $($_.hits)/$($_.tries)" })
    $pending=@($rows | Where-Object { $_['answer'] -ne '正常了' } | ForEach-Object { $_.symptom } | Select-Object -Unique)
    $next=if ($events.Count -and $events[-1].state -eq '已解除，下次重读个人设置') {
        '救援已结束，请核对恢复后的体验。仍有问题可附本报告求助。'
    } elseif ($events.Count -and $rows.Count -and $rows[-1].attempt -ceq $events[-1].attempt) {
        $rows[-1].next
    } else { '核对目录和本轮启动回执，补充体验或直接求助' }
    if (!$symptoms.Count) { $symptoms=@('尚未填写') }
    $lines=@("现象 · $($symptoms -join '，')","事实 · $status，$($events.Count) 条安排与状态记录，$($visits.Count) 条回访",
        "未解决或待复核 · $($pending -join '、') $($missing -join '；')","建议 · $next","恢复状态（按救援记录） · $restore",
        '体验按症状与局次分别判断。场景、角色、记录档位变化时不可直接比较。以下仅供排查，不代表定因。')
    $last=''
    foreach ($e in $events) {
        $delta=if ($last -and $last -ne $e.planned) { "$last → " } else { '' }
        $lines+="第 $($e.round) 轮（仅摘要） · $delta$($e.planned) · $($e.state)"
        $last=$e.planned
    }
    foreach ($v in $visits) { $lines+="回访 $($v.revision) · 第 $($v.round) 轮 $($v.session) $($v.actual) $($v.role) $($v.symptom) $($v.answer) $($v.scene) $($v.note)" }
    $lines+="救援 $key · 原始现场附件 $($parts.Count) 项 · 手写内容 $WithNotes · 原始日志 $WithEvidence"
    $lines+=@($files | Where-Object included | ForEach-Object { "$($_.name) · $($_.bytes) 字节" })
    $nl=[Environment]::NewLine
    $summary=$lines -join $nl
    $manifest=[ordered]@{format=1;caseId=$key;events=$events;visits=$visits;gaps=$missing;originalSession=$proof.Target.Session;files=$files;restore=$restore}
    $json=$manifest | ConvertTo-Json -Depth 8 -Compress
    $total+=$utf.GetByteCount($json)+$utf.GetByteCount($summary)
    if ($total -gt 68MB) { throw '报告超限，请排除原始附件' }
    $digest=Fingerprint $utf.GetBytes("$OutDir|$summary|$json")
    if (!$ExpectedRescue) {
        Write-Output "$summary$nl 保存位置 $OutDir · 压缩前 $total 字节$nl$digest"
        Write-SrToolEnvelope -Tool 'rescue_package' -Mode 'preview' -Status 'ok' -Digest $digest
        if ($NonInteractive) { exit 0 }
        if ((Read-Host '输入 YES 保存，其他取消') -cne 'YES') { exit 0 }
    } elseif ($ExpectedRescue -cne $digest) { throw '预览后内容变化，请重新确认' }
    $zip=Join-PathSafe $OutDir "SR_Rescue_$key-$stamp.zip"
    $output=[IO.File]::Open($zip,'CreateNew','Write','None')
    try {
        $archive=[IO.Compression.ZipArchive]::new($output,[IO.Compression.ZipArchiveMode]::Create)
        try {
            $parts['SUMMARY.txt']=$utf.GetBytes($summary)
            $parts['rescue.json']=$utf.GetBytes($json)
            foreach ($name in $parts.Keys) {
                $entry=$archive.CreateEntry($name).Open()
                try { $entry.Write($parts[$name],0,$parts[$name].Length) }
                finally { $entry.Dispose() }
            }
        } finally { $archive.Dispose() }
    } catch { $output.Dispose(); [IO.File]::Delete($zip); throw }
    finally { $output.Dispose() }
    Write-Output "已保存本地反馈，未上传 $zip"
    Write-SrToolEnvelope -Tool 'rescue_package' -Mode 'apply' -Status 'ok' -Digest $digest -ArchivePath $zip
    exit 0
    } catch [System.OperationCanceledException] {
        Write-SrToolEnvelope -Tool 'rescue_package' -Mode $(if ($ExpectedRescue) { 'apply' } else { 'preview' }) -Status 'canceled'
        exit 130
    } finally {
        if ($null -ne $script:SrCancelHandle) { $script:SrCancelHandle.Dispose(); $script:SrCancelHandle = $null }
    }
}
if ($AskDescription -and !$NonInteractive) {
    $Note=Read-Host '选填发生时间、操作、预期、实际表现。回车跳过，不填账号或私人路径'
}
$exits=@()
$attempt=''
$matchedSession=$false
$matchState='未确认本局，入口未运行时请补充异常发生时间'
$rounds=@()
$reports=@()
$captures=@()
if ($root) {
    try {
        $last=[IO.Directory]::GetFiles($runtime,'launch-*.attempt') | Where-Object {
            [IO.Path]::GetFileName($_) -cmatch '^launch-[0-9A-F]{16}-[0-9A-F]{8}\.attempt\z'
        } | Sort-Object -Descending | Select-Object -First 1
        if ($last -and (Test-PlainPath $last $false) -and [CollectionFile]::Text($last,0) -ceq '') {
            $leaf=[IO.Path]::GetFileName($last)
            $attempt=([Convert]::ToUInt32($leaf.Substring(24,8),16)).ToString()+'-'+$leaf.Substring(7,16).ToLowerInvariant()
            $matchState="最近可观察启动 $attempt · 未见对应引擎启动记录"
        }
    } catch { $warnings.Add('无法确认最近启动凭据') }
}
$summary=@($status,"收集时间 $([DateTimeOffset]::Now.ToString('o')) · $PlatformHint",'以下均为历史观测，请按实际时间核对。没有启动记录不能认定本局已加载。')
try {
    Test-SrCancelRequested
    [void][IO.Directory]::CreateDirectory($stage)
    if ($root) {
        foreach ($folder in @('Logs','Diagnostics','Runtime','Config')) {
            Test-SrCancelRequested
            try {
                $base=Join-PathSafe $root $folder
                if (!(Test-PlainPath $base $true)) { throw "目录缺失 $folder" }
                if ($folder -eq 'Logs') {
                    foreach ($round in @('latest','prev','history')) {
                        if (($round -eq 'prev' -and !$IncludePrev) -or ($round -eq 'history' -and !$IncludeHistory)) { continue }
                        $dest=Join-PathSafe $stage $round
                        Copy-LogTree (Join-PathSafe $base $round) $dest
                        if ($round -eq 'history') { continue }
                        $events=Join-PathSafe $dest 'plugin_conflicts.jsonl'
                        if (Test-PlainPath $events $false) {
                            $head=Get-Content -LiteralPath $events -Encoding UTF8 -TotalCount 1 | ConvertFrom-Json
                            if (!$head.session -or $head.event -ne 'start') { throw "$round 缺少启动事件" }
                            $rows=@()
                            if (([IO.FileInfo]::new($events)).Length -le 4194304) {
                                foreach ($line in (Get-Content -LiteralPath $events -Encoding UTF8 -TotalCount 2049)) {
                                    try {
                                        $row=$line | ConvertFrom-Json
                                        if ($row.session -cne $head.session -or $row.pid -ne $head.pid -or $row.build -ne $head.build) { throw '会话不符' }
                                        $rows+=$row
                                    } catch { $warnings.Add("$round 记录中断或混入其他会话"); break }
                                }
                            } else { $warnings.Add("$round 专用记录过大，未解析") }
                            $bound=@($rows | Where-Object { $_.event -eq 'engine_path' -and $_.detail -eq $record.engine_path.Replace('\','/') })
                            if ($round -eq 'latest' -and $attempt -and $head.session -ceq $attempt -and $attempt.StartsWith("$($head.pid)-") -and
                                $head.build -eq $record.build_id -and $bound.Count -eq 1) {
                                $matchedSession=$true
                                $matchState="最近可观察启动 $attempt · 引擎已启动，未确认初始化完成"
                                if ($rows.event -contains 'ready') { $matchState="最近可观察启动 $attempt · 引擎已响应，玩法待核对" }
                            }
                            $mapped=@($rows | Where-Object event -eq 'mapped_seen' | ForEach-Object { $_.detail })
                            $summary+="$round 曾映射 · $($mapped -join '、')"
                            foreach ($request in @($rows | Where-Object event -eq 'capture_request')) {
                                $result='未完成或记录中断'
                                $answer=$rows | Where-Object { $_.value -eq $request.value -and $_.event -in @('capture_failed','capture_limited','capture_disabled','snapshot') -and $_.detail -ne 'automatic_cooldown_or_budget_mask' } | Select-Object -First 1
                                if ($answer) {
                                    $result="$($answer.event) $($answer.detail)"
                                    if ($answer.event -eq 'snapshot' -and ($answer.detail -notmatch '^[\w.-]+\.log\z' -or
                                        !(Test-PlainPath (Join-PathSafe $dest ("anomalies\"+$answer.detail)) $false))) {
                                        $result+=' · 反馈包内缺少快照'
                                    }
                                }
                                $captures+="$round $($head.session) #$($request.value) $($request.detail) $result"
                            }
                            $summary+="$round 观测会话 $($head.session) · $($head.ts) · $($head.build)"
                        } elseif ($round -eq 'latest') { $warnings.Add('缺少最近一局专用日志，不能借用上一局') }
                    }
                } elseif ($folder -eq 'Diagnostics') {
                    $report=Join-PathSafe $base 'install.txt'
                    if (Test-PlainPath $report $false) {
                        $target=Join-PathSafe $stage $folder
                        [void][IO.Directory]::CreateDirectory($target)
                        [CollectionFile]::Copy($report,(Join-PathSafe $target 'install.txt'),$true)
                    }
                    foreach ($kind in @('environment','recovery','round','exit','monitor')) {
                        $list=@([IO.Directory]::GetFiles($base,"$kind-*.json") | Where-Object {
                            [IO.Path]::GetFileName($_) -cmatch '^(environment|recovery|round|exit|monitor)-[0-9]{17}-[a-f0-9]{32}\.json\z'
                        } | Sort-Object -Descending | Select-Object -First 20)
                        foreach ($file in $list) {
                            $name=[IO.Path]::GetFileName($file)
                            try {
                                if (!(Test-PlainPath $file $false)) { throw '报告不存在' }
                                $content=[CollectionFile]::Text($file,65536)
                                $report=$content | ConvertFrom-Json
                                if ($report.format -ne 1 -or $report.operation -cne $kind) { throw '格式异常' }
                                $target=Join-PathSafe $stage $folder
                                [void][IO.Directory]::CreateDirectory($target)
                                [IO.File]::WriteAllText((Join-PathSafe $target $name),$content,[Text.UTF8Encoding]::new($false))
                                $reports+=$name
                                if ($kind -in @('monitor','exit') -and $report.detail -cmatch '^([0-9]+-[0-9a-f]{16})\r?\n') {
                                    $key=$Matches[1]
                                    $exits+=@{operation=$kind; session=$key; report=$name; matches_launch=($key -ceq $attempt)}
                                    $summary+="进程观测 $kind $key · $name"
                                }
                                if ($kind -eq 'round') { $rounds+=$report.round }
                            } catch { $warnings.Add("跳过无效或不可读报告 $name") }
                        }
                    }
                }
                else {
                    $names=if ($folder -eq 'Config') { @('240Hz.ini','SR_Tweaks.ini','SR_Coop.ini') } else { @('proxy_loader.log','SR_Defaults.v2') }
                    foreach ($name in $names) {
                        try {
                            $file=Join-PathSafe $base $name
                            if (Test-PlainPath $file $false) { [CollectionFile]::Copy($file,(Join-PathSafe $stage $name),$true) }
                            elseif ($folder -eq 'Config') { $warnings.Add("缺失 $name") }
                        } catch { $warnings.Add("跳过 $name · $($_.Exception.Message)") }
                    }
                }
            } catch [System.OperationCanceledException] { throw }
            catch { $warnings.Add("跳过 $folder · $($_.Exception.Message)") }
        }
    }
    $summary+=$matchState
    $summary+='没有入口观测时无法排除更晚的启动失败，需核对玩家填写的时间。'
    $summary+=$captures
    $summary+="附带报告 $($reports.Count) 份，对照记录 $($rounds.Count) 轮。每类最多最近 20 份。"
    foreach ($trial in $rounds) {
        $summary+="玩家记录 $($trial.Time) · $($trial.Session) · $($trial.Combination) · 复现 $($trial.Reproduced)/$($trial.Attempts) · 宿主失效 $($trial.HostLost)"
    }
    $summary+=@('第三方宿主日志未采集。请检查本机路径、配置和联机信息后再自行发送。',$Note)
    $summary+=$warnings.ToArray()
    $summary | ForEach-Object { Write-Host $_ }
    $meta=[ordered]@{platform_hint=$PlatformHint; note=$Note; warnings=$warnings.ToArray(); state=$status; collected_at=[DateTimeOffset]::Now.ToString('o'); observations=$summary; launch=$attempt; matched_session=$matchedSession; exits=$exits; evidence=$matchState; captures=$captures; reports=$reports; rounds=$rounds; binaries=@()}
    [IO.File]::WriteAllText((Join-PathSafe $stage 'meta.json'),($meta | ConvertTo-Json -Depth 5),[Text.UTF8Encoding]::new($false))
    [IO.File]::WriteAllLines((Join-PathSafe $stage 'SESSION.txt'),[string[]]$summary,[Text.Encoding]::UTF8)
    [IO.Compression.ZipFile]::CreateFromDirectory($stage,$zip)
    Write-Host "[OK] $zip"
    Write-SrToolEnvelope -Tool 'collect' -Mode 'apply' -Status $(if ($warnings.Count) { 'partial' } else { 'ok' }) -ArchivePath $zip -WarnList @($warnings)
} catch [System.OperationCanceledException] {
    Write-SrToolEnvelope -Tool 'collect' -Mode 'apply' -Status 'canceled'
    exit 130
} finally {
    if ($null -ne $script:SrCancelHandle) { $script:SrCancelHandle.Dispose(); $script:SrCancelHandle = $null }
    if (Test-PlainPath $stage $true) { [IO.Directory]::Delete($stage,$true) }
}
if ($SignalWarnExit -and $warnings.Count) { exit 2 }
exit 0
