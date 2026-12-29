using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.VisualStudio.TestTools.UnitTesting;

[TestClass]
public sealed class CoreContractMstest
{
    [AssemblyInitialize]
    public static void InitAssembly(TestContext _)
    {
        var root = ResolveRepoRoot();
        Environment.CurrentDirectory = root;

        // Some hosted runners expose a system TEMP directory that is readable
        // but denies .NET directory creation. Keep all MSTest fixtures in the
        // repository's disposable verification area instead of relying on the
        // host ACLs. The tests still use Path.GetTempPath and
        // Directory.CreateTempSubdirectory normally.
        var temp = Path.Combine(root, "build", ".verify", "tmp");
        Directory.CreateDirectory(temp);
        Environment.SetEnvironmentVariable("TEMP", temp);
        Environment.SetEnvironmentVariable("TMP", temp);
        Environment.SetEnvironmentVariable("TMPDIR", temp);
    }

    static string ResolveRepoRoot()
    {
        var dir = new DirectoryInfo(AppContext.BaseDirectory);
        while (dir != null)
        {
            if (File.Exists(Path.Combine(dir.FullName, "build.zig")))
                return dir.FullName;
            dir = dir.Parent;
        }
        throw new DirectoryNotFoundException("Cannot locate repo root (build.zig) from " + AppContext.BaseDirectory);
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [Timeout(30_000)]
    public void CoreFoundationBoundaryCheck()
    {
        TestStepRecorder.Begin(nameof(CoreFoundationBoundaryCheck));
        TestStepRecorder.Step("game_process_locator_userdata_store_and_file_access_boundary");

        // 1) GameProcessLocator returns structured snapshot for current process and honors excludeSelf
        using (var self = System.Diagnostics.Process.GetCurrentProcess())
        {
            using (var query = GameProcessLocator.Query(self.ProcessName))
            {
                var snap = query.Snapshots.SingleOrDefault(s => s.Pid == self.Id);
                Assert.IsNotNull(snap, "GameProcessLocator.Query must find current process");
                Assert.AreEqual(self.SessionId, snap.SessionId);
                Assert.IsTrue(string.Equals(snap.ImagePath, Environment.ProcessPath, StringComparison.OrdinalIgnoreCase),
                    $"Expected image {Environment.ProcessPath}, got {snap.ImagePath}");
                Assert.IsNotNull(snap.StartUtc);
                long expectedFt = self.StartTime.ToUniversalTime().ToFileTimeUtc();
                Assert.AreEqual(expectedFt, snap.StartUtc.Value.ToFileTimeUtc());
                Assert.AreEqual(PluginTools.LaunchKey(self.Id, expectedFt), snap.LaunchKey);
                Assert.AreEqual(ProcessAccessLevel.LimitedHandle, snap.AccessLevel);
                Assert.IsTrue(snap.MatchesTarget);
            }
            using (var excluded = GameProcessLocator.Query(self.ProcessName, excludeSelf: true))
            {
                Assert.IsFalse(excluded.Snapshots.Any(s => s.Pid == self.Id),
                    "excludeSelf: true must omit the calling process");
            }
        }

        var temp = Directory.CreateTempSubdirectory("SR-core33-");
        string? linkRoot = null;
        string? innerLink = null;
        try
        {
            // 2) OpenPinnedForCommit vs OpenReadShared / ReadAllBytesShared / ReadAllTextShared semantics
            string sample = Path.Combine(temp.FullName, "sample.txt");
            File.WriteAllText(sample, "hello-core-33", new System.Text.UTF8Encoding(false));

            using (var pin = FileAccessBoundary.OpenPinnedForCommit(sample))
            {
                Assert.ThrowsException<IOException>(() =>
                    File.Open(sample, FileMode.Open, FileAccess.Write, FileShare.ReadWrite),
                    "OpenPinnedForCommit must block concurrent writers");
                Assert.AreEqual("hello-core-33", FileAccessBoundary.ReadAllTextShared(sample));
                Assert.AreEqual("hello-core-33", System.Text.Encoding.UTF8.GetString(FileAccessBoundary.ReadAllBytesShared(sample)));
            }

            using (File.Open(sample, FileMode.Open, FileAccess.ReadWrite, FileShare.ReadWrite | FileShare.Delete))
            {
                Assert.ThrowsException<IOException>(() => FileAccessBoundary.OpenPinnedForCommit(sample),
                    "OpenPinnedForCommit must fail when another writer holds the file");
                Assert.AreEqual("hello-core-33", FileAccessBoundary.ReadAllTextShared(sample),
                    "OpenReadShared must succeed alongside a ReadWrite|Delete writer");
            }

            // 3) UserDataStore unified paths + legacy read compatibility + fallback
            StringAssert.EndsWith(UserDataStore.PrimaryPath(UserDataStore.EffectsFile),
                Path.Combine("SnowRunner", "SRConfig", UserDataStore.EffectsFile));
            StringAssert.EndsWith(UserDataStore.LegacyPrimaryPath(UserDataStore.EffectsFile),
                Path.Combine("SRConfig", UserDataStore.EffectsFile));

            string primaryPref = Path.Combine(temp.FullName, "unified", "SnowRunner", "SRConfig", "view.txt");
            string fallbackPref = Path.Combine(temp.FullName, "fallback", "SnowRunner", "SRConfig", "view.txt");
            string legacyPref = Path.Combine(temp.FullName, "legacy", "SRConfig", "view.txt");
            Directory.CreateDirectory(Path.GetDirectoryName(legacyPref)!);
            File.WriteAllText(legacyPref, "detailed");
            File.SetLastWriteTimeUtc(legacyPref, DateTime.UtcNow.AddMinutes(-10));

            Assert.AreEqual(legacyPref, UserDataStore.ResolvePreferenceToRead(primaryPref, fallbackPref, legacyPref),
                "Should read legacy preference when unified primary/fallback do not exist yet");

            UserDataStore.SaveUserPreference(primaryPref, fallbackPref, System.Text.Encoding.UTF8.GetBytes("simple"),
                primaryBoundary: Path.Combine(temp.FullName, "unified"),
                fallbackBoundary: Path.Combine(temp.FullName, "fallback"));
            Assert.AreEqual(primaryPref, UserDataStore.ResolvePreferenceToRead(primaryPref, fallbackPref, legacyPref),
                "Newer unified primary write must supersede legacy preference");

            // 4) NoLinkWithin boundary: allow junctioned root (e.g. %TEMP% / %LocalAppData%),
            //    but strictly reject any reparse point below the boundary root.
            string realRoot = Directory.CreateDirectory(Path.Combine(temp.FullName, "real_root")).FullName;
            string realInner = Directory.CreateDirectory(Path.Combine(temp.FullName, "real_inner")).FullName;
            linkRoot = Path.Combine(temp.FullName, "link_root");
            innerLink = Path.Combine(realRoot, "inner_link");

            static void MakeJunction(string link, string target)
            {
                using var mk = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("cmd.exe")
                {
                    UseShellExecute = false,
                    CreateNoWindow = true,
                    ArgumentList = { "/c", "mklink", "/J", link, target }
                })!;
                Assert.IsTrue(mk.WaitForExit(5000) && mk.ExitCode == 0, $"mklink /J {link} -> {target}");
            }
            MakeJunction(linkRoot, realRoot);
            MakeJunction(innerLink, realInner);

            // Allowed: root itself is a junction, subdirs under it are regular directories
            string safeUnderLink = Path.Combine(linkRoot, "SnowRunner", "SRConfig", "view.txt");
            UserDataStore.SavePreference(safeUnderLink, System.Text.Encoding.UTF8.GetBytes("ok"), boundaryRoot: linkRoot);
            Assert.AreEqual("ok", FileAccessBoundary.ReadAllTextShared(safeUnderLink));

            string safeScriptDir = Path.Combine(linkRoot, "SnowRunner", "SRConfig", "Temp");
            string safeStaged;
            using (var staged = UserDataStore.StageScript(
                "Write-Host 'safe'",
                primary: () => safeScriptDir,
                fallback: () => realRoot,
                primaryBoundary: () => linkRoot,
                fallbackBoundary: () => realRoot))
            {
                safeStaged = staged.Name;
                Assert.IsTrue(safeStaged.StartsWith(safeScriptDir, StringComparison.OrdinalIgnoreCase),
                    "StageScript must allow regular subdirs under a junctioned boundary root");
            }
            File.Delete(safeStaged);

            // Blocked: inner subdirectory below boundary root is a junction
            string badUnderLink = Path.Combine(linkRoot, "inner_link", "SRConfig", "view.txt");
            Assert.ThrowsException<IOException>(() =>
                UserDataStore.SavePreference(badUnderLink, System.Text.Encoding.UTF8.GetBytes("nope"), boundaryRoot: linkRoot),
                "SavePreference must reject reparse point strictly below boundary root");

            string badScriptDir = Path.Combine(linkRoot, "inner_link", "Temp");
            string fallbackStaged;
            using (var staged = UserDataStore.StageScript(
                "Write-Host 'fallback'",
                primary: () => badScriptDir,
                fallback: () => realRoot,
                primaryBoundary: () => linkRoot,
                fallbackBoundary: () => realRoot))
            {
                fallbackStaged = staged.Name;
                Assert.IsTrue(fallbackStaged.StartsWith(realRoot, StringComparison.OrdinalIgnoreCase),
                    "StageScript must reject inner junction below boundary root and fall back");
            }
            File.Delete(fallbackStaged);

            string badCrash = Path.Combine(linkRoot, "inner_link", "srconfig_crash.log");
            string goodCrash = Path.Combine(linkRoot, "SnowRunner", "SRConfig", "srconfig_crash.log");
            string? crashOut = UserDataStore.WriteCrashLog("CoreTest", new InvalidOperationException("err"),
                primaryPath: badCrash, fallbackPath: goodCrash,
                primaryBoundary: linkRoot, fallbackBoundary: linkRoot);
            Assert.AreEqual(goodCrash, crashOut, "WriteCrashLog must reject inner junction and fall back");
            StringAssert.Contains(FileAccessBoundary.ReadAllTextShared(goodCrash), "err");
        }
        finally
        {
            if (innerLink != null && Directory.Exists(innerLink)) Directory.Delete(innerLink, false);
            if (linkRoot != null && Directory.Exists(linkRoot)) Directory.Delete(linkRoot, false);
            temp.Delete(true);
        }
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [Timeout(30_000)]
    public void EngineSignalAndLinkageRobustnessCheck()
    {
        TestStepRecorder.Begin(nameof(EngineSignalAndLinkageRobustnessCheck));
        TestStepRecorder.Step("unified_process_signals_reload_receipt_and_fallbacks");

        // 1) Health.Observe accepts post-ready live policy/settings transitions,
        //    ignores trailing partial JSON lines, and preserves prior confirmed state on unpaired policy.
        const string session = "42-01db000000000001";
        const string build = "DEADBEEF";
        const string engine = @"SR_Plugin\SR_Engine.asi";
        string Row(string kind, string detail, int value = 0, long lastOkMs = 0) => System.Text.Json.JsonSerializer.Serialize(new
        {
            ts = "2026-12-26 12:00:00.000",
            offset_min = 480,
            session,
            build,
            pid = 42,
            @event = kind,
            detail,
            value,
            last_ok_ms = lastOkMs
        });
        string attempt1 = new string('a', 32);
        string attempt2 = new string('b', 32);
        string liveLog = string.Join("\n", [
            Row("start", ""),
            Row("engine_path", engine),
            Row("initialized", "240Hz", 1),
            Row("initialized", "SR_Tweaks", 1),
            Row("initialized", "SR_Coop", 1),
            Row("policy", "personal"),
            Row("settings", "personal", 7),
            Row("ready", "", 3),
            Row("policy", "standard"),
            Row("settings", attempt1, 16),
            Row("policy", "cautious"),
            Row("settings", attempt2, 36),
            Row("ui_reload", "ok", 3),
            Row("observed", "disk_and_process", 4, 500_000),
            Row("policy", "personal"), // unpaired pending policy before settings is written
            "{\"ts\":\"2026-12-26 12:01:00.000\",\"event\":\"obser" // truncated trailing partial line
        ]);
        var obs = PluginTools.Observe(new StringReader(liveLog), session, build, engine);
        Assert.IsTrue(obs.Complete, "Observe must stay Complete across live policy transitions and partial trailing line");
        Assert.AreEqual("cautious", obs.Policy);
        Assert.AreEqual(attempt2, obs.Attempt);
        Assert.AreEqual(36, obs.Flags);

        // 2) GameMonitor.ParseSignals tolerates trailing partial line & captures monotonic last_ok_ms;
        //    IsHeartbeatFresh prefers monotonic tick over wall-clock jumps.
        var sig = PluginTools.GameMonitor.ParseSignals(new StringReader(liveLog), session, 42, build, engine);
        Assert.AreEqual("ready", sig.Response);
        Assert.AreEqual(500_000L, sig.BeatTickMs);
        Assert.IsTrue(PluginTools.GameMonitor.IsHeartbeatFresh(
            "2020-01-01T00:00:00+00:00", 500_000L, 530_000L, DateTimeOffset.UtcNow),
            "Monotonic tick within 95s must remain fresh even if wall clock jumped years");
        Assert.IsFalse(PluginTools.GameMonitor.IsHeartbeatFresh(
            DateTimeOffset.UtcNow.ToString("o"), 500_000L, 600_000L, DateTimeOffset.UtcNow),
            "Monotonic tick > 95s must expire");
        Assert.IsTrue(PluginTools.GameMonitor.IsHeartbeatFresh(
            DateTimeOffset.UtcNow.AddSeconds(-10).ToString("o"), 0L, 600_000L, DateTimeOffset.UtcNow),
            "Legacy engine without last_ok_ms must still fall back to wall clock");

        // 3) ReadLatestUiReload parses ui_reload sequence even with trailing partial line
        var reloadReceipt = PluginTools.ReadLatestUiReload(new StringReader(liveLog), session, build, engine);
        Assert.IsNotNull(reloadReceipt);
        Assert.AreEqual(1, reloadReceipt.Sequence);
        Assert.IsTrue(reloadReceipt.Ok);
        Assert.AreEqual(3u, reloadReceipt.ReloadedCount);

        // 4) Unified process & handle-free window query helpers
        using (var self = System.Diagnostics.Process.GetCurrentProcess())
        {
            Assert.IsTrue(PluginTools.TryQueryGameWindowState(self.Id, out _, out _));
            Assert.IsFalse(PluginTools.TryQueryGameWindowState(0, out bool hasWin, out _));
            Assert.IsFalse(hasWin);
        }

        // 5) Crash log fallback + StageScript under junctioned TEMP + IsPathInsideDirectory across junction + shared read
        var temp = Directory.CreateTempSubdirectory("SR-linkage-");
        string? tempLink = null;
        try
        {
            string primaryCrash = Path.Combine(temp.FullName, "ro", "srconfig_crash.log");
            string fallbackCrash = Path.Combine(temp.FullName, "fb", "srconfig_crash.log");
            Directory.CreateDirectory(Path.GetDirectoryName(primaryCrash)!);
            File.WriteAllText(primaryCrash, "locked");
            File.SetAttributes(primaryCrash, FileAttributes.ReadOnly);
            try
            {
                string? written = PluginTools.WriteCrashLog("UnitTest", new InvalidOperationException("boom"), primaryCrash, fallbackCrash);
                Assert.AreEqual(fallbackCrash, written);
                StringAssert.Contains(File.ReadAllText(fallbackCrash), "boom");
            }
            finally
            {
                File.SetAttributes(primaryCrash, FileAttributes.Normal);
            }

            string realTemp = Directory.CreateDirectory(Path.Combine(temp.FullName, "real_tmp")).FullName;
            tempLink = Path.Combine(temp.FullName, "link_tmp");
            using (var mk = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("cmd.exe")
            {
                UseShellExecute = false,
                CreateNoWindow = true,
                ArgumentList = { "/c", "mklink", "/J", tempLink, realTemp }
            })!)
            {
                Assert.IsTrue(mk.WaitForExit(5000) && mk.ExitCode == 0, "create junctioned temp");
            }

            string stagedPath;
            using (var staged = PluginTools.StageScript("Write-Host 'ok'", () => tempLink, () => realTemp))
            {
                stagedPath = staged.Name;
                Assert.IsTrue(stagedPath.StartsWith(tempLink, StringComparison.OrdinalIgnoreCase),
                    "StageScript must allow junctioned root TEMP directory");
                Assert.IsTrue(PluginTools.IsPathInsideDirectory(Path.Combine(realTemp, "SRConfig.exe"), tempLink),
                    "IsPathInsideDirectory must match across parent directory junctions");
            }
            File.Delete(stagedPath);

            // Shared read under concurrent ReadWrite|Delete handle
            string probeFile = Path.Combine(temp.FullName, "probe.dll");
            File.WriteAllBytes(probeFile, [0x4D, 0x5A, 0x90, 0x00]);
            using (File.Open(probeFile, FileMode.Open, FileAccess.ReadWrite, FileShare.ReadWrite | FileShare.Delete))
            {
                Assert.IsFalse(EngineContract.Candidate(probeFile), "EngineContract.Candidate must succeed with shared read on locked non-PE");
                Assert.IsNull(EngineContract.Read(probeFile, new string('0', 64)));
            }
        }
        finally
        {
            if (tempLink != null && Directory.Exists(tempLink)) Directory.Delete(tempLink, false);
            temp.Delete(true);
        }
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [Timeout(30_000)]
    public void EngineIpcProtocolAndRescueSyncCheck()
    {
        TestStepRecorder.Begin(nameof(EngineIpcProtocolAndRescueSyncCheck));
        TestStepRecorder.Step("ipc_named_pipe_roundtrip_and_contract");

        // 1) EngineContract.SupportsIpc distinguishes Ipc=1 vs legacy default Ipc=0
        var emptyFiles = new Dictionary<string, Dictionary<string, string>>();
        var legacyContract = new EngineContract(1, 1, emptyFiles, "12345678", Rescue: 4, TrialSchema: new string('A', 64));
        var modernContract = new EngineContract(1, 1, emptyFiles, "12345678", Rescue: 4, TrialSchema: new string('A', 64), Ipc: 1);
        Assert.IsFalse(legacyContract.SupportsIpc, "Legacy .srcfg without Ipc field must default to 0");
        Assert.IsTrue(modernContract.SupportsIpc, "Modern .srcfg with Ipc=1 must report SupportsIpc");
        Assert.IsTrue(modernContract.Accepts(legacyContract), "Modern frontend must still accept legacy engine for offline update");

        // 2) Live Named Pipe end-to-end tests: status / reload (ok & fail) / capture (ok, disabled) / rescue_sync
        string pipeShort = $"SR_Engine.IPC.v1.TEST{Guid.NewGuid():N}"[..32];
        Assert.IsFalse(EngineIpcClient.ProbeAvailable(0, pipeShort));
        Assert.AreEqual(EngineIpcCallStatus.Unavailable, EngineIpcClient.QueryStatus(0, 120, pipeShort).Status);

        string expectedSession = "4242-0000000000000001";
        string expectedBuild = "8C53224D";
        string expectedEngine = @"SR_Plugin\SR_Engine.asi";
        Guid attemptGuid = Guid.Parse("11111111-2222-3333-4444-555555555555");
        string attemptHex = attemptGuid.ToString("N");
        string[] responses =
        [
            $"{{\"v\":1,\"ok\":true,\"cmd\":\"status\",\"seq\":1,\"session\":\"{expectedSession}\",\"pid\":4242,\"build\":\"{expectedBuild}\",\"engine_path\":\"SR_Plugin/SR_Engine.asi\",\"engine_identity\":\"abc\",\"phase\":\"ready\",\"tick_ms\":987654,\"uptime_ms\":5000,\"last_ok_ms\":987000,\"observed_count\":6,\"warnings\":{{\"duplicate_rejected\":false,\"incomplete\":false,\"history_protected\":false,\"log_limit\":false,\"incident_days\":14}},\"modules\":[{{\"name\":\"240Hz\",\"status\":1,\"committed\":true,\"active\":true}},{{\"name\":\"SR_Tweaks\",\"status\":1,\"committed\":true,\"active\":true}},{{\"name\":\"SR_Coop\",\"status\":2,\"committed\":false,\"active\":false}}],\"rescue\":{{\"policy\":\"cautious\",\"attempt\":\"{attemptHex}\",\"disable_mask\":4,\"flags\":36,\"claimed\":false}},\"last_reload\":{{\"seq\":1,\"ok\":true,\"reloaded\":2,\"failed_mod\":\"\",\"error\":0}},\"last_capture\":{{\"seq\":0,\"ok\":false,\"id\":0,\"reason\":\"\",\"file\":\"\"}}}}\n",
            $"{{\"v\":1,\"ok\":false,\"cmd\":\"reload\",\"seq\":2,\"session\":\"{expectedSession}\",\"pid\":4242,\"build\":\"{expectedBuild}\",\"engine_path\":\"SR_Plugin/SR_Engine.asi\",\"phase\":\"ready\",\"tick_ms\":987700,\"reloaded\":1,\"failed_mod\":\"SR_Tweaks\",\"error\":32}}\n",
            $"{{\"v\":1,\"ok\":true,\"cmd\":\"capture\",\"seq\":3,\"session\":\"{expectedSession}\",\"pid\":4242,\"build\":\"{expectedBuild}\",\"engine_path\":\"SR_Plugin/SR_Engine.asi\",\"phase\":\"ready\",\"capture_id\":9,\"reason\":\"ok\",\"file\":\"195000_MANUAL_F12.log\"}}\n",
            $"{{\"v\":1,\"ok\":false,\"cmd\":\"capture\",\"seq\":4,\"session\":\"{expectedSession}\",\"pid\":4242,\"build\":\"{expectedBuild}\",\"engine_path\":\"SR_Plugin/SR_Engine.asi\",\"phase\":\"ready\",\"capture_id\":10,\"reason\":\"disabled\",\"file\":\"\"}}\n",
            $"{{\"v\":1,\"ok\":true,\"cmd\":\"rescue_sync\",\"seq\":5,\"session\":\"{expectedSession}\",\"pid\":4242,\"build\":\"{expectedBuild}\",\"engine_path\":\"SR_Plugin/SR_Engine.asi\",\"phase\":\"ready\",\"changed\":true,\"reloaded\":3,\"reason\":\"ok\",\"rescue\":{{\"policy\":\"cautious\",\"attempt\":\"{attemptHex}\",\"disable_mask\":4,\"flags\":36,\"claimed\":false}}}}\n"
        ];
        using (var cts = new CancellationTokenSource(8000))
        {
            var server = Task.Run(async () =>
            {
                foreach (var payload in responses)
                {
                    using var pipe = new System.IO.Pipes.NamedPipeServerStream(
                        pipeShort, System.IO.Pipes.PipeDirection.InOut, 1,
                        System.IO.Pipes.PipeTransmissionMode.Byte,
                        System.IO.Pipes.PipeOptions.Asynchronous);
                    await pipe.WaitForConnectionAsync(cts.Token);
                    using var reader = new StreamReader(pipe, System.Text.Encoding.UTF8, false, 256, leaveOpen: true);
                    _ = await reader.ReadLineAsync(cts.Token);
                    byte[] bytes = System.Text.Encoding.UTF8.GetBytes(payload);
                    await pipe.WriteAsync(bytes, cts.Token);
                    await pipe.FlushAsync(cts.Token);
                }
            }, cts.Token);

            Thread.Sleep(40);
            var st = EngineIpcClient.QueryStatus(4242, 1500, pipeShort);
            Assert.AreEqual(EngineIpcCallStatus.Ok, st.Status);
            Assert.IsNotNull(st.Response);
            Assert.IsTrue(EngineIpcClient.MatchesSession(st.Response!, expectedSession, 4242, expectedBuild, expectedEngine));
            Assert.IsFalse(EngineIpcClient.MatchesSession(st.Response!, expectedSession, 4242, "DEAD0000", expectedEngine));
            Assert.AreEqual(3, st.Response!.Modules.Length);
            Assert.AreEqual("cautious", st.Response.Rescue.Policy);
            Assert.AreEqual(4u, st.Response.Rescue.DisableMask);
            Assert.AreEqual("", PluginTools.GameMonitor.SummarizeIpcWarnings(st.Response));

            var fakeCase = new RescueCase(Guid.NewGuid(), 2, "inst", expectedBuild, new string('A', 64),
                "target", "mid", "mhash", "src", 0, attemptGuid, Policy: "cautious", DisableMask: 4u);
            var fakeView = new RescueView(new RescueEvent(2, "prev", DateTimeOffset.UtcNow, fakeCase, RescueStage.Scheduled), "tok", MarkerState.Valid);
            Assert.AreEqual("保守救援", PluginTools.DescribeRescueSnapshot(fakeView, st.Response));

            Thread.Sleep(30);
            var rel = EngineIpcClient.Reload(4242, 1500, pipeShort);
            Assert.AreEqual(EngineIpcCallStatus.Ok, rel.Status);
            Assert.IsFalse(rel.Response!.Ok);
            Assert.AreEqual("SR_Tweaks", rel.Response.FailedMod);
            Assert.AreEqual(32u, rel.Response.FailedError);

            Thread.Sleep(30);
            var capOk = EngineIpcClient.Capture(4242, 1500, pipeShort);
            Assert.AreEqual(EngineIpcCallStatus.Ok, capOk.Status);
            Assert.IsTrue(capOk.Response!.Ok);
            Assert.AreEqual(9u, capOk.Response.CaptureId);
            Assert.AreEqual("195000_MANUAL_F12.log", capOk.Response.CaptureFile);

            Thread.Sleep(30);
            var capDis = EngineIpcClient.Capture(4242, 1500, pipeShort);
            Assert.AreEqual(EngineIpcCallStatus.Ok, capDis.Status);
            Assert.IsFalse(capDis.Response!.Ok);
            Assert.AreEqual("disabled", capDis.Response.CaptureReason);

            Thread.Sleep(30);
            var rsync = EngineIpcClient.RescueSync(4242, 1500, pipeShort);
            Assert.AreEqual(EngineIpcCallStatus.Ok, rsync.Status);
            Assert.IsTrue(rsync.Response!.Ok);
            Assert.IsTrue(rsync.Response.RescueChanged);
            Assert.AreEqual("ok", rsync.Response.RescueReason);

            server.GetAwaiter().GetResult();
        }
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [Timeout(30_000)]
    public void HandleFreeProcessAndPreferenceFallbackCheck()
    {
        TestStepRecorder.Begin(nameof(HandleFreeProcessAndPreferenceFallbackCheck));
        TestStepRecorder.Step("nt_query_process_and_preference_fallback");

        // 1) Handle-free kernel queries match current process image path & exact UTC FILETIME
        using (var self = System.Diagnostics.Process.GetCurrentProcess())
        {
            string? ntImage = PluginTools.NtQueryProcessImagePath(self.Id);
            Assert.IsNotNull(ntImage, "NtQueryProcessImagePath must resolve current process without OpenProcess");
            Assert.IsTrue(string.Equals(ntImage, Environment.ProcessPath, StringComparison.OrdinalIgnoreCase),
                $"Expected {Environment.ProcessPath}, got {ntImage}");

            Assert.IsTrue(PluginTools.TryQueryProcessInfoNoHandle(self.Id, out long createFt, out double cpuMs));
            long expectedFt = self.StartTime.ToUniversalTime().ToFileTimeUtc();
            Assert.AreEqual(expectedFt, createFt, "SystemProcessInformation CreateTime must match exact UTC FILETIME");
            Assert.IsTrue(cpuMs >= 0);

            Assert.IsFalse(PluginTools.TryQueryProcessInfoNoHandle(int.MaxValue - 1, out _, out _));
        }

        // 2) SaveUserPreference falls back to writable secondary path when primary is denied
        var temp = Directory.CreateTempSubdirectory("SR-pref-fb-");
        try
        {
            string primary = Path.Combine(temp.FullName, "primary", "effects.json");
            string fallback = Path.Combine(temp.FullName, "fallback", "effects.json");
            Directory.CreateDirectory(Path.GetDirectoryName(primary)!);
            File.WriteAllText(primary, "{\"Mode\":0,\"Muted\":[]}");
            File.SetLastWriteTimeUtc(primary, DateTime.UtcNow.AddMinutes(-5));
            File.SetAttributes(primary, FileAttributes.ReadOnly);
            try
            {
                byte[] updated = System.Text.Encoding.UTF8.GetBytes("{\"Mode\":1,\"Muted\":[]}");
                PluginTools.SaveUserPreference(primary, fallback, updated);
                Assert.IsTrue(File.Exists(fallback), "Fallback preference must be written when primary is read-only/denied");
                string? chosen = PluginTools.ResolvePreferenceToRead(primary, fallback);
                Assert.AreEqual(fallback, chosen, "ResolvePreferenceToRead must pick newer fallback preference");
                Assert.AreEqual("{\"Mode\":1,\"Muted\":[]}", File.ReadAllText(chosen!));
            }
            finally
            {
                File.SetAttributes(primary, FileAttributes.Normal);
            }
        }
        finally
        {
            temp.Delete(true);
        }
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [Timeout(30_000)]
    public void FrontendRobustnessP2Check()
    {
        TestStepRecorder.Begin(nameof(FrontendRobustnessP2Check));
        TestStepRecorder.Step("non_steam_discovery_multimonitor_and_handoff_wait");
        var temp = Directory.CreateTempSubdirectory("SR-p2-");
        try
        {
            // 1) Non-Steam discovery: Epic manifest (.item -> en_us\Sources\Bin),
            //    Xbox .GamingRoot (custom library -> SnowRunner - Windows 10\Content\Sources\Bin),
            //    direct drive root (SnowRunner\Sources\Bin), plus resilience to corrupt .item files.
            string epicGame = Directory.CreateDirectory(Path.Combine(temp.FullName, "EpicLib", "SnowRunner")).FullName;
            string epicBin = Directory.CreateDirectory(Path.Combine(epicGame, "en_us", "Sources", "Bin")).FullName;
            File.WriteAllBytes(Path.Combine(epicBin, "SnowRunner.exe"), [0x4D, 0x5A]);

            string manifestDir = Directory.CreateDirectory(Path.Combine(temp.FullName, "EpicManifests")).FullName;
            File.WriteAllText(Path.Combine(manifestDir, "corrupt.item"), "{ not valid json");
            File.WriteAllText(Path.Combine(manifestDir, "snowrunner.item"),
                System.Text.Json.JsonSerializer.Serialize(new { InstallLocation = epicGame }));

            string fakeDrive = Directory.CreateDirectory(Path.Combine(temp.FullName, "DriveD")).FullName;
            string xboxRel = "CustomXboxLib";
            byte[] gamingRoot = [
                (byte)'R', (byte)'G', (byte)'B', (byte)'X', 1, 0, 0, 0,
                .. System.Text.Encoding.Unicode.GetBytes(xboxRel + "\0")
            ];
            File.WriteAllBytes(Path.Combine(fakeDrive, ".GamingRoot"), gamingRoot);
            string xboxBin = Directory.CreateDirectory(
                Path.Combine(fakeDrive, xboxRel, "SnowRunner - Windows 10", "Content", "Sources", "Bin")).FullName;
            File.WriteAllBytes(Path.Combine(xboxBin, "SnowRunner.exe"), [0x4D, 0x5A]);

            string customRoot = Directory.CreateDirectory(Path.Combine(temp.FullName, "DriveE")).FullName;
            string customBin = Directory.CreateDirectory(Path.Combine(customRoot, "SnowRunner", "Sources", "Bin")).FullName;
            File.WriteAllBytes(Path.Combine(customBin, "SnowRunner.exe"), [0x4D, 0x5A]);

            string[] found = PluginTools.FindGames([fakeDrive, customRoot], [manifestDir]);
            Assert.AreEqual(3, found.Length, "Must discover Epic, Xbox (.GamingRoot), and custom-root SnowRunner installs");
            Assert.IsTrue(found.Contains(epicBin, StringComparer.OrdinalIgnoreCase));
            Assert.IsTrue(found.Contains(xboxBin, StringComparer.OrdinalIgnoreCase));
            Assert.IsTrue(found.Contains(customBin, StringComparer.OrdinalIgnoreCase));

            // 2) Multi-monitor window placement resolution preserves secondary monitors
            //    (positive & negative coordinates) and rescues disconnected monitors back to primary.
            var primary = new System.Windows.Rect(0, 0, 1920, 1040);
            var rightMon = new System.Windows.Rect(1920, 0, 1920, 1040);
            var leftMon = new System.Windows.Rect(-1920, 0, 1920, 1040);
            var monitors = new[] { primary, rightMon, leftMon };
            var minSize = new System.Windows.Size(800, 520);

            var onRight = EraWindow.ResolveWindowBounds(new System.Windows.Rect(2100, 120, 1200, 800), minSize, monitors, primary);
            Assert.AreEqual(2100, onRight.Left);
            Assert.AreEqual(120, onRight.Top);

            var onLeft = EraWindow.ResolveWindowBounds(new System.Windows.Rect(-1700, 80, 1200, 800), minSize, monitors, primary);
            Assert.AreEqual(-1700, onLeft.Left);
            Assert.AreEqual(80, onLeft.Top);

            var disconnected = EraWindow.ResolveWindowBounds(new System.Windows.Rect(4200, 100, 1200, 800), minSize, monitors, primary);
            Assert.IsTrue(disconnected.Left >= primary.Left && disconnected.Right <= primary.Right);
            Assert.IsTrue(disconnected.Top >= primary.Top && disconnected.Bottom <= primary.Bottom);

            var oversized = EraWindow.ResolveWindowBounds(new System.Windows.Rect(1920, 0, 3000, 2000), minSize, monitors, primary);
            Assert.AreEqual(rightMon.Width, oversized.Width);
            Assert.AreEqual(rightMon.Height, oversized.Height);
            Assert.AreEqual(rightMon.Left, oversized.Left);

            // 3) Handoff parent exit wait handles missing PID, short-lived child exit, and timeout.
            PluginTools.WaitForParentExit(int.MaxValue - 1, 200);
            using (var child = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("cmd.exe", "/c exit 0")
            {
                UseShellExecute = false,
                CreateNoWindow = true
            })!)
            {
                PluginTools.WaitForParentExit(child.Id, 5000);
            }
            Assert.ThrowsExactly<IOException>(() => PluginTools.WaitForParentExit(Environment.ProcessId, 80));
        }
        finally
        {
            temp.Delete(true);
        }
    }

    [STATestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [Timeout(30_000)]
    public void TheaterTimersStoppedOnCloseCheck()
    {
        (int Tracked, int Transient) beforeClose = default;
        (int Tracked, int Transient) afterClose = (-1, -1);
        (int Tracked, int Transient) afterPostCloseTrigger = (-1, -1);
        UnattendedGuard.RunWpf(nameof(TheaterTimersStoppedOnCloseCheck), TimeSpan.FromSeconds(15), window =>
        {
            TestStepRecorder.Step("spawn_theater_timers_and_close");
            window.TriggerTheaterTimersForTest();
            beforeClose = window.ActiveTheaterTimerCountsForTest();
            window.Closed += (_, _) =>
            {
                afterClose = window.ActiveTheaterTimerCountsForTest();
                window.TriggerTheaterTimersForTest();
                afterPostCloseTrigger = window.ActiveTheaterTimerCountsForTest();
            };
        });
        Assert.IsTrue(beforeClose.Tracked >= 3, $"Expected >=3 active tracked theater timers before close, got {beforeClose.Tracked}");
        Assert.IsTrue(beforeClose.Transient >= 2, $"Expected >=2 active transient theater timers before close, got {beforeClose.Transient}");
        Assert.AreEqual((0, 0), afterClose, "All tracked and transient theater timers must stop when EraWindow closes");
        Assert.AreEqual((0, 0), afterPostCloseTrigger, "No theater timer may re-arm after EraWindow closes");
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [Timeout(30_000)]
    public void FrontendRobustnessP1Check()
    {
        TestStepRecorder.Begin(nameof(FrontendRobustnessP1Check));
        TestStepRecorder.Step("shared_read_and_disabled_module_health");
        var temp = Directory.CreateTempSubdirectory("SR-p1-");
        try
        {
            // 1) Read-only readers succeed while another writer holds ReadWrite|Delete share
            string iniPath = Path.Combine(temp.FullName, "240Hz.ini");
            File.WriteAllText(iniPath, "Enabled=1\r\nDrive=1\r\n");
            var schema = Catalog.Load().Files["240Hz"];
            using (File.Open(iniPath, FileMode.Open, FileAccess.ReadWrite, FileShare.ReadWrite | FileShare.Delete))
            {
                var snap = new IniSnapshot(iniPath, schema);
                Assert.AreEqual("Present", snap.State, "IniSnapshot must read concurrently open INI");
                Assert.IsNotNull(PluginTools.Digest(iniPath));
                Assert.IsTrue(PluginTools.LayoutItem(iniPath, false));
            }

            // 2) Health.Observe accepts intentionally disabled module (SR_MOD_DISABLED == 2)
            //    while still failing on init error (value == 0).
            const string session = "42-01db000000000001";
            const string build = "DEADBEEF";
            const string engine = @"SR_Plugin\SR_Engine.asi";
            string Row(string kind, string detail, int value = 0) => System.Text.Json.JsonSerializer.Serialize(new
            {
                session, build, pid = 42, @event = kind, detail, value
            });
            string disabledLog = string.Join("\n", [
                Row("start", ""),
                Row("engine_path", engine),
                Row("initialized", "240Hz", 1),
                Row("initialized", "SR_Tweaks", 1),
                Row("skipped", "SR_Coop", 2),
                Row("policy", "personal"),
                Row("settings", "personal", 7),
                Row("ready", "", 3)
            ]);
            var disabledObs = PluginTools.Observe(new StringReader(disabledLog), session, build, engine);
            Assert.IsTrue(disabledObs.Complete, "Intentionally disabled module (value=2) must still produce Complete=true");
            Assert.IsTrue(disabledObs.Modules.Any(m => m.Contains("SR_Coop") && m.Contains("Enabled=0")));

            string failedLog = disabledLog.Replace("\"value\":2", "\"value\":0");
            var failedObs = PluginTools.Observe(new StringReader(failedLog), session, build, engine);
            Assert.IsFalse(failedObs.Complete, "Module init error (value=0) must keep Complete=false");
        }
        finally
        {
            temp.Delete(true);
        }
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [Timeout(30_000)]
    public void FrontendRobustnessP0Check()
    {
        TestStepRecorder.Begin(nameof(FrontendRobustnessP0Check));
        TestStepRecorder.Step("process_helpers_and_junction_and_busy");
        using (var self = System.Diagnostics.Process.GetCurrentProcess())
        {
            string? image = PluginTools.ProcessImagePath(self);
            Assert.IsNotNull(image);
            Assert.IsTrue(string.Equals(image, Environment.ProcessPath, StringComparison.OrdinalIgnoreCase));
            Assert.IsTrue(PluginTools.IsSameSession(self, self.SessionId));
            Assert.IsFalse(PluginTools.IsProcessExited(self));
            Assert.IsTrue(PluginTools.TryGetProcessStartTimeUtc(self, out var startUtc));
            Assert.IsTrue(startUtc <= DateTime.UtcNow.AddSeconds(5));
        }

        var temp = Directory.CreateTempSubdirectory("SR-p0-");
        try
        {
            // 1) Busy lease self-heal (including ReadOnly 0-byte) vs active lock diagnostics vs non-empty guard
            string backups = Path.Combine(temp.FullName, "Backups");
            Directory.CreateDirectory(backups);
            string busy = Path.Combine(backups, "busy");
            File.WriteAllBytes(busy, []);
            File.SetAttributes(busy, FileAttributes.ReadOnly);
            Assert.IsFalse(PluginTools.IsBusyLeaseHeld(backups), "stale 0-byte ReadOnly busy must self-heal");
            Assert.IsFalse(File.Exists(busy), "stale ReadOnly busy must be deleted after probe");
            File.WriteAllBytes(busy, []);
            File.SetAttributes(busy, FileAttributes.ReadOnly | FileAttributes.Hidden);
            using (PluginTools.AcquireBusyLease(backups))
            {
                Assert.IsTrue(PluginTools.IsBusyLeaseHeld(backups), "active lease must report held");
                var busyEx = Assert.ThrowsException<IOException>(() => PluginTools.AcquireBusyLease(backups));
                StringAssert.Contains(busyEx.Message, "获取目录独占锁", "failure must include stage");
                StringAssert.Contains(busyEx.Message, $"PID {Environment.ProcessId}", "failure must identify actual lock holder");
            }
            Assert.IsFalse(File.Exists(busy), "lease file must vanish on dispose");
            File.WriteAllBytes(busy, [42]);
            Assert.ThrowsException<IOException>(() => PluginTools.AcquireBusyLease(backups));
            File.Delete(busy);

            // 1b) Integrity level query and MIC mismatch diagnostic formatting
            var curIl = FileAccessBoundary.GetCurrentProcessIntegrityLevel();
            var dirIl = FileAccessBoundary.GetObjectIntegrityLevel(backups);
            Assert.IsTrue(curIl.IsKnown, "current process integrity level must be queryable");
            Assert.IsTrue(dirIl.IsKnown, "target directory integrity level must be queryable");
            string micDiag = FileAccessBoundary.FormatAccessFailureCore(
                "获取目录独占锁 (Backups\\busy)",
                busy,
                5,
                "Access to the path is denied.",
                procOverride: FileAccessBoundary.IntegrityLevel.FromRid(0x1000u),
                targetOverride: FileAccessBoundary.IntegrityLevel.FromRid(0x2000u),
                holdersOverride: []);
            StringAssert.Contains(micDiag, "获取目录独占锁", "MIC diagnostic must include stage");
            StringAssert.Contains(micDiag, "S-1-16-4096", "MIC diagnostic must identify Low IL");
            StringAssert.Contains(micDiag, "S-1-16-8192", "MIC diagnostic must identify target Medium IL");
            StringAssert.Contains(micDiag, "未检测到其他进程占用", "MIC diagnostic must note no lock holder");

            // 2) Ancestor junction above Bin works, while junction inside Bin is still rejected
            string realBase = Directory.CreateDirectory(Path.Combine(temp.FullName, "real_lib")).FullName;
            string realBin = Directory.CreateDirectory(Path.Combine(realBase, "SnowRunner", "Sources", "Bin")).FullName;
            string realExe = Path.Combine(realBin, "SnowRunner.exe");
            File.WriteAllBytes(realExe, [0x4D, 0x5A]);
            string linkBase = Path.Combine(temp.FullName, "link_lib");
            using (var mk = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("cmd.exe")
            {
                UseShellExecute = false, CreateNoWindow = true,
                ArgumentList = { "/c", "mklink", "/J", linkBase, realBase }
            })!)
            {
                Assert.IsTrue(mk.WaitForExit(5000) && mk.ExitCode == 0, "create ancestor junction");
            }
            string linkedBin = Path.Combine(linkBase, "SnowRunner", "Sources", "Bin");
            Assert.AreEqual(linkedBin, PluginTools.Bin(linkedBin));
            Assert.IsTrue(PluginTools.GamePath(linkedBin + "\\", realExe), "GamePath must match canonical exe across ancestor junction");

            string engineSrc = Environment.GetEnvironmentVariable("SR_TEST_ENGINE")
                ?? Path.Combine(ResolveRepoRoot(), "build", "SR_Engine.asi");
            if (File.Exists(engineSrc))
            {
                string pluginRoot = Directory.CreateDirectory(Path.Combine(realBin, "SR_Plugin")).FullName;
                Directory.CreateDirectory(Path.Combine(pluginRoot, "Config"));
                Directory.CreateDirectory(Path.Combine(pluginRoot, "Runtime"));
                Directory.CreateDirectory(Path.Combine(pluginRoot, "Backups"));
                Directory.CreateDirectory(Path.Combine(pluginRoot, "Diagnostics"));
                Directory.CreateDirectory(Path.Combine(pluginRoot, "Logs"));
                Directory.CreateDirectory(Path.Combine(pluginRoot, "Feedback"));
                File.Copy(engineSrc, Path.Combine(pluginRoot, "SR_Engine.asi"));
                var layout = PluginTools.ResolveLayout(linkedBin);
                Assert.AreEqual("启用", layout.Status);
                var rescue = PluginTools.InspectRescue(linkedBin);
                Assert.AreEqual("", rescue.Conflict);

                // Inner junction inside SR_Plugin must still be strictly rejected on write boundary checks,
                // while read-only LayoutItem remains non-blocking.
                string outside = Directory.CreateDirectory(Path.Combine(temp.FullName, "outside")).FullName;
                string innerLink = Path.Combine(pluginRoot, "Logs", "redirect");
                using (var mk2 = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("cmd.exe")
                {
                    UseShellExecute = false, CreateNoWindow = true,
                    ArgumentList = { "/c", "mklink", "/J", innerLink, outside }
                })!)
                {
                    Assert.IsTrue(mk2.WaitForExit(5000) && mk2.ExitCode == 0, "create inner junction");
                }
                Assert.IsTrue(PluginTools.LayoutItem(innerLink, true), "read-only LayoutItem should not block junction");
                Assert.ThrowsException<IOException>(() => FileAccessBoundary.NoLinkWithin(innerLink, realBin));
            }
        }
        finally
        {
            string linkBase = Path.Combine(temp.FullName, "link_lib");
            if (Directory.Exists(linkBase)) Directory.Delete(linkBase, false);
            string innerLink = Path.Combine(temp.FullName, "real_lib", "SnowRunner", "Sources", "Bin", "SR_Plugin", "Logs", "redirect");
            if (Directory.Exists(innerLink)) Directory.Delete(innerLink, false);
            temp.Delete(true);
        }
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [Timeout(30_000)]
    public void ModuleSourcesCheck()
    {
        TestStepRecorder.Begin(nameof(ModuleSourcesCheck));
        TestStepRecorder.Step("check_module_sources");
        PluginInventoryTests.CheckModuleSources();
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Layout")]
    [Timeout(30_000)]
    public void LayoutUnitCheck()
    {
        TestStepRecorder.Begin(nameof(LayoutUnitCheck));
        var temp = Directory.CreateTempSubdirectory("SR-layout-");
        try
        {
            TestStepRecorder.Step("plugin_layout_tests");
            PluginLayoutTests.Run(temp.FullName);
        }
        finally
        {
            temp.Delete(true);
        }
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Program")]
    [Timeout(60_000)]
    public void ProgramTransactionsCheck()
    {
        TestStepRecorder.Begin(nameof(ProgramTransactionsCheck));
        TestStepRecorder.Step("program_transactions");
        PluginTools.ProgramTests();
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [Timeout(30_000)]
    public void EngineContractCheck()
    {
        TestStepRecorder.Begin(nameof(EngineContractCheck));
        string engine = Environment.GetEnvironmentVariable("SR_TEST_ENGINE")
            ?? Path.Combine(ResolveRepoRoot(), "build", "SR_Engine.asi");
        if (!File.Exists(engine))
            Assert.Inconclusive("Engine binary not present at " + engine + "; build engine first.");
        TestStepRecorder.Step("contract_check:" + engine);
        ContractTests.Run(engine);
    }

#if DEBUG
    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Settings")]
    [TestCategory("ReleaseCatalog")]
    [Timeout(60_000)]
    public async Task SettingsAndInventoryCheck()
    {
        TestStepRecorder.Begin(nameof(SettingsAndInventoryCheck));
        if (Catalog.Load().Standalone.Count == 0)
            Assert.Inconclusive("SettingsAndInventoryCheck requires SRRelease=true catalog metadata.");
        var temp = Directory.CreateTempSubdirectory("SR-settings-");
        try
        {
            TestStepRecorder.Step("settings_tests");
            await SettingsTests.Run(temp.FullName);
        }
        finally
        {
            temp.Delete(true);
        }
    }
#endif
}

[TestClass]
public sealed class EditorMstest
{
    [STATestMethod]
    [TestCategory("Editor")]
    [Timeout(90_000)]
    public void EditorRulesShortcutsAndReadSaveCheck()
    {
        UnattendedGuard.RunWpf(nameof(EditorRulesShortcutsAndReadSaveCheck), TimeSpan.FromSeconds(80), window =>
        {
            TestStepRecorder.Step("run_editor_tests");
            window.RunEditorTests();
        });
    }
}

[TestClass]
public sealed class EraFullMstest
{
    [STATestMethod]
    [TestCategory("Era")]
    [Timeout(180_000)]
    public void FullEraLayoutNavigationDiagnosticsAndRescueCheck()
    {
        UnattendedGuard.RunWpf(nameof(FullEraLayoutNavigationDiagnosticsAndRescueCheck), TimeSpan.FromSeconds(160), window =>
        {
            string png = Path.Combine(TestStepRecorder.EvidenceDir, "era_full.png");
            TestStepRecorder.Step("test_and_capture");
            window.TestAndCapture(png);
            Assert.IsTrue(File.Exists(png), "Expected ERA capture artifact: " + png);
        });
    }

    [STATestMethod]
    [TestCategory("Era")]
    [TestCategory("Entry")]
    [Timeout(60_000)]
    public void InstallEntryOptionsCheck()
    {
        UnattendedGuard.RunWpf(nameof(InstallEntryOptionsCheck), TimeSpan.FromSeconds(50), window =>
        {
            string stem = Path.Combine(TestStepRecorder.EvidenceDir, "entry");
            TestStepRecorder.Step("test_entry_options");
            window.TestEntryOptions(stem);
            Assert.IsTrue(File.Exists(stem + "_entry.png"), "Expected entry capture artifact");
        });
    }
}

[TestClass]
public sealed class UnattendedGuardMstest
{
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern int MessageBoxW(IntPtr hWnd, string text, string caption, uint type);

    [STATestMethod]
    [TestCategory("Guard")]
    [Timeout(15_000)]
    public void UnexpectedSystemDialogFailsFastWithEvidence()
    {
        UnexpectedSystemDialogException? caught = null;
        try
        {
            UnattendedGuard.RunWpf(nameof(UnexpectedSystemDialogFailsFastWithEvidence), TimeSpan.FromSeconds(10), window =>
            {
                TestStepRecorder.Step("trigger_unmocked_pick_folder");
                _ = SystemDialogs.Current.PickFolder(window, "Simulated unattended PickFolder");
            });
        }
        catch (UnexpectedSystemDialogException ex)
        {
            caught = ex;
        }
        Assert.IsNotNull(caught, "Expected UnexpectedSystemDialogException");
        Assert.AreEqual("OpenFolderDialog", caught.DialogKind);
        Assert.AreEqual("trigger_unmocked_pick_folder", caught.LastStep);
        Assert.IsTrue(File.Exists(caught.EvidenceDir), "Expected guard evidence file: " + caught.EvidenceDir);
    }

    [STATestMethod]
    [TestCategory("Guard")]
    [Timeout(15_000)]
    public void UnexpectedNativeModalDialogInterceptedByCbtHook()
    {
        UnexpectedSystemDialogException? caught = null;
        try
        {
            UnattendedGuard.RunWpf(nameof(UnexpectedNativeModalDialogInterceptedByCbtHook), TimeSpan.FromSeconds(10), window =>
            {
                TestStepRecorder.Step("trigger_raw_win32_messagebox");
                MessageBoxW(IntPtr.Zero, "Simulated rogue native modal", "RogueDialog", 0);
            });
        }
        catch (UnexpectedSystemDialogException ex)
        {
            caught = ex;
        }
        Assert.IsNotNull(caught, "Expected CBT hook to intercept and fail rogue Win32 MessageBox");
        Assert.AreEqual("Win32:#32770", caught.DialogKind);
        Assert.AreEqual("trigger_raw_win32_messagebox", caught.LastStep);
        Assert.IsTrue(File.Exists(caught.EvidenceDir), "Expected CBT evidence file: " + caught.EvidenceDir);
    }

    [STATestMethod]
    [TestCategory("Guard")]
    [Timeout(15_000)]
    public void TimeoutWatchdogExitsBoundedWithEvidence()
    {
        TimeoutException? caught = null;
        try
        {
            UnattendedGuard.RunWpf(nameof(TimeoutWatchdogExitsBoundedWithEvidence), TimeSpan.FromMilliseconds(1200), _ =>
            {
                TestStepRecorder.Step("simulate_modal_dispatcher_stall");
                var blocked = new System.Windows.Threading.DispatcherFrame();
                System.Windows.Threading.Dispatcher.PushFrame(blocked);
            });
        }
        catch (TimeoutException ex)
        {
            caught = ex;
        }
        Assert.IsNotNull(caught, "Expected TimeoutException from watchdog");
        StringAssert.Contains(caught.Message, "simulate_modal_dispatcher_stall");
        string report = Path.Combine(TestStepRecorder.EvidenceDir, "timeout_report.json");
        Assert.IsTrue(File.Exists(report), "Expected timeout evidence report: " + report);

        // Ensure the shared STA thread recovers cleanly after ExitAllFrames() so
        // subsequent WPF tests never deadlock on a stopped dispatcher.
        bool recovered = false;
        UnattendedGuard.RunWpf("PostTimeoutSharedStaRecoveryCheck", TimeSpan.FromSeconds(10), _ =>
        {
            TestStepRecorder.Step("verify_post_timeout_sta_alive");
            recovered = true;
        });
        Assert.IsTrue(recovered, "Shared STA dispatcher must stay usable after a timeout unwind");
    }
}

[TestClass]
public sealed class Layer2GateGovernanceMstest
{
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool CreateHardLinkW(string lpFileName, string lpExistingFileName, IntPtr lpSecurityAttributes);

    static string ResolveEngineFixture()
    {
        if (Environment.GetEnvironmentVariable("SR_TEST_ENGINE") is string env && File.Exists(env))
            return env;
        string? cur = AppContext.BaseDirectory;
        for (int i = 0; i < 8 && !string.IsNullOrEmpty(cur); i++)
        {
            string candidate = Path.Combine(cur, "build", "SR_Engine.asi");
            if (File.Exists(candidate)) return candidate;
            cur = Path.GetDirectoryName(cur);
        }
        throw new FileNotFoundException("Could not locate build/SR_Engine.asi for Layer-2 tests.");
    }

    static void CreateJunction(string link, string target)
    {
        using var proc = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("cmd.exe")
        {
            UseShellExecute = false,
            CreateNoWindow = true,
            ArgumentList = { "/c", "mklink", "/J", link, target }
        })!;
        Assert.IsTrue(proc.WaitForExit(5000) && proc.ExitCode == 0, $"mklink /J failed: {link} -> {target}");
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Layer2")]
    [Timeout(30_000)]
    public void JunctionAndHardLinkReadWriteWorkflowCheck()
    {
        var temp = Directory.CreateTempSubdirectory("sr-l2-links-");
        string junctionRoot = Path.Combine(temp.FullName, "Mods", "LinkedGame");
        try
        {
            Directory.CreateDirectory(Path.Combine(temp.FullName, "Mods"));
            string realGame = Directory.CreateDirectory(Path.Combine(temp.FullName, "RealGame")).FullName;
            string realBin = Directory.CreateDirectory(Path.Combine(realGame, "Sources", "Bin")).FullName;
            string engineSrc = ResolveEngineFixture();
            string realCfg = PluginTools.ConfigFixture(realBin, engineSrc);

            // Hard-link 240Hz.ini from a separate backing file (simulating Vortex hard-link deployment)
            string backingIni = Path.Combine(temp.FullName, "vortex_240hz.ini");
            File.WriteAllText(backingIni, "[240Hz]\r\nEnabled=1\r\nDrive=1\r\nDriveTorque=1.5\r\n", new UTF8Encoding(false));
            string linkedIni = Path.Combine(realCfg, "240Hz.ini");
            Assert.IsTrue(CreateHardLinkW(linkedIni, backingIni, IntPtr.Zero), "create hardlink INI");
            File.WriteAllText(Path.Combine(realCfg, "SR_Tweaks.ini"), "[SR_Tweaks]\r\nEnabled=1\r\nFuelMultiplier=1.0\r\n", new UTF8Encoding(false));
            File.WriteAllText(Path.Combine(realCfg, "SR_Coop.ini"), "[SR_Coop]\r\nEnabled=1\r\n", new UTF8Encoding(false));

            CreateJunction(junctionRoot, realGame);
            string resolvedBin = PluginTools.ResolveUserSelectedBin(junctionRoot);
            Assert.IsTrue(resolvedBin.EndsWith(@"Sources\Bin", StringComparison.OrdinalIgnoreCase));

            var layout = PluginTools.ResolveLayout(resolvedBin);
            Assert.AreEqual("启用", layout.Status);

            // Export, ListBackups, Diagnose, and Edit/Save all succeed across junction + hardlink + Mods ancestor name
            string manualBackup = PluginTools.ExportIni(resolvedBin);
            string manualDir = manualBackup.Split('\n')[0].Trim();
            Assert.IsTrue(Directory.Exists(manualDir), "manual backup via junction failed");

            var backups = PluginTools.ListBackups(resolvedBin);
            Assert.IsTrue(backups.Length >= 1, "ListBackups should list backup across junction");

            var diag = PluginTools.Diagnose(resolvedBin);
            StringAssert.Contains(diag.Detail, "SR_Plugin");

            var draft = new Draft(resolvedBin);
            draft.Set(draft.Values[("240Hz", "DriveTorque")], 2.5m);
            string savedDir = PluginTools.ApplyConfig(SavePlan.Create(draft));
            Assert.IsTrue(Directory.Exists(savedDir));
            Assert.AreEqual(2.5m, new Draft(resolvedBin).Values[("240Hz", "DriveTorque")].Opening);

            var restorePlan = PluginTools.PreviewRestore(resolvedBin, manualDir, "240Hz.ini");
            Assert.IsNotNull(restorePlan);
            Assert.AreEqual(1, restorePlan!.Files.Length);
        }
        finally
        {
            if (Directory.Exists(junctionRoot)) Directory.Delete(junctionRoot, false);
            temp.Delete(true);
        }
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Layer2")]
    [Timeout(30_000)]
    public void IniToleranceAndOutOfRangeEditCheck()
    {
        var temp = Directory.CreateTempSubdirectory("sr-l2-ini-");
        try
        {
            string bin = temp.FullName;
            string cfg = PluginTools.ConfigFixture(bin, ResolveEngineFixture());
            string hzPath = Path.Combine(cfg, "240Hz.ini");
            string twPath = Path.Combine(cfg, "SR_Tweaks.ini");
            string coPath = Path.Combine(cfg, "SR_Coop.ini");

            // 1) 0-byte INI is Present with notice, editable, and auto-inserts [Section] on save.
            File.WriteAllBytes(hzPath, []);
            // 2) GBK/ANSI Chinese comments + cross-section same-name key (should NOT trigger duplicate) + bad value
            byte[] gbkComment = [0x3B, 0x20, 0xD6, 0xD0, 0xCE, 0xC4, 0xD7, 0xA2, 0xCA, 0xCD]; // "; 中文注释" in GBK
            using (var ms = new MemoryStream())
            {
                ms.Write(gbkComment);
                ms.Write(Encoding.ASCII.GetBytes("\r\n[SR_Tweaks]\r\nEnabled=1\r\nFuelMultiplier=NaN\r\n[OtherSection]\r\nEnabled=0\r\n"));
                File.WriteAllBytes(twPath, ms.ToArray());
            }
            // 3) UTF-16 LE INI with genuine same-section duplicates + out-of-range value
            string utf16Text = "[SR_Coop]\r\n; 中文注释\r\nEnabled=0\r\nEnabled=1\r\nCoopSendRateHz=10\r\n";
            File.WriteAllBytes(coPath, [.. Encoding.Unicode.GetPreamble(), .. Encoding.Unicode.GetBytes(utf16Text)]);

            var draft = new Draft(bin);
            Assert.AreEqual("Present", draft.Files["240Hz.ini"].State);
            Assert.IsNotNull(draft.Files["240Hz.ini"].Notice);
            Assert.AreEqual("GBK/ANSI", draft.Files["SR_Tweaks.ini"].EncodingLabel);
            Assert.AreEqual("UTF-16 LE", draft.Files["SR_Coop.ini"].EncodingLabel);

            // Cross-section Enabled in [OtherSection] does not create duplicate in [SR_Tweaks]
            var twEnabled = draft.Values[("SR_Tweaks", "Enabled")];
            Assert.AreEqual(1, twEnabled.Rows.Length);
            Assert.IsFalse(twEnabled.HasDuplicates);

            // Bad value FuelMultiplier=NaN is editable with warning
            var fuelMult = draft.Values[("SR_Tweaks", "FuelMultiplier")];
            Assert.IsTrue(fuelMult.Available && fuelMult.NeedsRepair && fuelMult.Warning != null);

            // Duplicate Enabled & out-of-range CoopSendRateHz=10 in UTF-16 LE are editable with warnings
            var coEnabled = draft.Values[("SR_Coop", "Enabled")];
            Assert.IsTrue(coEnabled.Available && coEnabled.HasDuplicates && coEnabled.Warning != null);
            var sendRate = draft.Values[("SR_Coop", "CoopSendRateHz")];
            Assert.AreEqual(10m, sendRate.Opening);
            Assert.IsTrue(sendRate.Available && sendRate.OutOfRange && sendRate.Warning != null);

            // Out-of-range write on 0-byte 240Hz.ini (DriveTorque=50 > Max) succeeds with notice
            var torque = draft.Values[("240Hz", "DriveTorque")];
            draft.Set(torque, 50m, append: true);
            Assert.IsTrue(torque.OutOfRange);
            Assert.IsNotNull(torque.F.RangeWarning(50m));

            // Repair bad FuelMultiplier & clean duplicate Enabled
            draft.Set(fuelMult, fuelMult.F.Default);
            draft.Set(coEnabled, 1m);

            var plan = SavePlan.Create(draft);
            Assert.AreEqual(3, plan.Files.Length);
            StringAssert.Contains(plan.Notice ?? "", "DriveTorque=50");
            PluginTools.ApplyConfig(plan);

            // Re-read and verify: 0-byte got [240Hz] + DriveTorque=50; GBK preserved; UTF-16 preserved & deduplicated
            var after = new Draft(bin);
            Assert.AreEqual(50m, after.Values[("240Hz", "DriveTorque")].Opening);
            StringAssert.Contains(File.ReadAllText(hzPath), "[240Hz]");
            Assert.AreEqual(fuelMult.F.Default, after.Values[("SR_Tweaks", "FuelMultiplier")].Opening);
            Assert.AreEqual("GBK/ANSI", after.Files["SR_Tweaks.ini"].EncodingLabel);
            Assert.IsTrue(File.ReadAllBytes(twPath).AsSpan().StartsWith(gbkComment), "GBK Chinese comment preserved");
            Assert.AreEqual("UTF-16 LE", after.Files["SR_Coop.ini"].EncodingLabel);
            Assert.AreEqual(1, after.Values[("SR_Coop", "Enabled")].Rows.Length, "Duplicate lines cleaned");
            StringAssert.Contains(Encoding.Unicode.GetString(File.ReadAllBytes(coPath)[2..]), "中文注释");

            // 4) Arbitrary *.ini import + per-key skip of bad entry without aborting good keys
            string customIni = Path.Combine(temp.FullName, "my_custom_preset.ini");
            File.WriteAllText(customIni, "[240Hz]\r\nDriveTorque=2.25\r\nDriveOverspeed=not_a_number\r\n", new UTF8Encoding(false));
            var importPlan = PluginTools.PreviewIni(bin, temp.FullName, ["my_custom_preset.ini"]);
            Assert.AreEqual(1, importPlan.Count, "Good key should still import");
            Assert.IsTrue(importPlan.Skipped >= 1, "Bad key should be skipped individually");
            StringAssert.Contains(importPlan.Details, "DriveOverspeed");
        }
        finally
        {
            temp.Delete(true);
        }
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Layer2")]
    [Timeout(30_000)]
    public void RescueAndWithdrawnEditingAndMonitorTelemetryCheck()
    {
        var temp = Directory.CreateTempSubdirectory("sr-l2-rescue-");
        try
        {
            string bin = temp.FullName;
            string cfg = PluginTools.ConfigFixture(bin, ResolveEngineFixture());
            File.WriteAllText(Path.Combine(cfg, "240Hz.ini"), "[240Hz]\r\nEnabled=1\r\nDriveTorque=1.0\r\nHistoryLimitMiB=256\r\n", new UTF8Encoding(false));
            File.WriteAllText(Path.Combine(cfg, "SR_Tweaks.ini"), "[SR_Tweaks]\r\nEnabled=1\r\n", new UTF8Encoding(false));
            File.WriteAllText(Path.Combine(cfg, "SR_Coop.ini"), "[SR_Coop]\r\nEnabled=1\r\nCoopDiagLevel=1\r\n", new UTF8Encoding(false));

            // Enter [666] rescue
            PluginTools.PreserveScene(bin, PluginTools.InspectRescue(bin).Token);
            PluginTools.ChangeOverride(bin, false);
            Assert.IsTrue(PluginTools.ReadOverride(bin));

            using var ctrl = new WorkspaceController();
            var loaded = ctrl.LoadLiveSync(bin);
            Assert.AreEqual(LiveLoadStatus.Loaded, loaded.Status);
            Assert.IsTrue(ctrl.Session.OverrideLocked, "OverrideLocked reflects active rescue");
            Assert.IsFalse(ctrl.Session.ConfigLocked, "ConfigLocked must be decoupled from OverrideLocked");

            // Edit personal INI & blackbox/diag settings during rescue and commit
            ctrl.Session.Draft.Set(ctrl.Session.Draft.Values[("240Hz", "DriveTorque")], 1.75m);
            ctrl.Session.Draft.Set(ctrl.Session.Draft.Values[("240Hz", "HistoryLimitMiB")], 512m);
            ctrl.Session.Draft.Set(ctrl.Session.Draft.Values[("SR_Coop", "CoopDiagLevel")], 2m);
            string bak = PluginTools.ApplyConfig(SavePlan.Create(ctrl.Session.Draft));
            Assert.IsTrue(Directory.Exists(bak));
            Assert.IsTrue(PluginTools.ReadOverride(bin), "Saving personal INI must keep rescue active");
            Assert.AreEqual(512m, new Draft(bin).Values[("240Hz", "HistoryLimitMiB")].Opening);

            // GuardManagement allows withdrawal even during active rescue
            string withdrawPreview = PluginTools.ToggleEngine(bin, restore: false, expected: null);
            StringAssert.Contains(withdrawPreview, "[SNAPSHOT] ");
            string token = withdrawPreview.Split("[SNAPSHOT] ")[^1].Trim();
            string withdrew = PluginTools.ToggleEngine(bin, restore: false, expected: token);
            StringAssert.Contains(withdrew, "[OK]");

            // Withdrawn state keeps Draft editable instead of dropping to StandbyLocked
            var withdrawnLoad = ctrl.LoadLiveSync(bin);
            Assert.AreEqual(LiveLoadStatus.Withdrawn, withdrawnLoad.Status);
            Assert.IsFalse(ctrl.Session.StandbyLocked, "Withdrawn state should not force StandbyLocked");
            Assert.IsTrue(ctrl.Session.Live, "Withdrawn state should still allow editing/saving personal INI");
            Assert.IsFalse(string.IsNullOrEmpty(ctrl.Session.EngineNotice));
            ctrl.Session.Draft.Set(ctrl.Session.Draft.Values[("240Hz", "DriveTorque")], 2.0m);
            PluginTools.ApplyConfig(SavePlan.Create(ctrl.Session.Draft));
            Assert.AreEqual(2.0m, new Draft(bin).Values[("240Hz", "DriveTorque")].Opening);

            // Monitor state in Standby mode does not mask real running/crash telemetry
            var (normalLink, _, _, _) = EraWindow.DescribeMonitorState(EraWindow.MagiState.Normal, EraWindow.MagiMode.Standby);
            var (crashLink, _, _, _) = EraWindow.DescribeMonitorState(EraWindow.MagiState.Crash, EraWindow.MagiMode.Standby);
            Assert.IsFalse(normalLink.Contains("暂停"), "Standby monitor must not mask live Normal telemetry");
            StringAssert.Contains(crashLink, "异常退出");
        }
        finally
        {
            temp.Delete(true);
        }
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Layer2")]
    [Timeout(30_000)]
    public void LayoutDegradationHostRiskAndIpcBuildDriftCheck()
    {
        var temp = Directory.CreateTempSubdirectory("sr-l2-diag-");
        try
        {
            string bin = temp.FullName;
            string cfg = PluginTools.ConfigFixture(bin, ResolveEngineFixture());
            File.WriteAllText(Path.Combine(cfg, "240Hz.ini"), "[240Hz]\r\nEnabled=1\r\n", new UTF8Encoding(false));
            File.WriteAllText(Path.Combine(cfg, "SR_Tweaks.ini"), "[SR_Tweaks]\r\nEnabled=1\r\n", new UTF8Encoding(false));
            File.WriteAllText(Path.Combine(cfg, "SR_Coop.ini"), "[SR_Coop]\r\nEnabled=1\r\n", new UTF8Encoding(false));

            // 1) Residual _backups/last_deploy.json, damaged layout.json, stray *.pending, extra SR_Plugin -> degrade with warnings instead of throwing
            Directory.CreateDirectory(Path.Combine(bin, "_backups"));
            File.WriteAllText(Path.Combine(bin, "_backups", "last_deploy.json"), "{}");
            File.WriteAllText(Path.Combine(bin, "SR_Plugin", "Runtime", "layout.json"), "{corrupted");
            File.WriteAllText(Path.Combine(bin, "SR_Plugin", "Runtime", "stale.pending"), "x");
            Directory.CreateDirectory(Path.Combine(bin, "plugins", "SR_Plugin"));

            var degradedLayout = PluginTools.ResolveLayout(bin);
            StringAssert.Contains(degradedLayout.RecordWarning, "last_deploy.json");
            StringAssert.Contains(degradedLayout.RecordWarning, "损坏");
            StringAssert.Contains(degradedLayout.RecordWarning, "pending");
            StringAssert.Contains(degradedLayout.RecordWarning, "多个插件数据目录");

            var diag = PluginTools.Diagnose(bin);
            StringAssert.Contains(diag.Detail, "last_deploy.json");
            Assert.IsFalse(diag.Summary.Contains("暂停运行状态判断"), "Read-only diagnosis should degrade instead of aborting");

            // 2) HostRisk excludes ReShade (dxgi.dll/d3d11.dll) and non-ASI subfolder files
            string cleanBin = Directory.CreateDirectory(Path.Combine(temp.FullName, "reshade_bin")).FullName;
            File.WriteAllText(Path.Combine(cleanBin, "SnowRunner.exe"), "mock");
            File.WriteAllText(Path.Combine(cleanBin, "dxgi.dll"), "reshade");
            File.WriteAllText(Path.Combine(cleanBin, "d3d11.dll"), "reshade");
            Directory.CreateDirectory(Path.Combine(cleanBin, "plugins"));
            File.WriteAllText(Path.Combine(cleanBin, "plugins", "notes.txt"), "doc");
            Assert.IsFalse(PluginTools.NeedsHostChoice(cleanBin), "ReShade DLLs and non-ASI files must not trigger HostRisk");
            File.WriteAllText(Path.Combine(cleanBin, "dinput8.dll"), "asi-loader");
            Assert.IsTrue(PluginTools.NeedsHostChoice(cleanBin), "Real ASI proxy dinput8.dll should trigger HostRisk");

            // 3) Forward-compatible EngineContract & IPC v2 + build-drift tolerance on Usage & CrashEvidence
            var forwardContract = EngineContract.Parse("{\"Format\":2,\"Interface\":2,\"Build\":\"v1.2.0-rc.1\",\"Ipc\":2,\"Files\":{}}"u8);
            Assert.IsNotNull(forwardContract);
            Assert.IsTrue(forwardContract!.SupportsIpc);

            var ipcV2 = EngineIpcClient.ParseResponse("{\"v\":2,\"ok\":true,\"cmd\":\"status\",\"pid\":4242,\"session\":\"4242-0000000000000001\",\"build\":\"OLD12345\",\"engine_path\":\"SR_Plugin\\\\SR_Engine.asi\",\"phase\":\"ready\"}"u8);
            Assert.IsNotNull(ipcV2);
            Assert.IsTrue(EngineIpcClient.MatchesProcessSession(ipcV2!, "4242-0000000000000001", 4242));

            // Usage succeeds even when disk engine build differs from running session log build
            string latest = Directory.CreateDirectory(Path.Combine(bin, "SR_Plugin", "Logs", "latest")).FullName;
            string jsonl = Path.Combine(latest, "plugin_conflicts.jsonl");
            File.WriteAllText(jsonl,
                "{\"event\":\"start\",\"session\":\"4242-0000000000000001\",\"pid\":4242,\"build\":\"OLD12345\",\"detail\":\"\",\"value\":0}\n" +
                "{\"event\":\"engine_path\",\"session\":\"4242-0000000000000001\",\"pid\":4242,\"build\":\"OLD12345\",\"detail\":\"SR_Plugin\\\\SR_Engine.asi\",\"value\":0}\n" +
                "{\"event\":\"log_limit\",\"session\":\"4242-0000000000000001\",\"pid\":4242,\"build\":\"OLD12345\",\"detail\":\"boot.log\",\"value\":2097152}\n",
                new UTF8Encoding(false));
            File.WriteAllText(Path.Combine(latest, "boot.log"), "ok\n", new UTF8Encoding(false));
            string usage = PluginTools.Usage(bin, "4242-0000000000000001");
            StringAssert.Contains(usage, "boot.log");
            StringAssert.Contains(usage, "OLD12345");

            // Scoped EnsureGameClosed on a non-running bin succeeds cleanly
            GameProcessLocator.EnsureGameClosed(bin);
        }
        finally
        {
            temp.Delete(true);
        }
    }
}

[TestClass]
public sealed class Layer3UiRelaxationMstest
{
    static string ResolveEngineFixture()
    {
        string? env = Environment.GetEnvironmentVariable("SR_TEST_ENGINE");
        if (!string.IsNullOrWhiteSpace(env) && File.Exists(env)) return env;
        string? dir = Environment.CurrentDirectory;
        while (dir != null)
        {
            string candidate = Path.Combine(dir, "build", "SR_Engine.asi");
            if (File.Exists(candidate)) return candidate;
            dir = Directory.GetParent(dir)?.FullName;
        }
        throw new FileNotFoundException("SR_Engine.asi fixture not found");
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("ConfigUI")]
    [TestCategory("Layer3")]
    [Timeout(60_000)]
    public void Issue48LiveReloadFeedbackAndIpcWatchFields()
    {
        // 1) EngineIpcClient parses new per-module watch_file / reload_hotkey / toggle_hotkey / log_on fields
        var ipcWithWatch = EngineIpcClient.ParseResponse(Encoding.UTF8.GetBytes(
            "{\"v\":1,\"ok\":true,\"cmd\":\"status\",\"pid\":4242,\"session\":\"4242-0001\",\"build\":\"TEST1234\",\"engine_path\":\"SR_Plugin\\\\SR_Engine.asi\",\"phase\":\"ready\",\"modules\":[" +
            "{\"name\":\"240Hz\",\"status\":1,\"committed\":true,\"active\":true,\"watch_file\":false,\"reload_hotkey\":false,\"toggle_hotkey\":false,\"log_on\":false}," +
            "{\"name\":\"SR_Tweaks\",\"status\":1,\"committed\":true,\"active\":true,\"watch_file\":true,\"reload_hotkey\":true,\"toggle_hotkey\":true,\"log_on\":true}" +
            "]}"));
        Assert.IsNotNull(ipcWithWatch);
        Assert.AreEqual(2, ipcWithWatch!.Modules.Length);
        Assert.AreEqual(false, ipcWithWatch.Modules[0].WatchFile);
        Assert.AreEqual(false, ipcWithWatch.Modules[0].ReloadHotkey);
        Assert.AreEqual(false, ipcWithWatch.Modules[0].ToggleHotkey);
        Assert.AreEqual(false, ipcWithWatch.Modules[0].LogOn);
        Assert.AreEqual(true, ipcWithWatch.Modules[1].WatchFile);
        Assert.AreEqual(true, ipcWithWatch.Modules[1].ReloadHotkey);
        Assert.AreEqual(true, ipcWithWatch.Modules[1].LogOn);

        // Legacy engine omitting the new fields parses them as null
        var ipcLegacy = EngineIpcClient.ParseResponse(
            "{\"v\":1,\"ok\":true,\"cmd\":\"status\",\"pid\":4242,\"session\":\"4242-0001\",\"modules\":[{\"name\":\"240Hz\",\"status\":1,\"committed\":true,\"active\":true}]}"u8);
        Assert.IsNotNull(ipcLegacy);
        Assert.IsNull(ipcLegacy!.Modules[0].WatchFile);
        Assert.IsNull(ipcLegacy.Modules[0].ReloadHotkey);
        Assert.IsNull(ipcLegacy.Modules[0].LogOn);

        // 2) LiveReloadFeedback: running + all HotReload=1 -> AutoReload
        var d = new Draft();
        Assert.IsNull(LiveReloadFeedback.DescribeDisabledControls(d));
        d.Set(d.Values[("240Hz", "DriveTorque")], 1.25m);
        var autoRep = LiveReloadFeedback.EvaluateDraftSave(d, d.Changes.ToArray(), isRunning: true, overrideLocked: false, engineNotice: null, liveStatus: null, v => v.F.Key);
        Assert.AreEqual(SaveEffectTone.AutoReload, autoRep.Tone);
        StringAssert.Contains(autoRep.SaveHeadline, "自动热重载");

        // 3) Exact Issue #48 scenario: HotReload=0 & Hotkeys=0 (simulated via live IPC status) -> ManualRequired, warns in-game Ctrl+F9 is off
        var issue48Rep = LiveReloadFeedback.EvaluateDraftSave(d, d.Changes.ToArray(), isRunning: true, overrideLocked: false, engineNotice: null, liveStatus: ipcWithWatch, v => v.F.Key);
        Assert.AreEqual(SaveEffectTone.ManualRequired, issue48Rep.Tone);
        StringAssert.Contains(issue48Rep.DialogBody, "游戏内 Ctrl+F9 已关闭");
        StringAssert.Contains(issue48Rep.SaveHeadline, "未自动热重载");
        Assert.IsFalse(issue48Rep.SaveHeadline.Contains("当场热重载生效"), "Must not claim live hot-reload when disabled");

        // 4) Chicken-and-egg: HotReload changed 0 -> 1 while running (live IPC still watch_file=false) -> ManualRequired with activation note
        d.Set(d.Values[("240Hz", "HotReload")], 1m);
        var chickenRep = LiveReloadFeedback.EvaluateDraftSave(d, d.Changes.ToArray(), isRunning: true, overrideLocked: false, engineNotice: null, liveStatus: ipcWithWatch, v => v.F.Key);
        Assert.AreEqual(SaveEffectTone.ManualRequired, chickenRep.Tone);
        StringAssert.Contains(chickenRep.DialogBody, "刚重新开启自动热重载");

        // 5) Mixed: 240Hz watch_file=false + SR_Tweaks watch_file=true -> PartialManual
        d.Set(d.Values[("SR_Tweaks", "FuelMultiplier")], 0.5m);
        var mixedRep = LiveReloadFeedback.EvaluateDraftSave(d, d.Changes.ToArray(), isRunning: true, overrideLocked: false, engineNotice: null, liveStatus: ipcWithWatch, v => v.F.Key);
        Assert.AreEqual(SaveEffectTone.PartialManual, mixedRep.Tone);
        StringAssert.Contains(mixedRep.DialogBody, "SR_Tweaks");
        StringAssert.Contains(mixedRep.DialogBody, "240Hz");

        // 6) Restart-only change -> RestartOnly (never says "其余当场热重载")
        var dRestart = new Draft();
        dRestart.Set(dRestart.Values[("240Hz", "HistoryLimitMiB")], 128m);
        var restartRep = LiveReloadFeedback.EvaluateDraftSave(dRestart, dRestart.Changes.ToArray(), isRunning: true, overrideLocked: false, engineNotice: null, liveStatus: null, v => v.F.Key);
        Assert.AreEqual(SaveEffectTone.RestartOnly, restartRep.Tone);
        Assert.IsFalse(restartRep.DialogBody.Contains("其余"));

        // 7) Rescue mode overrideLocked=true while running -> RescueDeferred (never contradicts with hot-reload claim)
        var rescueRep = LiveReloadFeedback.EvaluateDraftSave(d, d.Changes.ToArray(), isRunning: true, overrideLocked: true, engineNotice: null, liveStatus: null, v => v.F.Key);
        Assert.AreEqual(SaveEffectTone.RescueDeferred, rescueRep.Tone);
        StringAssert.Contains(rescueRep.SaveHeadline, "解除 [666] 救援后生效");

        // 8) ConfigTransfer: rescue + running -> RescueDeferred; comment rewrite -> Offline; HotReload=0 -> ManualRequired
        var dummyPlan = new SavePlan("C:\\dummy", "", [new Replacement("240Hz.ini", [], [])]);
        Assert.AreEqual(SaveEffectTone.RescueDeferred,
            LiveReloadFeedback.EvaluateFileTransfer(d, dummyPlan, isRunning: true, overrideLocked: true, engineNotice: null, isCommentRewrite: false, liveStatus: null).Tone);
        Assert.AreEqual(SaveEffectTone.Offline,
            LiveReloadFeedback.EvaluateFileTransfer(d, dummyPlan, isRunning: true, overrideLocked: false, engineNotice: null, isCommentRewrite: true, liveStatus: null).Tone);
        Assert.AreEqual(SaveEffectTone.ManualRequired,
            LiveReloadFeedback.EvaluateFileTransfer(d, dummyPlan, isRunning: true, overrideLocked: false, engineNotice: null, isCommentRewrite: false, liveStatus: ipcWithWatch).Tone);

        // 9) DescribeDisabledControls detects HotReload / Hotkeys / Log turned off
        var dCtrl = new Draft();
        dCtrl.Set(dCtrl.Values[("240Hz", "HotReload")], 0m);
        dCtrl.Set(dCtrl.Values[("SR_Coop", "Log")], 0m);
        string? desc = LiveReloadFeedback.DescribeDisabledControls(dCtrl);
        Assert.IsNotNull(desc);
        StringAssert.Contains(desc!, "240Hz");
        StringAssert.Contains(desc!, "SR_Coop");
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("ConfigUI")]
    [TestCategory("Layer3")]
    [Timeout(60_000)]
    public void Issue49HighHzNormalizationAndClearCopyCheck()
    {
        UnattendedGuard.RunWpf("Issue49HighHzNormalizationAndClearCopyCheck", TimeSpan.FromSeconds(45), win =>
        {
            win.VerifyIssue49HighHzNormalizationAndCopy();
        });
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("ConfigUI")]
    [TestCategory("Layer3")]
    [Timeout(60_000)]
    public void Issue48BulkTogglePreservesControlsAndSpecialItemsCheck()
    {
        UnattendedGuard.RunWpf("Issue48BulkTogglePreservesControlsAndSpecialItemsCheck", TimeSpan.FromSeconds(45), win =>
        {
            win.VerifyIssue48BulkToggleAndControls();
        });
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("ConfigUI")]
    [TestCategory("Layer3")]
    [Timeout(60_000)]
    public void Issue50SavePathPersistenceAndBusyRecoveryCheck()
    {
        UnattendedGuard.RunWpf("Issue50SavePathPersistenceAndBusyRecoveryCheck", TimeSpan.FromSeconds(45), win =>
        {
            win.VerifyIssue50SavePathAndBusyStates();
        });
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("ConfigUI")]
    [TestCategory("Layer3")]
    [Timeout(60_000)]
    public void Layer3InlineEditorSimpleBrowseAndNavigationRelaxationCheck()
    {
        UnattendedGuard.RunWpf("Layer3InlineEditorSimpleBrowseAndNavigationRelaxationCheck", TimeSpan.FromSeconds(45), win =>
        {
            win.VerifyLayer3UiRelaxation();
        });
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [TestCategory("ConfigUI")]
    [TestCategory("Layer3")]
    [Timeout(60_000)]
    public async Task Layer3RescuePipelineSkipAndDirectoryLogPackageCheck()
    {
        var temp = Directory.CreateTempSubdirectory("sr-l3-rescue-");
        try
        {
            string bin = temp.FullName;
            string cfg = PluginTools.ConfigFixture(bin, ResolveEngineFixture(), true);
            var catalog = Catalog.Load();
            var opening = new Dictionary<string, string?>();
            foreach (var schema in catalog.Files.Values)
            {
                using var stream = typeof(PluginTools).Assembly.GetManifestResourceStream(
                    Path.GetFileNameWithoutExtension(schema.Name) + ".default.ini")!;
                string path = Path.Combine(cfg, schema.Name);
                using (var f = File.Create(path)) stream.CopyTo(f);
                opening[schema.Name] = new IniSnapshot(path, schema).Fingerprint;
            }

            // 1) #38 Baseline: hot-reloaded INI (mtime >= start) is allowed with advisory note, not blocked in Stop
            long start = DateTime.UtcNow.AddMinutes(-2).ToFileTimeUtc();
            var layout = PluginTools.ResolveLayout(bin);
            File.WriteAllBytes(Path.Combine(bin, layout.Runtime, $"launch-{start:X16}-0000002A.attempt"), []);
            string session = PluginTools.LaunchKey(42, start);
            string latestDir = Directory.CreateDirectory(Path.Combine(bin, layout.Logs, "latest")).FullName;
            string logPath = Path.Combine(latestDir, "plugin_conflicts.jsonl");
            var (build, identity) = PluginTools.ReadEngineBuildAndIdentityForTest(bin);
            string Row(string kind, string detail, int value = 0) => System.Text.Json.JsonSerializer.Serialize(new
            {
                session, build, pid = 42, @event = kind, detail, value
            });
            File.WriteAllLines(logPath, [
                Row("start", ""), Row("engine_path", layout.Engine!), Row("engine_identity", identity),
                ..catalog.Files.Keys.Select(x => Row("initialized", x)),
                Row("policy", "personal"), Row("settings", "personal", 7), Row("ready", "", catalog.Files.Count)
            ]);
            // Set INI mtime newer than launch start to simulate hot-reloaded config
            foreach (var schema in catalog.Files.Values)
                File.SetLastWriteTimeUtc(Path.Combine(cfg, schema.Name), DateTime.UtcNow);
            var health = PluginTools.Health(bin, opening);
            Assert.IsNotNull(health.Candidate, "Hot-reloaded INI (mtime >= start) must still yield a valid baseline candidate: " + health.Report);
            StringAssert.Contains(health.Report, "热重载");
            var registered = PluginTools.Health(bin, opening, health.Candidate, "单机驾驶");
            StringAssert.Contains(registered.Report, "已保存");

            // 2) #38 Rescue skip scene + direct cautious start (no prior PreserveScene required)
            PluginTools.ChangeOverride(bin, false, allowRunning: true, skipScene: true, initialPolicy: "cautious");
            var afterSkip = PluginTools.InspectRescue(bin);
            Assert.IsTrue(afterSkip.Locked && afterSkip.Last!.Case.Policy == "cautious",
                "Rescue should enter cautious mode directly when skipping scene preservation");

            // 3) #38 PreserveScene works while rescue is locked (active rescue new scene snapshot)
            var activeScene = PluginTools.PreserveScene(bin, afterSkip.Token, allowRunning: true);
            Assert.IsTrue(activeScene.Ready, "PreserveScene must succeed during active rescue instead of failing on view.Locked");

            // 4) #38 Modes.SwitchMode is not blocked after personal INI is edited during rescue
            File.AppendAllText(Path.Combine(cfg, "240Hz.ini"), "\r\n; personal edit during rescue\r\n");
            var opts = PluginTools.PreviewModes(bin, afterSkip, out _);
            var toStd = opts.Single(o => o.Policy == "standard");
            PluginTools.SwitchMode(bin, afterSkip.Token, toStd, allowRunning: true);
            var afterSwitch = PluginTools.InspectRescue(bin);
            Assert.AreEqual("standard", afterSwitch.Last!.Case.Policy);

            // 5) #38 FollowUp works after exiting rescue, allows long notes (>400 chars), and correction can change symptom
            PluginTools.ChangeOverride(bin, true, allowRunning: true);
            var afterExit = PluginTools.InspectRescue(bin);
            Assert.IsFalse(afterExit.Locked);
            var postInterview = PluginTools.InterviewFor(bin);
            string longNote = new string('测', 600);
            string savedVisit = PluginTools.SaveVisit(bin, postInterview, "画面", "没变化", "长场景描述", "单人", 2, 1, longNote, false);
            StringAssert.Contains(savedVisit, "长场景描述");
            var withHistory = PluginTools.InterviewFor(bin);
            Assert.AreEqual(1, withHistory.History.Length);
            Assert.AreEqual("画面", withHistory.History[0].Result.Action);
            Assert.AreEqual(longNote, withHistory.History[0].Result.Actual);
            string corrected = PluginTools.SaveVisit(bin, withHistory, "操控", "正常了", "修改后的场景", "单人", 2, 0, longNote, false, correction: withHistory.History[0]);
            StringAssert.Contains(corrected, "修改后的场景");
            StringAssert.Contains(corrected, "正常了");
            var afterCorrect = PluginTools.InterviewFor(bin);
            Assert.AreEqual("操控", afterCorrect.History[^1].Result.Action);

            // 6) #38 Log packaging works on any directory containing logs without SnowRunner.exe
            string looseDir = Directory.CreateDirectory(Path.Combine(temp.FullName, "loose_logs")).FullName;
            string looseLogs = Directory.CreateDirectory(Path.Combine(looseDir, "SR_Plugin", "Logs", "latest")).FullName;
            File.WriteAllText(Path.Combine(looseLogs, "boot.log"), "loose boot log\n");
            File.WriteAllText(Path.Combine(looseDir, "custom.log"), "root custom log\n");
            string zipOut = Directory.CreateDirectory(Path.Combine(temp.FullName, "zip_out")).FullName;
            var collected = await PluginTools.CollectStructured(looseDir, zipOut);
            Assert.IsNotNull(collected.ArchivePath);
            Assert.IsTrue(File.Exists(collected.ArchivePath!));
            using var zip = System.IO.Compression.ZipFile.OpenRead(collected.ArchivePath!);
            Assert.IsTrue(zip.Entries.Any(e => e.FullName.EndsWith("boot.log", StringComparison.OrdinalIgnoreCase)));
            Assert.IsTrue(zip.Entries.Any(e => e.FullName.EndsWith("custom.log", StringComparison.OrdinalIgnoreCase)));
        }
        finally
        {
            try { temp.Delete(true); } catch { }
        }
    }
}

public partial class EraWindow
{
    internal void VerifyLayer3UiRelaxation()
    {
        static void Require(bool ok, string msg)
        {
            if (!ok) throw new InvalidOperationException("Layer3 check failed: " + msg);
        }
        void Click(System.Windows.Controls.Button b)
        {
            Require(b.IsVisible && b.IsEnabled, "button not clickable: " + b.Content);
            b.RaiseEvent(new System.Windows.RoutedEventArgs(System.Windows.Controls.Button.ClickEvent));
            UpdateLayout();
        }

        // 1) Window MinWidth/MinHeight relaxed & per-monitor DPI scaling
        Require(MinWidth == 760 && MinHeight == 520, $"MinWidth/MinHeight should be 760x520, got {MinWidth}x{MinHeight}");
        var dpi150 = ScaleMonitorWorkArea(0, 0, 3840, 2100, 144, 144);
        var dpi100 = ScaleMonitorWorkArea(3840, 0, 5760, 1040, 96, 96);
        Require(Math.Abs(dpi150.Width - 2560) < 0.1 && Math.Abs(dpi100.Width - 1920) < 0.1,
            "ScaleMonitorWorkArea computes per-monitor DPI independently");

        // 2) Domain 1: Inline NumberEditor does not hijack ActiveScope; external action commits & does not swallow clicks
        navIndex = 2; // [101]
        detailed = false;
        ClearCommonFilters();
        ClearDetailFilters();
        Refresh();
        UpdateLayout();
        var quickRow = rows.First(r => r.Page == 0 && r.Quick != null);
        var rowBorder = StageContent.Children.OfType<System.Windows.Controls.Border>().Single(b => ReferenceEquals(b.Tag, quickRow));
        var customBtn = RowButtons(rowBorder).Single(b => ReferenceEquals(b.Tag, quickRow.Quick));
        Click(customBtn);
        Require(editor != null && numberInput != null && ActiveScope == null,
            "NumberEditor opens without locking ActiveScope");
        decimal originalQuick = quickRow.Quick!.Current;
        decimal newQuick = quickRow.Quick.F.Options.Values.First(v => v != originalQuick);
        numberInput!.Text = NumberText(newQuick);
        // Click another row's switch directly without closing editor first
        var otherRow = rows.First(r => r.Page == 0 && r != quickRow);
        bool otherBefore = otherRow.On;
        var otherBorder = StageContent.Children.OfType<System.Windows.Controls.Border>().Single(b => ReferenceEquals(b.Tag, otherRow));
        var otherSwitchBtn = RowButtons(otherBorder).Single(b => ReferenceEquals(b.Tag, otherRow.Switch));
        Click(otherSwitchBtn);
        Require(editor == null && quickRow.Quick.Current == newQuick && otherRow.On != otherBefore,
            "External click auto-commits NumberEditor and executes target button without swallowing click");
        DoReset();

        // 3) Domain 2: Simple view allows tuning presets & custom when switch is OFF
        if (quickRow.On) ToggleRow(quickRow);
        Refresh();
        UpdateLayout();
        Require(!quickRow.On, "quickRow turned OFF");
        rowBorder = StageContent.Children.OfType<System.Windows.Controls.Border>().Single(b => ReferenceEquals(b.Tag, quickRow));
        var presetBtn = RowButtons(rowBorder).First(b => b.Tag is decimal d && d != quickRow.Quick!.Current);
        decimal targetPreset = (decimal)presetBtn.Tag;
        Require(presetBtn.IsEnabled, "Simple view preset button stays enabled when switch is OFF");
        Click(presetBtn);
        Require(quickRow.Quick!.Current == targetPreset && !quickRow.On,
            "Simple view preset updates value while switch remains OFF");
        DoReset();

        // 4) Domain 2: Top ViewModeSwitch toggles Simple <-> Detailed directly without opening Settings
        Require(!SettingsPanel.IsVisible && !detailed, "start in simple config view");
        Click(ViewModeSwitch);
        Require(detailed && !SettingsPanel.IsVisible && ViewModeSwitch.Content.ToString()!.Contains("详细"),
            "Top ViewModeSwitch switches to detailed view directly");
        Click(ViewModeSwitch);
        Require(!detailed && !SettingsPanel.IsVisible && ViewModeSwitch.Content.ToString()!.Contains("简洁"),
            "Top ViewModeSwitch switches back to simple view directly");

        // 5) Domain 2: Filters combine without clearing search or kicking out of category, and fold button stays available
        navIndex = 2;
        Refresh();
        UpdateLayout();
        Click(FilterBar.Children.OfType<System.Windows.Controls.Button>().Single(b => Equals(b.Tag, "quick")));
        Click(FilterBar.Children.OfType<System.Windows.Controls.Button>().Single(b => Equals(b.Tag, "changed")));
        Require(quickOnly && onlyChanged && navIndex == 2, "quickOnly and onlyChanged combine and keep current category");
        Click(FilterBar.Children.OfType<System.Windows.Controls.Button>().Single(b => Equals(b.Tag, "clear")));
        Require(!quickOnly && !onlyChanged, "clear chip resets combined filters");

        // Detailed view keeps fold button while filtering
        Click(ViewModeSwitch);
        CmdInput.Text = "动力";
        ApplyLiveFilterNow();
        UpdateLayout();
        Require(FilterBar.Children.OfType<System.Windows.Controls.Button>().Any(b => Equals(b.Tag, "fold")),
            "Detailed view retains fold chip during filtering");
        ClearCmd();
        Click(ViewModeSwitch);

        // 6) Domain 2: Home [000] live search switches to [100] & decimal shortcut command works
        navIndex = 0;
        Refresh();
        UpdateLayout();
        CmdInput.Text = "无敌";
        ApplyLiveFilterNow();
        UpdateLayout();
        Require(navIndex == 1 && StageContent.Children.OfType<System.Windows.FrameworkElement>().Any(e => e.Tag is Row { Switch.F.Key: "Damage" }),
            "Typing search keyword on Home [000] filters live");
        ClearCmd();
        var torqueVal = draft.Values[("240Hz", "DriveTorque")];
        CmdInput.Text = "01 1.75";
        Require(IsCommandText("01 1.75"), "Decimal shortcut command recognized");
        RunCommand();
        Require(torqueVal.Current == 1.75m, "Decimal shortcut command applies exact value");
        DoReset();

        // 7) Domain 2: [恢复原配置] stays visible after manually re-enabling 1 item; sidebar shows <5 extra items & keeps openCategories on fold
        navIndex = 0;
        Refresh();
        UpdateLayout();
        Click(FindHomeSubButton("mod-feat-off:240Hz")!);
        var oneHzRow = ModuleFeatureRows("240Hz").First();
        ToggleRow(oneHzRow);
        Refresh();
        UpdateLayout();
        Require(FindHomeSubButton("mod-feat-restore:240Hz") != null,
            "[恢复原配置] remains visible even after manually turning 1 item back ON");
        DoReset();

        openCategories.Add(0);
        Refresh();
        UpdateLayout();
        var smallRow = rows.First(r => r.Page == 0 && !r.HasBranch);
        Require(RowButtons(NavList).Any(b => ReferenceEquals(b.Tag, smallRow)),
            "Simple sidebar includes rows with fewer than 5 extra parameters");
        Click(FoldDirectory);
        Click(FoldDirectory);
        Require(openCategories.Contains(0), "Folding and unfolding directory preserves openCategories");

        // 8) Domain 3: Direct Settings <-> Monitor switching keeps both switches visible
        ToggleSettings();
        UpdateLayout();
        Require(SettingsPanel.IsVisible && MonitorSwitch.IsVisible, "MonitorSwitch stays visible in Settings");
        Click(MonitorSwitch);
        Require(Monitoring && !SettingsPanel.IsVisible && SettingsSwitch.IsVisible,
            "Clicking MonitorSwitch in Settings jumps directly to Monitor and keeps SettingsSwitch visible");
        Click(SettingsSwitch);
        Require(SettingsPanel.IsVisible && !Monitoring,
            "Clicking SettingsSwitch in Monitor jumps directly back to Settings");
        ToggleSettings();

        // 9) Domain 5: EraHandoffWindow is resizable and log history retains >60 entries with exportable text
        var handoff = new EraHandoffWindow("长报告内容", "缩放测试");
        Require(handoff.ResizeMode == System.Windows.ResizeMode.CanResizeWithGrip && handoff.SizeToContent == System.Windows.SizeToContent.Manual,
            "EraHandoffWindow allows free resizing");
        for (int i = 0; i < 80; i++) LogOp("测试", $"记录 #{i}", CBlue);
        Require(OpLog.Children.Count >= 80 && FormatOpLogsText().Contains("记录 #0") && FormatOpLogsText().Contains("记录 #79"),
            "OpLog keeps more than 60 entries and formats text for copy/export");
    }

    internal void VerifyIssue50SavePathAndBusyStates()
    {
        static void Require(bool ok, string msg)
        {
            if (!ok) throw new InvalidOperationException("Issue50 UI check failed: " + msg);
        }

        // 1) Local save paths persist in both OpLog and SettingsLastSavedBar across page switches, report overwrites, and language switches
        ToggleSettings();
        UpdateLayout();
        Require(SettingsPanel.IsVisible, "entered SettingsPanel");
        Require(!SettingsLastSavedBar.IsVisible, "SettingsLastSavedBar hidden before any local save");

        string zipPath = @"D:\TestFeedback\SR_Logs_20261229_213000.zip";
        RecordLocalSave(T("打包日志"), T("日志压缩包已保存在本地（未上传）"), zipPath, "#C4B4F0");
        ShowSettingsDecor(SettingsDecorKind.LogsDone, T("保存位置：{0}", zipPath), lockBanner: true);
        UpdateLayout();
        Require(SettingsLastSavedBar.IsVisible && SettingsLastSavedPath.Text == zipPath,
            "SettingsLastSavedBar displays packed log ZIP path");
        Require(FormatOpLogsText().Contains(zipPath) && FormatOpLogsText().Contains("打包日志"),
            "OpLog retains packed log ZIP path");

        // Switch out to Config -> Monitor -> Settings
        ToggleSettings();
        UpdateLayout();
        Require(!SettingsPanel.IsVisible && FormatOpLogsText().Contains(zipPath),
            "Config Terminal info bar retains saved path after leaving Settings");
        SetMonitorPage(true);
        UpdateLayout();
        SetMonitorPage(false);
        ToggleSettings();
        UpdateLayout();
        Require(SettingsLastSavedBar.IsVisible && SettingsLastSavedPath.Text == zipPath,
            "SettingsLastSavedBar survives switching out to Config/Monitor and returning");

        // Overwriting SettingsReport (e.g. clicking SendLogs / Help) must not erase SettingsLastSavedBar or OpLog
        Report(T("已请求浏览器打开反馈页"), "https://github.com/example/issues");
        ShowSettingsHelp();
        UpdateLayout();
        Require(SettingsLastSavedBar.IsVisible && SettingsLastSavedPath.Text == zipPath,
            "SettingsLastSavedBar survives Report() and ShowSettingsHelp()");

        // Second local save updates bar while OpLog retains history of both
        string exportDir = @"D:\TestExport\SRConfig-20261229";
        RecordLocalSave(T("导出配置"), T("当前游戏 INI 已按原字节导出"), exportDir, CBlue);
        UpdateLayout();
        Require(SettingsLastSavedPath.Text == exportDir &&
            FormatOpLogsText().Contains(zipPath) && FormatOpLogsText().Contains(exportDir),
            "Multiple local saves accumulate in OpLog while SettingsLastSavedBar tracks latest");

        // Language switch preserves path in SettingsLastSavedBar
        string prevLang = L10n.Preference;
        try
        {
            L10n.SetPreference(L10n.EnCode, persist: false);
            ApplyLanguageRefresh();
            UpdateLayout();
            Require(SettingsLastSavedBar.IsVisible && SettingsLastSavedPath.Text == exportDir,
                "SettingsLastSavedBar preserves path across language switch");
        }
        finally
        {
            L10n.SetPreference(prevLang, persist: false);
            ApplyLanguageRefresh();
            UpdateLayout();
        }

        // 2) Busy visual never gets permanently stuck on cancel / reset / tab switch
        StartSettingsBusyVisual(T("正在提交程序变更，请勿启动游戏…"));
        UpdateLayout();
        Require(currentSettingsDecor == SettingsDecorKind.Busy && SettingsStatePill.Text.Contains("处理中"),
            "StartSettingsBusyVisual enters Busy decor & pill");

        StopSettingsBusyVisual(resetBusyDecor: true);
        UpdateLayout();
        Require(currentSettingsDecor != SettingsDecorKind.Busy && !SettingsStatePill.Text.Contains("处理中"),
            "StopSettingsBusyVisual(resetBusyDecor: true) exits Busy decor & pill");

        // Switching out while Busy decor was left locked must recover on return
        StartSettingsBusyVisual(T("正在重新安装插件组件，请勿启动游戏…"));
        UpdateLayout();
        ToggleSettings();
        UpdateLayout();
        ToggleSettings();
        UpdateLayout();
        Require(currentSettingsDecor != SettingsDecorKind.Busy && !SettingsStatePill.Text.Contains("处理中"),
            "Leaving and re-entering SettingsPanel recovers from stuck Busy decor");

        // 3) ExtractSavedZipPath extracts full zip path from multi-line output
        string extracted = ExtractSavedZipPath("ok\n输出 ZIP：E:\\Logs\\SR_Logs_demo.zip\ndone", @"E:\Fallback");
        Require(extracted == @"E:\Logs\SR_Logs_demo.zip", "ExtractSavedZipPath parses zip path: " + extracted);
        Require(ExtractSavedZipPath("no zip here", @"E:\Fallback") == @"E:\Fallback",
            "ExtractSavedZipPath falls back cleanly");

        // 4) SetPluginDetected reflects PrimaryMaintenance (Reinstall / Restore) even when detected==true
        var temp = Directory.CreateTempSubdirectory("sr-issue50-maint-");
        string? prevBin = gameBin;
        try
        {
            string bin = temp.FullName;
            string runtime = Directory.CreateDirectory(Path.Combine(bin, "SR_Plugin", "Runtime")).FullName;
            File.WriteAllBytes(Path.Combine(bin, "SnowRunner.exe"), [0x4D, 0x5A]);
            File.WriteAllText(Path.Combine(runtime, "layout.json"), "{}");
            File.WriteAllText(Path.Combine(runtime, "removed.json"), "{}");
            gameBin = bin;
            SetPluginDetected(true);
            Require(InstallPlugin.Content?.ToString() == T("[重新安装]"),
                "Uninstalled dir with removed.json shows [重新安装], actual: " + InstallPlugin.Content);

            File.Delete(Path.Combine(runtime, "removed.json"));
            File.WriteAllBytes(Path.Combine(runtime, "SR_Engine.disabled"), [1, 2, 3]);
            SetPluginDetected(true);
            Require(InstallPlugin.Content?.ToString() == T("[恢复引擎]"),
                "Withdrawn dir with SR_Engine.disabled shows [恢复引擎], actual: " + InstallPlugin.Content);

            File.Delete(Path.Combine(runtime, "SR_Engine.disabled"));
            SetPluginDetected(true);
            Require(InstallPlugin.Content?.ToString() == T("[更新插件]") && RepairPlugin.Visibility == System.Windows.Visibility.Visible,
                "Healthy installed dir with layout.json keeps [更新插件] and RepairPlugin visible, actual: " + InstallPlugin.Content);
        }
        finally
        {
            gameBin = prevBin;
            SetPluginDetected(true);
            try { temp.Delete(true); } catch { }
        }
        ToggleSettings();
    }

    internal void VerifyIssue48BulkToggleAndControls()
    {
        static void Require(bool ok, string msg)
        {
            if (!ok) throw new InvalidOperationException("Issue48 UI check failed: " + msg);
        }

        void Click(System.Windows.Controls.Button b)
        {
            Require(b.IsVisible && b.IsEnabled, "button not clickable: " + b.Content);
            b.RaiseEvent(new System.Windows.RoutedEventArgs(System.Windows.Controls.Button.ClickEvent));
            UpdateLayout();
        }

        void AssertControlsIntact(string stage)
        {
            foreach (string sec in new[] { "240Hz", "SR_Tweaks", "SR_Coop" })
            {
                Require(draft.Values[(sec, "Enabled")].Current == 1m, $"{stage}: {sec}.Enabled must stay 1");
                Require(draft.Values[(sec, "Log")].Current == 1m, $"{stage}: {sec}.Log must stay 1");
                Require(draft.Values[(sec, "HotReload")].Current == 1m, $"{stage}: {sec}.HotReload must stay 1");
                Require(draft.Values[(sec, "Hotkeys")].Current == 1m, $"{stage}: {sec}.Hotkeys must stay 1");
            }
        }

        void AssertSpecialUnchanged(string stage, decimal expected)
        {
            foreach (var r in rows.Where(r => r.Page == SpecialPage))
                Require(r.Switch.Current == expected, $"{stage}: [108] {r.Switch.F.Key} expected {expected}, got {r.Switch.Current}");
        }

        // 1) Home [000] per-module [关闭全部] & [开启全部] never touch [109] controls or [108] special items
        navIndex = 0;
        Refresh();
        UpdateLayout();
        foreach (string sec in new[] { "240Hz", "SR_Tweaks", "SR_Coop" })
        {
            Click(FindHomeSubButton($"mod-feat-off:{sec}")!);
            Require(ModuleFeatureRows(sec).All(r => !r.On), $"mod-feat-off:{sec} closes all normal features");
        }
        AssertControlsIntact("after home mod-feat-off all 3 modules");
        AssertSpecialUnchanged("after home mod-feat-off", 0m);

        Click(FindHomeSubButton("mod-feat-on:SR_Tweaks")!);
        AssertControlsIntact("after home mod-feat-on SR_Tweaks");
        AssertSpecialUnchanged("after home mod-feat-on SR_Tweaks (must not enable [108])", 0m);
        DoReset();

        // 2) Sidebar [100] bulk switch starts [开], toggles only [101..107], leaves [108] and [109] intact; [109] has no bulk switch
        var allCatSw = RowButtons(NavList).Single(b => Equals(b.Tag, "cat-sw:-1"));
        Require((string)allCatSw.Content == "[开]", "[100] bulk switch starts [开]");
        Require(!RowButtons(NavList).Any(b => Equals(b.Tag, $"cat-sw:{ModulePage}")), "[109] must not have a category bulk switch");
        Require(RowButtons(NavList).Any(b => Equals(b.Tag, $"cat-sw:{SpecialPage}")), "[108] keeps its own category switch");

        Click(allCatSw);
        Require(rows.Where(r => r.Page is >= 0 and < SpecialPage).All(r => !r.On), "[100] off turns off all normal features");
        AssertControlsIntact("after [100] bulk off");
        AssertSpecialUnchanged("after [100] bulk off", 0m);

        allCatSw = RowButtons(NavList).Single(b => Equals(b.Tag, "cat-sw:-1"));
        Click(allCatSw);
        Require(rows.Where(r => r.Page is >= 0 and < SpecialPage).All(r => r.On), "[100] restore turns normal features back on");
        AssertControlsIntact("after [100] bulk restore");
        AssertSpecialUnchanged("after [100] bulk restore", 0m);
        DoReset();

        // 3) Middle pane [全选当前] on [100] selects only [101..107]; [109] has no checkboxes; on [108] [全选当前] selects [108]
        navIndex = 1; // [100]
        Refresh();
        UpdateLayout();
        var selAllChip = FilterBar.Children.OfType<System.Windows.Controls.Button>().Single(b => Equals(b.Tag, "select-all"));
        Click(selAllChip);
        Require(selectedRowIds.Count > 0, "[100] select-all picks normal rows");
        Require(selectedRowIds.All(id => rows.Single(r => r.Id == id).Page is >= 0 and < SpecialPage),
            "[100] select-all excludes both [108] special and [109] control items");
        selectedRowIds.Clear();

        navIndex = ModulePage + 2; // [109]
        Refresh();
        UpdateLayout();
        Require(!FilterBar.Children.OfType<System.Windows.Controls.Button>().Any(b => Equals(b.Tag, "select-all")),
            "[109] page hides select-all chip");
        Require(!RowButtons(StageContent).Any(b => b.Tag is string s && s.StartsWith("sel:")),
            "[109] page rows have no batch checkboxes");

        navIndex = SpecialPage + 2; // [108]
        Refresh();
        UpdateLayout();
        var selSpecialChip = FilterBar.Children.OfType<System.Windows.Controls.Button>().Single(b => Equals(b.Tag, "select-all"));
        Click(selSpecialChip);
        Require(selectedRowIds.Count == rows.Count(r => r.Page == SpecialPage),
            "[108] page select-all selects all [108] special rows");
        selectedRowIds.Clear();

        // 4) Home [000] renders 控制提醒 when HotReload=0 and hides it when restored
        navIndex = 0;
        Refresh();
        UpdateLayout();
        string defaultHomeText = string.Concat(AllTexts(StageContent));
        Require(!defaultHomeText.Contains("控制提醒"), "Home hides 控制提醒 when all controls are ON");
        TryChange(draft.Values[("240Hz", "HotReload")], 0m);
        Refresh();
        UpdateLayout();
        string warnHomeText = string.Concat(AllTexts(StageContent));
        Require(warnHomeText.Contains("控制提醒") && warnHomeText.Contains("240Hz"),
            "Home shows 控制提醒 when HotReload is OFF");
        DoReset();
    }

    internal void VerifyIssue49HighHzNormalizationAndCopy()
    {
        static void Require(bool ok, string msg)
        {
            if (!ok) throw new InvalidOperationException("Issue49 UI check failed: " + msg);
        }

        // 1) Drive & high-Hz normalization classification + unambiguous bilingual titles
        var driveRow = rows.Single(r => r.Switch.Schema.Section == "240Hz" && r.Switch.F.Key == "Drive");
        var launchRow = rows.Single(r => r.Switch.Schema.Section == "240Hz" && r.Switch.F.Key == "Launch");
        var coreRow = rows.Single(r => r.Switch.Schema.Section == "240Hz" && r.Switch.F.Key == "Core");
        var damageRow = rows.Single(r => r.Switch.Schema.Section == "SR_Tweaks" && r.Switch.F.Key == "Damage");
        var iceLoadRow = rows.Single(r => r.Switch.Schema.Section == "240Hz" && r.Switch.F.Key == "IceLoadAssist");
        var tiltStallRow = rows.Single(r => r.Switch.Schema.Section == "SR_Tweaks" && r.Switch.F.Key == "TiltEngineStall");
        var cockpitRow = rows.Single(r => r.Switch.Schema.Section == "SR_Tweaks" && r.Switch.F.Key == "CockpitSpeedShiftFix");

        Require(driveRow.Card.Title == "动力极速归一化" && driveRow.Card.EnglishTitle == "High-Hz Drive Normalization",
            $"Drive title mismatch: zh={driveRow.Card.Title}, en={driveRow.Card.EnglishTitle}");
        Require(iceLoadRow.Card.Title == "薄冰压碎判定补正" && damageRow.Card.Title == "碰撞伤害倍率调节" &&
            tiltStallRow.Card.Title == "侧翻熄火角度放宽" && cockpitRow.Card.Title == "驾驶室视角防拉扯",
            "Renamed anti-misleading card titles mismatch");

        Require(IsHighHzNormalizationBase(driveRow.Switch.F), "Drive must be marked as high-Hz normalization base");
        Require(!IsHighHzNormalizationBase(launchRow.Switch.F), "Launch is standalone and not high-Hz normalization base");
        Require(!IsHighHzNormalizationBase(coreRow.Switch.F), "Core itself is not a normalization child");
        Require(!IsHighHzNormalizationBase(damageRow.Switch.F), "SR_Tweaks items are not high-Hz normalization base");

        // 2) HighHzNormalizationOffWarning tracks PhysicsHz, Core, and switch state live without locking edits
        Require(HighHzNormalizationOffWarning(driveRow.Switch.F) == null, "No warning when Drive=1");
        TryChange(driveRow.Switch, 0m);
        string? warn240 = HighHzNormalizationOffWarning(driveRow.Switch.F);
        Require(warn240 != null && warn240.Contains("240Hz") && warn240.Contains("4×"),
            "Drive=0 at 240Hz warns about 4x rocket acceleration: " + warn240);

        // Simple view displays badge + live warning inline and Info panel includes parent switch explanation for Quick rows
        navIndex = 2; // [101]
        detailed = false;
        ClearCommonFilters();
        Refresh();
        UpdateLayout();
        string simpleText = string.Concat(AllTexts(StageContent));
        Require(simpleText.Contains("高步频物理归一化") && simpleText.Contains("240Hz") && simpleText.Contains("4×"),
            "Simple view renders high-Hz badge and live Drive=0 warning");
        ShowInfo(driveRow, driveRow.Quick!);
        Require(InfoBody.Text.Contains("主开关") && InfoBody.Text.Contains("火箭加速") && InfoWarn.Text.Contains("240Hz"),
            "ShowInfo on quick child DriveTorque shows parent Drive role and live warning");

        // Detail view also renders badge + live warning and updates when PhysicsHz changes
        SelectView(true);
        UpdateLayout();
        string detail240 = string.Concat(AllTexts(StageContent));
        Require(detail240.Contains("高步频物理归一化") && detail240.Contains("4×"),
            "Detail view renders high-Hz badge and 4x warning");

        TryChange(draft.Values[("240Hz", "PhysicsHz")], 120m);
        Refresh();
        UpdateLayout();
        string? warn120 = HighHzNormalizationOffWarning(driveRow.Switch.F);
        Require(warn120 != null && warn120.Contains("120Hz") && warn120.Contains("2×"),
            "Drive=0 at 120Hz updates to 2x warning: " + warn120);
        string detail120 = string.Concat(AllTexts(StageContent));
        Require(detail120.Contains("120Hz") && detail120.Contains("2×"),
            "Detail view refreshes live when PhysicsHz changes from 240 to 120");

        TryChange(draft.Values[("240Hz", "PhysicsHz")], 60m);
        Require(HighHzNormalizationOffWarning(driveRow.Switch.F) == null, "No high-Hz warning at 60Hz");

        TryChange(draft.Values[("240Hz", "PhysicsHz")], 240m);
        TryChange(draft.Values[("240Hz", "Core")], 0m);
        Require(HighHzNormalizationOffWarning(driveRow.Switch.F) == null, "No high-Hz warning when Core=0");

        TryChange(draft.Values[("240Hz", "Core")], 1m);
        TryChange(draft.Values[("240Hz", "Brake")], 0m);
        string? brakeWarn = HighHzNormalizationOffWarning(draft.Values[("240Hz", "Brake")].F);
        Require(brakeWarn != null && brakeWarn.Contains("240Hz"),
            "Other high-Hz normalization switches warn when turned off at high Hz: " + brakeWarn);

        // 3) Legacy search terms still find renamed rows
        SelectView(false);
        DoReset();
        navIndex = 1;
        foreach (var (term, key) in new[] { ("火箭加速", "Drive"), ("撞车掉血", "Damage"), ("倾斜熄火", "TiltEngineStall") })
        {
            CmdInput.Text = term;
            ApplyLiveFilterNow();
            UpdateLayout();
            Require(StageContent.Children.OfType<System.Windows.FrameworkElement>().Any(e => e.Tag is Row r && r.Switch.F.Key == key),
                $"Search '{term}' must still match '{key}'");
        }
        ClearCmd();
        DoReset();
    }
}
