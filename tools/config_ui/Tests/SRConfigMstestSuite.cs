using System.IO;
using System.Runtime.InteropServices;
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
            // 1) Busy lease self-heal vs active lock vs non-empty guard
            string backups = Path.Combine(temp.FullName, "Backups");
            Directory.CreateDirectory(backups);
            string busy = Path.Combine(backups, "busy");
            File.WriteAllBytes(busy, []);
            Assert.IsFalse(PluginTools.IsBusyLeaseHeld(backups), "stale 0-byte busy must self-heal");
            Assert.IsFalse(File.Exists(busy), "stale busy must be deleted after probe");
            File.WriteAllBytes(busy, []);
            using (PluginTools.AcquireBusyLease(backups))
            {
                Assert.IsTrue(PluginTools.IsBusyLeaseHeld(backups), "active lease must report held");
                Assert.ThrowsException<IOException>(() => PluginTools.AcquireBusyLease(backups));
            }
            Assert.IsFalse(File.Exists(busy), "lease file must vanish on dispose");
            File.WriteAllBytes(busy, [42]);
            Assert.ThrowsException<IOException>(() => PluginTools.AcquireBusyLease(backups));
            File.Delete(busy);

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

                // Inner junction inside SR_Plugin must still be strictly rejected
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
                Assert.ThrowsException<IOException>(() => PluginTools.LayoutItem(innerLink, true));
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
