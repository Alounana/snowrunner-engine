using System.Globalization;
using System.Windows.Input;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

public partial class EraWindow
{
    sealed record Row(int Id, Card Card, Value Switch, Value? Quick, Value[] Values)
    {
        public string Title
        {
            get
            {
                string prefix = Card.Section switch
                {
                    "SR_Tweaks" => T("驾驶"),
                    "SR_Coop" => T("联机"),
                    _ => T("物理")
                };
                string cardTitle = Card.DisplayTitle;
                return Switch.F.Page == ModulePage && Card.Key != "Enabled"
                    ? prefix + " · " + cardTitle
                    : cardTitle;
            }
        }
        public int Page => Switch.F.Page;
        public bool On => Switch.Current == 1;
        public int ExtraCount => Values.Length - (Quick == null ? 1 : 2);
        public bool HasBranch => ExtraCount >= 5;
        public bool HasOptions { get; } = Values.Any(v => v.F.Options.Count > 0);
        public bool Changed => Values.Any(v => v.Changed);
        public IEnumerable<Value> Extra => Values.Where(v => v != Switch && v != Quick);
        public string Search { get; } = Card.Title + " " + Card.EnglishTitle + " " + Switch.Schema.Section + " " +
            string.Join(" ", Values.Select(v => $"{SimpleName(v)} {v.F.Key} {v.F.Search} {v.F.EnglishSearch} {v.F.Hint} {v.F.EnglishHint} {v.F.Effect} {v.F.EnglishEffect} {string.Join(" ", v.F.AllOptionLabels())}"));
        public SearchDocument SearchDoc { get; } = ConfigSearch.BuildDocument(
            new[] { Card.Title, Card.EnglishTitle, Switch.Schema.Section, Switch.Schema.Name }
                .Concat(Values.SelectMany(v => new[] { SimpleName(v), v.F.Key }.Concat(v.F.AllOptionLabels()))),
            Values.SelectMany(v => new[] { v.F.Search, v.F.EnglishSearch, v.F.Hint, v.F.EnglishHint, v.F.Effect, v.F.EnglishEffect }));
    }

    readonly List<Row> rows = [];
    readonly HashSet<int> selectedRowIds = [];
    int? lastSelectedRowId;
    int[] currentVisibleRowIds = [];
    Row? activeRow;
    bool quickOnly;

    static bool IsSpecialModHighlight(Field f) => f.Key == "MudThrustDirFix";
    static string SpecialModHighlightBadge => T("★ 魔改/软胎防泥地倒溜摇摆");
    static string SpecialModHighlightNote => T("★ 重点说明：遇到魔改宽胎或高摩擦软胎在泥地起步原地摇摆、倒溜、手刹刹不住时，开启此项即可解决。");

    static readonly HashSet<string> HighHzNormalizationKeys = new(StringComparer.Ordinal)
    {
        "Drive", "Engine", "Handbrake", "Brake",
        "CameraSmooth", "CameraFirstPersonSmooth", "CameraFollowSmooth",
        "Suspension", "ContactFriction", "ContactRecovery", "WheelImpulse", "BodyDigFix",
        "WheelSubstance", "WheelWaterFix", "WheelMudFix", "Water", "Mud",
        "Breakable", "BreakableImpulseFix", "PlantDamageFix",
        "Winch", "WinchReelControl", "WinchStrengthFix", "Hydraulic"
    };

    static bool IsHighHzNormalizationBase(Field f) =>
        f.Section == "240Hz" && HighHzNormalizationKeys.Contains(f.Key);

    static string HighHzNormalizationBadge => T("⚙ 高步频物理归一化");
    static string HighHzNormalizationNote =>
        T("⚙ 基础归位项：用于在 120~360Hz 高物理步频下把物理表现还原回原版 60Hz 基准，并非额外增强外挂；关闭会释放当前步频原生倍增或失真。");

