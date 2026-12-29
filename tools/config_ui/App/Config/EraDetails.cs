using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

public partial class EraWindow
{
    bool detailed;
    bool detailExpanded;
    bool nonDefaultOnly;
    string? detailModule;
    internal static bool ReadViewMode(string path)
    {
        try
        {
            if (!File.Exists(path)) return false;
            using var reader = new StreamReader(FileAccessBoundary.OpenReadShared(path));
            return reader.ReadToEnd().Trim() == "detailed";
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { return false; }
    }

    void InitViewMode()
    {
        detailed = host.EnablePreferencePersistence &&
            host.ResolvePreferenceToRead(UserDataStore.ViewModeFile, includeLegacy: true) is string path &&
            ReadViewMode(path);
        SyncViewMode();
        SimpleViewBtn.Click += (_, _) => SelectView(false);
        DetailedViewBtn.Click += (_, _) => SelectView(true);
        ViewModeSwitch.Click += (_, _) => SelectView(!detailed);
    }

    void SyncViewMode()
    {
        MarkChoice(SimpleViewBtn, !detailed);
        MarkChoice(DetailedViewBtn, detailed);
        if (ViewModeSwitch != null)
        {
            ViewModeSwitch.Content = detailed ? T("[视图:详细]") : T("[视图:简洁]");
            ViewModeSwitch.ToolTip = detailed
                ? T("当前为详细版（全参数表）· 点击立即切换为简洁版（保留草稿）")
                : T("当前为简洁版（按组快调）· 点击立即切换为详细版（保留草稿）");
        }
    }

    void ClearDetailFilters()
    {
        detailModule = null;
        nonDefaultOnly = false;
    }

    void SelectView(bool next)
    {
        if (settingsBusy || ActiveScope != null) return;
        DismissInlineEditor(commit: true, refresh: false);
        bool changed = detailed != next;
        detailed = next;
        SyncViewMode();
        if (changed)
        {
            quickOnly = false;
            detailFiltering = false;
            detailFilterOpen.Clear();
            lastView = null;
            lineHeights.Clear();
            ClearDetailFilters();
            ListScroll.ScrollToTop();
            if (host.EnablePreferencePersistence)
            {
                try
                {
                    host.SaveNamedPreference(UserDataStore.ViewModeFile,
                        System.Text.Encoding.UTF8.GetBytes(detailed ? "detailed" : "simple"));
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
                {
                    LogOp(T("提示"), T("无法记住界面选择，本次切换仍有效"), COrange, ex.Message);
                }
            }
            ApplyTheme();
            if (!SettingsPanel.IsVisible && !Monitoring) Refresh();
            else if (Monitoring) drawMonitor?.Invoke();
            LogOp(T("视图"), detailed ? T("详细版 · 高密度全参数表") : T("简洁版 · 按组快速调节"), CBlue);
            PlayTransitionBanner(detailed ? TransitionKind.SimpleToDetailed : TransitionKind.DetailedToSimple);
        }
    }

    readonly Dictionary<Value, SearchDocument> fieldSearchDocs = [];

    SearchDocument FieldSearchDoc(Row row, Value v)
    {
        if (fieldSearchDocs.TryGetValue(v, out var cached)) return cached;
        var doc = ConfigSearch.BuildDocument(
            new[] { row.Card.Title, row.Card.EnglishTitle, v.Schema.Section, v.Schema.Name, SimpleName(v), v.F.Key }.Concat(v.F.AllOptionLabels()),
            [v.F.Search, v.F.EnglishSearch, v.F.Hint, v.F.EnglishHint, v.F.Effect, v.F.EnglishEffect]);
        fieldSearchDocs[v] = doc;
        return doc;
    }

    static bool MatchesField(Row row, Value v, string query) =>
        query.Length == 0 || ConfigSearch.Matches(ConfigSearch.BuildDocument(
            new[] { row.Card.Title, row.Card.EnglishTitle, v.Schema.Section, v.Schema.Name, SimpleName(v), v.F.Key }.Concat(v.F.AllOptionLabels()),
            [v.F.Search, v.F.EnglishSearch, v.F.Hint, v.F.EnglishHint, v.F.Effect, v.F.EnglishEffect]), query);

    // Unlike the simple view, the shortcut value also occupies a child line.
    readonly Dictionary<int, bool> detailOpen = [];
    readonly Dictionary<int, bool> detailFilterOpen = [];
    readonly HashSet<Value> detailLastChildren = [];
    bool detailFiltering;
    string? lastDetailFilterKey;
    bool lastDetailExpanded;
    bool DetailOpen(Row row) => (detailFiltering || selectedGroup == row)
        ? detailFilterOpen.GetValueOrDefault(row.Id, true)
        : detailOpen.GetValueOrDefault(row.Id);

    static string DetailReloadColor(string reload) => reload switch
    {
        "热读" => "#73E2B8",
        "重挂" => "#7AA2F7",
        "派生" => "#7DCFFF",
        "启停" => "#FAD975",
        "登记" => "#CBA6F7",
        "重启" => "#FAB387",
        _ => "#8FA0CC"
    };

    void RenderDetails(string query)
    {
        bool geek = DetailGeekTheme;
        FilterBar.Children.Clear();
        Button Chip(string title, bool on, Action click, string? tag = null, string? activeFg = null, string? activeBg = null)
        {
            string fgOn = activeFg ?? (geek ? "#7DCFFF" : CGold);
            string bgOn = activeBg ?? (geek ? "#1C2D4D" : CGoldBg);
            var b = MakeBtn($"⟨{title}⟩", on ? fgOn : (geek ? "#C4D0F2" : CText), () => {
                ListScroll.ScrollToTop();
                click();
                Refresh();
            }, on ? bgOn : "Transparent");
            b.FontSize = 12.5;
            b.Margin = new Thickness(0, 1, 6, 1);
            b.Tag = tag;
            FilterBar.Children.Add(b);
            return b;
        }
        void BarSep()
        {
            var sep = Txt("│", geek ? "#27324F" : "#383838", 11.5);
            sep.Margin = new Thickness(3, 0, 3, 0);
            sep.VerticalAlignment = VerticalAlignment.Center;
            FilterBar.Children.Add(sep);
        }

        int totalChanged = draft.Values.Values.Count(DirectoryChanged);
        int totalNonDef = draft.Values.Values.Count(v => v.Current != v.F.Default);
        bool all = navIndex == 1 && !onlyChanged && !conflictOnly && !nonDefaultOnly && detailModule == null &&
            switchFilter == SwitchStateFilter.All && query == "" && selectedGroup == null;

        var candidates = from row in rows
                         where selectedGroup == null || selectedGroup == row
                         where query != "" || navIndex == 1 || row.Page == navIndex - 2
                         from v in row.Values
                         where detailModule == null || v.Schema.Section == detailModule
                         where !onlyChanged || DirectoryChanged(v)
                         where !nonDefaultOnly || v.Current != v.F.Default
                         where !conflictOnly || PossibleConflictNote(v) != null
                         select (row, v);
        var preMatches = (query != ""
            ? ConfigSearch.FilterAndRank(candidates, x => FieldSearchDoc(x.row, x.v), query)
            : candidates).ToArray();
        var preGroups = preMatches.Select(x => x.row).Distinct().ToArray();
        int onCount = preGroups.Count(EffectiveRowOn);
        int offCount = preGroups.Length - onCount;
        var matches = switchFilter == SwitchStateFilter.All
            ? preMatches
            : preMatches.Where(x => MatchesSwitchFilter(x.row)).ToArray();

        Chip(T("全部"), all, () => {
            navIndex = 1;
            selectedGroup = null;
            ClearCommonFilters();
            ClearDetailFilters();
            ClearCmd(false);
        }, "all");
        foreach (var section in draft.Values.Keys.Select(k => k.Item1).Distinct())
            Chip(section.Replace("SR_", ""), detailModule == section, () => {
                detailModule = detailModule == section ? null : section;
            }, "mod:" + section);

        BarSep();
        Chip(T("已开启 {0}", onCount), switchFilter == SwitchStateFilter.EnabledOnly, () => {
            switchFilter = switchFilter == SwitchStateFilter.EnabledOnly ? SwitchStateFilter.All : SwitchStateFilter.EnabledOnly;
        }, "state-on", geek ? "#73E2B8" : CGreen, geek ? "#122B29" : "#102418");
        Chip(T("已关闭 {0}", offCount), switchFilter == SwitchStateFilter.DisabledOnly, () => {
            switchFilter = switchFilter == SwitchStateFilter.DisabledOnly ? SwitchStateFilter.All : SwitchStateFilter.DisabledOnly;
        }, "state-off", geek ? "#FAB387" : COrange, geek ? "#2B1E1A" : "#261808");
        Chip(totalChanged > 0 ? T("改动 {0}", totalChanged) : T("改动"), onlyChanged, () => { onlyChanged = !onlyChanged; }, "changed", geek ? "#FAD975" : CGold, geek ? "#221D12" : "#28220E");
        Chip(totalNonDef > 0 ? T("非默认 {0}", totalNonDef) : T("非默认"), nonDefaultOnly, () => nonDefaultOnly = !nonDefaultOnly, "nondefault");
        Chip(T("可能冲突"), conflictOnly, () => { conflictOnly = !conflictOnly; }, "conflict", "#E8C060", "#332A10");

        bool wasFiltering = detailFiltering;
        detailFiltering = query != "" || onlyChanged || conflictOnly || nonDefaultOnly;
        string? filterKey = (detailFiltering || selectedGroup != null)
            ? $"{navIndex}:{selectedGroup?.Id}:{query}:{onlyChanged}:{conflictOnly}:{nonDefaultOnly}:{detailModule}"
            : null;
        if (lastDetailFilterKey != filterKey)
        {
            lastDetailFilterKey = filterKey;
            detailFilterOpen.Clear();
        }
        var groups = matches.GroupBy(x => x.row).ToArray();
        var foldable = groups.Select(g => g.Key).Where(r => BranchCount(r) > 0).ToArray();

        BarSep();
        var densityBtn = Chip(detailExpanded ? T("视图:展开") : T("视图:紧凑"), detailExpanded, () => {
            detailExpanded = !detailExpanded;
            lineHeights.Clear();
            lastView = null;
        }, "density");
        densityBtn.ToolTip = detailExpanded
            ? T("当前为展开说明模式（显示完整范围与中文说明）；点击切回紧凑单行表")
            : T("当前为紧凑单行表（一屏浏览更多参数，说明见右侧当前焦点）；点击展开行内说明");

        if (foldable.Length > 0)
        {
            bool open = foldable.All(DetailOpen);
            Chip(open ? T("收起参数") : T("全部展开"), false, () => {
                bool targetOpen = !open;
                foreach (var row in foldable)
                {
                    if (detailFiltering || selectedGroup != null) detailFilterOpen[row.Id] = targetOpen;
                    else detailOpen[row.Id] = targetOpen;
                }
                lastView = null;
            }, "fold");
        }
        if (selectedGroup != null) Chip(T("返回分类"), true, () => selectedGroup = null, "back");
        var visibleDetailRows = groups.Select(g => g.Key).ToArray();
        var selectableDetailRows = visibleDetailRows.Where(IsSelectAllTarget).ToArray();
        if (!ConfigLocked && selectableDetailRows.Length > 0)
        {
            bool allSel = selectableDetailRows.All(r => selectedRowIds.Contains(r.Id));
            Chip(allSel ? T("取消当前") : T("全选当前"), allSel, () => ToggleSelectAllVisible(visibleDetailRows), "select-all");
        }
        RenderBatchBar(visibleDetailRows);

        bool hasFilter = onlyChanged || conflictOnly || nonDefaultOnly || detailModule != null ||
            switchFilter != SwitchStateFilter.All || query != "" || selectedGroup != null;
        if (hasFilter)
        {
            var clearBtn = MakeBtn(T("[×清空筛选]"), geek ? "#73E2B8" : CGreen, () => {
                selectedGroup = null;
                ClearCommonFilters();
                ClearDetailFilters();
                ClearCmd(false);
                ListScroll.ScrollToTop();
                Refresh();
            }, geek ? "#122B29" : "#102418");
            clearBtn.FontSize = 12.5;
            clearBtn.Margin = new Thickness(4, 0, 0, 0);
            clearBtn.Tag = "clear";
            clearBtn.ToolTip = T("一键清空当前筛选、搜索与单项聚焦");
            FilterBar.Children.Add(clearBtn);
        }

        // Keep a switch above matched children even when the switch itself did not match.
        detailLastChildren.Clear();
        var fieldList = new List<(Row row, Value v)>();
        foreach (var g in groups)
        {
            fieldList.Add((g.Key, g.Key.Switch));
            if (!DetailOpen(g.Key)) continue;
            var kids = g.Where(x => x.v != g.Key.Switch).Select(x => x.v).ToArray();
            for (int i = 0; i < kids.Length; i++)
            {
                fieldList.Add((g.Key, kids[i]));
                if (i == kids.Length - 1) detailLastChildren.Add(kids[i]);
            }
        }
        var fields = fieldList.ToArray();

        SummaryBadge.Text = StandbyLocked ? T("{0} 组 · ○ 待启动", groups.Length)
            : OverrideLocked ? T("{0} 组 · ▣ 锁定", groups.Length)
            : detailFiltering ? T("命中 {0} 键 / {1} 组", matches.Length, groups.Length)
            : T("{0} 组 / {1} 键", groups.Length, matches.Length);

        // Keep distant rows realized during edits. Filtered membership can change even on undo.
        var view = new View(navIndex, selectedGroup?.Id, query, false, onlyChanged, conflictOnly, switchFilter, LocalGateBlocked, LockMode, detailModule, nonDefaultOnly);
        var lines = StageContent.Children.OfType<FrameworkElement>().Where(e => e.Tag is Value).ToArray();
        bool reuse = fields.Length > 0 && wasFiltering == detailFiltering && lastDetailExpanded == detailExpanded &&
            lastView == view && lines.Select(e => (Value)e.Tag).SequenceEqual(fields.Select(x => x.v));
        lastView = view;
        lastDetailExpanded = detailExpanded;

        var changed = new HashSet<Value>();
        foreach (var v in draft.Values.Values)
        {
            if (!displayed.TryGetValue(v, out var prior) || prior != v.Current) changed.Add(v);
            displayed[v] = v.Current;
        }
        if (reuse)
        {
            bool hzContextChanged = changed.Any(v => v.Schema.Section == "240Hz" && v.F.Key is "Enabled" or "Core" or "PhysicsHz");
            for (int i = 0; i < lines.Length; i++)
            {
                var (owner, field) = fields[i];
                if (lines[i] is DeferredLine || !changed.Contains(field) && !changed.Contains(owner.Switch)
                    && !(field == owner.Switch && owner.Values.Any(changed.Contains))
                    && !(hzContextChanged && field == owner.Switch && IsHighHzNormalizationBase(field.F))) continue;
                int index = StageContent.Children.IndexOf(lines[i]);
                StageContent.Children.RemoveAt(index);
                StageContent.Children.Insert(index, BuildDetail(owner, field));
            }
            return;
        }

        StageContent.Children.Clear();
        if (fields.Length == 0)
        {
            StageContent.Children.Add(Txt(T("(´・ω・`) 没有匹配项。点 [×清空筛选] 或 ⟨全部⟩ 重置。"), geek ? "#C4D0F2" : CText));
            return;
        }

        if (geek) StageContent.Children.Add(BuildDetailColumnLegend());

        double estHeight = detailExpanded ? 78 : 42;
        int immediate = Math.Max(16, (int)(ListScroll.ViewportHeight / estHeight) + 4);
        foreach (var pageGroup in fields.GroupBy(x => x.row.Page))
        {
            int gCnt = pageGroup.Count(x => x.v == x.row.Switch);
            var pageRows = pageGroup.Select(x => x.row).Distinct().ToArray();
            int kCnt = pageRows.Sum(r => r.Values.Length);
            int ndCnt = pageRows.SelectMany(r => r.Values).Count(v => v.Current != v.F.Default);
            int chCnt = pageRows.SelectMany(r => r.Values).Count(DirectoryChanged);
            string stats = T("{0} 组 · {1} 键", gCnt, kCnt) + (ndCnt > 0 ? T(" · {0} 非默认", ndCnt) : "") + (chCnt > 0 ? $" · ★{chCnt}" : "");
            string? tag = StandbyLocked ? T("⟦○ 未识别 · {0}⟧", stats) : (OverrideLocked ? T("⟦▣ 覆盖锁 · {0}⟧", stats) : $"[{stats}]");
            if (geek)
                StageContent.Children.Add(DetailSectionBar(configPageNames[pageGroup.Key + 1], tag, chCnt > 0, ndCnt > 0));
            else
                StageContent.Children.Add(SectionBar(configPageNames[pageGroup.Key + 1],
                    StandbyLocked ? "#90949C" : "#CCCCCC", 7, StandbyLocked ? "#3E424A" : "#3A3A3A", tag));
            foreach (var (row, v) in pageGroup)
                if (StageContent.Children.Count < immediate) StageContent.Children.Add(BuildDetail(row, v));
                else AddSlot(row, v);
        }
        if (StageContent.Children.Count > immediate) ScheduleFill();
        ShowInfo(fields[0].row, fields[0].v);
    }
}
