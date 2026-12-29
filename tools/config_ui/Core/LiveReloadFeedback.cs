internal enum SaveEffectTone
{
    AutoReload,
    PartialManual,
    ManualRequired,
    RestartOnly,
    RescueDeferred,
    EngineNotice,
    Offline
}

internal sealed record ModuleReloadCapability(
    string Section,
    bool WatchFile,
    bool InGameReloadHotkey,
    bool LogOn,
    bool FromLiveIpc,
    bool TurningWatchOn,
    bool TurningWatchOff);

internal sealed record SaveEffectReport(
    SaveEffectTone Tone,
    string Seal,
    string DialogTitle,
    string DialogBody,
    string SaveHeadline,
    string OpLogSummary,
    string? ExtraHint = null);

/// <summary>
/// 统一判定配置保存、导入、恢复与控制状态提示的真实生效路径（零 WPF 依赖）。
/// 优先采信运行中引擎 IPC 实时上报的 watch_file / reload_hotkey / log_on；
/// IPC 不可用或旧版引擎未返回这些字段时，回退到保存前磁盘 Opening 值（避免把刚从 0→1 的 HotReload 误判为已在监听）。
/// </summary>
internal static class LiveReloadFeedback
{
    internal static readonly string[] AllSections = ["240Hz", "SR_Tweaks", "SR_Coop"];

    internal static bool IsRestartField(Field f) => f.Restart || f.Reload is "重启" or "登记";

    internal static string? SectionForIniName(string name)
    {
        string file = System.IO.Path.GetFileName(name);
        if (string.Equals(file, "240Hz.ini", StringComparison.OrdinalIgnoreCase)) return "240Hz";
        if (string.Equals(file, "SR_Tweaks.ini", StringComparison.OrdinalIgnoreCase)) return "SR_Tweaks";
        if (string.Equals(file, "SR_Coop.ini", StringComparison.OrdinalIgnoreCase)) return "SR_Coop";
        return null;
    }

    internal static string ShortModuleName(string section) => section switch
    {
        "240Hz" => "240Hz",
        "SR_Tweaks" => "SR_Tweaks",
        "SR_Coop" => "SR_Coop",
        _ => section
    };

    static string JoinMods(IEnumerable<ModuleReloadCapability> caps) =>
        string.Join(L10n.IsChinese ? "、" : ", ", caps.Select(c => ShortModuleName(c.Section)));

    static string JoinSections(IEnumerable<string> sections) =>
        string.Join(L10n.IsChinese ? "、" : ", ", sections.Select(ShortModuleName));

    static bool TryOpeningFlag(Draft draft, string section, string key, bool fallback = true) =>
        draft.Values.TryGetValue((section, key), out var v) ? v.Opening == 1m : fallback;

    static bool TryCurrentFlag(Draft draft, string section, string key, bool fallback = true) =>
        draft.Values.TryGetValue((section, key), out var v) ? v.Current == 1m : fallback;

    internal static ModuleReloadCapability ResolveModuleCapability(
        Draft draft,
        string section,
        EngineIpcResponse? liveStatus)
    {
        var liveMod = liveStatus?.Modules.FirstOrDefault(m =>
            string.Equals(m.Name, section, StringComparison.OrdinalIgnoreCase));

        bool openingWatch = TryOpeningFlag(draft, section, "HotReload", fallback: true);
        bool openingHotkeys = TryOpeningFlag(draft, section, "Hotkeys", fallback: true);
        bool openingReloadKey = TryOpeningFlag(draft, section, "ReloadHotkey", fallback: true);
        bool openingF9 = openingHotkeys && openingReloadKey;
        bool openingLog = TryOpeningFlag(draft, section, "Log", fallback: true);

        bool watch = liveMod?.WatchFile ?? openingWatch;
        bool f9 = liveMod?.ReloadHotkey ?? openingF9;
        bool logOn = liveMod?.LogOn ?? openingLog;
        bool fromIpc = liveMod?.WatchFile.HasValue == true;

        bool currentWatch = TryCurrentFlag(draft, section, "HotReload", fallback: watch);
        bool turningOn = !watch && currentWatch;
        bool turningOff = watch && !currentWatch;

        return new ModuleReloadCapability(section, watch, f9, logOn, fromIpc, turningOn, turningOff);
    }