    string? HighHzNormalizationOffWarning(Field f)
    {
        if (StandbyLocked || OverrideLocked || !IsHighHzNormalizationBase(f)) return null;
        if (!draft.Values.TryGetValue(("240Hz", "Enabled"), out var modEn) || modEn.Current != 1) return null;
        if (!draft.Values.TryGetValue(("240Hz", "Core"), out var core) || core.Current != 1) return null;
        if (!draft.Values.TryGetValue(("240Hz", "PhysicsHz"), out var hzVal) || hzVal.Current <= 60) return null;
        if (!draft.Values.TryGetValue(("240Hz", f.Key), out var cur) || cur.Current != 0) return null;
        int hz = (int)hzVal.Current;
        int mult = Math.Max(2, hz / 60);
        if (f.Key == "Drive")
            return T("⚠ 当前 {0}Hz：动力极速归一化已关闭，将释放原生 {1}× 动力与极速（火箭加速）；想恢复原版 60Hz 请保持开启并将倍率设为 1.0。", hz, mult);
        return T("⚠ 当前 {0}Hz：高步频基础归一化已关闭，该项物理将退回 {0}Hz 原生失真表现（非关闭辅助增强）。", hz);
    }

    // Numbers are commands, independent of schema order and the active view.
    static readonly Dictionary<int, (string Section, string Key)> shortcuts = new()
    {
        { 1, ("240Hz", "DriveTorque") },
        { 2, ("SR_Tweaks", "EngineBrakeStrength") },
        { 3, ("SR_Tweaks", "AutoAwdEngageDelay") },
        { 4, ("SR_Tweaks", "FuelMultiplier") },
        { 5, ("SR_Tweaks", "DamageMultiplier") },
        { 6, ("240Hz", "WinchReelMaxSpeed") },
        { 7, ("SR_Tweaks", "WaterDamageMultiplier") },
        { 8, ("SR_Tweaks", "WaterPaddleThrust") },
        { 9, ("240Hz", "WinchStrengthScale") },
        { 13, ("SR_Tweaks", "CraneLoadSpeedMult") }
    };

    void BuildCatalog()
    {
        var quick = new Dictionary<(string, string), (int Id, Value Setting)>();
        foreach (var (id, key) in shortcuts)
        {
            var setting = draft.Values[key];
            if (id is not (>= 1 and <= 9 or 13) || setting.F.Options.Count == 0)
                throw new InvalidOperationException(T("快捷编号或档位无效 {0} · {1}", id, key));
            quick.Add((key.Section, setting.F.Owner), (id, setting));
        }
        int next = 200;
        fieldSections.Clear();
        fieldSearchDocs.Clear();
        foreach (var card in Catalog.Load().Cards)
        {
            var values = card.Children.Prepend(card.Key).Select(k => draft.Values[(card.Section, k)]).ToArray();
            foreach (var v in values) fieldSections[v.F] = card.Section;
            quick.Remove((card.Section, card.Key), out var shortcut);
            if (shortcut.Setting != null && !values.Contains(shortcut.Setting))
                throw new InvalidOperationException(T("快捷参数归属不符 {0}", shortcut.Id));
            if (shortcut.Id == 0 && next == 240) next++; // Reserve "240" for searching 240Hz physics settings.
            rows.Add(new(shortcut.Id == 0 ? next++ : shortcut.Id, card, values[0], shortcut.Setting, values));
        }
        if (quick.Count != 0) throw new InvalidOperationException(T("快捷参数缺少所属分组"));
        rows.Sort((a, b) => a.Page == b.Page ? a.Id.CompareTo(b.Id) : a.Page.CompareTo(b.Page));
    }

    bool Flip(Value v) => TryChange(v, v.Current == 1 ? 0 : 1);

