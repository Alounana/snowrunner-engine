using System.IO;
using System.Threading;
using Microsoft.VisualStudio.TestTools.UnitTesting;

[TestClass]
public sealed class ProtocolAndConfigSyncTests
{
    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [TestCategory("ConfigUI")]
    public void ExternalToolProtocolParsesStructuredEnvelopeIgnoringWarningsAndSpoofedFrames()
    {
        string nonce = ExternalToolProtocol.CreateNonce();
        string fakeNonce = ExternalToolProtocol.CreateNonce();
        string expectedSnapshot = new string('A', 64);

        string stdout = string.Join("\n", [
            "WARNING: PowerShell module hint",
            $"[SR_RESULT_V1:{fakeNonce}] {{\"protocol\":1,\"tool\":\"install\",\"mode\":\"preview\",\"status\":\"error\",\"snapshot\":\"{new string('0', 64)}\"}}",
            "[TARGET] D:\\Games\\SnowRunner\\Sources\\Bin",
            "[PLAN] 首装 v2",
            $"[SR_RESULT_V1:{nonce}] {{\"protocol\":1,\"tool\":\"install\",\"mode\":\"preview\",\"status\":\"ok\",\"snapshot\":\"{expectedSnapshot}\",\"digest\":\"\",\"archive\":\"\",\"warnings\":[\"w1\"],\"error\":\"\"}}"
        ]);

        var parsed = ExternalToolProtocol.ParseOutput(stdout, "stderr notice", nonce, 0);
        Assert.IsTrue(parsed.UsedStructuredProtocol);
        Assert.IsNotNull(parsed.Envelope);
        Assert.AreEqual("install", parsed.Envelope!.Tool);
        Assert.AreEqual("preview", parsed.Envelope.Mode);
        Assert.AreEqual("ok", parsed.Envelope.Status);
        Assert.AreEqual(expectedSnapshot, parsed.Envelope.Snapshot);
        CollectionAssert.AreEqual(new[] { "w1" }, parsed.Envelope.Warnings);
        Assert.IsFalse(parsed.Partial);
        Assert.IsFalse(parsed.Canceled);
        Assert.IsFalse(parsed.Output.Contains($"[SR_RESULT_V1:{nonce}]", StringComparison.Ordinal));
        StringAssert.Contains(parsed.Output, "[TARGET]");
        StringAssert.Contains(parsed.Output, "stderr notice");

        // Fallback parsing when no matching nonce frame exists.
        var fallbackPartial = ExternalToolProtocol.ParseOutput("legacy partial output", "", nonce, 2);
        Assert.IsFalse(fallbackPartial.UsedStructuredProtocol);
        Assert.IsTrue(fallbackPartial.Partial);
        Assert.IsFalse(fallbackPartial.Canceled);

        var fallbackCanceled = ExternalToolProtocol.ParseOutput("", "", nonce, ExternalToolProtocol.CooperativeCancelExitCode);
        Assert.IsFalse(fallbackCanceled.UsedStructuredProtocol);
        Assert.IsTrue(fallbackCanceled.Canceled);
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [TestCategory("ConfigUI")]
    public async Task ExternalToolProtocolRunsViaStdinAndSupportsCooperativeCancellation()
    {
        // 1. Stdin execution passes complex literal arguments safely and parses structured JSON frame.
        const string echoScript = """
param(
    [string]$GameBin = '',
    [switch]$DryRun
)
$snap = ('B' * 64)
Write-Output ("BIN=" + $GameBin + "|DRY=" + [bool]$DryRun)
$payload = [ordered]@{
    protocol = 1
    tool     = 'install'
    mode     = 'preview'
    status   = 'ok'
    snapshot = $snap
    digest   = ''
    archive  = ''
    warnings = @('note-1')
    error    = ''
}
[Console]::Out.WriteLine(("[SR_RESULT_V1:{0}] {1}" -f $env:SR_RESULT_NONCE, ($payload | ConvertTo-Json -Compress)))
""";
        string trickyPath = @"C:\Games\测试 [a] & (b)\$env\Sources\Bin";
        var res = await ExternalToolProtocol.RunPowerShellScriptAsync(
            echoScript,
            new Dictionary<string, object?>
            {
                ["GameBin"] = trickyPath,
                ["DryRun"] = true
            });

        Assert.IsTrue(res.UsedStructuredProtocol);
        Assert.AreEqual(0, res.ExitCode);
        Assert.AreEqual(new string('B', 64), res.Envelope!.Snapshot);
        StringAssert.Contains(res.Output, $"BIN={trickyPath}|DRY=True");
        Assert.IsFalse(res.Output.Contains("SR_RESULT_V1", StringComparison.Ordinal));

        // 2. Cooperative cancellation notifies the script via SR_CANCEL_EVENT so finally runs cleanly.
        var tempDir = Directory.CreateTempSubdirectory("SR-coop-cancel-");
        try
        {
            string readyFile = Path.Combine(tempDir.FullName, "ready.flag");
            string cleanupFile = Path.Combine(tempDir.FullName, "cleaned.flag");
            const string cancelScript = """
param(
    [string]$ReadyPath = '',
    [string]$CleanupPath = ''
)
$evt = [System.Threading.EventWaitHandle]::OpenExisting($env:SR_CANCEL_EVENT)
try {
    [IO.File]::WriteAllText($ReadyPath, 'ready')
    for ($i = 0; $i -lt 200; $i++) {
        if ($evt.WaitOne(25)) {
            throw [System.OperationCanceledException]::new('canceled')
        }
    }
} catch [System.OperationCanceledException] {
    [IO.File]::WriteAllText($CleanupPath, 'cleaned')
    $payload = [ordered]@{
        protocol = 1
        tool     = 'collect'
        mode     = 'preview'
        status   = 'canceled'
        snapshot = ''
        digest   = ''
        archive  = ''
        warnings = @()
        error    = ''
    }
    [Console]::Out.WriteLine(("[SR_RESULT_V1:{0}] {1}" -f $env:SR_RESULT_NONCE, ($payload | ConvertTo-Json -Compress)))
    exit 130
} finally {
    $evt.Dispose()
}
""";
            using var cts = new CancellationTokenSource();
            var runTask = ExternalToolProtocol.RunPowerShellScriptAsync(
                cancelScript,
                new Dictionary<string, object?>
                {
                    ["ReadyPath"] = readyFile,
                    ["CleanupPath"] = cleanupFile
                },
                cancel: cts.Token,
                gracefulCancelMs: 3000);

            var deadline = DateTime.UtcNow.AddSeconds(5);
            while (!File.Exists(readyFile) && DateTime.UtcNow < deadline)
                await Task.Delay(25);
            Assert.IsTrue(File.Exists(readyFile), "Subprocess did not signal readiness before cancel.");

            cts.Cancel();
            bool threwCancel = false;
            try { await runTask; }
            catch (OperationCanceledException) { threwCancel = true; }

            Assert.IsTrue(threwCancel, "Cooperative cancel must surface OperationCanceledException.");
            Assert.IsTrue(File.Exists(cleanupFile), "Cooperative cancel should run PowerShell cleanup handler before exit.");
        }
        finally
        {
            try { tempDir.Delete(true); } catch { }
        }
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [TestCategory("ConfigUI")]
    public async Task ExternalConfigChangeAutoReloadsWhenCleanAndPreservesDraftWhenDirty()
    {
        string engineSrc = Environment.GetEnvironmentVariable("SR_TEST_ENGINE")
            ?? Path.Combine(Environment.CurrentDirectory, "build", "SR_Engine.asi");
        Assert.IsTrue(File.Exists(engineSrc), "build/SR_Engine.asi must exist: " + engineSrc);

        var tempDir = Directory.CreateTempSubdirectory("SR-ext-sync-");
        try
        {
            string root = tempDir.FullName;
            string config = PluginTools.ConfigFixture(root, engineSrc);
            string ini240 = Path.Combine(config, "240Hz.ini");
            string iniTweaks = Path.Combine(config, "SR_Tweaks.ini");
            string iniCoop = Path.Combine(config, "SR_Coop.ini");
            File.WriteAllText(ini240, "Enabled=1\r\n");
            File.WriteAllText(iniTweaks, "Enabled=1\r\n");
            File.WriteAllText(iniCoop, "Enabled=1\r\n");

            using var controller = new WorkspaceController(host: new LiveWorkspaceHost());
            controller.Session.GameBin = root;
            var loaded = await controller.LoadLiveAsync(root);
            Assert.AreEqual(LiveLoadStatus.Loaded, loaded.Status);
            Assert.AreEqual(1m, controller.Session.Draft.Values[("240Hz", "Enabled")].Current);

            // 1. Clean state + external edit -> auto-reloaded without clobbering anything.
            File.WriteAllText(ini240, "Enabled=0\r\n");
            var cleanSync = await controller.CheckExternalConfigChangesAsync();
            Assert.AreEqual(ExternalConfigSyncStatus.AutoReloaded, cleanSync.Status);
            CollectionAssert.Contains(cleanSync.ChangedFiles, "240Hz.ini");
            Assert.AreEqual(0m, controller.Session.Draft.Values[("240Hz", "Enabled")].Current);
            Assert.IsFalse(controller.Session.HasExternalConfigChanges);

            // 2. Dirty draft on SR_Tweaks.ini + external edit on 240Hz.ini -> PendingMerge, draft preserved.
            var tweaksEnabled = controller.Session.Draft.Values[("SR_Tweaks", "Enabled")];
            controller.Session.Draft.Set(tweaksEnabled, 0m);
            File.WriteAllText(ini240, "Enabled=1\r\n");

            var dirtySync = await controller.CheckExternalConfigChangesAsync();
            Assert.AreEqual(ExternalConfigSyncStatus.PendingMerge, dirtySync.Status);
            Assert.IsTrue(dirtySync.IsNewNotification);
            CollectionAssert.Contains(dirtySync.ChangedFiles, "240Hz.ini");
            Assert.AreEqual(0m, controller.Session.Draft.Values[("SR_Tweaks", "Enabled")].Current);
            Assert.IsTrue(controller.Session.HasExternalConfigChanges);
            Assert.IsTrue(controller.Session.ShouldShowExternalChangeBanner);

            // Dismissing hides banner for the same signature, but a further disk change re-surfaces it.
            controller.Session.DismissExternalChangeBanner();
            Assert.IsFalse(controller.Session.ShouldShowExternalChangeBanner);
            File.WriteAllText(iniCoop, "Enabled=0\r\n");
            var secondSync = await controller.CheckExternalConfigChangesAsync();
            Assert.AreEqual(ExternalConfigSyncStatus.PendingMerge, secondSync.Status);
            Assert.IsTrue(secondSync.IsNewNotification);
            Assert.IsTrue(controller.Session.ShouldShowExternalChangeBanner);

            // 3. Reopen merges cleanly when draft and disk changed different keys.
            var mergeOk = await controller.ReopenWithExternalChangesAsync();
            Assert.IsTrue(mergeOk.Executed && !mergeOk.Stale && mergeOk.Error == null);
            Assert.IsNotNull(mergeOk.FreshDraft);
            Assert.AreEqual(0, mergeOk.Conflicts!.Count);
            Assert.AreEqual(1m, mergeOk.FreshDraft!.Values[("240Hz", "Enabled")].Current);
            Assert.AreEqual(0m, mergeOk.FreshDraft.Values[("SR_Coop", "Enabled")].Current);
            Assert.AreEqual(0m, mergeOk.FreshDraft.Values[("SR_Tweaks", "Enabled")].Current);
            Assert.IsTrue(mergeOk.FreshDraft.Values[("SR_Tweaks", "Enabled")].Changed);

            // 4. External edit on the SAME key produces a precise conflict report.
            File.WriteAllText(iniTweaks, "Enabled=0\r\n");
            var mergeConflict = await controller.ReopenWithExternalChangesAsync();
            Assert.IsTrue(mergeConflict.Executed && !mergeConflict.Stale && mergeConflict.Error == null);
            Assert.AreEqual(1, mergeConflict.Conflicts!.Count);
            StringAssert.Contains(mergeConflict.Conflicts[0], "SR_Tweaks.ini");

            // 5. Debounced FileSystemWatcher fires on INI write and disposes cleanly.
            var signalTcs = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
            using var monitor = new ConfigChangeMonitor(debounceMs: 80);
            monitor.ChangeDetected += () => signalTcs.TrySetResult(true);
            monitor.Watch(controller.Session.Draft);
            File.WriteAllText(ini240, "Enabled=0\r\n");
            File.WriteAllText(ini240, "Enabled=1\r\n");
            bool fired = await signalTcs.Task.WaitAsync(TimeSpan.FromSeconds(3));
            Assert.IsTrue(fired);
        }
        finally
        {
            try { tempDir.Delete(true); } catch { }
        }
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [TestCategory("ConfigUI")]
    public void ManualFolderSelectionResolvesNestedBinAndSteamUnderEnUsPath()
    {
        var tempDir = Directory.CreateTempSubdirectory("SR-dir-select-");
        try
        {
            // 1. Standard Steam root -> auto-resolves Sources\Bin
            string steamRoot = Path.Combine(tempDir.FullName, "SteamGame");
            string steamBin = Directory.CreateDirectory(Path.Combine(steamRoot, "Sources", "Bin")).FullName;
            File.WriteAllText(Path.Combine(steamBin, "SnowRunner.exe"), "stub");
            Assert.AreEqual(steamBin, PluginTools.ResolveUserSelectedBin(steamRoot));
            Assert.AreEqual(steamBin, PluginTools.ResolveUserSelectedBin(steamBin));

            // 2. Non-standard root with en_us\Sources\Bin (e.g. C:\Games\SnowRunner\en_us\Sources\Bin)
            string gamesRoot = Path.Combine(tempDir.FullName, "Games", "SnowRunner");
            string enUsRoot = Path.Combine(gamesRoot, "en_us");
            string enUsBin = Directory.CreateDirectory(Path.Combine(enUsRoot, "Sources", "Bin")).FullName;
            File.WriteAllText(Path.Combine(enUsBin, "SnowRunner.exe"), "stub");
            Assert.AreEqual(enUsBin, PluginTools.ResolveUserSelectedBin(gamesRoot));
            Assert.AreEqual(enUsBin, PluginTools.ResolveUserSelectedBin(enUsRoot));

            // Without steam_api64.dll or Steam PE import, en_us\Sources\Bin stays Epic.
            Assert.AreEqual("Epic", PluginTools.DetectGamePlatform(enUsBin));

            // With steam_api64.dll present in en_us\Sources\Bin (portable/custom Steam build), detects Steam.
            File.WriteAllText(Path.Combine(enUsBin, "steam_api64.dll"), "steam");
            Assert.AreEqual("Steam", PluginTools.DetectGamePlatform(enUsBin));

            // 3. Ambiguous root containing both Sources\Bin and en_us\Sources\Bin -> refuses with clear guidance.
            string ambigRoot = Path.Combine(tempDir.FullName, "Ambiguous");
            string ambigA = Directory.CreateDirectory(Path.Combine(ambigRoot, "Sources", "Bin")).FullName;
            string ambigB = Directory.CreateDirectory(Path.Combine(ambigRoot, "en_us", "Sources", "Bin")).FullName;
            File.WriteAllText(Path.Combine(ambigA, "SnowRunner.exe"), "a");
            File.WriteAllText(Path.Combine(ambigB, "SnowRunner.exe"), "b");
            bool threwAmbig = false;
            try { PluginTools.ResolveUserSelectedBin(ambigRoot); }
            catch (IOException ex) { threwAmbig = ex.Message.Contains("多个 SnowRunner.exe", StringComparison.Ordinal); }
            Assert.IsTrue(threwAmbig);
        }
        finally
        {
            try { tempDir.Delete(true); } catch { }
        }
    }
}