    internal static SaveEffectReport EvaluateDraftSave(
        Draft draft,
        Value[] changes,
        bool isRunning,
        bool overrideLocked,
        string? engineNotice,
        EngineIpcResponse? liveStatus,
        Func<Value, string> formatItemLabel)
    {
        if (overrideLocked)
        {
            return new SaveEffectReport(
                SaveEffectTone.RescueDeferred,
                T("⟦ 救援中 · 写入个人 INI ⟧"),
                T("▲ 当前处于 [666] 救援模式 · 可继续保存"),
                T("个人 INI 改动将写入磁盘，但救援期间不会当场生效，将在解除 [666] 救援后生效。"),
                T("[保存完成] 已写入个人 INI · 救援期间暂不生效（解除 [666] 救援后生效）"),
                T("游戏配置已保存 · 救援解除后生效"));
        }

        if (!string.IsNullOrEmpty(engineNotice))
        {
            return new SaveEffectReport(
                SaveEffectTone.EngineNotice,
                T("⟦ 仅写入磁盘 ⟧"),
                T("ℹ 引擎状态提示 · 仅写入个人 INI"),
                engineNotice,
                T("[保存完成] 已写入磁盘 · {0}", engineNotice),
                T("游戏配置已保存 · 待引擎就绪后生效"));
        }

        string[] restartItems = changes.Where(c => IsRestartField(c.F)).Select(formatItemLabel).Distinct().ToArray();
        Value[] liveChanges = changes.Where(c => !IsRestartField(c.F)).ToArray();
        string restartList = string.Join("、", restartItems);

        if (!isRunning)
        {
            if (restartItems.Length > 0 && liveChanges.Length == 0)
            {
                return new SaveEffectReport(
                    SaveEffectTone.Offline,
                    T("⟦ 含重启生效项 ⟧"),
                    T("◈ 保存生效时机"),
                    T("本次改动（{0}）将在下次启动游戏时生效。", restartList),
                    T("[保存完成] 已写入磁盘 · 下次启动游戏生效（{0}）", restartList),
                    T("游戏配置已保存 · 下次启动生效"));
            }

            string[] liveSections = liveChanges.Select(c => c.Schema.Section).Distinct().ToArray();
            string[] watchOffAfter = liveSections.Where(s => !TryCurrentFlag(draft, s, "HotReload", fallback: true)).ToArray();
            string offlineBody = restartItems.Length > 0
                ? (watchOffAfter.Length > 0
                    ? T("写入后即时落盘，下次启动游戏生效；其中 {0} 需重启游戏生效，且 {1} 当前已关闭自动热重载。", restartList, JoinSections(watchOffAfter))
                    : T("除 {0} 需重启游戏生效外，其余改动在开启自动热重载时支持游戏运行中热重载。", restartList))
                : (watchOffAfter.Length > 0
                    ? T("写入后即时落盘，下次启动游戏生效；注意 {0} 当前已关闭自动热重载，后续局内改配置需手动重载。", JoinSections(watchOffAfter))
                    : T("写入后即时落盘；游戏运行中修改在开启自动热重载时将自动生效。"));
            string offlineHeadline = restartItems.Length > 0
                ? T("[保存完成] 已写入磁盘 · {0} 需重启生效，其余将在启动后生效", restartList)
                : (watchOffAfter.Length > 0
                    ? T("[保存完成] 已写入磁盘 · 原文件已自动备份（{0} 已关闭自动热重载）", JoinSections(watchOffAfter))
                    : T("[保存完成] 已写入磁盘 · 原文件已自动备份"));
            return new SaveEffectReport(
                SaveEffectTone.Offline,
                restartItems.Length > 0 ? T("⟦ 含重启生效项 ⟧") : T("⟦ 即时落盘 ⟧"),
                T("◈ 保存生效时机"),
                offlineBody,
                offlineHeadline,
                restartItems.Length > 0
                    ? T("游戏配置已保存（其中 {0} 需重启游戏生效）", restartList)
                    : T("游戏配置已保存"));
        }

        if (liveChanges.Length == 0)
        {
            return new SaveEffectReport(
                SaveEffectTone.RestartOnly,
                T("⟦ 需重启生效 ⟧"),
                T("⚡ 检测到游戏正在运行 · 本次改动需重启生效"),
                T("本次修改的 {0} 需重启游戏后生效，本次写盘不会在当前局内立即改变运行效果。", restartList),
                T("[保存完成] 已写入磁盘 · 本次改动（{0}）需重启游戏生效", restartList),
                T("游戏配置已保存 · 需重启游戏生效（{0}）", restartList));
        }

        string[] affectedSections = liveChanges.Select(c => c.Schema.Section).Distinct().ToArray();
        var caps = affectedSections.Select(s => ResolveModuleCapability(draft, s, liveStatus)).ToArray();
        return BuildRunningReport(caps, restartItems);
    }

