using System.IO;
using System.Threading;

internal sealed record RescuePageSnapshot(
    RescueView View,
    GamePhase Phase,
    bool Ready,
    bool SceneValid,
    Guid Scene,
    string Info,
    string Exit,
    string Observation,
    string? ExitToken,
    string? Error,
    PluginTools.ModeOption[] Options,
    Dictionary<(string, string), decimal>? Trial);

internal enum LiveLoadStatus
{
    Skipped,
    Stale,
    Loaded,
    Withdrawn,
    Failed
}

internal sealed record LiveLoadOutcome(
    LiveLoadStatus Status,
    string? Bin = null,
    Draft? Draft = null,
    RescueView? Rescue = null,
    Dictionary<(string, string), decimal>? Trial = null,
    string? Message = null,
    string? LayoutDescription = null,
    int LockedCount = 0);

internal sealed record StartupDetectOutcome(
    bool Applied,
    bool Detected,
    string? Bin,
    string? Reason,
    LiveLoadOutcome? LoadOutcome = null);

internal sealed record RescueToggleOutcome(
    bool Executed,
    bool Stale,
    bool InMemory,
    bool ActiveAfter,
    string Message,
    string? BlockReason = null,
    Exception? Error = null,
    PluginTools.LiveRescueSyncResult? Sync = null);

internal sealed record RescueConfirmOutcome(
    bool Executed,
    bool Stale,
    bool LockedAfter,
    bool Ending,
    PluginTools.LiveRescueSyncResult? Sync = null,
    Exception? Error = null);

internal sealed record LiveCommandOutcome(
    bool Executed,
    bool Stale,
    bool Ok,
    string Message);

internal sealed record MonitorPollOutcome(
    bool Executed,
    bool Stale,
    bool Alert,
    PluginTools.Observation Previous,
    PluginTools.Observation Observation,
    bool Failed = false);

internal enum ExternalConfigSyncStatus
{
    Skipped,
    Stale,
    Unchanged,
    AutoReloaded,
    PendingMerge,
    Failed
}

internal sealed record ExternalConfigSyncOutcome(
    ExternalConfigSyncStatus Status,
    string[] ChangedFiles,
    string Signature = "",
    LiveLoadOutcome? ReloadOutcome = null,
    Draft? ReloadedCopyDraft = null,
    RescueView? ReloadedCopyRescue = null,
    Dictionary<(string, string), decimal>? ReloadedCopyTrial = null,
    bool IsNewNotification = false,
    string? Error = null);

internal sealed record ExternalConfigMergeOutcome(
    bool Executed,
    bool Stale,
    Draft? FreshDraft = null,
    List<string>? Conflicts = null,
    RescueView? Rescue = null,
    Dictionary<(string, string), decimal>? Trial = null,
    string? Error = null);

/// <summary>
/// SRConfig 核心业务流程编排控制器（零 WPF 依赖）。
/// 将启动探测、目录/副本载入、保存、救援读写/模式切换、实时抓拍/重载与后台监测轮询
/// 从大窗体剥离至独立可测试层，所有并发均通过 OperationCoordinator 串行化与代次隔离。
/// </summary>
internal sealed class WorkspaceController : IDisposable
{
    public WorkspaceSession Session { get; }
    public OperationCoordinator Coordinator { get; }
    public IWorkspaceHost Host { get; }

    public WorkspaceController(
        WorkspaceSession? session = null,
        OperationCoordinator? coordinator = null,
        IWorkspaceHost? host = null)
    {
        Session = session ?? new WorkspaceSession();
        Coordinator = coordinator ?? new OperationCoordinator();
        Host = host ?? new LiveWorkspaceHost();
    }

    public bool AllowInMemoryFallback => Host.UseInMemoryFallback;

    public async Task<StartupDetectOutcome> DetectPluginOnStartupAsync()
    {
        long startEpoch = Coordinator.Epoch;
        try
        {
            string[] bins = await Task.Run(Host.FindGames, Coordinator.ShutdownToken);
            if (!Coordinator.IsCurrent(startEpoch) || Session.GameBin != null || Session.EditingCopy ||
                Coordinator.IsWriteActive(WriteOperationKind.SettingsMaintenance))
                return new StartupDetectOutcome(false, Session.PluginDetected, Session.GameBin, null);

            Session.DetectedGameBins = bins;
            if (bins.Length == 1)
            {
                string bin = bins[0];
                Session.GameBin = bin;
                var loaded = await LoadLiveAsync(bin);
                return new StartupDetectOutcome(true, Session.PluginDetected, bin, Session.PluginMissingReason, loaded);
            }

            string reason = bins.Length == 0
                ? T("未自动找到 SnowRunner 游戏目录")
                : T("检测到 {0} 个游戏目录，请到设置终端快捷切换", bins.Length);
            Session.SetPluginDetectedState(false, reason);
            return new StartupDetectOutcome(true, false, null, reason);
        }
        catch (OperationCanceledException)
        {
            return new StartupDetectOutcome(false, Session.PluginDetected, Session.GameBin, null);
        }
        catch (Exception ex)
        {
            if (Coordinator.IsCurrent(startEpoch) && !Session.EditingCopy &&
                !Coordinator.IsWriteActive(WriteOperationKind.SettingsMaintenance) && Session.GameBin == null)
            {
                string reason = string.IsNullOrWhiteSpace(ex.Message) ? T("检测插件目录时发生异常") : ex.Message;
                Session.SetPluginDetectedState(false, reason);
                return new StartupDetectOutcome(true, false, null, reason);
            }
            return new StartupDetectOutcome(false, Session.PluginDetected, Session.GameBin, ex.Message);
        }
    }

