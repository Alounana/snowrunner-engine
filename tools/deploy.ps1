param(
    [ValidateSet('Both','Frontend','Engine')][string]$Target = 'Both',
    [string]$GameBin = '',
    [switch]$DryRun,
    [switch]$AllowDirty,
    [switch]$AppendMissingIni,
    [string]$NestedPackage = '',
    [string]$ExpectedPlan = '',
    [ValidateSet('engine','hid','iphlpapi','dbghelp')][string]$Trial,
    [string]$TrialReceipt = ''
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'powershell_compat.ps1')
$RepoRoot = Split-Path -Parent $PSScriptRoot
. (Join-Path $RepoRoot 'tools\resolve_python.ps1')
$PythonExe = Resolve-PythonExe

function Assert-GameNotRunning {
    $procs = Get-Process -Name 'SnowRunner' -ErrorAction SilentlyContinue
    if ($procs) {
        $pids = ($procs | ForEach-Object { $_.Id }) -join ', '
        Write-Host "[ABORT] SnowRunner.exe is currently running (PID: $pids). Close the game before deploying." -ForegroundColor Red
        exit 1
    }
}

if ($Trial -or $TrialReceipt) {
    if (!$Trial -or $NestedPackage -or $AppendMissingIni -or $PSBoundParameters.ContainsKey('Target') -or
        (@($DryRun.IsPresent, [bool]$ExpectedPlan, [bool]$TrialReceipt).Where({ $_ }).Count -ne 1)) {
        throw 'Use -Trial with exactly one of -DryRun, -ExpectedPlan or -TrialReceipt. Trial never edits INI.'
    }
    $action = if ($DryRun) { 'preview' } elseif ($TrialReceipt) { 'withdraw' } else { 'apply' }
    $options = @($action, $Trial.ToLowerInvariant())
    if ($GameBin) { $options += @('--bin', $GameBin) }
    if ($TrialReceipt) { $options += @('--receipt', $TrialReceipt) }
    if ($ExpectedPlan) {
        $changes = @(& git -C $RepoRoot --no-optional-locks status --porcelain)
        if ($LASTEXITCODE -ne 0 -or ($changes.Count -and !$AllowDirty)) { throw 'Check working tree or use -AllowDirty.' }
        $options += @('--expected', $ExpectedPlan)
    }
    & $PythonExe -B -W error (Join-Path $PSScriptRoot 'candidate_trial.py') @options
    exit $LASTEXITCODE
}

. (Join-Path $PSScriptRoot 'game_bin.ps1')
$GameBin = Resolve-SnowRunnerBin -GameBin $GameBin -PythonExe $PythonExe

function Invoke-IniAudit {
    param([string]$BinDir)
    & $PythonExe -B -W error (Join-Path $RepoRoot 'tools\gen_cfg.py') --diff-ini $BinDir
    if ($LASTEXITCODE -ne 0) {
        Write-Host "[WARN] gen_cfg.py --diff-ini exited with code $LASTEXITCODE" -ForegroundColor Yellow
    }
}

