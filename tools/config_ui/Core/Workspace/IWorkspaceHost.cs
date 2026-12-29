using System.Diagnostics;
using System.IO;
using System.Threading;

/// <summary>
/// SRConfig 前端业务层的可注入宿主边界（零 WPF 依赖）。
/// 通过替换宿主实现替代散落在业务代码中的 if (inTest) 硬编码分支，
/// 使真实业务逻辑可在无窗口测试中直接运行，同时兼容既有 WPF UI 预览测试。
/// </summary>
internal interface IWorkspaceHost : IDisposable
{
    /// <summary>是否允许在无真实磁盘目录时使用内存救援演练态（仅用于 UI 预览测试）。</summary>
    bool UseInMemoryFallback { get; }

    /// <summary>是否允许向本机用户目录读写界面偏好（视图模式/演出/批量暂停）。</summary>
    bool EnablePreferencePersistence { get; }

    /// <summary>是否启用后台进程定时监测。</summary>
    bool EnableBackgroundMonitor { get; }

    /// <summary>是否默认播放界面演出动画。</summary>
    bool EnableTheaterByDefault { get; }

    /// <summary>是否允许自动执行实时目录磁盘载入与关闭未保存确认。</summary>
    bool EnableLiveDiskWorkflow { get; }

    string[] FindGames();
    Draft OpenLiveDraft(string bin);
    Draft OpenCopyDraft(ConfigCopy copy);
    Draft ReopenDraft(Draft current, out List<string> conflicts);
    ExternalConfigChangeSnapshot DetectExternalConfigChanges(Draft draft);
    string PrimaryMaintenance(string bin);
    RescueView InspectRescue(string bin, ConfigCopy? copy = null);
    GamePhase GetRescuePhase(bool seenGame);
    Dictionary<(string, string), decimal>? ReadTrialValues(string bin, RescueCase item, ConfigCopy? copy = null);
    string ApplyConfig(SavePlan plan, Action<string>? onDiff = null);
    void ChangeOverride(string bin, bool ending, ConfigLayout? layout, string token,
        Guid sceneId, string? exitPreview, bool detail, ConfigCopy? copy, bool allowRunning,
        bool skipScene = false, string initialPolicy = "standard", string initialProofs = "", string initialScope = "");
    string ForceClearRescue(string bin, ConfigCopy? copy);
    void SwitchMode(string bin, string token, PluginTools.ModeOption? choice, ConfigCopy? copy, bool allowRunning);
    RescueView SetDisableMask(string bin, string token, uint mask, ConfigCopy? copy);
    PluginTools.LiveRescueSyncResult TrySyncLiveRescue(string bin, ConfigCopy? copy);
    PluginTools.SceneEvidence PreserveScene(string bin, string token, Guid expectedId, ConfigCopy? copy, bool allowRunning);
    void EndPreservation(string bin, string token, Guid expectedId, ConfigCopy? copy);
    string ExportGaps(string bin, string token, string detail, ConfigCopy? copy);
    string SceneSummary(string bin, RescueView view, out bool ready, out Guid sceneId, ConfigCopy? copy);
    string ExitPreview(string bin, RescueView view, out string summary, ConfigCopy? copy);
    PluginTools.ModeOption[] PreviewModes(string bin, RescueView view, out string observation, ConfigCopy? copy);
    string CurrentRescue(string bin, RescueView view, string? session, EngineIpcResponse? liveSnapshot = null);
    string DescribeRescueSnapshot(RescueView view, EngineIpcResponse snapshot);

    string SendLiveReload(string? expectedBin);
    string SendLiveCapture(string? expectedBin);
    EngineIpcResponse? QueryLiveStatus(string? expectedBin);
    PluginTools.Observation PollMonitor(string? bin);
    void ResetMonitorSession();

    string? ResolvePreferenceToRead(string fileName, bool includeLegacy = true);
    void SaveNamedPreference(string fileName, byte[] data);
}