    public LiveLoadOutcome LoadLiveSync(string? bin)
    {
        if (!Host.EnableLiveDiskWorkflow || Session.EditingCopy)
            return new LiveLoadOutcome(LiveLoadStatus.Skipped);
        try
        {
            if (bin == null) throw new IOException(T("请指定游戏目录。"));
            var next = Host.OpenLiveDraft(bin);
            RescueView? rescue = null;
            Dictionary<(string, string), decimal>? trial = null;
            if (next.Version is { EngineState: "Current", ReadOnly: false } && next.Version.Layout.State == "Current")
            {
                rescue = Host.InspectRescue(bin);
                if (rescue is { Locked: true, Conflict: "", Last.Case.Policy: "normal" })
                {
                    try { trial = Host.ReadTrialValues(bin, rescue.Last.Case); }
                    catch (Exception) { }
                }
            }
            return ApplyLoadedLive(bin, next, rescue, trial);
        }
        catch (Exception ex)
        {
            Session.BindDraft(new Draft());
            Session.SetPluginDetectedState(false, ex.Message);
            return new LiveLoadOutcome(LiveLoadStatus.Failed, Bin: bin, Message: ex.Message);
        }
    }

    public async Task<LiveLoadOutcome> LoadLiveAsync(string? bin)
    {
        if (!Host.EnableLiveDiskWorkflow || Session.EditingCopy)
            return new LiveLoadOutcome(LiveLoadStatus.Skipped);
        long capturedEpoch = Coordinator.Epoch;
        try
        {
            if (bin == null) throw new IOException(T("请指定游戏目录。"));
            var (next, rescue, trial) = await Task.Run(() =>
            {
                var d = Host.OpenLiveDraft(bin);
                RescueView? r = null;
                Dictionary<(string, string), decimal>? t = null;
                if (d.Version is { EngineState: "Current", ReadOnly: false } && d.Version.Layout.State == "Current")
                {
                    r = Host.InspectRescue(bin);
                    if (r is { Locked: true, Conflict: "", Last.Case.Policy: "normal" })
                    {
                        try { t = Host.ReadTrialValues(bin, r.Last.Case); }
                        catch (Exception) { }
                    }
                }
                return (d, r, t);
            }, Coordinator.ShutdownToken);

            if (!Coordinator.IsCurrent(capturedEpoch) || Session.EditingCopy ||
                (Session.GameBin != null && !StringComparer.OrdinalIgnoreCase.Equals(Session.GameBin, bin)))
                return new LiveLoadOutcome(LiveLoadStatus.Stale, Bin: bin);

            return ApplyLoadedLive(bin, next, rescue, trial);
        }
        catch (OperationCanceledException)
        {
            return new LiveLoadOutcome(LiveLoadStatus.Stale, Bin: bin);
        }
        catch (Exception ex)
        {
            if (!Coordinator.IsCurrent(capturedEpoch) || Session.EditingCopy)
                return new LiveLoadOutcome(LiveLoadStatus.Stale, Bin: bin);
            Session.BindDraft(new Draft());
            Session.SetPluginDetectedState(false, ex.Message);
            return new LiveLoadOutcome(LiveLoadStatus.Failed, Bin: bin, Message: ex.Message);
        }
    }

    LiveLoadOutcome ApplyLoadedLive(
        string bin,
        Draft next,
        RescueView? rescue,
        Dictionary<(string, string), decimal>? trial)
    {
        if (next.Version == null)
            throw new IOException(T("未能读取目标目录配置布局，请在设置终端检查目录或安装状态。"));

        if (next.Version.Layout.State == "Withdrawn")
        {
            Session.BindDraft(next);
            Session.EngineNotice = next.Version.VersionNotice ?? T("当前引擎已撤回：仍可编辑并保存个人 INI，恢复引擎后生效。");
            Session.SetPluginDetectedState(true);
            return new LiveLoadOutcome(
                LiveLoadStatus.Withdrawn,
                Bin: bin,
                Draft: next,
                Message: T("引擎已撤回（仍可编辑并保存个人 INI，可在设置页恢复引擎）"),
                LayoutDescription: next.Version.Layout.Description,
                LockedCount: next.Values.Values.Count(v => !v.Available));
        }

        if (next.Version.EngineState != "Current" || next.Version.Layout.State != "Current")
        {
            Session.BindDraft(next);
            Session.EngineNotice = next.Version.VersionNotice ?? T("未识别完全匹配的引擎版本：仍可编辑并保存个人 INI，保存后请核对兼容性。");
            Session.SetPluginDetectedState(true);
            return new LiveLoadOutcome(
                LiveLoadStatus.Loaded,
                Bin: bin,
                Draft: next,
                Rescue: rescue,
                Trial: trial,
                Message: Session.EngineNotice,
                LayoutDescription: next.Version.Layout.Description,
                LockedCount: next.Values.Values.Count(v => !v.Available));
        }

        Session.BindDraft(next, rescue?.Locked == true);
        Session.EngineNotice = next.Version.VersionNotice;
        Session.RescueState = rescue;
        Session.ApplyTrialPreview(trial);
        Session.SetPluginDetectedState(true);
        int locked = next.Values.Values.Count(v => !v.Available);
        return new LiveLoadOutcome(
            LiveLoadStatus.Loaded,
            Bin: bin,
            Draft: next,
            Rescue: rescue,
            Trial: trial,
            LayoutDescription: next.Version.Layout.Description,
            LockedCount: locked);
    }

