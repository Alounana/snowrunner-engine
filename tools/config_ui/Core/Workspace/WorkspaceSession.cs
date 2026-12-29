using System.IO;

internal enum WorkspaceLockMode
{
    None,
    Standby,
    Override
}

/// <summary>
/// SRConfig 前端核心业务状态容器（零 WPF 依赖）。
/// 集中管理当前配置草稿、目标目录/副本上下文、锁态推导、救援状态与监测读数，
/// 供 WPF 窗体绑定投影与无窗口自动化回归共用同一真源。
/// </summary>
internal sealed class WorkspaceSession
{
    public static string[] ConfigPageNames =>
    [
        T("全部配置"), T("驾驶与传动"), T("物理与镜头"), T("底盘与越野"), T("泥雪、水与冰"),
        T("撞击与损伤"), T("绞盘、拖车与吊装"), T("联机"), T("特殊情况下可以开启"), T("模块与快捷键")
    ];

    public static string DefaultCaptureStatus =>
        T("启动游戏后可在这里抓拍黑匣子快照，或立即重载配置（等同游戏内 Ctrl+F9）。");

    public static string DefaultMissingReason => T("未定位到已安装配套引擎的游戏目录");

    public Draft Draft { get; set; } = new();
    public string? GameBin { get; set; }
    public ConfigCopy? Copy { get; set; }
    public bool EditingCopy => Copy != null;
    public string Destination => EditingCopy ? T("配置副本") : T("游戏配置");

    public bool PluginDetected { get; set; } = true;
    public bool PreviewUnlock { get; set; }
    public bool PreviewStandby { get; set; }
    public string PluginMissingReason { get; set; } = DefaultMissingReason;
    public string? EngineNotice { get; set; }
    public string[] DetectedGameBins { get; set; } = [];

    public bool ForceDefaultOverride { get; set; }
    public RescueView? RescueState { get; set; }
    public string? VerifiedToken { get; set; }
    public string VerifiedStatus { get; set; } = "";
    public bool SeenRescueGame { get; set; }
    public Guid SceneId { get; set; }
    public bool TestCautious { get; set; }
    public uint TestDisableMask { get; set; }

    public Dictionary<Field, decimal> TrialPreview { get; } = new(ReferenceEqualityComparer.Instance);
    public Dictionary<Field, string> FieldSections { get; } = new(ReferenceEqualityComparer.Instance);

    public PluginTools.Observation Reading { get; set; } = new(T("等待检测"), T("待确认"), "");
    public PluginTools.Observation? Incident { get; set; }
    public string CaptureStatus { get; set; } = DefaultCaptureStatus;
    public string[] ExternalChangedFiles { get; private set; } = [];
    public string ExternalChangeSignature { get; private set; } = "";
    public string DismissedExternalChangeSignature { get; private set; } = "";
    public bool HasExternalConfigChanges => ExternalChangedFiles.Length > 0;
    public bool ShouldShowExternalChangeBanner =>
        HasExternalConfigChanges && !string.Equals(ExternalChangeSignature, DismissedExternalChangeSignature, StringComparison.Ordinal);
    public string ExternalChangeSummary => ExternalChangedFiles.Length == 0 ? "" : string.Join(L10n.IsChinese ? "、" : ", ", ExternalChangedFiles);

    public bool StandbyLocked => (!PluginDetected && !PreviewUnlock) || (PluginDetected && PreviewStandby);
    public bool OverrideLocked => !StandbyLocked && ForceDefaultOverride;
    public bool ConfigLocked => StandbyLocked;

    public WorkspaceLockMode LockMode => StandbyLocked
        ? WorkspaceLockMode.Standby
        : (OverrideLocked ? WorkspaceLockMode.Override : WorkspaceLockMode.None);

    public bool PreviewWithoutPlugin => !PluginDetected && PreviewUnlock;

    public bool Live => Draft.Version != null && !PreviewWithoutPlugin && !StandbyLocked;

    public bool IsAllDefaultConfig => Draft.Values.Values.All(v => !v.Available || v.Current == v.F.Default);

    public string? ActiveTargetRoot => EditingCopy ? Copy!.Root : GameBin ?? Draft.Version?.DirectoryPath;

    public event Action? StateChanged;

    public void NotifyChanged() => StateChanged?.Invoke();