/// <summary>
/// 生产环境默认宿主：直接对接 PluginTools、GameProcessLocator、EngineIpcClient、GameMonitor 与 UserDataStore。
/// </summary>
internal class LiveWorkspaceHost : IWorkspaceHost
{
    PluginTools.GameMonitor? monitor;

    public virtual bool UseInMemoryFallback => false;
    public virtual bool EnablePreferencePersistence => true;
    public virtual bool EnableBackgroundMonitor => true;
    public virtual bool EnableTheaterByDefault => true;
    public virtual bool EnableLiveDiskWorkflow => true;

    public virtual string[] FindGames() => PluginTools.FindGames();

    public virtual Draft OpenLiveDraft(string bin) => new(PluginTools.Bin(bin));

    public virtual Draft OpenCopyDraft(ConfigCopy copy) => copy.Read();

    public virtual Draft ReopenDraft(Draft current, out List<string> conflicts) => current.Reopen(out conflicts);

    public virtual ExternalConfigChangeSnapshot DetectExternalConfigChanges(Draft draft) =>
        ConfigChangeMonitor.DetectExternalChanges(draft);

    public virtual string PrimaryMaintenance(string bin) => PluginTools.PrimaryMaintenance(bin);

    public virtual RescueView InspectRescue(string bin, ConfigCopy? copy = null) =>
        PluginTools.InspectRescue(bin, copy);

    public virtual GamePhase GetRescuePhase(bool seenGame) => PluginTools.RescuePhase(seenGame);

    public virtual Dictionary<(string, string), decimal>? ReadTrialValues(string bin, RescueCase item, ConfigCopy? copy = null) =>
        PluginTools.TrialValues(bin, item, copy);

    public virtual string ApplyConfig(SavePlan plan, Action<string>? onDiff = null) =>
        PluginTools.ApplyConfig(plan, onDiff);

    public virtual void ChangeOverride(string bin, bool ending, ConfigLayout? layout, string token,
        Guid sceneId, string? exitPreview, bool detail, ConfigCopy? copy, bool allowRunning,
        bool skipScene = false, string initialPolicy = "standard", string initialProofs = "", string initialScope = "") =>
        PluginTools.ChangeOverride(bin, ending, layout, token,
            sceneId: sceneId, exitPreview: exitPreview, detail: detail, copy: copy, allowRunning: allowRunning,
            skipScene: skipScene, initialPolicy: initialPolicy, initialProofs: initialProofs, initialScope: initialScope);

    public virtual string ForceClearRescue(string bin, ConfigCopy? copy) =>
        PluginTools.ForceClearRescue(bin, copy);

    public virtual void SwitchMode(string bin, string token, PluginTools.ModeOption? choice, ConfigCopy? copy, bool allowRunning) =>
        PluginTools.SwitchMode(bin, token, choice, copy: copy, allowRunning: allowRunning);

    public virtual RescueView SetDisableMask(string bin, string token, uint mask, ConfigCopy? copy) =>
        PluginTools.SetDisableMask(bin, token, mask, copy);

    public virtual PluginTools.LiveRescueSyncResult TrySyncLiveRescue(string bin, ConfigCopy? copy) =>
        PluginTools.TrySyncLiveRescue(bin, copy);

    public virtual PluginTools.SceneEvidence PreserveScene(string bin, string token, Guid expectedId, ConfigCopy? copy, bool allowRunning) =>
        PluginTools.PreserveScene(bin, token, expectedId: expectedId, copy: copy, allowRunning: allowRunning);

    public virtual void EndPreservation(string bin, string token, Guid expectedId, ConfigCopy? copy) =>
        PluginTools.EndPreservation(bin, token, expectedId, copy);

    public virtual string ExportGaps(string bin, string token, string detail, ConfigCopy? copy) =>
        PluginTools.ExportGaps(bin, token, detail, copy);

    public virtual string SceneSummary(string bin, RescueView view, out bool ready, out Guid sceneId, ConfigCopy? copy) =>
        PluginTools.SceneSummary(bin, view, out ready, out sceneId, copy);

    public virtual string ExitPreview(string bin, RescueView view, out string summary, ConfigCopy? copy) =>
        PluginTools.ExitPreview(bin, view, out summary, copy);