    public RescuePageSnapshot ReadRescuePageSync(
        string bin,
        bool seen,
        RescueView? previous,
        CancellationToken ct,
        ConfigCopy? activeCopy = null)
    {
        var view = Host.InspectRescue(bin, activeCopy);
        var phase = activeCopy != null ? GamePhase.BeforeLaunch : Host.GetRescuePhase(seen);
        if (view.Conflict != "")
            return new RescuePageSnapshot(view, phase, false, false, Guid.Empty, "", "", "", null, null, [], null);

        ct.ThrowIfCancellationRequested();
        Dictionary<(string, string), decimal>? trial = null;
        if (view != previous && view is { Locked: true, Last.Case.Policy: "normal" })
        {
            try { trial = Host.ReadTrialValues(bin, view.Last.Case, activeCopy); }
            catch (Exception) { /* Unverified trial retains default preview. */ }
        }

        ct.ThrowIfCancellationRequested();
        string info;
        bool ready = false;
        bool sceneValid = false;
        Guid scene = Guid.Empty;
        try
        {
            info = Host.SceneSummary(bin, view, out ready, out scene, activeCopy);
            sceneValid = true;
        }
        catch (Exception ex)
        {
            info = T("现场核对失败 · ") + ex.Message;
        }

        if (!sceneValid || !view.Release)
            return new RescuePageSnapshot(view, phase, ready, sceneValid, scene, info, "", "", null, null, [], trial);

        ct.ThrowIfCancellationRequested();
        string exit = "";
        string observation = "";
        string? exitToken = null;
        string? error = null;
        PluginTools.ModeOption[] options = [];
        try
        {
            exitToken = Host.ExitPreview(bin, view, out exit, activeCopy);
            if (!view.Interrupted && !ct.IsCancellationRequested)
                options = Host.PreviewModes(bin, view, out observation, activeCopy);
        }
        catch (Exception ex)
        {
            error = ex.Message;
        }

        return new RescuePageSnapshot(view, phase, ready, sceneValid, scene, info, exit, observation,
            exitToken, error, options, trial);
    }

    public async Task<RescueConfirmOutcome> ApplyRescueConfirmAsync(
        bool ending,
        Guid expectedScene,
        string? expectedExit,
        bool detail,
        Action<OperationCoordinator.WriteLease>? onStarted = null,
        bool skipScene = false,
        string initialPolicy = "standard",
        string initialProofs = "",
        string initialScope = "")
    {
        if (!Session.Live || Session.Draft.Version == null || Session.RescueState == null)
            return new RescueConfirmOutcome(false, false, Session.ForceDefaultOverride, ending);

        if (!Coordinator.TryBeginWrite(WriteOperationKind.RescueWrite, out var lease) || lease == null)
            return new RescueConfirmOutcome(false, false, Session.ForceDefaultOverride, ending);

        string bin = Session.Draft.Version.DirectoryPath;
        var layout = Session.Draft.Version.Layout;
        var previous = Session.RescueState;
        var source = Session.Draft;
        var activeCopy = Session.Copy;

        using (lease!)
        {
            onStarted?.Invoke(lease);
            try
            {
                var (updated, trial, sync) = await Task.Run(() =>
                {
                    Host.ChangeOverride(bin, ending, layout, previous.Token,
                        expectedScene, expectedExit, detail, activeCopy, allowRunning: true,
                        skipScene: skipScene, initialPolicy: initialPolicy, initialProofs: initialProofs, initialScope: initialScope);
                    var nextView = Host.InspectRescue(bin, activeCopy);
                    Dictionary<(string, string), decimal>? nextTrial = null;
                    if (nextView is { Locked: true, Last.Case.Policy: "normal" })
                    {
                        try { nextTrial = Host.ReadTrialValues(bin, nextView.Last.Case, activeCopy); }
                        catch (Exception) { }
                    }
                    var syncRes = Host.TrySyncLiveRescue(bin, activeCopy);
                    return (nextView, nextTrial, syncRes);
                }, Coordinator.ShutdownToken);

                if (!lease.IsCurrent || Session.Draft != source || Session.Copy != activeCopy ||
                    Session.Draft.Version?.DirectoryPath != bin)
                    return new RescueConfirmOutcome(true, true, Session.ForceDefaultOverride, ending);

                Session.ApplyRescueView(updated, trial, sync);
                return new RescueConfirmOutcome(true, false, updated.Locked, ending, sync);
            }
            catch (Exception ex)
            {
                if (!lease.IsCurrent || Session.Draft != source || Session.Copy != activeCopy)
                    return new RescueConfirmOutcome(true, true, Session.ForceDefaultOverride, ending, Error: ex);

                try
                {
                    var recovered = await Task.Run(() => Host.InspectRescue(bin, activeCopy));
                    if (lease.IsCurrent && Session.Draft == source && Session.Copy == activeCopy)
                        Session.ApplyRescueView(recovered, preserveExistingTrialWhenNull: true);
                }
                catch (Exception) { }
                return new RescueConfirmOutcome(true, false, Session.ForceDefaultOverride, ending, Error: ex);
            }
        }
    }