    void ToggleRow(Row row, FrameworkElement? anchor = null)
    {
        if (ConfigLocked)
        {
            DenyEdit(anchor, $"[{row.Id:00}] {row.Title}");
            return;
        }
        activeRow = row;
        if (!Flip(row.Switch)) return;
        LogOp(T("开关"), $"[{row.Id:00}] {row.Title} → {(row.On ? TC("bool", "开") : TC("bool", "关"))}", row.On ? CGreen : COrange,
            row.Switch.F.DisplaySaveWarning.Length > 0 ? row.Switch.F.DisplaySaveWarning :
            HighHzNormalizationOffWarning(row.Switch.F) is { } hzOffWarn ? hzOffWarn :
            row.Switch.F.Key == "CoopDiag" || row.Switch == draft.Values[("SR_Coop", "Enabled")]
                ? T("联机监测关闭时，两项地形辅助不可用。") : null);
    }

    void SetQuick(Row row, decimal n, FrameworkElement? anchor = null)
    {
        if (ConfigLocked)
        {
            DenyEdit(anchor, $"[{row.Id:00}] {row.Title}");
            return;
        }
        activeRow = row;
        var v = row.Quick!;
        decimal prev = v.Current;
        if (!TryChange(v, n)) return;
        string note = !row.On ? T("（本组当前关闭，开启后生效）") : "";
        LogOp("档位", $"[{row.Id:00}] {row.Title} → {v.F.Label(n)}{note}", !row.On ? COrange : CGold);
        if (anchor != null && prev != n) ShowRowToast(anchor, $"{NumberText(prev)} → {NumberText(n)}", CGold);
    }

    static bool IsBatchSelectable(Row r) => r.Page is >= 0 and < ModulePage;
    bool IsSelectAllTarget(Row r) => IsBatchSelectable(r) && (r.Page != SpecialPage || navIndex == SpecialPage + 2);

    Button MakeRowSelectButton(Row row)
    {
        bool picked = selectedRowIds.Contains(row.Id);
        bool geek = DetailGeekTheme;
        var btn = MakeBtn(picked ? "[✓]" : "[ ]",
            picked ? (geek ? "#7DCFFF" : CGold) : (geek ? "#4A5980" : "#5A5A5A"),
            () => ToggleRowSelect(row, (Keyboard.Modifiers & ModifierKeys.Shift) != 0),
            picked ? (geek ? "#1B2945" : "#26200D") : "Transparent",
            new Thickness(1, 0, 1, 0));
        btn.Width = 28;
        btn.FontSize = 12;
        btn.HorizontalContentAlignment = HorizontalAlignment.Center;
        btn.VerticalAlignment = VerticalAlignment.Center;
        btn.Tag = $"sel:{row.Id}";
        btn.ToolTip = picked
            ? T("已勾选 [{0:00}] {1}（点击取消；Shift+点击可连选区间）", row.Id, row.Title)
            : T("勾选 [{0:00}] {1} 加入批量操作（支持跨分类多选与 Shift 连选）", row.Id, row.Title);
        return btn;
    }

    void ToggleRowSelect(Row row, bool shift)
    {
        if (ConfigLocked || !IsBatchSelectable(row)) return;
        if (shift && lastSelectedRowId is int anchor)
        {
            int a = Array.IndexOf(currentVisibleRowIds, anchor);
            int b = Array.IndexOf(currentVisibleRowIds, row.Id);
            if (a >= 0 && b >= 0)
            {
                int lo = Math.Min(a, b), hi = Math.Max(a, b);
                for (int i = lo; i <= hi; i++)
                {
                    int targetId = currentVisibleRowIds[i];
                    var targetRow = rows.FirstOrDefault(x => x.Id == targetId);
                    if (targetRow != null && IsBatchSelectable(targetRow))
                        selectedRowIds.Add(targetId);
                }
                lastSelectedRowId = row.Id;
                lastView = null;
                Refresh();
                return;
            }
        }
        if (!selectedRowIds.Add(row.Id)) selectedRowIds.Remove(row.Id);
        lastSelectedRowId = row.Id;
        lastView = null;
        Refresh();
    }

    void ToggleSelectAllVisible(IReadOnlyList<Row> visibleRows)
    {
        var targets = visibleRows.Where(IsSelectAllTarget).ToArray();
        if (ConfigLocked || targets.Length == 0) return;
        bool allSelected = targets.All(r => selectedRowIds.Contains(r.Id));
        foreach (var r in targets)
        {
            if (allSelected) selectedRowIds.Remove(r.Id);
            else selectedRowIds.Add(r.Id);
        }
        lastSelectedRowId = targets[^1].Id;
        lastView = null;
        Refresh();
    }

