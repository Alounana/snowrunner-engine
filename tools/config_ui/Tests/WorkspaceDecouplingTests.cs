using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.VisualStudio.TestTools.UnitTesting;

[TestClass]
public sealed class WorkspaceDecouplingTests
{
    sealed class FakeWorkspaceHost : LiveWorkspaceHost
    {
        public Func<string[]>? OnFindGames { get; set; }
        public Func<string, Draft>? OnOpenLiveDraft { get; set; }
        public Func<string, ConfigCopy?, RescueView>? OnInspectRescue { get; set; }
        public Func<string?, string>? OnSendLiveReload { get; set; }
        public Func<string?, string>? OnSendLiveCapture { get; set; }
        public Func<string?, PluginTools.Observation>? OnPollMonitor { get; set; }
        public bool InMemoryMode { get; set; }

        public override bool UseInMemoryFallback => InMemoryMode;
        public override bool EnablePreferencePersistence => false;
        public override bool EnableBackgroundMonitor => true;
        public override bool EnableTheaterByDefault => false;
        public override bool EnableLiveDiskWorkflow => true;

        public override string[] FindGames() => OnFindGames != null ? OnFindGames() : [];
        public override Draft OpenLiveDraft(string bin) => OnOpenLiveDraft != null ? OnOpenLiveDraft(bin) : new Draft();
        public override RescueView InspectRescue(string bin, ConfigCopy? copy = null) =>
            OnInspectRescue != null ? OnInspectRescue(bin, copy) : base.InspectRescue(bin, copy);
        public override string SendLiveReload(string? expectedBin) =>
            OnSendLiveReload != null ? OnSendLiveReload(expectedBin) : "未检测到游戏，请先启动 SnowRunner。";
        public override string SendLiveCapture(string? expectedBin) =>
            OnSendLiveCapture != null ? OnSendLiveCapture(expectedBin) : "未检测到游戏，请先启动 SnowRunner。";
        public override PluginTools.Observation PollMonitor(string? bin) =>
            OnPollMonitor != null ? OnPollMonitor(bin) : new PluginTools.Observation("未运行", "待确认", "");
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [TestCategory("ConfigUI")]
    public void ExclusiveWriteSerializesConcurrentOperationsAndBlocksWindowClose()
    {
        using var coord = new OperationCoordinator();
        Assert.IsTrue(coord.CanCloseWindow);
        Assert.IsFalse(coord.HasActiveWrite);

        Assert.IsTrue(coord.TryBeginWrite(WriteOperationKind.SaveConfig, out var saveLease));
        Assert.IsNotNull(saveLease);
        Assert.IsTrue(coord.HasActiveWrite);
        Assert.AreEqual(WriteOperationKind.SaveConfig, coord.ActiveWrite);
        Assert.IsFalse(coord.CanCloseWindow);

        // Concurrent exclusive writes are rejected regardless of kind.
        Assert.IsFalse(coord.TryBeginWrite(WriteOperationKind.SettingsMaintenance, out var settingsLease));
        Assert.IsNull(settingsLease);
        Assert.IsFalse(coord.TryBeginWrite(WriteOperationKind.RescueWrite, out var rescueLease));
        Assert.IsNull(rescueLease);

        // Rescue read rejects while an exclusive write is active.
        Assert.IsFalse(coord.TryBeginRead(ReadDomain.Rescue, out var blockedRead));
        Assert.IsNull(blockedRead);

        // Runtime capture channel remains independent of config write.
        Assert.IsTrue(coord.TryBeginChannel(RuntimeChannel.LiveCapture, out var captureLease));
        Assert.IsNotNull(captureLease);
        captureLease.Dispose();

        saveLease.Dispose();
        Assert.IsFalse(coord.HasActiveWrite);
        Assert.IsTrue(coord.CanCloseWindow);
        Assert.IsTrue(coord.TryBeginWrite(WriteOperationKind.RescueWrite, out var nextWrite));
        Assert.IsNotNull(nextWrite);
        Assert.IsTrue(coord.IsRescueBusy);
        nextWrite.Dispose();
        Assert.IsFalse(coord.IsRescueBusy);
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [TestCategory("ConfigUI")]
    public async Task ReadDomainInvalidationCancelsInFlightReadAndIsolatesLateResults()
    {
        using var coord = new OperationCoordinator();
        var started = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        var cancelledFlag = 0;

        var readTask = coord.RunReadAsync(ReadDomain.Rescue, async ct =>
        {
            using var _ = ct.Register(() => Interlocked.Exchange(ref cancelledFlag, 1));
            started.TrySetResult(true);
            await Task.Delay(5000, ct);
            return "late";
        });

        await started.Task.WaitAsync(TimeSpan.FromSeconds(2));
        Assert.IsTrue(coord.IsReading(ReadDomain.Rescue));
        Assert.IsTrue(coord.IsRescueBusy);

        // #38: A newer read in the same domain cancels the prior in-flight read instead of dropping clicks.
        var newer = await coord.RunReadAsync(ReadDomain.Rescue, _ => Task.FromResult("fresh"));
        Assert.IsTrue(newer.Ran && newer.Succeeded && newer.Value == "fresh");
        var outcome = await readTask.WaitAsync(TimeSpan.FromSeconds(2));
        Assert.IsTrue(outcome.Cancelled);
        Assert.IsFalse(outcome.Succeeded);
        Assert.AreEqual(1, Volatile.Read(ref cancelledFlag));

        // #38: A rescue write automatically cancels an in-flight rescue read instead of blocking clicks.
        var read2Started = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        var read2Task = coord.RunReadAsync(ReadDomain.Rescue, async ct =>
        {
            read2Started.TrySetResult(true);
            await Task.Delay(5000, ct);
            return "stale-read";
        });
        await read2Started.Task.WaitAsync(TimeSpan.FromSeconds(2));
        Assert.IsTrue(coord.TryBeginWrite(WriteOperationKind.RescueWrite, out var rescueWrite));
        Assert.IsNotNull(rescueWrite);
        var read2Outcome = await read2Task.WaitAsync(TimeSpan.FromSeconds(2));
        Assert.IsTrue(read2Outcome.Cancelled);
        rescueWrite.Dispose();

        // Leaving the page invalidates the read domain cleanly.
        coord.InvalidateReadDomain(ReadDomain.Rescue);
        Assert.IsFalse(coord.IsReading(ReadDomain.Rescue));
        Assert.IsFalse(coord.IsRescueBusy);
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [TestCategory("ConfigUI")]
    public async Task RuntimeChannelDrainAwaitsActivePollWithoutBusySpin()
    {
        using var coord = new OperationCoordinator();
        Assert.IsTrue(coord.TryBeginChannel(RuntimeChannel.MonitorPoll, out var lease));
        Assert.IsNotNull(lease);
        Assert.IsTrue(coord.IsChannelActive(RuntimeChannel.MonitorPoll));

        var drain = coord.DrainChannelAsync(RuntimeChannel.MonitorPoll);
        Assert.IsFalse(drain.IsCompleted);

        lease.Dispose();
        await drain.WaitAsync(TimeSpan.FromSeconds(2));
        Assert.IsFalse(coord.IsChannelActive(RuntimeChannel.MonitorPoll));
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [TestCategory("ConfigUI")]
    public async Task WaitForActiveWriteAwaitsActiveWriteLeaseWithoutBusySpin()
    {
        using var coord = new OperationCoordinator();
        Assert.IsTrue(coord.WaitForActiveWriteAsync().IsCompleted);

        Assert.IsTrue(coord.TryBeginWrite(WriteOperationKind.SettingsMaintenance, out var lease));
        Assert.IsNotNull(lease);

        var wait = coord.WaitForActiveWriteAsync();
        Assert.IsFalse(wait.IsCompleted);

        lease.Dispose();
        await wait.WaitAsync(TimeSpan.FromSeconds(2));
        Assert.IsFalse(coord.HasActiveWrite);
        Assert.IsTrue(coord.WaitForActiveWriteAsync().IsCompleted);
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [TestCategory("ConfigUI")]
    public async Task EpochAdvancementDiscardsStaleReloadAndMonitorUpdates()
    {
        var reloadEntered = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        var reloadRelease = new TaskCompletionSource<string>(TaskCreationOptions.RunContinuationsAsynchronously);
        var pollEntered = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        var pollRelease = new TaskCompletionSource<PluginTools.Observation>(TaskCreationOptions.RunContinuationsAsynchronously);

        using var host = new FakeWorkspaceHost
        {
            OnSendLiveReload = _ =>
            {
                reloadEntered.TrySetResult(true);
                return reloadRelease.Task.GetAwaiter().GetResult();
            },
            OnPollMonitor = _ =>
            {
                pollEntered.TrySetResult(true);
                return pollRelease.Task.GetAwaiter().GetResult();
            }
        };
        using var controller = new WorkspaceController(host: host);
        controller.Session.GameBin = @"D:\GameA\Bin";

        var reloadTask = controller.RequestReloadAsync();
        var pollTask = controller.PollMonitorOnceAsync();

        await Task.WhenAll(
            reloadEntered.Task.WaitAsync(TimeSpan.FromSeconds(2)),
            pollEntered.Task.WaitAsync(TimeSpan.FromSeconds(2)));

        // Simulate switching target directory while reload and poll are in flight.
        controller.Coordinator.AdvanceEpoch();
        controller.Session.GameBin = @"D:\GameB\Bin";
        controller.Session.CaptureStatus = "新目录初始状态";
        var expectedReading = new PluginTools.Observation("等待检测", "待确认", "新目录");
        controller.Session.Reading = expectedReading;

        reloadRelease.TrySetResult("已确认游戏当场重载生效（成功重载 3 个模块，耗时 5 ms）。");
        pollRelease.TrySetResult(new PluginTools.Observation("已退出", "异常", "旧目录告警", Alert: true, Bin: @"D:\GameA\Bin"));

        var reloadOutcome = await reloadTask.WaitAsync(TimeSpan.FromSeconds(2));
        var pollOutcome = await pollTask.WaitAsync(TimeSpan.FromSeconds(2));

        Assert.IsTrue(reloadOutcome.Stale);
        Assert.IsTrue(pollOutcome.Stale);
        Assert.AreEqual("新目录初始状态", controller.Session.CaptureStatus);
        Assert.AreEqual(expectedReading, controller.Session.Reading);
        Assert.IsNull(controller.Session.Incident);
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [TestCategory("ConfigUI")]
    public async Task FireAndForgetCapturesExceptionsWithoutEscaping()
    {
        var localCaptured = new TaskCompletionSource<Exception>(TaskCreationOptions.RunContinuationsAsynchronously);
        var globalCaptured = new TaskCompletionSource<Exception>(TaskCreationOptions.RunContinuationsAsynchronously);

        using var coord = new OperationCoordinator(ex => globalCaptured.TrySetResult(ex));
        coord.FireAndForget(async () =>
        {
            await Task.Yield();
            throw new InvalidOperationException("simulated UI callback failure");
        }, ex => localCaptured.TrySetResult(ex));

        var localEx = await localCaptured.Task.WaitAsync(TimeSpan.FromSeconds(2));
        var globalEx = await globalCaptured.Task.WaitAsync(TimeSpan.FromSeconds(2));
        Assert.AreEqual("simulated UI callback failure", localEx.Message);
        Assert.AreSame(localEx, globalEx);
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [TestCategory("ConfigUI")]
    public async Task WorkspaceSessionLockModesAndInMemoryRescueTogglesWorkHeadless()
    {
        using var host = new FakeWorkspaceHost { InMemoryMode = true };
        using var controller = new WorkspaceController(host: host);
        var session = controller.Session;

        // Standby & preview unlock transitions.
        Assert.IsTrue(session.SetPluginDetectedState(false, "未找到目录"));
        Assert.IsTrue(session.StandbyLocked);
        Assert.AreEqual(WorkspaceLockMode.Standby, session.LockMode);

        Assert.IsTrue(session.ToggleFrontendPreview());
        Assert.IsFalse(session.StandbyLocked);
        Assert.IsTrue(session.PreviewWithoutPlugin);
        Assert.AreEqual(WorkspaceLockMode.None, session.LockMode);

        // Override mode with in-memory cautious and disable mask toggles.
        session.SetPluginDetectedState(true);
        session.ForceDefaultOverride = true;
        Assert.IsTrue(session.OverrideLocked);
        Assert.AreEqual(WorkspaceLockMode.Override, session.LockMode);

        var cautiousOn = await controller.ToggleCautiousAsync();
        Assert.IsTrue(cautiousOn.Executed && cautiousOn.InMemory && cautiousOn.ActiveAfter);
        Assert.IsTrue(session.CautiousActive(controller.AllowInMemoryFallback));

        // Disable module 240Hz (bit 0) and category [101] (bit 8).
        var modOff = await controller.ToggleDisableMaskAsync(1u, "物理模块");
        Assert.IsTrue(modOff.Executed && modOff.ActiveAfter);
        var catOff = await controller.ToggleDisableMaskAsync(1u << 8, "[101] 驾驶与传动");
        Assert.IsTrue(catOff.Executed && catOff.ActiveAfter);

        string desc = session.DescribeActiveDisableMask(controller.AllowInMemoryFallback);
        StringAssert.Contains(desc, "物理模块全部功能");
        StringAssert.Contains(desc, "[101]");

        session.ResetRescueAfterUnlock();
        Assert.IsFalse(session.OverrideLocked);
        Assert.AreEqual(0u, session.ActiveDisableMask(controller.AllowInMemoryFallback));
        Assert.IsFalse(session.CautiousActive(controller.AllowInMemoryFallback));
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [TestCategory("ConfigUI")]
    public async Task StartupDetectionAndMonitorPollHandleSuccessFailureAndRecoveryHeadless()
    {
        int pollStep = 0;
        var runningObs = new PluginTools.Observation("运行中", "已加载", "正常", Running: true, Bin: @"D:\SR\Bin", Session: "S1");
        var crashObs = new PluginTools.Observation("已退出", "异常退出", "捕获崩溃现场", Running: false, Alert: true, Bin: @"D:\SR\Bin", Archive: @"D:\SR\Logs\inc1");

        using var host = new FakeWorkspaceHost
        {
            OnFindGames = () => [],
            OnSendLiveReload = _ => "已确认游戏当场重载生效（成功重载 3 个模块，耗时 4 ms）。",
            OnSendLiveCapture = _ => "发现本局手动快照 #1  snap.json（耗时 3 ms）",
            OnPollMonitor = _ => (++pollStep) switch
            {
                1 => runningObs,
                2 => crashObs,
                _ => throw new InvalidOperationException("transient WMI error")
            }
        };
        using var controller = new WorkspaceController(host: host);

        // 1. Startup detection with zero games transitions cleanly to standby.
        var detect = await controller.DetectPluginOnStartupAsync();
        Assert.IsTrue(detect.Applied);
        Assert.IsFalse(detect.Detected);
        Assert.IsTrue(controller.Session.StandbyLocked);

        // 2. Live reload & capture succeed and update session status without WPF window.
        controller.Session.GameBin = @"D:\SR\Bin";
        var reload = await controller.RequestReloadAsync();
        Assert.IsTrue(reload.Executed && reload.Ok && !reload.Stale);
        StringAssert.Contains(controller.Session.CaptureStatus, "已确认");

        var capture = await controller.RequestCaptureAsync();
        Assert.IsTrue(capture.Executed && capture.Ok && !capture.Stale);
        StringAssert.Contains(controller.Session.CaptureStatus, "发现本局手动快照");

        // 3. Monitor poll records observation transitions, alerts, and degrades cleanly on exception.
        var p1 = await controller.PollMonitorOnceAsync();
        Assert.IsTrue(p1.Executed && !p1.Alert && !p1.Failed);
        Assert.AreEqual("等待检测", p1.Previous.Game);
        Assert.AreEqual(runningObs, p1.Observation);

        var p2 = await controller.PollMonitorOnceAsync();
        Assert.IsTrue(p2.Executed && p2.Alert && !p2.Failed);
        Assert.AreEqual(runningObs, p2.Previous);
        Assert.AreEqual(crashObs, controller.Session.Incident);

        var p3 = await controller.PollMonitorOnceAsync();
        Assert.IsTrue(p3.Executed && p3.Failed && !p3.Stale);
        Assert.AreEqual("无法确认", controller.Session.Reading.Game);
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [TestCategory("ConfigUI")]
    public async Task StartupDetectYieldsWhenUserSelectsDirectoryFirst()
    {
        var findEntered = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        var findRelease = new TaskCompletionSource<string[]>(TaskCreationOptions.RunContinuationsAsynchronously);

        using var host = new FakeWorkspaceHost
        {
            OnFindGames = () =>
            {
                findEntered.TrySetResult(true);
                return findRelease.Task.GetAwaiter().GetResult();
            }
        };
        using var controller = new WorkspaceController(host: host);

        var detectTask = controller.DetectPluginOnStartupAsync();
        await findEntered.Task.WaitAsync(TimeSpan.FromSeconds(2));

        // User manually selects a directory while startup detection is still scanning.
        controller.Coordinator.AdvanceEpoch();
        controller.Session.GameBin = @"E:\ManualGame\Bin";

        findRelease.TrySetResult([@"C:\AutoDetected\Bin"]);
        var outcome = await detectTask.WaitAsync(TimeSpan.FromSeconds(2));

        Assert.IsFalse(outcome.Applied);
        Assert.AreEqual(@"E:\ManualGame\Bin", controller.Session.GameBin);
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [TestCategory("ConfigUI")]
    public async Task LiveRescueLifecycleRunsEndToEndHeadlessAgainstRealFixture()
    {
        string engineSrc = Environment.GetEnvironmentVariable("SR_TEST_ENGINE")
            ?? Path.Combine(Environment.CurrentDirectory, "build", "SR_Engine.asi");
        Assert.IsTrue(File.Exists(engineSrc), "build/SR_Engine.asi must exist for headless rescue lifecycle test: " + engineSrc);

        var tempDir = Directory.CreateTempSubdirectory("SR-headless-rescue-");
        try
        {
            string root = tempDir.FullName;
            string config = PluginTools.ConfigFixture(root, engineSrc);
            foreach (string name in new[] { "240Hz.ini", "SR_Tweaks.ini", "SR_Coop.ini" })
                File.WriteAllText(Path.Combine(config, name), "Enabled=1\r\n");

            using var controller = new WorkspaceController(host: new LiveWorkspaceHost());
            controller.Session.GameBin = root;

            // 1. Load live fixture off-thread without any WPF window.
            var loaded = await controller.LoadLiveAsync(root);
            Assert.AreEqual(LiveLoadStatus.Loaded, loaded.Status);
            Assert.IsTrue(controller.Session.Live);
            Assert.IsFalse(controller.Session.OverrideLocked);

            // 2. Read rescue page and preserve scene.
            var beforePage = controller.ReadRescuePageSync(root, false, controller.Session.RescueState, CancellationToken.None);
            Assert.IsTrue(beforePage.SceneValid);
            Assert.IsFalse(beforePage.Ready);

            controller.Host.PreserveScene(root, beforePage.View.Token, beforePage.Scene, copy: null, allowRunning: true);
            var readyPage = controller.ReadRescuePageSync(root, false, controller.Session.RescueState, CancellationToken.None);
            Assert.IsTrue(readyPage.Ready);
            controller.Session.SceneId = readyPage.Scene;

            // 3. Confirm enabling standard rescue.
            var enter = await controller.ApplyRescueConfirmAsync(
                ending: false,
                expectedScene: readyPage.Scene,
                expectedExit: null,
                detail: false);
            Assert.IsTrue(enter.Executed && !enter.Stale && enter.Error == null);
            Assert.IsTrue(enter.LockedAfter);
            Assert.IsTrue(controller.Session.OverrideLocked);

            // 4. Switch to cautious mode and disable category [101] without WPF UI.
            var cautious = await controller.ToggleCautiousAsync();
            Assert.IsTrue(cautious.Executed && !cautious.Stale && cautious.Error == null, cautious.BlockReason ?? "");
            Assert.IsTrue(cautious.ActiveAfter);
            Assert.IsTrue(controller.Session.CautiousActive(allowInMemoryFallback: false));

            var maskOff = await controller.ToggleDisableMaskAsync(1u << 8, "[101] 驾驶与传动");
            Assert.IsTrue(maskOff.Executed && !maskOff.Stale && maskOff.Error == null, maskOff.BlockReason ?? "");
            Assert.IsTrue(maskOff.ActiveAfter);
            Assert.AreEqual(1u << 8, controller.Session.ActiveDisableMask(allowInMemoryFallback: false));

            // 5. Read exit preview and release rescue cleanly.
            var releasePage = controller.ReadRescuePageSync(root, false, controller.Session.RescueState, CancellationToken.None);
            Assert.IsNotNull(releasePage.ExitToken);
            var exit = await controller.ApplyRescueConfirmAsync(
                ending: true,
                expectedScene: Guid.Empty,
                expectedExit: releasePage.ExitToken,
                detail: false);
            Assert.IsTrue(exit.Executed && !exit.Stale && exit.Error == null);
            Assert.IsFalse(exit.LockedAfter);
            Assert.IsFalse(controller.Session.OverrideLocked);
        }
        finally
        {
            try { tempDir.Delete(true); } catch { }
        }
    }
}