    public async Task<(RescueConfirmOutcome Outcome, string Report)> ForceClearRescueAsync(
        Action<OperationCoordinator.WriteLease>? onStarted = null)
    {
        if (!Session.Live || Session.Draft.Version == null)
            return (new RescueConfirmOutcome(false, false, Session.ForceDefaultOverride, true), "");

        if (!Coordinator.TryBeginWrite(WriteOperationKind.RescueWrite, out var lease) || lease == null)
            return (new RescueConfirmOutcome(false, false, Session.ForceDefaultOverride, true), "");

        string bin = Session.Draft.Version.DirectoryPath;
        var source = Session.Draft;
        var activeCopy = Session.Copy;

        using (lease!)
        {
            onStarted?.Invoke(lease);
            try
            {
                var (report, updated, sync) = await Task.Run(() =>
                {
                    string cleared = Host.ForceClearRescue(bin, activeCopy);
                    var nextView = Host.InspectRescue(bin, activeCopy);
                    var syncRes = Host.TrySyncLiveRescue(bin, activeCopy);
                    return (cleared, nextView, syncRes);
                }, Coordinator.ShutdownToken);

                if (!lease.IsCurrent || Session.Draft != source || Session.Copy != activeCopy ||
                    Session.Draft.Version?.DirectoryPath != bin)
                    return (new RescueConfirmOutcome(true, true, Session.ForceDefaultOverride, true), report);

                Session.ApplyRescueView(updated, null, sync);
                return (new RescueConfirmOutcome(true, false, updated.Locked, true, sync), report);
            }
            catch (Exception ex)
            {
                if (!lease.IsCurrent || Session.Draft != source || Session.Copy != activeCopy)
                    return (new RescueConfirmOutcome(true, true, Session.ForceDefaultOverride, true, Error: ex), "");
                return (new RescueConfirmOutcome(true, false, Session.ForceDefaultOverride, true, Error: ex), "");
            }
        }
    }