    public virtual PluginTools.ModeOption[] PreviewModes(string bin, RescueView view, out string observation, ConfigCopy? copy) =>
        PluginTools.PreviewModes(bin, view, out observation, copy);

    public virtual string CurrentRescue(string bin, RescueView view, string? session, EngineIpcResponse? liveSnapshot = null) =>
        PluginTools.CurrentRescue(bin, view, session, liveSnapshot);

    public virtual string DescribeRescueSnapshot(RescueView view, EngineIpcResponse snapshot) =>
        PluginTools.DescribeRescueSnapshot(view, snapshot);

    public virtual string SendLiveReload(string? expectedBin) => ReloadInGame(expectedBin);

    public virtual string SendLiveCapture(string? expectedBin) => CaptureFromGame(expectedBin);

    public virtual EngineIpcResponse? QueryLiveStatus(string? expectedBin) => QueryLiveEngineStatus(expectedBin);

    public virtual PluginTools.Observation PollMonitor(string? bin)
    {
        monitor ??= new PluginTools.GameMonitor();
        return monitor.Poll(bin);
    }

    public virtual void ResetMonitorSession()
    {
        monitor?.Dispose();
        monitor = null;
    }

    public virtual string? ResolvePreferenceToRead(string fileName, bool includeLegacy = true) =>
        UserDataStore.ResolvePreferenceToRead(fileName, includeLegacy);

    public virtual void SaveNamedPreference(string fileName, byte[] data) =>
        UserDataStore.SaveNamedPreference(fileName, data);

    public virtual void Dispose() => ResetMonitorSession();

    public static string? ResolveLiveGame(
        string? expectedBin,
        string action,
        out Process? matched,
        out string? matchedBin,
        out DateTime startUtc)
    {
        matched = null;
        matchedBin = null;
        startUtc = default;
        using var live = GameProcessLocator.Query("SnowRunner", expectedBin);
        if (expectedBin == null)
        {
            var resolved = live.Snapshots
                .Where(m => m.ImagePath != null && Path.GetDirectoryName(m.ImagePath) != null)
                .Select(m => (Snap: m, Dir: Path.GetDirectoryName(m.ImagePath)!))
                .ToArray();
            if (resolved.Length == 1)
            {
                var (snap, dir) = resolved[0];
                var proc = live.GetProcess(snap.Pid);
                if (proc == null || GameProcessLocator.IsExited(proc) || snap.StartUtc is not DateTime started)
                    return T("游戏进程正在退出或状态不可读，未发送{0}请求。", action);
                startUtc = started;
                matched = live.DetachProcess(snap.Pid);
                matchedBin = dir;
                return null;
            }
            if (resolved.Length > 1) return T("检测到多个游戏进程，未发送{0}请求。", action);
            if (live.UnreadableCount > 0) return T("无法读取游戏进程目录（可能正在退出或权限受限），未发送{0}请求。", action);
            return T("未检测到游戏，请先启动 SnowRunner。");
        }
        if (live.Snapshots.Length == 1)
        {
            var snap = live.Snapshots[0];
            var proc = live.GetProcess(snap.Pid);
            if (GameProcessLocator.IsExited(proc) || snap.StartUtc is not DateTime started)
                return T("游戏进程正在退出或状态不可读，未发送{0}请求。", action);
            startUtc = started;
            matched = live.DetachProcess(snap.Pid);
            matchedBin = Path.TrimEndingDirectorySeparator(Path.GetFullPath(expectedBin));
            return null;
        }
        if (live.Snapshots.Length > 1) return T("检测到多个游戏进程，未发送{0}请求。", action);
        if (live.UnreadableCount > 0) return T("无法读取游戏进程目录（可能正在退出或权限受限），未发送{0}请求。", action);
        if (live.OtherTargetCount > 0) return T("当前游戏与选定目录不符，未发送{0}请求。", action);
        return T("未检测到游戏，请先启动 SnowRunner。");
    }