    void BatchSetSelectedRows(bool turnOn)
    {
        if (ConfigLocked || selectedRowIds.Count == 0) return;
        var targets = rows.Where(r => selectedRowIds.Contains(r.Id) && IsBatchSelectable(r)).ToArray();
        decimal val = turnOn ? 1m : 0m;
        int already = 0, skipped = 0;
        var plan = new List<(Value, decimal)>();
        bool coopTurnedOff = false;
        foreach (var r in targets)
        {
            var sw = r.Switch;
            if (!sw.Available || !sw.F.CanWrite(val)) { skipped++; continue; }
            if (sw.Current == val) { already++; continue; }
            plan.Add((sw, val));
            if (!turnOn && (sw.F.Key == "CoopDiag" || sw == draft.Values[("SR_Coop", "Enabled")]))
                coopTurnedOff = true;
        }
        if (turnOn && plan.Count > 0)
            ClearBulkPausedForEdit(plan.Select(x => x.Item1));
        int changed = draft.SetMany(plan);
        if (coopTurnedOff && changed > 0) TriggerSpCascade();
        string verb = turnOn ? T("批量打开") : T("批量关闭");
        string msg = T("{0} {1} 组 · 变更 {2} 项", verb, targets.Length, changed) +
            (already > 0 ? T("，已是{0} {1} 项", (turnOn ? TC("bool", "开") : TC("bool", "关")), already) : "") +
            (skipped > 0 ? T("，跳过只读 {0} 项", skipped) : "");
        LogOp(T("批量"), msg, changed > 0 ? (turnOn ? CGreen : COrange) : CGray,
            changed > 0 ? T("按 Ctrl+Z / [901] 可一步整批撤销") : null);
        ShowCmdEcho(msg, changed > 0 ? (turnOn ? CGreen : COrange) : CGray);
        lastView = null;
        Refresh();
        cascadeGate = false;
        cascadeRowIds.Clear();
    }

    void RenderBatchBar(IReadOnlyList<Row> visibleRows)
    {
        currentVisibleRowIds = visibleRows.Select(r => r.Id).ToArray();
        BatchBar.Children.Clear();
        if (ConfigLocked || selectedRowIds.Count == 0)
        {
            BatchBarHost.Visibility = Visibility.Collapsed;
            return;
        }
        bool geek = DetailGeekTheme;
        BatchBarHost.Background = Ink(geek ? "#121C30" : "#14120A");
        BatchBarHost.BorderBrush = Ink(geek ? "#2F456E" : "#4C4220");
        BatchBarHost.Visibility = Visibility.Visible;

        int inView = currentVisibleRowIds.Count(selectedRowIds.Contains);
        int other = selectedRowIds.Count - inView;
        string summary = other > 0
            ? T("☑ 已选 {0} 组（含其他分类 {1} 组）", selectedRowIds.Count, other)
            : T("☑ 已选 {0} 组", selectedRowIds.Count);
        var lbl = Txt(summary, geek ? "#FAD975" : CGold, 12, true);
        lbl.Margin = new Thickness(0, 0, 8, 0);
        BatchBar.Children.Add(lbl);

        void AddBatchBtn(string caption, string fg, string bg, Action click, string tag)
        {
            var b = MakeBtn(caption, fg, click, bg, new Thickness(5, 1, 5, 1));
            b.FontSize = 12;
            b.Margin = new Thickness(0, 0, 6, 0);
            b.Tag = tag;
            BatchBar.Children.Add(b);
        }

        var selectableVisible = visibleRows.Where(IsSelectAllTarget).ToArray();
        if (selectableVisible.Length > 0)
        {
            AddBatchBtn(T("[全选当前 {0}]", selectableVisible.Length), geek ? "#7DCFFF" : CBlue, "Transparent", () => {
                foreach (var r in selectableVisible) selectedRowIds.Add(r.Id);
                lastView = null; Refresh();
            }, "batch-all");
            AddBatchBtn(T("[反选当前]"), geek ? "#C4D0F2" : CText, "Transparent", () => {
                foreach (var r in selectableVisible)
                {
                    if (!selectedRowIds.Add(r.Id)) selectedRowIds.Remove(r.Id);
                }
                lastView = null; Refresh();
            }, "batch-invert");
        }
        AddBatchBtn(T("[清空选择]"), geek ? "#8FA0CC" : "#9E9E9E", "Transparent", () => {
            selectedRowIds.Clear();
            lastSelectedRowId = null;
            lastView = null;
            Refresh();
        }, "batch-clear");
        AddBatchBtn(T("[批量打开]"), geek ? "#73E2B8" : CGreen, geek ? "#122B29" : "#102418",
            () => BatchSetSelectedRows(true), "batch-on");
        AddBatchBtn(T("[批量关闭]"), geek ? "#FAB387" : COrange, geek ? "#2B1E1A" : "#261808",
            () => BatchSetSelectedRows(false), "batch-off");
    }