    public async Task<RescueToggleOutcome> ToggleCautiousAsync()
    {
        if (!Session.OverrideLocked)
            return new RescueToggleOutcome(false, false, false, false, "");

        if (Host.UseInMemoryFallback && Session.RescueState == null)
        {
            Session.TestCautious = !Session.TestCautious;
            Session.NotifyChanged();
            string msg = Session.TestCautious
                ? T("保守功能配置 → 开启（仅保留基础物理与常用辅助，当场生效）")
                : T("保守功能配置 → 关闭（恢复标准救援，当场生效）");
            return new RescueToggleOutcome(true, false, true, Session.TestCautious, msg);
        }

        if (!Session.Live || Session.Draft.Version == null || Session.RescueState == null)
            return new RescueToggleOutcome(false, false, false, false, "", BlockReason: T("当前未接入可用目录，无法写入救援策略。"));
        if (Session.RescueState.Conflict != "")
            return new RescueToggleOutcome(false, false, false, false, "", BlockReason: Session.RescueState.Report);
        if (Session.RescueState.Interrupted)
            return new RescueToggleOutcome(false, false, false, false, "", BlockReason: T("上次救援切换被中断，请先打开 [666] 续办。"));

        if (!Coordinator.TryBeginWrite(WriteOperationKind.RescueCautiousSwitch, out var lease) || lease == null)
            return new RescueToggleOutcome(false, false, false, false, "");

        bool turnOn = !Session.CautiousActive(AllowInMemoryFallback);
        string targetPolicy = turnOn ? "cautious" : "standard";
        string bin = Session.Draft.Version.DirectoryPath;
        var source = Session.Draft;
        var activeCopy = Session.Copy;
        bool seen = Session.SeenRescueGame;

        using (lease!)
        {
            try
            {
                var (view, phase, error, sync) = await Task.Run(() =>
                {
                    var current = Host.InspectRescue(bin, activeCopy);
                    var p = activeCopy != null ? GamePhase.BeforeLaunch : Host.GetRescuePhase(seen);
                    if (current.Conflict != "") return (current, p, current.Report, (PluginTools.LiveRescueSyncResult?)null);
                    if (current.Interrupted) return (current, p, T("上次救援切换被中断，请先打开 [666] 续办。"), (PluginTools.LiveRescueSyncResult?)null);
                    if (!current.Allows(RescueAction.Release, p))
                        return (current, p, T("当前救援阶段不支持切换模式，请打开 [666] 核对。"), (PluginTools.LiveRescueSyncResult?)null);
                    var opts = Host.PreviewModes(bin, current, out string msg, activeCopy);
                    var choice = opts.FirstOrDefault(x => x.Policy == targetPolicy);
                    if (choice == null)
                        return (current, p, string.IsNullOrWhiteSpace(msg) ? T("当前状态暂不支持切换该模式。") : msg, (PluginTools.LiveRescueSyncResult?)null);
                    Host.SwitchMode(bin, current.Token, choice, activeCopy, allowRunning: true);
                    var updated = Host.InspectRescue(bin, activeCopy);
                    var syncRes = Host.TrySyncLiveRescue(bin, activeCopy);
                    return (updated, p, "", (PluginTools.LiveRescueSyncResult?)syncRes);
                }, Coordinator.ShutdownToken);

                if (!lease.IsCurrent || Session.Draft != source || Session.Copy != activeCopy ||
                    Session.Draft.Version?.DirectoryPath != bin)
                    return new RescueToggleOutcome(true, true, false, false, "");

                if (activeCopy == null) Session.SeenRescueGame |= phase == GamePhase.Running;
                Dictionary<(string, string), decimal>? trial = null;
                if (view is { Locked: true, Conflict: "", Last.Case.Policy: "normal" })
                {
                    try { trial = Host.ReadTrialValues(bin, view.Last.Case, activeCopy); }
                    catch (Exception) { }
                }
                Session.ApplyRescueView(view, trial, sync);

                if (error.Length > 0)
                    return new RescueToggleOutcome(true, false, false, Session.CautiousActive(AllowInMemoryFallback), "", BlockReason: error);

                bool activeNow = Session.CautiousActive(AllowInMemoryFallback);
                var notes = new List<string>();
                if (activeCopy != null) notes.Add(T("仅作用于当前副本，不影响真实游戏"));
                else if (sync is { Attempted: true, Note.Length: > 0 }) notes.Add(sync.Note);
                else notes.Add(T("当场生效"));
                if (Session.Draft.Changes.Any()) notes.Add(T("已保留 {0} 项未保存草稿", Session.Draft.Changes.Count()));
                string suffix = "（" + string.Join("；", notes) + "）";
                string doneMsg = (activeNow
                    ? T("保守功能配置 → 开启 · 仅保留基础物理与常用辅助")
                    : T("保守功能配置 → 关闭 · 恢复标准救援")) + suffix;
                return new RescueToggleOutcome(true, false, false, activeNow, doneMsg, Sync: sync);
            }
            catch (Exception ex)
            {
                bool stale = !lease.IsCurrent || Session.Draft != source;
                return new RescueToggleOutcome(true, stale, false, Session.CautiousActive(AllowInMemoryFallback), "", Error: ex);
            }
        }
    }