    public void BindDraft(Draft next, bool rescue = false)
    {
        Draft = next;
        TrialPreview.Clear();
        FieldSections.Clear();
        foreach (var ((section, _), value) in next.Values)
            FieldSections[value.F] = section;
        SceneId = Guid.Empty;
        VerifiedToken = null;
        VerifiedStatus = "";
        RescueState = null;
        SeenRescueGame = false;
        TestCautious = false;
        TestDisableMask = 0;
        ForceDefaultOverride = rescue;
        ExternalChangedFiles = [];
        ExternalChangeSignature = "";
        DismissedExternalChangeSignature = "";
        NotifyChanged();
    }

    public bool SetExternalConfigChanges(string[]? files, string signature)
    {
        string[] next = files is { Length: > 0 } ? files : [];
        string nextSig = next.Length > 0 ? signature : "";
        bool changed = !ExternalChangedFiles.SequenceEqual(next, StringComparer.OrdinalIgnoreCase) ||
            !string.Equals(ExternalChangeSignature, nextSig, StringComparison.Ordinal);
        ExternalChangedFiles = next;
        ExternalChangeSignature = nextSig;
        if (next.Length == 0) DismissedExternalChangeSignature = "";
        if (changed) NotifyChanged();
        return changed;
    }

    public void ClearExternalConfigChanges() => SetExternalConfigChanges(null, "");

    public void DismissExternalChangeBanner()
    {
        if (string.IsNullOrEmpty(ExternalChangeSignature)) return;
        DismissedExternalChangeSignature = ExternalChangeSignature;
        NotifyChanged();
    }

    public void ApplyTrialPreview(Dictionary<(string, string), decimal>? values)
    {
        TrialPreview.Clear();
        if (values == null || !Draft.Values.Keys.All(values.ContainsKey)) return;
        foreach (var (key, value) in Draft.Values)
            TrialPreview[value.F] = values[key];
    }

    public void ApplyRescueView(
        RescueView view,
        Dictionary<(string, string), decimal>? trialValues = null,
        PluginTools.LiveRescueSyncResult? sync = null,
        bool preserveExistingTrialWhenNull = false)
    {
        RescueState = view;
        ForceDefaultOverride = view.Locked;
        if (sync is { Confirmed: true, Snapshot: not null })
        {
            VerifiedToken = view.Token;
            VerifiedStatus = PluginTools.DescribeRescueSnapshot(view, sync.Snapshot);
        }
        else
        {
            VerifiedToken = null;
        }
        if (trialValues != null || !preserveExistingTrialWhenNull)
            ApplyTrialPreview(trialValues);
        NotifyChanged();
    }

    public void ResetRescueAfterUnlock()
    {
        ForceDefaultOverride = false;
        SceneId = Guid.Empty;
        TestCautious = false;
        TestDisableMask = 0;
        NotifyChanged();
    }

    public bool SetPluginDetectedState(bool detected, string? reason = null)
    {
        bool wasStandby = StandbyLocked;
        PluginDetected = detected;
        if (detected)
        {
            PreviewUnlock = false;
            PluginMissingReason = "";
        }
        else
        {
            PreviewStandby = false;
            if (!string.IsNullOrWhiteSpace(reason))
                PluginMissingReason = reason;
        }
        NotifyChanged();
        return wasStandby != StandbyLocked;
    }

    public bool ToggleFrontendPreview()
    {
        if (!PluginDetected)
            PreviewUnlock = !PreviewUnlock;
        else
            PreviewStandby = !PreviewStandby;
        NotifyChanged();
        return !PluginDetected ? PreviewUnlock : PreviewStandby;
    }

    public int CountTotalChanges() => Draft.Changes.Count() + (ForceDefaultOverride ? 1 : 0);

    public string ModuleState(string key)
    {
        var enabled = Draft.Values[(key, "Enabled")];
        if (!Live) return T("仅预览");
        if (!enabled.Available) return T("只读 · 请核对 INI");
        if (OverrideLocked) return enabled.Changed ? T("未保存 · 救援解除后生效") : T("已保存 · 救援中暂按策略覆盖");
        if (!string.IsNullOrEmpty(EngineNotice)) return enabled.Changed ? T("未保存 · 引擎就绪后生效") : T("已保存 · 请核对引擎状态");
        bool watchOff = Draft.Values.TryGetValue((key, "HotReload"), out var hr) && hr.Current == 0m;
        if (watchOff)
            return enabled.Changed ? T("未保存 · 自动热重载已关（保存后需手动重载或重启）") : T("已保存 · 自动热重载已关");
        return enabled.Changed ? T("未保存 · 按 [903] 保存后当场生效") : T("已保存 · 当场生效");
    }