    IEnumerable<Row> ScopeRows(string query)
    {
        var baseRows = rows.Where(r =>
            (selectedGroup == null || selectedGroup == r) &&
            (!onlyChanged || r.Values.Any(DirectoryChanged)) && (!quickOnly || r.HasOptions) &&
            (!conflictOnly || r.Values.Any(v => PossibleConflictNote(v) != null)) &&
            (query.Length > 0 || navIndex == 1 || r.Page == navIndex - 2));
        return query.Length > 0
            ? ConfigSearch.FilterAndRank(baseRows, r => r.SearchDoc, query)
            : baseRows;
    }

    IEnumerable<Row> VisibleRows(string query) =>
        switchFilter == SwitchStateFilter.All ? ScopeRows(query) : ScopeRows(query).Where(MatchesSwitchFilter);

    // Keep the visual tree for ordinary edits. Reconcile expanded groups in place when the filter is stable.
    record View(int Page, int? Group, string Query, bool Quick, bool Changed, bool Conflict, SwitchStateFilter SwitchFilter, bool GateBlocked, ConfigLockMode LockMode, string? DetailModule = null, bool NonDefault = false);
    View? lastView;
    readonly HashSet<int> displayedExpanded = [];

    IEnumerable<Value> VisibleExtras(Row r) => IsExpanded(r) ? r.Extra :
        onlyChanged && OverrideLocked ? r.Extra.Where(v => ForcedOff(v.F)) : [];
    readonly Dictionary<Value, decimal> displayed = [];

    bool UpdateExisting(View view)
    {
        bool dynamicFilter = onlyChanged || switchFilter != SwitchStateFilter.All;
        bool reuse = lastView == view && !dynamicFilter;
        lastView = dynamicFilter ? null : view;
        var changed = new HashSet<Value>();
        foreach (var v in draft.Values.Values)
        {
            if (!displayed.TryGetValue(v, out var before) || before != v.Current)
            {
                changed.Add(v);
                displayed[v] = v.Current;
            }
        }
        var toggled = new HashSet<int>(displayedExpanded);
        toggled.SymmetricExceptWith(expanded);
        displayedExpanded.Clear();
        displayedExpanded.UnionWith(expanded);
        if (!reuse || toggled.Count > 8) return false;
        void Replace(int i, UIElement element)
        {
            StageContent.Children.RemoveAt(i);
            StageContent.Children.Insert(i, element);
        }
        bool hzContextChanged = changed.Any(v => v.Schema.Section == "240Hz" && v.F.Key is "Enabled" or "Core" or "PhysicsHz");
        for (int i = 0; i < StageContent.Children.Count; i++)
        {
            var element = (FrameworkElement)StageContent.Children[i];
            if (element is DeferredLine slot && !toggled.Contains(slot.Owner.Id)) continue;
            if (element.Tag is Row r)
            {
                if (toggled.Contains(r.Id))
                {
                    Replace(i, BuildRow(r));
                    while (i + 1 < StageContent.Children.Count &&
                        StageContent.Children[i + 1] is FrameworkElement { Tag: Value })
                        StageContent.Children.RemoveAt(i + 1);
                    foreach (var extra in VisibleExtras(r))
                        StageContent.Children.Insert(++i, BuildExtra(r, extra));
                }
                else if (r.Values.Any(changed.Contains) || (hzContextChanged && IsHighHzNormalizationBase(r.Switch.F))) Replace(i, BuildRow(r));
            }
            else if (element.Tag is Value v && changed.Count > 0)
            {
                var owner = rows.Single(x => x.Values.Contains(v));
                if (changed.Contains(v) || changed.Contains(owner.Switch)) Replace(i, BuildExtra(owner, v));
            }
        }
        return true;
    }