    public async Task<RescueToggleOutcome> ToggleDisableMaskAsync(uint bitMask, string label, bool? forceDisable = null)
    {
        if (!Session.OverrideLocked)
            return new RescueToggleOutcome(false, false, false, false, "");

        uint NextMask(uint current) => forceDisable.HasValue
            ? (forceDisable.Value ? (current | bitMask) : (current & ~bitMask))
            : (current ^ bitMask);

        if (Host.UseInMemoryFallback && Session.RescueState == null)
        {
            uint next = NextMask(Session.TestDisableMask);
            if (next == Session.TestDisableMask)
                return new RescueToggleOutcome(false, false, true, (next & bitMask) != 0, "");
            Session.TestDisableMask = next;
            Session.NotifyChanged();
            bool nowOff = (next & bitMask) != 0;
            string msg = forceDisable == false
                ? T("已恢复全部临时关闭（{0}，当场生效）", label)
                : T("{0} → {1}（当场生效）", label, (nowOff ? T("关闭") : T("开启")));
            return new RescueToggleOutcome(true, false, true, nowOff, msg);
        }

        if (!Session.Live || Session.Draft.Version == null || Session.RescueState == null)
            return new RescueToggleOutcome(false, false, false, false, "", BlockReason: T("当前未接入可用目录，无法写入救援策略。"));
        if (Session.RescueState.Conflict != "")
            return new RescueToggleOutcome(false, false, false, false, "", BlockReason: Session.RescueState.Report);
        if (Session.RescueState.Interrupted)
            return new RescueToggleOutcome(false, false, false, false, "", BlockReason: T("上次救援切换被中断，请先打开 [666] 续办。"));

        if (!Coordinator.TryBeginWrite(WriteOperationKind.RescueDisableMaskSwitch, out var lease) || lease == null)
            return new RescueToggleOutcome(false, false, false, false, "");

        string bin = Session.Draft.Version.DirectoryPath;
        var source = Session.Draft;
        var activeCopy = Session.Copy;

        using (lease!)
        {
            try
            {
                var (view, nextMask, error, sync) = await Task.Run(() =>
                {
                    var current = Host.InspectRescue(bin, activeCopy);
                    if (current.Conflict != "") return (current, 0u, current.Report, (PluginTools.LiveRescueSyncResult?)null);
                    if (current.Interrupted) return (current, 0u, T("上次救援切换被中断，请先打开 [666] 续办。"), (PluginTools.LiveRescueSyncResult?)null);
                    if (current.Last?.Case is not { } item || !current.Release)
                        return (current, 0u, T("当前救援阶段不支持更新临时停用，请打开 [666] 核对。"), (PluginTools.LiveRescueSyncResult?)null);
                    uint target = NextMask(item.DisableMask);
                    if (target == item.DisableMask) return (current, target, "", (PluginTools.LiveRescueSyncResult?)null);
                    var updated = Host.SetDisableMask(bin, current.Token, target, activeCopy);
                    var syncRes = Host.TrySyncLiveRescue(bin, activeCopy);
                    return (updated, target, "", (PluginTools.LiveRescueSyncResult?)syncRes);
                }, Coordinator.ShutdownToken);

                if (!lease.IsCurrent || Session.Draft != source || Session.Copy != activeCopy ||
                    Session.Draft.Version?.DirectoryPath != bin)
                    return new RescueToggleOutcome(true, true, false, false, "");

                Dictionary<(string, string), decimal>? trial = null;
                if (view is { Locked: true, Conflict: "", Last.Case.Policy: "normal" })
                {
                    try { trial = Host.ReadTrialValues(bin, view.Last.Case, activeCopy); }
                    catch (Exception) { }
                }
                Session.ApplyRescueView(view, trial, sync);

                if (error.Length > 0)
                    return new RescueToggleOutcome(true, false, false, false, "", BlockReason: error);

                bool nowOff = (nextMask & bitMask) != 0;
                string scope = activeCopy != null
                    ? T("（仅作用于当前副本）")
                    : sync is { Attempted: true, Note.Length: > 0 }
                        ? T("（{0}，不改动个人配置）", sync.Note)
                        : T("（当场生效，不改动个人配置）");
                string doneMsg = (forceDisable == false
                    ? T("已恢复全部临时关闭 · {0}", label)
                    : $"{label} → {(nowOff ? T("关闭") : T("开启"))}") + scope;
                return new RescueToggleOutcome(true, false, false, nowOff, doneMsg, Sync: sync);
            }
            catch (Exception ex)
            {
                bool stale = !lease.IsCurrent || Session.Draft != source;
                return new RescueToggleOutcome(true, stale, false, false, "", Error: ex);
            }
        }
    }

    public async Task<LiveCommandOutcome> RequestReloadAsync()
    {
        if (!Coordinator.TryBeginChannel(RuntimeChannel.LiveReload, out var lease) || lease == null)
            return new LiveCommandOutcome(false, false, false, "");

        string? target = Session.GameBin;
        Session.CaptureStatus = T("正在通知游戏当场重载配置…");
        using (lease!)
        {
            string outcome;
            try
            {
                outcome = await Task.Run(() => Host.SendLiveReload(target), Coordinator.ShutdownToken);
            }
            catch (OperationCanceledException)
            {
                return new LiveCommandOutcome(true, true, false, "");
            }
            catch (Exception ex)
            {
                outcome = T("未能发送重载请求。") + ex.Message;
            }

            if (!lease.IsCurrent || target != Session.GameBin)
                return new LiveCommandOutcome(true, true, false, outcome);

            Session.CaptureStatus = outcome;
            bool ok = outcome.StartsWith(T("已确认")) || outcome.StartsWith(T("已触发"));
            Session.NotifyChanged();
            return new LiveCommandOutcome(true, false, ok, outcome);
        }
    }

    public async Task<LiveCommandOutcome> RequestCaptureAsync()
    {
        if (!Coordinator.TryBeginChannel(RuntimeChannel.LiveCapture, out var lease) || lease == null)
            return new LiveCommandOutcome(false, false, false, "");

        string? target = Session.GameBin;
        Session.CaptureStatus = T("正在请求游戏导出快照 [▓▓░░░░░░░░]…");
        using (lease!)
        {
            string outcome;
            try
            {
                outcome = await Task.Run(() => Host.SendLiveCapture(target), Coordinator.ShutdownToken);
            }
            catch (OperationCanceledException)
            {
                return new LiveCommandOutcome(true, true, false, "");
            }
            catch (Exception ex)
            {
                outcome = T("未能确认抓拍结果。") + ex.Message;
            }

            if (!lease.IsCurrent || target != Session.GameBin)
                return new LiveCommandOutcome(true, true, false, outcome);

            Session.CaptureStatus = outcome;
            bool ok = outcome.StartsWith(T("发现"));
            Session.NotifyChanged();
            return new LiveCommandOutcome(true, false, ok, outcome);
        }
    }