    public bool CautiousActive(bool allowInMemoryFallback) => OverrideLocked &&
        (RescueState?.Last?.Case.Policy == "cautious" || (allowInMemoryFallback && RescueState == null && TestCautious));

    public uint ActiveDisableMask(bool allowInMemoryFallback) => OverrideLocked
        ? (RescueState is { Conflict: "", Last.Case: { } c }
            ? c.DisableMask
            : (allowInMemoryFallback && RescueState == null ? TestDisableMask : 0u))
        : 0u;

    public static int ModuleMaskBit(string section) => section switch
    {
        "240Hz" => 0,
        "SR_Tweaks" => 1,
        "SR_Coop" => 2,
        _ => -1
    };

    public bool IsModuleDisabledInRescue(string section, bool allowInMemoryFallback) =>
        ModuleMaskBit(section) is int bit and >= 0 && (ActiveDisableMask(allowInMemoryFallback) & (1u << bit)) != 0;

    public bool IsCategoryDisabledInRescue(int page, bool allowInMemoryFallback) =>
        page is >= 0 and <= 7 && (ActiveDisableMask(allowInMemoryFallback) & (1u << (8 + page))) != 0;

    public bool IsMaskForcedOff(Field field, bool allowInMemoryFallback) =>
        OverrideLocked && RescueState is not { Conflict.Length: > 0 } &&
        field.Page is >= 0 and <= 7 && field.Kind == "bool" && field.Key == field.Owner &&
        (IsCategoryDisabledInRescue(field.Page, allowInMemoryFallback) ||
         FieldSections.TryGetValue(field, out var sec) && IsModuleDisabledInRescue(sec, allowInMemoryFallback));

    public bool ForcedOff(Field field, bool allowInMemoryFallback) =>
        OverrideLocked && RescueState is not { Conflict.Length: > 0 } &&
        (StandardRescue.Terrain(field.Key) ||
         CautiousActive(allowInMemoryFallback) && PluginTools.CautiousKeys.Contains(field.Key) ||
         IsMaskForcedOff(field, allowInMemoryFallback));

    public string DescribeActiveDisableMask(bool allowInMemoryFallback)
    {
        uint mask = ActiveDisableMask(allowInMemoryFallback);
        if (mask == 0) return "";
        var items = new List<string>();
        if ((mask & 1u) != 0) items.Add(T("物理模块全部功能"));
        if ((mask & 2u) != 0) items.Add(T("驾驶与越野全部功能"));
        if ((mask & 4u) != 0) items.Add(T("联机模块全部功能"));
        for (int p = 0; p < 8; p++)
            if ((mask & (1u << (8 + p))) != 0)
                items.Add($"[{101 + p}] {ConfigPageNames[p + 1]}");
        return string.Join("、", items);
    }

    public bool DirectoryChanged(Value value, bool allowInMemoryFallback) =>
        value.Changed || ForcedOff(value.F, allowInMemoryFallback);

    public decimal LockedValue(Field field, bool allowInMemoryFallback)
    {
        if (!OverrideLocked) return field.Default;
        if (ForcedOff(field, allowInMemoryFallback)) return 0;
        if (PluginTools.PersonalLimit(field.Key) &&
            Draft.Values.TryGetValue(("240Hz", field.Key), out var limit) && limit.Available)
            return limit.Opening;
        return TrialPreview.GetValueOrDefault(field, field.Default);
    }

    public string RescueStatusSummary(bool allowInMemoryFallback) =>
        RescueState is { Interrupted: true } or { Conflict.Length: > 0 }
            ? T("救援需核对 · 请打开 [666]")
            : CautiousActive(allowInMemoryFallback)
                ? T("救援中（保守救援）· 仅保留基础物理与常用辅助，暂停两项地形功能 · 可在左栏切回标准救援")
                : RescueState?.Last?.Case.Policy switch
                {
                    "normal" => TrialPreview.Count == 0
                        ? T("正常快照待核实，界面默认值不可作准")
                        : T("救援中（正常配置试用）· ") + RescueState.Last.Case.Scope + T(" · 两项地形功能已暂停"),
                    _ => StandardRescue.Pending
                };
}