    internal static SaveEffectReport EvaluateFileTransfer(
        Draft draft,
        SavePlan plan,
        bool isRunning,
        bool overrideLocked,
        string? engineNotice,
        bool isCommentRewrite,
        EngineIpcResponse? liveStatus)
    {
        if (overrideLocked)
        {
            return new SaveEffectReport(
                SaveEffectTone.RescueDeferred,
                T("⟦ 救援中 · 写入个人 INI ⟧"),
                T("▲ 当前处于 [666] 救援模式"),
                T("本次写入仅更新个人 INI，将在解除 [666] 救援后生效。"),
                T("已写入个人 INI（救援期间暂不生效，解除救援后生效）"),
                T("已写入个人 INI · 救援解除后生效"));
        }

        if (!string.IsNullOrEmpty(engineNotice))
        {
            return new SaveEffectReport(
                SaveEffectTone.EngineNotice,
                T("⟦ 仅写入磁盘 ⟧"),
                T("ℹ 引擎状态提示"),
                engineNotice,
                engineNotice,
                T("已写入磁盘 · 待引擎就绪后生效"));
        }

        if (isCommentRewrite)
        {
            return new SaveEffectReport(
                SaveEffectTone.Offline,
                T("⟦ 仅更新注释 ⟧"),
                T("◈ 仅转换 INI 注释语言"),
                T("本次写入仅更新注释文本，所有个人参数值原样保留，不会改变游戏内功能表现。"),
                T("INI 注释语言已更新（个人参数原样保留）"),
                T("INI 注释已更新"));
        }

        if (!isRunning)
        {
            return new SaveEffectReport(
                SaveEffectTone.Offline,
                T("⟦ 即时落盘 ⟧"),
                T("◈ 写入磁盘"),
                T("写入后即时落盘，下次启动游戏生效。"),
                T("已写入磁盘"),
                T("已写入磁盘"));
        }

        string[] sections = plan.Files
            .Select(f => SectionForIniName(f.Name))
            .Where(s => s != null)
            .Cast<string>()
            .Distinct(StringComparer.OrdinalIgnoreCase)
            .ToArray();
        if (sections.Length == 0) sections = AllSections;

        var caps = sections.Select(s => ResolveModuleCapability(draft, s, liveStatus)).ToArray();
        return BuildRunningReport(caps, []);
    }