    public static EngineIpcResponse? QueryLiveEngineStatus(string? expectedBin)
    {
        try
        {
            if (ResolveLiveGame(expectedBin, T("查询状态"), out var game, out _, out DateTime startUtc) != null || game == null)
                return null;
            using var liveGame = game;
            if (GameProcessLocator.IsExited(liveGame)) return null;
            string session = PluginTools.LaunchKey(liveGame.Id, startUtc.ToFileTimeUtc());
            var call = EngineIpcClient.QueryStatus(liveGame.Id, 450);
            if (call.Status != EngineIpcCallStatus.Ok || call.Response is not { } resp)
                return null;
            return EngineIpcClient.MatchesProcessSession(resp, session, liveGame.Id) ? resp : null;
        }
        catch (Exception)
        {
            return null;
        }
    }

    public static string ReloadInGame(string? expectedBin)
    {
        if (ResolveLiveGame(expectedBin, T("重载"), out var game, out string? bin, out DateTime startUtc) is string error)
            return error;
        using var liveGame = game!;
        if (GameProcessLocator.IsExited(liveGame)) return T("游戏进程已退出，未发送重载请求。");
        PluginLayout? layout = null;
        EngineContract? contract = null;
        string? session = null;
        if (bin != null)
        {
            try
            {
                var candidate = PluginTools.ResolveLayout(bin);
                if (candidate.Status == "启用" && candidate.Engine != null)
                {
                    string enginePath = Path.Combine(bin, candidate.Engine);
                    contract = EngineContract.Read(enginePath, FileAccessBoundary.Digest(enginePath));
                    layout = candidate;
                    session = PluginTools.LaunchKey(liveGame.Id, startUtc.ToFileTimeUtc());
                }
            }
            catch { /* Proceed with direct IPC identity check when layout is unavailable. */ }
        }
        if (contract is { SupportsIpc: false })
            return T("当前运行的是旧版引擎，不支持实时重载通道，请退出游戏并更新插件（或切到游戏按 Ctrl+F9）。");

        var call = EngineIpcClient.Reload(liveGame.Id, 3000);
        if (call.Status == EngineIpcCallStatus.AccessDenied)
            return T("检测到运行中的游戏，但当前前端权限受限无法连接引擎实时通道（请以与游戏相同的用户/权限运行 SRConfig，或切到游戏按 Ctrl+F9）。");
        if (call.Status == EngineIpcCallStatus.Unavailable)
            return T("未检测到引擎实时通道，请确认已加载最新插件并完成启动初始化（或切到游戏按 Ctrl+F9）。");
        if (call.Status == EngineIpcCallStatus.Timeout)
            return T("引擎实时通道重载超时，请稍后重试（或切到游戏按 Ctrl+F9）。");
        if (call.Status != EngineIpcCallStatus.Ok || call.Response is not { } resp)
            return T("引擎实时通道响应异常（{0}），请检查插件版本或运行日志。", call.Detail);
        if (session != null && !EngineIpcClient.MatchesProcessSession(resp, session, liveGame.Id))
            return T("实时通道返回的进程会话与目标游戏不一致，已拒绝确认。");

        string diffNote = layout?.Engine != null && contract?.Build != null &&
            !EngineIpcClient.MatchesSession(resp, session, liveGame.Id, contract.Build, layout.Engine)
            ? T("（提示：运行中引擎构建 {0} 与磁盘当前文件 {1} 不同，重启游戏后将加载磁盘新版）", resp.Build, contract.Build)
            : "";

        if (resp.Ok)
            return T("已确认游戏当场重载生效（成功重载 {0} 个模块，耗时 {1} ms）{2}。", resp.Reloaded, call.ElapsedMs, diffNote);
        string reason = !string.IsNullOrEmpty(resp.FailedMod)
            ? T("模块 {0} 重载失败（错误码 {1}）", resp.FailedMod, resp.FailedError)
            : T("模块重载失败");
        return T("游戏已收到重载请求，但{0}，请检查配置或运行日志{1}。", reason, diffNote);
    }