    public async Task<MonitorPollOutcome> PollMonitorOnceAsync()
    {
        var initial = Session.Reading;
        if (Coordinator.IsStopped)
            return new MonitorPollOutcome(false, true, false, initial, initial);

        if (!Coordinator.TryBeginChannel(RuntimeChannel.MonitorPoll, out var lease) || lease == null)
            return new MonitorPollOutcome(false, false, false, initial, initial);

        string? bin = Session.GameBin;
        using (lease)
        {
            try
            {
                var next = await Task.Run(() => Host.PollMonitor(bin), Coordinator.ShutdownToken);
                if (!lease.IsCurrent || Session.GameBin != bin)
                    return new MonitorPollOutcome(true, true, false, initial, next);

                var prior = Session.Reading;
                bool alert = next.Alert && next != prior;
                if (Session.Incident?.Bin != bin) Session.Incident = null;
                if (alert) Session.Incident = next;
                bool sameSession = next.Running && next.Session != null &&
                    prior.Session == next.Session && prior.Running;
                Session.Reading = next;

                var view = Session.RescueState;
                if (!Session.EditingCopy && bin != null && Session.Live && view != null && Session.Draft.Version?.DirectoryPath == bin)
                {
                    string status = !next.Running
                        ? (Is(next.Game, "已退出") ? T("游戏已退出") : T("待核实"))
                        : next.LiveSnapshot != null
                            ? Host.CurrentRescue(bin, view, next.Session, next.LiveSnapshot)
                            : (sameSession && Session.VerifiedToken == view.Token &&
                               !(Is(Session.VerifiedStatus, "待核实") || Is(Session.VerifiedStatus, "游戏未运行") || Is(Session.VerifiedStatus, "游戏已退出"))
                                ? Session.VerifiedStatus
                                : await Task.Run(() => Host.CurrentRescue(bin, view, next.Session), Coordinator.ShutdownToken));

                    if (!lease.IsCurrent || Session.EditingCopy || Session.GameBin != bin || Session.RescueState != view)
                        return new MonitorPollOutcome(true, true, false, prior, next);

                    Session.VerifiedToken = view.Token;
                    Session.VerifiedStatus = status;
                }
                else
                {
                    Session.VerifiedToken = null;
                }

                Session.NotifyChanged();
                return new MonitorPollOutcome(true, false, alert, prior, next);
            }
            catch (OperationCanceledException)
            {
                return new MonitorPollOutcome(true, true, false, initial, Session.Reading);
            }
            catch (Exception)
            {
                if (!lease.IsCurrent || Session.GameBin != bin)
                    return new MonitorPollOutcome(true, true, false, initial, Session.Reading, Failed: true);

                var prior = Session.Reading;
                Session.VerifiedToken = null;
                var fallback = new PluginTools.Observation(T("无法确认"), T("待确认"), T("本次观测失败，正在重试。"));
                Session.Reading = fallback;
                Session.NotifyChanged();
                return new MonitorPollOutcome(true, false, false, prior, fallback, Failed: true);
            }
        }
    }