    static SaveEffectReport BuildRunningReport(ModuleReloadCapability[] caps, string[] restartItems)
    {
        var autoMods = caps.Where(c => c.WatchFile).ToArray();
        var manualF9Mods = caps.Where(c => !c.WatchFile && c.InGameReloadHotkey).ToArray();
        var ipcOnlyMods = caps.Where(c => !c.WatchFile && !c.InGameReloadHotkey).ToArray();
        var turningOnMods = caps.Where(c => c.TurningWatchOn).ToArray();
        var turningOffMods = caps.Where(c => c.TurningWatchOff).ToArray();
        string restartList = string.Join("、", restartItems);

        if (manualF9Mods.Length == 0 && ipcOnlyMods.Length == 0)
        {
            string body = restartItems.Length > 0
                ? T("除 {0} 需重启游戏生效外，受影响模块均已开启自动热重载，保存后将自动热重载生效。", restartList)
                : T("受影响模块均已开启自动热重载，保存后将自动热重载生效。");
            if (turningOffMods.Length > 0)
                body += T("（注意：本次将关闭 {0} 的自动热重载，后续局内改配置需手动重载。）", JoinMods(turningOffMods));

            string headline = restartItems.Length > 0
                ? T("[保存完成] 已写入磁盘 · 除 {0} 需重启外，其余将自动热重载生效", restartList)
                : T("[保存完成] 已写入磁盘 · 已启用自动热重载，游戏运行中将自动生效");
            if (turningOffMods.Length > 0)
                headline += T("（{0} 此后将关闭自动热重载）", JoinMods(turningOffMods));

            string opSummary = restartItems.Length > 0
                ? T("游戏配置已保存 · 自动热重载（其中 {0} 需重启游戏生效）", restartList)
                : T("游戏配置已保存 · 自动热重载生效");

            return new SaveEffectReport(
                SaveEffectTone.AutoReload,
                restartItems.Length > 0 ? T("⟦ 部分需重启 ⟧") : T("⟦ 自动热重载 ⟧"),
                T("⚡ 检测到游戏正在运行 · 可继续保存"),
                body,
                headline,
                opSummary);
        }

        string manualGuide;
        if (ipcOnlyMods.Length > 0 && manualF9Mods.Length == 0)
        {
            manualGuide = T("{0} 当前未开启自动热重载且游戏内 Ctrl+F9 已关闭，本次写入不会自动生效、游戏内按 Ctrl+F9 也无效；请在本工具点击 [25] 立即重载配置（或在本工具窗口按 Ctrl+F9），或重启游戏生效。",
                JoinMods(ipcOnlyMods));
        }
        else if (ipcOnlyMods.Length == 0)
        {
            manualGuide = T("{0} 当前未开启自动热重载，本次写入不会自动生效；请在本工具点击 [25] 立即重载配置、切到游戏按 Ctrl+F9，或重启游戏生效。",
                JoinMods(manualF9Mods));
        }
        else
        {
            manualGuide = T("{0} 未开启自动热重载且游戏内 Ctrl+F9 已关闭（请在本工具点 [25] 立即重载配置/按 Ctrl+F9 或重启生效）；{1} 未开启自动热重载（可点 [25] 或切到游戏按 Ctrl+F9 重载）。",
                JoinMods(ipcOnlyMods), JoinMods(manualF9Mods));
        }

        string extra = "";
        if (turningOnMods.Length > 0)
            extra += T("（注：{0} 本次刚重新开启自动热重载，因运行中尚未监听文件，需先手动重载一次或重启以激活。）", JoinMods(turningOnMods));
        if (restartItems.Length > 0)
            extra += T("（另：{0} 需重启游戏生效。）", restartList);

        if (autoMods.Length == 0)
        {
            string headline = ipcOnlyMods.Length > 0 && manualF9Mods.Length == 0
                ? T("[保存完成] 已写入磁盘 · 但未自动热重载（{0} 自动热重载与游戏内 Ctrl+F9 均已关闭，请点本工具 [25] 立即重载或按本工具 Ctrl+F9）", JoinMods(ipcOnlyMods))
                : T("[保存完成] 已写入磁盘 · 但未自动热重载（{0} 未开自动热重载，请点本工具 [25] 立即重载或重启游戏）", JoinMods(caps));
            if (turningOnMods.Length > 0)
                headline += T(" · 刚开启的自动热重载需先手动重载一次激活");
            return new SaveEffectReport(
                SaveEffectTone.ManualRequired,
                T("⟦ 未自动热重载 ⟧"),
                T("▲ 游戏运行中 · 自动热重载已关闭"),
                manualGuide + extra,
                headline,
                T("游戏配置已保存 · 未自动热重载（需在本工具点 [25] 重载或重启）"),
                manualGuide + extra);
        }

        string partialBody = T("{0} 将自动热重载生效；但 {1}", JoinMods(autoMods), manualGuide) + extra;
        string partialHeadline = T("[保存完成] 已写入磁盘 · {0} 自动热重载，但 {1} 未自动热重载（请点本工具 [25] 立即重载）",
            JoinMods(autoMods), JoinMods(manualF9Mods.Concat(ipcOnlyMods)));
        return new SaveEffectReport(
            SaveEffectTone.PartialManual,
            T("⟦ 部分未自动重载 ⟧"),
            T("▲ 游戏运行中 · 部分模块未开启自动热重载"),
            partialBody,
            partialHeadline,
            T("游戏配置已保存 · 部分模块未自动热重载（{0}）", JoinMods(manualF9Mods.Concat(ipcOnlyMods))),
            partialBody);
    }

    internal static string? DescribeDisabledControls(Draft draft)
    {
        var items = new List<string>();
        foreach (string sec in AllSections)
        {
            var off = new List<string>();
            if (!TryCurrentFlag(draft, sec, "HotReload", fallback: true)) off.Add(T("热重载"));
            bool hk = TryCurrentFlag(draft, sec, "Hotkeys", fallback: true);
            bool rf = TryCurrentFlag(draft, sec, "ReloadHotkey", fallback: true);
            if (!hk) off.Add(T("快捷键"));
            else if (!rf) off.Add(T("Ctrl+F9重载"));
            if (!TryCurrentFlag(draft, sec, "Log", fallback: true)) off.Add(T("日志"));
            if (off.Count > 0)
                items.Add($"{sec}({string.Join("/", off)})");
        }
        return items.Count == 0 ? null : string.Join(L10n.IsChinese ? "、" : ", ", items);
    }

    internal static bool AnyHotReloadDisabled(Draft draft) =>
        AllSections.Any(sec => !TryCurrentFlag(draft, sec, "HotReload", fallback: true));
}