Push-Location $RepoRoot
try {
    if (!$DryRun) { Assert-GameNotRunning }

    if ($NestedPackage) {
        if ($Target -ne 'Both') { throw 'Component selection is for development deployment only.' }
        if (!$AppendMissingIni -or
            (!$DryRun -and $ExpectedPlan -notmatch '^[A-F0-9]{64}$')) {
            throw 'Nested install requires -AppendMissingIni and -DryRun or -ExpectedPlan. No legacy options.'
        }
    } else {
        $Target = [Globalization.CultureInfo]::InvariantCulture.TextInfo.ToTitleCase($Target.ToLowerInvariant())
        if (!$AppendMissingIni -or $ExpectedPlan) {
            throw 'Use -AppendMissingIni [-Target Frontend|Engine|Both] [-DryRun].'
        }
        function Assert-DeployTree {
            $changes = @(& git --no-optional-locks status --porcelain)
            if ($LASTEXITCODE -ne 0) { throw 'Cannot verify working tree.' }
            if ($changes.Count -and !$AllowDirty) { throw 'Commit first or use -AllowDirty for local testing.' }
        }
        Write-Host "[TARGET] $GameBin ($Target)"
        Assert-DeployTree
        & $PythonExe -B tools\development_gate.py verify $Target
        if ($LASTEXITCODE -ne 0) {
            if ($DryRun) { throw "Read-only preview needs .\tools\check.ps1 -Development $Target" }
            $shell = if ($PSVersionTable.PSEdition -eq 'Desktop') { 'powershell.exe' } else { 'pwsh.exe' }
            $refresh = @()
            if ($AllowDirty) { $refresh += '-UpdateManifest' }
            & (Join-Path $PSHOME $shell) -NoProfile -ExecutionPolicy Bypass -File .\tools\check.ps1 -Development $Target @refresh
            if ($LASTEXITCODE -ne 0) { throw 'Full gate failed.' }
            & $PythonExe -B tools\development_gate.py verify $Target
            if ($LASTEXITCODE -ne 0) { throw 'Deployment gate mismatch.' }
        } else { Write-Host '[GATE] Reusing verified development build.' }
        $hashJson = & $PythonExe -B tools\development_gate.py artifact-hashes $Target
        if ($LASTEXITCODE -ne 0) { throw 'Cannot resolve verified deployment artifact hashes.' }
        $hashes = $hashJson | ConvertFrom-Json
        $engine = $hashes.engine
        $front = $hashes.frontend
        $mode = if ($DryRun) { 'preview' } else { 'apply' }
        Assert-DeployTree
        if (!$DryRun) { Assert-GameNotRunning }
        & dotnet build\dev-cli\SRDeploy.dll $GameBin (Join-Path $RepoRoot 'build') $mode $engine $front
        exit $LASTEXITCODE
    }
    $liveBuildId = (& $PythonExe -B -W error (Join-Path $RepoRoot 'tools\gen_manifest.py') --print-build-id).Trim()
    if ($LASTEXITCODE -ne 0 -or [string]::IsNullOrWhiteSpace($liveBuildId)) {
        Write-Host "[ABORT] Failed to compute live SR_BUILD_ID." -ForegroundColor Red
        exit 1
    }
    $gitDirty = $false
    if (Test-Path (Join-Path $RepoRoot '.git')) {
        $dirtyLines = @(& git --no-optional-locks status --porcelain 2>$null)
        if ($LASTEXITCODE -ne 0) { throw "Cannot verify working tree." }
        $gitDirty = ($dirtyLines.Count -gt 0)
    }

    $stampPath = Join-Path $RepoRoot 'build\.last_check_pass.json'
    if (-not (Test-Path -LiteralPath $stampPath)) {
        Write-Host "[ABORT] Gate pass stamp missing (build\.last_check_pass.json). Run .\tools\check.ps1 before deploying." -ForegroundColor Red
        exit 1
    }
    $stamp = Get-Content -LiteralPath $stampPath -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($stamp.gate_complete -ne $true) {
        Write-Host "[ABORT] Last check.ps1 run was incomplete (skipped Cppcheck/Format/CaveAudit/Build/Tests). Re-run full .\tools\check.ps1 first." -ForegroundColor Red
        exit 1
    }
    if ($gitDirty) {
        if ($AllowDirty) {
            Write-Host "[DEV-DIRTY] -AllowDirty active: deploying uncommitted working tree (gate_complete & SHA-256 verified)." -ForegroundColor Yellow
        } else {
            Write-Host "[ABORT] Working tree has uncommitted changes (git dirty). Commit first and re-run .\tools\check.ps1 before deploying (or pass -AllowDirty for local testing)." -ForegroundColor Red
            exit 1
        }
    }
    if ([string]$stamp.build_id -ne $liveBuildId) {
        Write-Host "[ABORT] Source build_id ($liveBuildId) differs from last .\tools\check.ps1 stamp ($($stamp.build_id)). Re-run .\tools\check.ps1 first." -ForegroundColor Red
        exit 1
    }
    # A new layout still uses the first-install guard. Existing programs use the shared transaction.
    $pkg = (Get-Item -LiteralPath $NestedPackage).FullName
    $installer = Join-Path $pkg '安装升级_Install.bat'
    foreach ($name in @('安装升级_Install.bat','收集日志_CollectLogs.bat','SR_Engine.asi','winmm.dll','candidates/hid.dll','candidates/iphlpapi.dll')) {
        $src = if ($name.EndsWith('.bat')) { Join-Path $RepoRoot $name } else { Join-Path "$RepoRoot\build" $name }
        $hash = Get-UpperSha256 $src
        if (!$name.EndsWith('.bat') -and $hash -ne $stamp.artifacts.("build/$name").sha256) {
            throw "Artifact differs from gate stamp: $name"
        }
        if ($hash -ne (Get-UpperSha256 (Join-Path $pkg $name))) { throw "Package mismatch: $name" }
    }
    $options = @('-NonInteractive','-GameBin',$GameBin,'-Entry','NestedAsi','-HostFolder','plugins')
    if ($DryRun) { $options += '-DryRun' } else { $options += @('-ExpectedPlan',$ExpectedPlan) }
    if (!$DryRun) { Assert-GameNotRunning }
    & $installer @options
    if ($LASTEXITCODE -ne 0) { throw 'Nested installation stopped.' }
    if (!$DryRun) {
        $homeDir = Join-Path $GameBin 'plugins\SR_Plugin'
        if ((Get-UpperSha256 "$homeDir\SR_Engine.asi") -ne $stamp.artifacts.'build/SR_Engine.asi'.sha256) {
            throw 'Installed engine differs from gate stamp.'
        }
        Invoke-IniAudit -BinDir "$homeDir\Config"
    }
    exit 0
 } finally { Pop-Location }