    public static string CaptureFromGame(string? expectedBin)
    {
        if (ResolveLiveGame(expectedBin, T("抓拍"), out var game, out string? bin, out DateTime startUtc) is string error)
            return error;
        using (game!)
        {
            if (bin == null || game == null || GameProcessLocator.IsExited(game))
                return T("无法确定游戏目录，未发送请求。");
            PluginLayout? layout = null;
            EngineContract? contract = null;
            string session = PluginTools.LaunchKey(game.Id, startUtc.ToFileTimeUtc());
            try
            {
                layout = PluginTools.ResolveLayout(bin);
                if (layout.Engine != null)
                {
                    string enginePath = Path.Combine(bin, layout.Engine);
                    contract = EngineContract.Read(enginePath, FileAccessBoundary.Digest(enginePath));
                }
            }
            catch { }
            if (contract is { SupportsIpc: false })
                return T("当前运行的是旧版引擎，不支持实时抓拍通道，请退出游戏并更新插件（或切到游戏按 Ctrl+F12）。");

            var call = EngineIpcClient.Capture(game.Id, 3000);
            if (call.Status == EngineIpcCallStatus.AccessDenied)
                return T("检测到运行中的游戏，但当前前端权限受限无法连接引擎实时通道（请以与游戏相同的用户/权限运行 SRConfig，或切到游戏按 Ctrl+F12）。");
            if (call.Status == EngineIpcCallStatus.Unavailable)
                return T("抓拍服务尚未就绪，请确认最新插件已加载完成（或切到游戏按 Ctrl+F12）。");
            if (call.Status == EngineIpcCallStatus.Timeout)
                return T("抓拍请求超时，请稍后重试（或切到游戏按 Ctrl+F12）。");
            if (call.Status != EngineIpcCallStatus.Ok || call.Response is not { } resp)
                return T("抓拍通道响应异常（{0}），请检查插件版本。", call.Detail);
            if (!EngineIpcClient.MatchesProcessSession(resp, session, game.Id))
                return T("实时通道返回的进程会话与目标游戏不一致，已拒绝确认。");

            string diffNote = layout?.Engine != null && contract?.Build != null &&
                !EngineIpcClient.MatchesSession(resp, session, game.Id, contract.Build, layout.Engine)
                ? T("（提示：运行中引擎构建 {0} 与磁盘当前文件 {1} 不同）", resp.Build, contract.Build)
                : "";

            if (resp.Ok)
            {
                string file = string.IsNullOrEmpty(resp.CaptureFile) ? T("(已写入)") : resp.CaptureFile;
                return T("发现本局手动快照 #{0}  {1}（耗时 {2} ms）{3}", resp.CaptureId, file, call.ElapsedMs, diffNote);
            }
            return resp.CaptureReason switch
            {
                "disabled" => T("游戏已拒绝抓拍：手动黑匣子抓拍已关闭（请在 [110] 黑匣子与日志开启 [20] 手动抓拍键，或在 [109] 快捷键下开启 ManualSnapshotHotkey）。"),
                "manual_budget" => T("游戏已拒绝抓拍：本局手动快照导出次数已达上限。"),
                _ => T("游戏已收到抓拍请求，但写入快照文件失败（请检查日志目录权限或磁盘空间）。")
            };
        }
    }
}

/// <summary>
/// UI 预览测试宿主（供 EraWindow(inTest: true) 使用）：
/// 禁用本机偏好写盘、后台监测轮询与启动磁盘探测，允许无磁盘目录的纯内存救援演练。
/// </summary>
internal sealed class PreviewTestWorkspaceHost : LiveWorkspaceHost
{
    public override bool UseInMemoryFallback => true;
    public override bool EnablePreferencePersistence => false;
    public override bool EnableBackgroundMonitor => false;
    public override bool EnableTheaterByDefault => false;
    public override bool EnableLiveDiskWorkflow => false;

    public override EngineIpcResponse? QueryLiveStatus(string? expectedBin) => null;
    public override string? ResolvePreferenceToRead(string fileName, bool includeLegacy = true) => null;
    public override void SaveNamedPreference(string fileName, byte[] data) { }
}