    void RenderConfigStage(string raw, bool searching)
    {
        string query = searching ? raw : "";
        if (detailed) { RenderDetails(query); return; }
        var scopeRows = ScopeRows(query).ToList();
        int onCount = scopeRows.Count(EffectiveRowOn);
        int offCount = scopeRows.Count - onCount;
        var visible = switchFilter == SwitchStateFilter.All
            ? scopeRows
            : scopeRows.Where(MatchesSwitchFilter).ToList();
        SummaryBadge.Text = StandbyLocked ? T("{0} 组 · ○ 待启动", visible.Count)
            : OverrideLocked ? T("{0} 组 · ▣ 已锁定", visible.Count) : T("{0} 组", visible.Count);
        PrepareFolds(query, visible);
        FilterBar.Children.Clear();
        void Chip(string title, bool on, Action click, string? tag = null, string? activeFg = null, string? activeBg = null)
        {
            var b = MakeBtn($"⟨{title}⟩", on ? (activeFg ?? CGold) : CText, () => { ListScroll.ScrollToTop(); click(); },
                on ? (activeBg ?? CGoldBg) : "Transparent");
            b.FontSize = 13;
            b.Margin = new Thickness(0, 1, 6, 1);
            b.Tag = tag;
            FilterBar.Children.Add(b);
        }
        Chip(T("全部"), !onlyChanged && !quickOnly && !conflictOnly && switchFilter == SwitchStateFilter.All && !searching && navIndex == 1 && selectedGroup == null, () => {
            navIndex = 1; selectedGroup = null; ClearCommonFilters(); ClearCmd();
        }, "all");
        Chip(T("快捷调节"), quickOnly, () => { quickOnly = !quickOnly; Refresh(); }, "quick");
        Chip(T("已开启 {0}", onCount), switchFilter == SwitchStateFilter.EnabledOnly, () => {
            switchFilter = switchFilter == SwitchStateFilter.EnabledOnly ? SwitchStateFilter.All : SwitchStateFilter.EnabledOnly;
            Refresh();
        }, "state-on", CGreen, "#102418");
        Chip(T("已关闭 {0}", offCount), switchFilter == SwitchStateFilter.DisabledOnly, () => {
            switchFilter = switchFilter == SwitchStateFilter.DisabledOnly ? SwitchStateFilter.All : SwitchStateFilter.DisabledOnly;
            Refresh();
        }, "state-off", COrange, "#261808");
        Chip(T("改动 {0}", draft.Values.Values.Count(DirectoryChanged)), onlyChanged, () => { onlyChanged = !onlyChanged; Refresh(); }, "changed");
        Chip(T("可能冲突"), conflictOnly, () => { conflictOnly = !conflictOnly; Refresh(); }, "conflict");
        var foldable = visible.Where(r => r.ExtraCount > 0).ToArray();
        bool all = foldable.Length > 0 && foldable.All(r => expanded.Contains(r.Id));
        if (selectedGroup != null) Chip(T("返回分类"), true, ReturnToCategory, "back");
        if (foldable.Length > 0)
        {
            Chip(all ? T("收起参数") : T("全部展开"), false, () => {
                foreach (var r in foldable) { if (all) expanded.Remove(r.Id); else expanded.Add(r.Id); }
                Refresh();
            }, "fold");
        }
        var selectableVisible = visible.Where(IsSelectAllTarget).ToArray();
        if (!ConfigLocked && selectableVisible.Length > 0)
        {
            bool allSel = selectableVisible.All(r => selectedRowIds.Contains(r.Id));
            Chip(allSel ? T("取消当前") : T("全选当前"), allSel, () => ToggleSelectAllVisible(visible), "select-all");
        }
        if (quickOnly || onlyChanged || conflictOnly || switchFilter != SwitchStateFilter.All || searching || selectedGroup != null)
        {
            var clearBtn = MakeBtn(T("[×清空筛选]"), CGreen, () => {
                selectedGroup = null;
                ClearCommonFilters();
                ClearCmd(false);
                ListScroll.ScrollToTop();
                Refresh();
            }, "#102418");
            clearBtn.FontSize = 12.5;
            clearBtn.Margin = new Thickness(4, 0, 0, 0);
            clearBtn.Tag = "clear";
            clearBtn.ToolTip = T("一键清空当前筛选、搜索与单项聚焦");
            FilterBar.Children.Add(clearBtn);
        }
        RenderBatchBar(visible);
        var view = new View(navIndex, selectedGroup?.Id, query, quickOnly, onlyChanged, conflictOnly, switchFilter, LocalGateBlocked, LockMode);
        if (UpdateExisting(view))
        {
            if (activeRow != null && visible.Contains(activeRow)) ShowInfo(activeRow, activeRow.Quick ?? activeRow.Switch);
            return;
        }
        StageContent.Children.Clear();
        if (visible.Count == 0)
        {
            StageContent.Children.Add(Txt(T("(´・ω・`) 没有匹配项。按 Esc 清空，或点 ⟨全部⟩。"), CText));
            return;
        }
        int revealIdx = 0;
        // Small categories keep their existing synchronous layout.
        int immediate = visible.Count > 45 ? Math.Max(14, (int)(ListScroll.ViewportHeight / 30) + 3) : int.MaxValue;
        foreach (var group in visible.GroupBy(r => r.Page))
        {
            var hdr = SectionBar($"{configPageNames[group.Key + 1]}  /  {group.Count()}",
                StandbyLocked ? "#90949C" : "#BBBBBB", 6, StandbyLocked ? "#3E424A" : "#3A3A3A",
                StandbyLocked ? T("⟦○ 未识别 · 待启动⟧") : (OverrideLocked ? T("⟦▣ 默认覆盖⟧") : null));
            if (!searching && StageContent.Children.Count < immediate) AnimateReveal(hdr, revealIdx++);
            StageContent.Children.Add(hdr);
            foreach (var r in group)
            {
                if (StageContent.Children.Count >= immediate)
                {
                    AddSlot(r, null);
                    foreach (var v in VisibleExtras(r)) AddSlot(r, v);
                    continue;
                }
                var built = BuildRow(r);
                if (!searching) AnimateReveal(built, revealIdx++);
                if (pendingLockWave == "lock")
                    FlashElementBackground(built, Color.FromArgb(95, 0xFF, 0x40, 0x40), Color.FromRgb(0x20, 0x09, 0x09), Math.Min(revealIdx * 24, 320), 420);
                else if (pendingLockWave == "unlock")
                    FlashElementBackground(built, Color.FromArgb(75, 0x70, 0xD0, 0x90), Colors.Transparent, Math.Min(revealIdx * 24, 320), 420);
                StageContent.Children.Add(built);
                foreach (var v in VisibleExtras(r))
                    if (StageContent.Children.Count >= immediate) AddSlot(r, v);
                    else StageContent.Children.Add(BuildExtra(r, v));
            }
        }
        if (StageContent.Children.Count > immediate) ScheduleFill();
        var first = activeRow != null && visible.Contains(activeRow) ? activeRow : visible[0];
        ShowInfo(first, first.Quick ?? first.Switch);
    }
}
