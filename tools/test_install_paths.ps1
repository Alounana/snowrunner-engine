# Unit checks for the two embedded PowerShell payloads. Never execute the batch entry point.
$ErrorActionPreference='Stop'
$profileTool=[IO.Path]::Combine($PSScriptRoot,'ini_profile.ps1')
foreach ($mode in '-Restore','-UseDefault','-PowerTest') {
    $ErrorActionPreference='Continue'
    $message=& powershell -NoProfile -ExecutionPolicy Bypass -File $profileTool -GameBin '?:\invalid' -Status $mode 2>&1
    $ErrorActionPreference='Stop'
    if (!$LASTEXITCODE -or "$message" -notlike '*Specify only one*') { throw "profile argument validation $mode" }
}
foreach ($name in @('安装升级_Install.bat','收集日志_CollectLogs.bat')) {
    $text=[IO.File]::ReadAllText([IO.Path]::Combine($PSScriptRoot,'..',$name))
    # Only run the extractor against a tiny synthetic body, never the extracted script.
    $extract=[regex]::Match($text,'(?m)^powershell .*? -Command "(\$tag=.*)"\r?$').Groups[1].Value
    if (!$extract) { throw 'missing extractor' }
    $sample=[IO.Path]::GetTempFileName()
    $out=$sample+'.ps1'
    try {
        [IO.File]::WriteAllText($sample,'#PS_START#测试')
        $prefix='$env:SR_INSTALL_BAT=$env:SR_COLLECT_BAT='''+$sample.Replace("'","''")+'''; $env:SR_TMP_PS1='''+$out.Replace("'","''")+'''; '
        foreach ($fail in @($true,$false)) {
            $code=$prefix+$extract
            if ($fail) { $code=$code.Replace('$f.Flush($true)','throw 112') }
            powershell -NoProfile -EncodedCommand ([Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($code)))
            if ($fail) {
                if ($LASTEXITCODE -ne 2 -or [IO.File]::Exists($out)) { throw 'flush failure' }
            } elseif ($LASTEXITCODE -ne 0 -or [IO.File]::ReadAllText($out) -ne '测试') { throw 'extract' }
        }
    } finally { [IO.File]::Delete($sample); [IO.File]::Delete($out) }
    $errors=$null
    $tree=[Management.Automation.Language.Parser]::ParseInput($text.Substring($text.IndexOf('#PS_START#')+10),[ref]$null,[ref]$errors)
    if ($errors) { throw ($errors -join ',') }
    $functions=$tree.FindAll({param($n) $n -is [Management.Automation.Language.FunctionDefinitionAst]},$false)
    foreach ($fn in $functions) {
        if ($fn.Name -in @('Join-PathSafe','Normalize-UserBinInput','Resolve-GameBin','Get-SteamAppInstallDirs','Get-Pe64ImportSummary','Get-PlatformHint','Assert-InstallPaths','Test-PlainPath','Assert-InstallState','Complete-FirstInstall','Get-InternalPart','Read-ManagementReport','Invoke-ProgramManagement','New-InstallReader','Test-Pe64Executable','Assert-GameCompatibility','Test-EngineCandidate','Get-InstallIdentity','Assert-NoAdjacentData','Get-FreeCoexistProxies','Find-ActiveTestProfiles','Test-LegacyBackupsOnlyTestProfile','Inspect-TestProfilePlan','Complete-TestProfileRecovery','Get-FirstInstallSnapshot')) {
            . ([scriptblock]::Create($fn.Extent.Text))
        }
    }
    function Resolve-ScriptDir { return '' }
    function Get-SteamLibraryPaths { return $libs }
    function Test-DirSafe([string]$path) { return $true }
    function Test-FileSafe([string]$path) { return $files -contains $path }
    $drive=[IO.Path]::GetPathRoot($PSScriptRoot)
    $one=$drive+'测试 [a] & (b)!'
    $two=$drive+'第二份'
    $libs=@($one,$one.ToUpperInvariant(),$two)
    $bin=$one+'\SnowRunner\Sources\Bin'
    $files=@($bin+'\SnowRunner.exe')
    if ((Resolve-GameBin -NoPrompt) -ne $bin) { throw 'dedup' }
    $files+=($two+'\SnowRunner\Sources\Bin\SnowRunner.exe')
    try { Resolve-GameBin -NoPrompt; throw 'chose first' }
    catch { if ($_.Exception.Message -notlike '*-GameBin*') { throw } }
    if ((Resolve-GameBin -Hint $bin -NoPrompt) -ne $bin) { throw 'explicit' }
    if ($name -like '*Install*') {
        $DryRun=$true
        $readerType=New-InstallReader
        $inspect=[scriptblock]::Create(($text -split '#INSPECT#' -split '#PS_START#')[1])
        $probe='param($GameBin,$LayoutAction,[switch]$DryRun,[switch]$NonInteractive) "$GameBin/$LayoutAction/$DryRun/$NonInteractive"'
        if ((& $inspect $probe @('-GameBin',$one,'-DryRun','-NonInteractive')) -ne "$one//True/True") { throw 'preview argv' }
        if ((& $inspect $probe @('-LayoutAction','Status')) -ne '/Status/False/False') { throw 'status argv' }
        try { & $inspect $probe @('-LayoutAction','Update'); throw 'allowed write' }
        catch { if ($_.Exception.Message -notlike '*-DryRun*') { throw } }
        $PkgDir=$one
        $LayoutAction='RepairPrograms'
        try { Invoke-ProgramManagement; throw 'missing manager accepted' }
        catch { if ($_.Exception.Message -notlike '*包内 SRConfig.exe*') { throw } }
        foreach ($code in 0,1) {
            $fake=[pscustomobject]@{ExitCode=$code;StandardOutput=[IO.StringReader]::new(' ');Waited=0}
            Add-Member -InputObject $fake -MemberType ScriptMethod -Name WaitForExit -Value { $this.Waited++ }
            try { Read-ManagementReport $fake; throw 'empty report accepted' }
            catch { if ($_.Exception.Message -notlike '*未返回结果*' -or $fake.Waited -ne 1) { throw } }
        }
        $fake.StandardOutput=[IO.StringReader]::new('[BLOCKED]')
        try { Read-ManagementReport $fake; throw 'failed manager accepted' }
        catch { if ($_.Exception.Message -notlike '*操作未完成*') { throw } }
        $fake.ExitCode=0
        $fake.StandardOutput=[IO.StringReader]::new('[STATUS] ok')
        if ((Read-ManagementReport $fake) -ne '[STATUS] ok') { throw 'valid report' }
        $entry=$tree.ParamBlock.Parameters | Where-Object { $_.Name.VariablePath.UserPath -eq 'Entry' }
        $choices=($entry.Attributes | Where-Object { $_.TypeName.Name -eq 'ValidateSet' }).PositionalArguments.Value
        if ('winmm' -in $choices -or 'version' -notin $choices -or 'dinput8' -notin $choices -or 'hid' -notin $choices -or 'iphlpapi' -notin $choices -or 'AutoCoexist' -notin $choices -or 'dbghelp' -in $choices) { throw 'proxy names' }
        $type=[regex]::Match($text,'(?ms)^Add-Type -TypeDefinition @"\r?\n(.*?)^"@').Groups[1].Value
        Add-Type -TypeDefinition $type
        $fixture=[IO.Path]::Combine([IO.Path]::GetTempPath(),[guid]::NewGuid().ToString('N'))
        $runtime=[IO.Path]::Combine($fixture,'Runtime')
        $backups=[IO.Path]::Combine($fixture,'Backups')
        $ResolvedBin=$fixture
        $created=@()
        try {
            [void][IO.Directory]::CreateDirectory($runtime)
            [void][IO.Directory]::CreateDirectory($backups)
            foreach ($item in @('Backups\busy','Runtime\SR_Engine.disabled','Runtime\SR_Defaults.v2','Runtime\update.pending')) {
                $path=[IO.Path]::Combine($fixture,$item)
                $created+=$path
                [IO.File]::WriteAllText($path,'test')
                try { Assert-InstallState $fixture; throw 'allowed conflict' }
                catch { if (!$_.Exception.Message.Contains($path)) { throw } }
                [IO.File]::Delete($path)
            }
            Assert-InstallState $fixture
            $parked=[IO.Path]::Combine($fixture,'sample.asi.pending')
            $created+=$parked
            [IO.File]::WriteAllText($parked,'test')
            if ((Get-InternalPart $fixture 'sample.asi' $true) -ne 'sample.asi.pending') { throw 'missed parked engine' }
            [IO.File]::Delete($parked)
            if ((Get-InternalPart $fixture 'sample.asi' $true) -ne 'sample.asi') { throw 'already restored' }
            $ids=@{}
            foreach ($item in @('Runtime\layout.json','Runtime\install.pending','part')) {
                $path=[IO.Path]::Combine($fixture,$item)
                $created+=$path
                [IO.File]::WriteAllText($path,'test')
                $hash=(Get-FileHash -LiteralPath $path).Hash
                $ids[$item]=[InstallFile]::Check($path,$hash,'','')
                if ((Get-InstallIdentity $path $hash) -ne $ids[$item]) { throw 'read identity' }
                try { Get-InstallIdentity $path $hash 'wrong'; throw 'accepted replacement' }
                catch { if ($_.Exception.Message -notlike '*文件已换*') { throw } }
            }
            & {
                function Get-SafeUpperSha256($file,$label) { (Get-FileHash -LiteralPath $file).Hash }
                function Assert-EmptyLayout { }
                $PkgDir=$fixture
                $manifestPath=$exe=$path
                $relManifest=@{steam_exe_sha256=$hash}
                $actualExeHash=$hash
                $folders=@('','plugins','scripts','mods','update')
                $opt=[IO.Path]::Combine($fixture,'OptiScaler')
                $plugins=[IO.Path]::Combine($opt,'plugins')
                $data=[IO.Path]::Combine($plugins,'SR_Plugin')
                $file=[IO.Path]::Combine($plugins,'SR_Engine.dll')
                $flag=[IO.Path]::Combine($data,'SR_Engine.disabled')
                [void][IO.Directory]::CreateDirectory($data)
                try {
                    # Unknown Steam hash still passes snapshot when exe has not changed since preflight.
                    $relManifest=@{steam_exe_sha256=('0'*64)}
                    $snapToken = Get-FirstInstallSnapshot
                    if (!$snapToken) { throw 'missing snapshot token for unknown steam hash' }
                    $actualExeHash=('F'*64)
                    try { Get-FirstInstallSnapshot; throw 'accepted changed exe' }
                    catch { if (!$_.Exception.Message.Contains('游戏已变化')) { throw } }
                    $actualExeHash=$hash
                    $relManifest=@{steam_exe_sha256=$hash}
                    foreach ($conflict in @($file,$flag)) {
                        [IO.File]::WriteAllText($conflict,'keep')
                        foreach ($recovery in @($false,$true)) {
                            try {
                                if ($recovery) { Get-FirstInstallSnapshot @('recover') }
                                else { Get-FirstInstallSnapshot }
                                throw 'accepted host conflict'
                            } catch { if (!$_.Exception.Message.Contains($conflict)) { throw } }
                        }
                        [IO.File]::Delete($conflict)
                    }
                } finally {
                    [IO.File]::Delete($file)
                    [IO.File]::Delete($flag)
                    foreach ($dir in @($data,$plugins,$opt)) { [IO.Directory]::Delete($dir,$false) }
                }
            }
            $row=@{rel_dest='part';sha256=$hash;file_id=$ids.part}
            [IO.File]::WriteAllText($path,'changed')
            try { Complete-FirstInstall $fixture @($row) $hash $ids['Runtime\layout.json'] $ids['Runtime\install.pending']; throw 'accepted edit' }
            catch { if (!$_.Exception.Message.Contains($path)) { throw } }
            if (![IO.File]::Exists([IO.Path]::Combine($runtime,'install.pending'))) { throw 'premature commit' }
        } finally {
            foreach ($path in $created) { [IO.File]::Delete($path) }
            foreach ($dir in @($runtime,$backups,$fixture)) { [IO.Directory]::Delete($dir,$false) }
        }
        $engine=[IO.Path]::Combine($PSScriptRoot,'..','build','SR_Engine.asi')
        if ((Test-EngineCandidate $PSCommandPath)) { throw 'unrelated file' }
        if ([IO.File]::Exists($engine) -and !(Test-EngineCandidate $engine)) { throw 'engine section' }
        # Test-Pe64Executable and Assert-GameCompatibility matrix
        $peDir=[IO.Path]::Combine([IO.Path]::GetTempPath(),[guid]::NewGuid().ToString('N'))
        [void][IO.Directory]::CreateDirectory($peDir)
        try {
            $peExe=[IO.Path]::Combine($peDir,'SnowRunner.exe')
            $peDll=[IO.Path]::Combine($peDir,'sample.dll')
            $pe32=[IO.Path]::Combine($peDir,'sample32.exe')
            $badExe=[IO.Path]::Combine($peDir,'bad.exe')
            $buf=New-Object byte[] 0x400
            $buf[0]=0x4D; $buf[1]=0x5A # MZ
            [BitConverter]::GetBytes([uint32]0x80).CopyTo($buf,0x3C)
            $buf[0x80]=0x50; $buf[0x81]=0x45 # PE\0\0
            [BitConverter]::GetBytes([uint16]0x8664).CopyTo($buf,0x84) # AMD64
            [BitConverter]::GetBytes([uint16]1).CopyTo($buf,0x86) # NumberOfSections
            [BitConverter]::GetBytes([uint16]0xF0).CopyTo($buf,0x94) # SizeOfOptionalHeader
            [BitConverter]::GetBytes([uint16]0x0022).CopyTo($buf,0x96) # EXECUTABLE_IMAGE | LARGE_ADDRESS_AWARE
            [BitConverter]::GetBytes([uint16]0x020B).CopyTo($buf,0x98) # PE32+
            [IO.File]::WriteAllBytes($peExe,$buf)
            $dllBuf=$buf.Clone()
            [BitConverter]::GetBytes([uint16]0x2022).CopyTo($dllBuf,0x96) # IMAGE_FILE_DLL
            [IO.File]::WriteAllBytes($peDll,$dllBuf)
            $pe32Buf=$buf.Clone()
            [BitConverter]::GetBytes([uint16]0x014C).CopyTo($pe32Buf,0x84) # x86
            [BitConverter]::GetBytes([uint16]0x010B).CopyTo($pe32Buf,0x98) # PE32
            [IO.File]::WriteAllBytes($pe32,$pe32Buf)
            [IO.File]::WriteAllText($badExe,'MZ_MOCK')
            if (!(Test-Pe64Executable $peExe)) { throw 'valid pe64 rejected' }
            if (Test-Pe64Executable $peDll) { throw 'dll accepted as exe' }
            if (Test-Pe64Executable $pe32) { throw 'pe32 accepted as pe64' }
            if (Test-Pe64Executable $badExe) { throw 'mock text accepted as pe64' }
            if ([IO.File]::Exists($engine) -and (Test-Pe64Executable $engine)) { throw 'asi dll accepted as exe' }
            & {
                function Get-SafeUpperSha256([string]$Path,[string]$ContextLabel) { (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToUpperInvariant() }
                $peHash=(Get-FileHash -LiteralPath $peExe -Algorithm SHA256).Hash.ToUpperInvariant()
                $badHash=(Get-FileHash -LiteralPath $badExe -Algorithm SHA256).Hash.ToUpperInvariant()
                $otherHash='A'*64
                # 1. Exact Steam baseline match succeeds (even on synthetic mock bytes)
                $r1=Assert-GameCompatibility -BinPath $peDir -ExePath $badExe -PlatformHint 'Steam' -ExpectedHash $badHash
                if (!$r1.Verified -or $r1.ActualHash -ne $badHash) { throw 'baseline steam failed' }
                # 2. Unknown Steam hash with valid PE64 passes with Verified=$false
                $r2=Assert-GameCompatibility -BinPath $peDir -ExePath $peExe -PlatformHint 'Steam' -ExpectedHash $otherHash
                if ($r2.Verified -or $r2.ActualHash -ne $peHash) { throw 'unknown steam valid pe64 failed' }
                # 3. Unknown Steam hash with non-PE64 blocks with diagnostics
                try { Assert-GameCompatibility -BinPath $peDir -ExePath $badExe -PlatformHint 'Steam' -ExpectedHash $otherHash; throw 'non-pe64 allowed' }
                catch {
                    $m=$_.Exception.Message
                    if ($m -notlike '*PE64*' -or !$m.Contains($peDir) -or !$m.Contains($badHash) -or !$m.Contains($otherHash)) { throw "bad non-pe64 diag: $m" }
                }
                # 4. Epic platform blocks with diagnostics
                try { Assert-GameCompatibility -BinPath $peDir -ExePath $peExe -PlatformHint 'Epic' -ExpectedHash $peHash; throw 'epic allowed' }
                catch {
                    $m=$_.Exception.Message
                    if ($m -notlike '*Epic*' -or !$m.Contains($peDir) -or !$m.Contains($peHash)) { throw "bad epic diag: $m" }
                }
                # 5. Unknown platform blocks with diagnostics
                try { Assert-GameCompatibility -BinPath $peDir -ExePath $peExe -PlatformHint 'Unknown' -ExpectedHash $otherHash; throw 'unknown platform allowed' }
                catch {
                    $m=$_.Exception.Message
                    if ($m -notlike '*平台=Unknown*' -or !$m.Contains($peDir) -or !$m.Contains($peHash) -or !$m.Contains($otherHash)) { throw "bad unknown diag: $m" }
                }
                # 6. MSStore platform blocks with diagnostics
                try { Assert-GameCompatibility -BinPath $peDir -ExePath $peExe -PlatformHint 'MSStore' -ExpectedHash $otherHash; throw 'msstore allowed' }
                catch {
                    $m=$_.Exception.Message
                    if ($m -notlike '*Microsoft Store*' -or !$m.Contains($peDir) -or !$m.Contains($peHash)) { throw "bad msstore diag: $m" }
                }
            }
            # 7. PE64 import table detection (normal import & delay import) for moved Steam folders + MSStore + FreeCoexistProxies
            & {
                function Test-FileSafe([string]$p) { return [IO.File]::Exists($p) }
                function Test-DirSafe([string]$p) { return [IO.Directory]::Exists($p) }
                function New-Pe64WithImport([string]$dllName, [bool]$delay) {
                    $b = New-Object byte[] 0x600
                    $b[0]=0x4D; $b[1]=0x5A
                    [BitConverter]::GetBytes([uint32]0x80).CopyTo($b,0x3C)
                    $b[0x80]=0x50; $b[0x81]=0x45
                    [BitConverter]::GetBytes([uint16]0x8664).CopyTo($b,0x84)
                    [BitConverter]::GetBytes([uint16]1).CopyTo($b,0x86)
                    [BitConverter]::GetBytes([uint16]0xF0).CopyTo($b,0x94)
                    [BitConverter]::GetBytes([uint16]0x0022).CopyTo($b,0x96)
                    [BitConverter]::GetBytes([uint16]0x020B).CopyTo($b,0x98)
                    [BitConverter]::GetBytes([uint32]16).CopyTo($b,0x98+108)
                    # Section 0: VRva=0x1000, VSz=0x400, RSz=0x400, RPtr=0x200
                    $sec = 0x80 + 24 + 0xF0
                    [BitConverter]::GetBytes([uint32]0x400).CopyTo($b,$sec+8)
                    [BitConverter]::GetBytes([uint32]0x1000).CopyTo($b,$sec+12)
                    [BitConverter]::GetBytes([uint32]0x400).CopyTo($b,$sec+16)
                    [BitConverter]::GetBytes([uint32]0x200).CopyTo($b,$sec+20)
                    $nameBytes = [Text.Encoding]::ASCII.GetBytes($dllName + "`0")
                    [Array]::Copy($nameBytes, 0, $b, 0x300, $nameBytes.Length)
                    if ($delay) {
                        [BitConverter]::GetBytes([uint32]0x1000).CopyTo($b,0x98+216)
                        [BitConverter]::GetBytes([uint32]0x40).CopyTo($b,0x98+220)
                        [BitConverter]::GetBytes([uint32]1).CopyTo($b,0x200)       # grAttrs = RVA
                        [BitConverter]::GetBytes([uint32]0x1100).CopyTo($b,0x204)  # szName RVA -> raw 0x300
                    } else {
                        [BitConverter]::GetBytes([uint32]0x1000).CopyTo($b,0x98+120)
                        [BitConverter]::GetBytes([uint32]0x28).CopyTo($b,0x98+124)
                        [BitConverter]::GetBytes([uint32]0x1100).CopyTo($b,0x20C)  # Name RVA -> raw 0x300
                    }
                    return $b
                }
                $movedBin = [IO.Path]::Combine($peDir, 'MovedCopy', 'Sources', 'Bin')
                [void][IO.Directory]::CreateDirectory($movedBin)
                $movedExe = [IO.Path]::Combine($movedBin, 'SnowRunner.exe')
                # Even with EOSSDK present and steam_api64.dll absent, PE delay import confirms Steam.
                [IO.File]::WriteAllText([IO.Path]::Combine($movedBin, 'EOSSDK-Win64-Shipping.dll'), 'eos')
                [IO.File]::WriteAllBytes($movedExe, (New-Pe64WithImport 'steam_api64.dll' $true))
                $imp = Get-Pe64ImportSummary $movedExe
                if (!$imp.IsValidPe64 -or !$imp.HasSteamApi) { throw 'delay import steam_api64 missed' }
                if ((Get-PlatformHint -BinPath $movedBin -EpicBins @()) -ne 'Steam') { throw 'moved steam with delay import not recognized' }
                [IO.File]::WriteAllBytes($movedExe, (New-Pe64WithImport 'steam_api64.dll' $false))
                if ((Get-PlatformHint -BinPath $movedBin -EpicBins @()) -ne 'Steam') { throw 'moved steam with normal import not recognized' }
                [IO.File]::WriteAllBytes($movedExe, (New-Pe64WithImport 'XGameRuntime.dll' $false))
                if ((Get-PlatformHint -BinPath $movedBin -EpicBins @()) -ne 'MSStore') { throw 'xgame import not recognized as MSStore' }
                # Non-standard en_us\Sources\Bin containing a Steam PE64 exe must still resolve as Steam, while non-Steam stays Epic.
                $enUsBin = [IO.Path]::Combine($peDir, 'Games', 'SnowRunner', 'en_us', 'Sources', 'Bin')
                [void][IO.Directory]::CreateDirectory($enUsBin)
                $enUsExe = [IO.Path]::Combine($enUsBin, 'SnowRunner.exe')
                [IO.File]::WriteAllBytes($enUsExe, $buf)
                if ((Get-PlatformHint -BinPath $enUsBin -EpicBins @()) -ne 'Epic') { throw 'plain en_us path should default to Epic' }
                [IO.File]::WriteAllBytes($enUsExe, (New-Pe64WithImport 'steam_api64.dll' $false))
                if ((Get-PlatformHint -BinPath $enUsBin -EpicBins @()) -ne 'Steam') { throw 'steam PE inside en_us path not recognized as Steam' }
                # FreeCoexistProxies cascade
                $coBin = [IO.Path]::Combine($peDir, 'CoexistSlots')
                [void][IO.Directory]::CreateDirectory($coBin)
                if (((Get-FreeCoexistProxies $coBin) -join ',') -ne 'version,hid,iphlpapi,dinput8') { throw 'free slots initial' }
                [IO.File]::WriteAllText([IO.Path]::Combine($coBin, 'version.dll'), 'x')
                [void][IO.Directory]::CreateDirectory([IO.Path]::Combine($coBin, 'hid.dll'))
                if (((Get-FreeCoexistProxies $coBin) -join ',') -ne 'iphlpapi,dinput8') { throw 'free slots cascade' }
                # appmanifest_1465360.acf custom installdir resolution
                $steamLib = [IO.Path]::Combine($peDir, 'CustomSteamLib')
                [void][IO.Directory]::CreateDirectory([IO.Path]::Combine($steamLib, 'steamapps'))
                [IO.File]::WriteAllText([IO.Path]::Combine($steamLib, 'steamapps', 'appmanifest_1465360.acf'), "`"AppState`" { `"installdir`" `"SR_Custom`" }")
                $appDirs = @(Get-SteamAppInstallDirs -Libraries @($steamLib) -AppId '1465360')
                if ($appDirs.Count -ne 1 -or $appDirs[0] -ne [IO.Path]::Combine($steamLib, 'steamapps\common\SR_Custom\Sources\Bin')) { throw 'acf installdir parse' }
                # Test profile detection and recovery inspection
                $tpBin = [IO.Path]::Combine($peDir, 'TestProfileBin')
                $tpDir = [IO.Path]::Combine($tpBin, '_backups', 'ini_user_profile')
                [void][IO.Directory]::CreateDirectory($tpDir)
                $bak240 = [IO.Path]::Combine($tpDir, '240Hz.ini')
                [IO.File]::WriteAllText($bak240, "; user240`r`nPhysicsHz=144`r`n")
                $bakHash = (Get-FileHash -LiteralPath $bak240 -Algorithm SHA256).Hash.ToUpperInvariant()
                $markerObj = @{ activated_at='2026-12-25T00:00:00Z'; game_bin=$tpBin; files=@(
                    @{ name='240Hz.ini'; existed=$true; orig_sha256=$bakHash; test_sha256=('0'*64) },
                    @{ name='SR_Tweaks.ini'; existed=$false; orig_sha256=''; test_sha256=('0'*64) },
                    @{ name='SR_Coop.ini'; existed=$false; orig_sha256=''; test_sha256=('0'*64) }
                )}
                [IO.File]::WriteAllText([IO.Path]::Combine($tpDir, 'ACTIVE_DEFAULT_PROFILE.json'), ($markerObj | ConvertTo-Json -Depth 4))
                if (!(Test-LegacyBackupsOnlyTestProfile $tpBin)) { throw 'legacy only test profile check' }
                $foundTp = @(Find-ActiveTestProfiles $tpBin)
                if ($foundTp.Count -ne 1 -or $foundTp[0].Kind -ne 'DEFAULT_TEST') { throw 'find active test profile' }
                function Get-SafeUpperSha256([string]$Path,[string]$ContextLabel) { (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToUpperInvariant() }
                $tpPlan = Inspect-TestProfilePlan -Profiles $foundTp -Mode 'RestoreUser'
                if ($tpPlan.RestoreItems.Count -ne 1 -or $tpPlan.RestoreItems[0].ExpectedHash -ne $bakHash) { throw 'inspect restore plan' }
                [IO.File]::WriteAllText($bak240, 'corrupted')
                try { [void](Inspect-TestProfilePlan -Profiles $foundTp -Mode 'RestoreUser'); throw 'corrupt backup accepted' }
                catch { if ($_.Exception.Message -notlike '*哈希不匹配*') { throw } }
                $keepPlan = Inspect-TestProfilePlan -Profiles $foundTp -Mode 'ArchiveKeepCurrent'
                if ($keepPlan.Mode -ne 'ArchiveKeepCurrent') { throw 'archive keep plan' }
            }
        } finally {
            [IO.Directory]::Delete($peDir,$true)
        }
        foreach ($bundled in @($true,$false)) {
            $data=if ($bundled) { 'plugins\SR_Plugin' } else { 'SR_Plugin' }
            $stage=$drive+'库'
            $dir=if ($bundled) { 'ThirdParty\ASI-Loader' } else { 'Diagnostics' }
            $stage+='x'*(247-$stage.Length-1-$dir.Length)
            Assert-InstallPaths $bin $data $stage $bundled
            try { Assert-InstallPaths $bin $data ($stage+'x') $bundled; throw 'allowed overflow' }
            catch { if (!$_.Exception.Message.Contains($stage)) { throw } }
        }
    }
    Write-Host "PASS $name"
}