    /// <summary>
    /// 检测当前接入目录或副本的磁盘 INI 外部变更：
    /// - 无未保存草稿时自动重读最新磁盘配置（支持游戏内热改/救援切换/手动编辑无感刷新）；
    /// - 有未保存草稿时绝不覆盖草稿，记录外部变更清单交由界面温和提示合并。
    /// </summary>
    public async Task<ExternalConfigSyncOutcome> CheckExternalConfigChangesAsync()
    {
        if (!Host.EnableLiveDiskWorkflow || !Session.Live || Session.Draft.Version == null ||
            Coordinator.HasActiveWrite || Coordinator.IsStopped)
            return new ExternalConfigSyncOutcome(ExternalConfigSyncStatus.Skipped, []);

        if (!Coordinator.TryBeginChannel(RuntimeChannel.ExternalConfigSync, out var lease) || lease == null)
            return new ExternalConfigSyncOutcome(ExternalConfigSyncStatus.Skipped, []);

        var source = Session.Draft;
        var activeCopy = Session.Copy;
        string bin = source.Version.DirectoryPath;

        using (lease)
        {
            try
            {
                var snapshot = await Task.Run(() => Host.DetectExternalConfigChanges(source), Coordinator.ShutdownToken);
                if (!lease.IsCurrent || Session.Draft != source || Session.Copy != activeCopy || Coordinator.HasActiveWrite)
                    return new ExternalConfigSyncOutcome(ExternalConfigSyncStatus.Stale, []);

                if (!snapshot.Changed)
                {
                    Session.ClearExternalConfigChanges();
                    return new ExternalConfigSyncOutcome(ExternalConfigSyncStatus.Unchanged, []);
                }

                if (source.Changes.Any())
                {
                    bool isNew = Session.SetExternalConfigChanges(snapshot.ChangedFiles, snapshot.Signature);
                    return new ExternalConfigSyncOutcome(
                        ExternalConfigSyncStatus.PendingMerge,
                        snapshot.ChangedFiles,
                        snapshot.Signature,
                        IsNewNotification: isNew);
                }

                var (nextDraft, rescue, trial) = await Task.Run(() =>
                {
                    Draft reloaded = activeCopy != null
                        ? Host.OpenCopyDraft(activeCopy)
                        : Host.OpenLiveDraft(bin);
                    RescueView? r = null;
                    Dictionary<(string, string), decimal>? t = null;
                    if (reloaded.Version is { EngineState: "Current", ReadOnly: false } &&
                        reloaded.Version.Layout.State == "Current")
                    {
                        r = Host.InspectRescue(activeCopy != null ? activeCopy.Root : bin, activeCopy);
                        if (r is { Locked: true, Conflict: "", Last.Case.Policy: "normal" })
                        {
                            try { t = Host.ReadTrialValues(activeCopy != null ? activeCopy.Root : bin, r.Last.Case, activeCopy); }
                            catch (Exception) { }
                        }
                    }
                    return (reloaded, r, t);
                }, Coordinator.ShutdownToken);

                if (!lease.IsCurrent || Session.Draft != source || Session.Copy != activeCopy || Coordinator.HasActiveWrite)
                    return new ExternalConfigSyncOutcome(ExternalConfigSyncStatus.Stale, []);

                // If user started editing while disk reload was in flight, never clobber their edits.
                if (source.Changes.Any())
                {
                    bool isNew = Session.SetExternalConfigChanges(snapshot.ChangedFiles, snapshot.Signature);
                    return new ExternalConfigSyncOutcome(
                        ExternalConfigSyncStatus.PendingMerge,
                        snapshot.ChangedFiles,
                        snapshot.Signature,
                        IsNewNotification: isNew);
                }

                if (activeCopy != null)
                {
                    Session.BindDraft(nextDraft, rescue?.Locked == true);
                    Session.RescueState = rescue;
                    Session.ApplyTrialPreview(trial);
                    return new ExternalConfigSyncOutcome(
                        ExternalConfigSyncStatus.AutoReloaded,
                        snapshot.ChangedFiles,
                        snapshot.Signature,
                        ReloadedCopyDraft: nextDraft,
                        ReloadedCopyRescue: rescue,
                        ReloadedCopyTrial: trial);
                }

                var loadOutcome = ApplyLoadedLive(bin, nextDraft, rescue, trial);
                return new ExternalConfigSyncOutcome(
                    ExternalConfigSyncStatus.AutoReloaded,
                    snapshot.ChangedFiles,
                    snapshot.Signature,
                    ReloadOutcome: loadOutcome);
            }
            catch (OperationCanceledException)
            {
                return new ExternalConfigSyncOutcome(ExternalConfigSyncStatus.Stale, []);
            }
            catch (Exception ex)
            {
                return new ExternalConfigSyncOutcome(ExternalConfigSyncStatus.Failed, [], Error: ex.Message);
            }
        }
    }

    /// <summary>
    /// 基于当前草稿重读最新磁盘配置，尽可能保留全部无冲突的未保存修改，并列出冲突项交由调用方决定。
    /// </summary>
    public async Task<ExternalConfigMergeOutcome> ReopenWithExternalChangesAsync(bool allowInsideSave = false)
    {
        if (!Session.Live || Session.Draft.Version == null ||
            (!allowInsideSave && Coordinator.HasActiveWrite) || Coordinator.IsStopped)
            return new ExternalConfigMergeOutcome(false, false);

        var source = Session.Draft;
        var activeCopy = Session.Copy;
        string bin = source.Version.DirectoryPath;
        long capturedEpoch = Coordinator.Epoch;

        try
        {
            var (fresh, conflicts, rescue, trial) = await Task.Run(() =>
            {
                var reopened = Host.ReopenDraft(source, out var conflictList);
                RescueView? r = null;
                Dictionary<(string, string), decimal>? t = null;
                if (reopened.Version is { EngineState: "Current", ReadOnly: false } &&
                    reopened.Version.Layout.State == "Current")
                {
                    r = Host.InspectRescue(activeCopy != null ? activeCopy.Root : bin, activeCopy);
                    if (r is { Locked: true, Conflict: "", Last.Case.Policy: "normal" })
                    {
                        try { t = Host.ReadTrialValues(activeCopy != null ? activeCopy.Root : bin, r.Last.Case, activeCopy); }
                        catch (Exception) { }
                    }
                }
                return (reopened, conflictList, r, t);
            }, Coordinator.ShutdownToken);

            if (!Coordinator.IsCurrent(capturedEpoch) || Session.Draft != source || Session.Copy != activeCopy)
                return new ExternalConfigMergeOutcome(true, true);

            return new ExternalConfigMergeOutcome(true, false, fresh, conflicts, rescue, trial);
        }
        catch (OperationCanceledException)
        {
            return new ExternalConfigMergeOutcome(true, true);
        }
        catch (Exception ex)
        {
            return new ExternalConfigMergeOutcome(true, false, Error: ex.Message);
        }
    }

    public void Dispose()
    {
        Coordinator.Dispose();
        Host.Dispose();
    }
}
