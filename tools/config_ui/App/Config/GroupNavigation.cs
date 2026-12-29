using System.Windows.Automation;
using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

public partial class EraWindow
{
    readonly HashSet<int> openCategories = [];
    Row? selectedGroup;
    string? bulkPauseFileOverride;
    readonly HashSet<(string Section, string Key)> bulkPaused = [];
    readonly HashSet<(string Section, string Key)> bulkPausedInitial = [];
    readonly Stack<(int Depth, HashSet<(string Section, string Key)> Snapshot)> bulkPausedHistory = [];

    static (string Section, string Key) BulkPauseKey(Value v) => (v.Schema.Section, v.F.Key);
    static bool IsNormalBulkFeatureRow(Row r) => r.Page is >= 0 and < SpecialPage && r.Switch.F.Key != "Enabled";
    static bool IsBulkToggleableRow(Row r) => r.Page is >= 0 and < ModulePage && r.Switch.F.Key != "Enabled";
    static bool IsBulkPausableValue(Value v) => v.F.Page is >= 0 and < ModulePage && v.F.Key != "Enabled";

    static string NormalizeBulkPauseRoot(string root) =>
        Path.GetFullPath(root).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar).ToUpperInvariant();

    void PushBulkPausedHistory() => bulkPausedHistory.Push((draft.UndoDepth, [.. bulkPaused]));

    void SyncBulkPausedAfterUndo()
    {
        while (bulkPausedHistory.Count > 0 && bulkPausedHistory.Peek().Depth >= draft.UndoDepth)
        {
            var prev = bulkPausedHistory.Pop().Snapshot;
            bulkPaused.Clear();
            bulkPaused.UnionWith(prev);
        }
    }

    void ResetBulkPausedToInitial()
    {
        bulkPausedHistory.Clear();
        bulkPaused.Clear();
        bulkPaused.UnionWith(bulkPausedInitial);
    }

    void ClearBulkPausedForEdit(IEnumerable<Value> turnedOnValues)
    {
        var hit = turnedOnValues.Select(BulkPauseKey).Where(bulkPaused.Contains).ToArray();
        if (hit.Length == 0) return;
        PushBulkPausedHistory();
        foreach (var k in hit) bulkPaused.Remove(k);
    }

    bool ClearAllBulkPausedForDefaults()
    {
        if (bulkPaused.Count == 0) return false;
        PushBulkPausedHistory();
        bulkPaused.Clear();
        return true;
    }

    void RollbackLastBulkPausedHistory()
    {
        if (bulkPausedHistory.Count == 0) return;
        var prev = bulkPausedHistory.Pop().Snapshot;
        bulkPaused.Clear();
        bulkPaused.UnionWith(prev);
    }

    void LoadBulkPausedForCurrentTarget()
    {
        bulkPaused.Clear();
        bulkPausedInitial.Clear();
        bulkPausedHistory.Clear();
        string? root = copy?.Root ?? (draft.Version is { EngineState: "Current", ReadOnly: false } ? draft.Version.DirectoryPath : null);
        string? file = bulkPauseFileOverride ?? (host.EnablePreferencePersistence ? host.ResolvePreferenceToRead(UserDataStore.BulkPausedFile, includeLegacy: true) : null);
        if (root == null || file == null || !File.Exists(file)) return;
        try
        {
            using var stream = FileAccessBoundary.OpenReadShared(file);
            var map = JsonSerializer.Deserialize<Dictionary<string, string[]>>(stream);
            if (map == null || !map.TryGetValue(NormalizeBulkPauseRoot(root), out var entries)) return;
            foreach (var entry in entries)
            {
                int sep = entry.IndexOf('/');
                if (sep <= 0 || sep >= entry.Length - 1) continue;
                var key = (entry[..sep], entry[(sep + 1)..]);
                if (draft.Values.TryGetValue(key, out var v) &&
                    IsBulkPausableValue(v) &&
                    v.Available && v.F.CanWrite(0) && v.F.CanWrite(1) && v.Opening == 0)
                    bulkPaused.Add(key);
            }
            bulkPausedInitial.UnionWith(bulkPaused);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException)
        {
            System.Diagnostics.Trace.WriteLine(ex.Message);
        }
    }

    internal void PersistBulkPausedForTarget(string targetRoot)
    {
        if (bulkPauseFileOverride == null && !host.EnablePreferencePersistence) return;
        if (string.IsNullOrWhiteSpace(targetRoot)) return;
        try
        {
            var map = new Dictionary<string, string[]>(StringComparer.OrdinalIgnoreCase);
            string? existingPath = bulkPauseFileOverride ?? UserDataStore.ResolvePreferenceToRead(UserDataStore.BulkPausedFile, includeLegacy: true);
            if (existingPath != null && File.Exists(existingPath))
            {
                try
                {
                    using var stream = FileAccessBoundary.OpenReadShared(existingPath);
                    var existing = JsonSerializer.Deserialize<Dictionary<string, string[]>>(stream);
                    if (existing != null)
                        foreach (var (k, v) in existing) map[k] = v;
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException) { }
            }
            string norm = NormalizeBulkPauseRoot(targetRoot);
            var active = bulkPaused
                .Where(k => draft.Values.TryGetValue(k, out var v) && IsBulkPausableValue(v) && v.Current == 0)
                .Select(k => $"{k.Section}/{k.Key}")
                .OrderBy(s => s, StringComparer.Ordinal)
                .ToArray();
            if (active.Length > 0) map[norm] = active;
            else map.Remove(norm);
            if (map.Count == 0 && existingPath == null) return;
            byte[] payload = JsonSerializer.SerializeToUtf8Bytes(map);
            if (bulkPauseFileOverride != null)
                UserDataStore.SavePreference(Path.GetFullPath(bulkPauseFileOverride), payload);
            else
                UserDataStore.SaveNamedPreference(UserDataStore.BulkPausedFile, payload);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException)
        {
            System.Diagnostics.Trace.WriteLine(ex.Message);
        }
    }

    Value[] ResolveBulkRestoreTargets(Value[] targets)
    {
        var paused = targets.Where(v => bulkPaused.Contains(BulkPauseKey(v))).ToArray();
        if (paused.Length > 0) return paused;
        var openedOn = targets.Where(v => v.Opening == 1).ToArray();
        if (openedOn.Length > 0) return openedOn;
        var defaultOn = targets.Where(v => v.F.Default == 1).ToArray();
        if (defaultOn.Length > 0) return defaultOn;
        return targets;
    }

    (bool TurnedOn, int Changed, int PreservedOff, bool UsedSnapshot) BulkToggleNormalFeatures(Value[] targets)
    {
        var onTargets = targets.Where(v => v.Current == 1).ToArray();
        if (onTargets.Length > 0)
        {
            PushBulkPausedHistory();
            int changed = draft.SetMany(onTargets.Select(v => (v, 0m)));
            if (changed > 0)
                foreach (var v in onTargets) bulkPaused.Add(BulkPauseKey(v));
            else
                RollbackLastBulkPausedHistory();
            return (false, changed, targets.Length - onTargets.Length, false);
        }
        bool usedSnapshot = targets.Any(v => bulkPaused.Contains(BulkPauseKey(v)));
        var restore = ResolveBulkRestoreTargets(targets);
        if (restore.Length == 0) return (true, 0, targets.Length, false);
        PushBulkPausedHistory();
        int restored = draft.SetMany(restore.Select(v => (v, 1m)));
        if (restored > 0)
            foreach (var v in restore) bulkPaused.Remove(BulkPauseKey(v));
        else
            RollbackLastBulkPausedHistory();
        return (true, restored, targets.Length - restore.Length, usedSnapshot);
    }

    bool IsExpanded(Row row) => selectedGroup == row || expanded.Contains(row.Id);

    void ReturnToCategory()
    {
        selectedGroup = null;
        ListScroll.ScrollToTop();
        ClearCmd();
    }

    int BranchCount(Row row) => detailed ? row.Values.Length - 1 : row.ExtraCount;
    bool HasBranch(Row row) => detailed ? BranchCount(row) >= 5 : row.HasBranch;

    static string ShortModTag(string section) => section switch
    {
        "240Hz" => "240",
        "SR_Tweaks" => "Ts",
        "SR_Coop" => "Cp",
        _ => section
    };

    void ToggleCategorySwitch(int page)
    {
        if (StandbyLocked || page is < -1 or >= ModulePage) return;
        if (OverrideLocked)
        {
            if (page == -1)
            {
                if (ActiveDisableMask != 0)
                    ToggleDisableMaskAsync(ActiveDisableMask, T("全部临时停用"), forceDisable: false);
                else
                    ToggleDisableMaskAsync(0xFF00u, T("全部 8 个功能大类"), forceDisable: true);
            }
            else if (page is >= 0 and <= 7)
            {
                ToggleDisableMaskAsync(1u << (8 + page), $"[{101 + page}] {configPageNames[page + 1]}");
            }
            return;
        }
        var targets = (page == -1
            ? rows.Where(IsNormalBulkFeatureRow)
            : rows.Where(r => r.Page == page && IsBulkToggleableRow(r)))
            .Select(r => r.Switch)
            .Where(v => v.Available && v.F.CanWrite(0) && v.F.CanWrite(1))
            .ToArray();
        if (targets.Length == 0) return;
        bool coopDiagWasOn = targets.Any(v => v.Current == 1 && (v.F.Key == "CoopDiag" || v == draft.Values[("SR_Coop", "Enabled")]));
        var (turnOn, changed, preservedOff, usedSnapshot) = BulkToggleNormalFeatures(targets);
        if (changed == 0) return;
        if (!turnOn && coopDiagWasOn)
            TriggerSpCascade();
        string name = page == -1 ? T("[100] 全部常规功能") : $"[{101 + page}] {configPageNames[page + 1]}";
        string keptNote = preservedOff > 0 ? T("，保留原本关闭 {0} 项", preservedOff) : "";
        string msg = turnOn
            ? T("{0} → {1}（开启 {2} 项{3}）", name, (usedSnapshot ? "恢复原配置" : "开启"), changed, keptNote)
            : T("{0} → 关闭（关闭 {1} 项{2}）", name, changed, keptNote);
        LogOp(T("大类开关"), msg, turnOn ? CGreen : COrange,
            turnOn ? T("原本关闭的功能未受影响，按 Ctrl+Z / [901] 可一步撤销")
                : T("再次点击可恢复关闭前配置，原本关闭项不受影响，按 Ctrl+Z / [901] 可一步撤销"));
        ShowCmdEcho(msg, turnOn ? CGreen : COrange);
        lastView = null;
        Refresh();
        cascadeGate = false;
        cascadeRowIds.Clear();
    }

    Button? BuildCategorySwitch(int page)
    {
        if (page is < -1 or >= ModulePage) return null;
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool geek = DetailGeekTheme;
        string caption, fg, bg, tip;
        bool enabled = true;

        if (sb)
        {
            caption = "[○]"; fg = "#6E7480"; bg = "Transparent";
            tip = T("未识别到插件：开关已锁定");
            enabled = false;
        }
        else if (ov)
        {
            enabled = !disableMaskSwitching && rescueState is not { Conflict.Length: > 0 } && rescueState?.Interrupted != true;
            if (page == -1)
            {
                bool anyOff = ActiveDisableMask != 0;
                caption = disableMaskSwitching ? T("[切]") : (anyOff ? T("[复]") : T("[开]"));
                fg = anyOff ? "#52F2AE" : "#5CE8DC";
                bg = anyOff ? "#0E383A" : "#092224";
                tip = anyOff
                    ? T("当前临时关闭：{0}；点击一键恢复全部临时关闭（当场生效）", DescribeActiveDisableMask())
                    : T("点击可一次性临时关闭全部 8 个功能大类（当场生效，不改动个人配置）");
            }
            else
            {
                bool off = IsCategoryDisabledInRescue(page);
                caption = disableMaskSwitching ? T("[切]") : (off ? T("[停]") : T("[开]"));
                fg = off ? "#FFB860" : "#5CE8DC";
                bg = off ? "#3A1510" : "#092224";
                tip = off
                    ? T("[{0}] {1} 救援临时关闭；点击恢复开启（当场生效）", 101 + page, configPageNames[page + 1])
                    : T("点击临时关闭 [{0}] {1}（当场生效，不改动个人配置）", 101 + page, configPageNames[page + 1]);
            }
        }
        else
        {
            var targets = (page == -1
                ? rows.Where(IsNormalBulkFeatureRow)
                : rows.Where(r => r.Page == page && IsBulkToggleableRow(r)))
                .Select(r => r.Switch)
                .Where(v => v.Available && v.F.CanWrite(0) && v.F.CanWrite(1))
                .ToArray();
            if (targets.Length == 0)
            {
                caption = T("[锁]"); fg = "#6E7480"; bg = "Transparent";
                tip = T("当前分类没有可编辑的开关");
                enabled = false;
            }
            else
            {
                int onCnt = targets.Count(v => v.Current == 1);
                int pausedCnt = targets.Count(v => v.Current == 0 && bulkPaused.Contains(BulkPauseKey(v)));
                bool allOn = onCnt == targets.Length;
                bool allOff = onCnt == 0;
                caption = allOn ? T("[开]") : (allOff ? T("[关]") : T("[半]"));
                fg = allOn ? (geek ? "#73E2B8" : CGreen) : (allOff ? (geek ? "#FAB387" : "#888888") : (geek ? "#FAD975" : CGold));
                bg = allOn ? (geek ? "#122B29" : "Transparent") : (allOff ? "Transparent" : (geek ? "#221D12" : "#221C08"));
                string title = page == -1 ? T("[100] 全部常规功能（不含 [108] 特殊项与 [109] 控制项）") : $"[{101 + page}] {configPageNames[page + 1]}";
                if (allOn)
                    tip = T("{0}（开启 {1}/{2} 组）· 点击关闭（再点可恢复原配置，一步 Ctrl+Z 可撤销）", title, onCnt, targets.Length);
                else if (allOff)
                {
                    int restoreCnt = pausedCnt > 0 ? pausedCnt : ResolveBulkRestoreTargets(targets).Length;
                    tip = pausedCnt > 0
                        ? T("{0}（关闭 0/{1} 组 · 已记录关闭前 {2} 组）· 点击恢复关闭前配置（原本关闭项不受影响）", title, targets.Length, pausedCnt)
                        : T("{0}（关闭 0/{1} 组）· 点击开启 {2} 组（原本默认关闭项不受影响）", title, targets.Length, restoreCnt);
                }
                else
                    tip = T("{0}（部分开启 {1}/{2} 组，其余 {3} 组关闭）· 点击关闭当前开启的 {4} 组（原本关闭项不受影响，再点可恢复）", title, onCnt, targets.Length, targets.Length - onCnt, onCnt);
            }
        }

        var sw = MakeBtn(caption, fg, () => ToggleCategorySwitch(page), bg, new Thickness(1, 0, 1, 0));
        sw.Width = L10n.IsChinese ? 34 : 46;
        sw.FontSize = 11.5;
        sw.HorizontalContentAlignment = HorizontalAlignment.Center;
        sw.VerticalAlignment = VerticalAlignment.Center;
        sw.Margin = new Thickness(2, 0, 0, 0);
        sw.Tag = $"cat-sw:{page}";
        sw.IsEnabled = enabled;
        sw.ToolTip = tip;
        AutomationProperties.SetName(sw, tip);
        string meta = ov ? T("救援大类临时开关 · 当场生效") : T("大类批量开关 · 一步 Ctrl+Z 可撤");
        sw.MouseEnter += (_, _) => SetInfo(page == -1 ? T("[100] 全部配置") : $"[{101 + page}] {configPageNames[page + 1]}", meta, tip, null);
        sw.GotKeyboardFocus += (_, _) => SetInfo(page == -1 ? T("[100] 全部配置") : $"[{101 + page}] {configPageNames[page + 1]}", meta, tip, null);
        return sw;
    }

    void AddCategory(Button category, int page, int changedCount = 0)
    {
        category.FontSize = 13;
        category.Padding = new Thickness(0, 2, 0, 2);
        category.Margin = new Thickness(0, 1, 0, 1);
        var children = rows.Where(r => r.Page == page).ToArray();
        var catSwitch = BuildCategorySwitch(page);
        if (children.Length == 0 && catSwitch == null && changedCount == 0)
        {
            NavList.Children.Add(category);
            return;
        }

        var header = new DockPanel();
        var list = new StackPanel { Margin = new Thickness(12, 0, 0, 3) };
        if (children.Length > 0)
        {
            var arrow = MakeBtn("", DetailGeekTheme ? "#CBA6F7" : CBlue, null, pad: new Thickness(0, 1, 0, 1));
            arrow.Width = 26;
            arrow.FontSize = 13;
            arrow.HorizontalContentAlignment = HorizontalAlignment.Center;
            arrow.VerticalAlignment = VerticalAlignment.Center;
            arrow.Margin = new Thickness(2, 0, 0, 0);
            arrow.Tag = page;
            void UpdateBranch()
            {
                bool open = openCategories.Contains(page);
                arrow.Content = open ? "[-]" : "[+]";
                arrow.ToolTip = detailed
                    ? T("{0}{1}的全部分组（{2} 组）", (open ? T("收起") : T("展开")), configPageNames[page + 1], children.Length)
                    : T("{0}{1}的独立调节项", (open ? T("收起") : T("展开")), configPageNames[page + 1]);
                AutomationProperties.SetName(arrow, (string)arrow.ToolTip);
                list.Visibility = open ? Visibility.Visible : Visibility.Collapsed;
                if (!open || list.Children.Count != 0) return;
                bool sb = StandbyLocked;
                bool ov = OverrideLocked;
                bool geek = DetailGeekTheme;
                foreach (var row in children)
                {
                    bool selected = selectedGroup == row;
                    int count = BranchCount(row);
                    string mod = ShortModTag(row.Switch.Schema.Section);
                    bool isModHl = !sb && !ov && IsSpecialModHighlight(row.Switch.F);
                    string caption = detailed
                        ? $"└ [{mod}] {(isModHl ? "★ " : "")}{row.Title}{(count > 0 ? $" ({count})" : "")}"
                        : $"└ {(isModHl ? "★ " : "")}{row.Title}{(count > 0 ? $" ({count})" : "")}";
                    string modCol = isModHl ? (geek ? "#FAD975" : CGold) : (geek ? mod switch
                    {
                        "240" => "#7DCFFF",
                        "Ts" => "#CBA6F7",
                        "Cp" => "#73E2B8",
                        _ => "#8FA0CC"
                    } : CText);
                    var item = MakeBtn(caption, selected ? (geek ? "#FAD975" : CGold) : modCol, () => {
                        navIndex = page + 2;
                        ClearCommonFilters();
                        ClearDetailFilters();
                        selectedGroup = row;
                        ListScroll.ScrollToTop();
                        ClearCmd();
                        LogOp(T("单项"), T("{0} · 按 Esc 返回分类", row.Title), CBlue);
                    }, selected ? (geek ? "#1B2945" : CGoldBg) : "Transparent");
                    item.FontSize = detailed ? 12 : 13;
                    item.Margin = new Thickness(0, 1, 0, 1);
                    item.Tag = row;
                    MarkChoice(item, selected);

                    // 折叠子项开关：平时与救援模式均可直接切换个人 INI 开关（救援解除后生效）
                    string swCap, swFg, swBg, swTip;
                    bool swEnabled;
                    if (sb)
                    {
                        swCap = "[○]"; swFg = "#6E7480"; swBg = "Transparent";
                        swTip = T("未识别到插件：单项开关已锁定"); swEnabled = false;
                    }
                    else
                    {
                        swEnabled = row.Switch.Available && row.Switch.F.CanWrite(0) && row.Switch.F.CanWrite(1);
                        swCap = !swEnabled ? T("[锁]") : (row.On ? T("[开]") : T("[关]"));
                        swFg = !swEnabled ? "#6E7480" : (ov ? (row.On ? "#E8C080" : "#B87878") : (row.On ? (geek ? "#73E2B8" : CGreen) : (geek ? "#FAB387" : "#888888")));
                        swBg = !swEnabled ? "Transparent" : (ov ? "#2A0C0C" : (row.On ? (geek ? "#122B29" : "Transparent") : "Transparent"));
                        swTip = !swEnabled ? T("该开关当前只读")
                            : ov ? T("{0}（救援中可改个人 INI，解除救援后生效）· 点击切换为{1}", row.Title, (row.On ? "关闭" : "开启"))
                            : T("{0} · 点击切换为{1}", row.Title, (row.On ? "关闭" : "开启"));
                    }
                    var rowSw = MakeBtn(swCap, swFg, () => {
                        ToggleRow(row);
                        Refresh();
                    }, swBg, new Thickness(1, 0, 1, 0));
                    rowSw.Width = L10n.IsChinese ? 34 : 46;
                    rowSw.FontSize = 11;
                    rowSw.HorizontalContentAlignment = HorizontalAlignment.Center;
                    rowSw.VerticalAlignment = VerticalAlignment.Center;
                    rowSw.Margin = new Thickness(2, 0, 0, 0);
                    rowSw.Tag = $"row-sw:{row.Id}";
                    rowSw.IsEnabled = swEnabled;
                    rowSw.ToolTip = swTip;
                    AutomationProperties.SetName(rowSw, $"{row.Title} {swCap}");

                    var childFoldSpacer = new Border { Width = 26, Margin = new Thickness(2, 0, 0, 0) };
                    var childHeader = new DockPanel();
                    DockPanel.SetDock(childFoldSpacer, Dock.Right);
                    childHeader.Children.Add(childFoldSpacer);
                    DockPanel.SetDock(rowSw, Dock.Right);
                    childHeader.Children.Add(rowSw);
                    childHeader.Children.Add(item);

                    var childWrap = new StackPanel();
                    childWrap.Children.Add(childHeader);

                    int childChanged = sb ? 0 : (ov
                        ? row.Values.Count(v => ForcedOff(v.F))
                        : row.Values.Count(v => v.Changed));
                    if (childChanged > 0)
                    {
                        var subChanged = Txt(T("└ ★ 改动 {0}", childChanged),
                            ov ? "#F0A848" : (geek ? "#FAD975" : CGold), 10.5);
                        subChanged.Margin = new Thickness(0, 0, 0, 2);
                        subChanged.Tag = $"row-changed:{row.Id}";
                        childWrap.Children.Add(subChanged);
                    }
                    list.Children.Add(childWrap);
                }
            }
            arrow.Click += (_, _) => {
                if (!CanInvoke(arrow)) return;
                if (!openCategories.Add(page)) openCategories.Remove(page);
                UpdateBranch();
            };
            UpdateBranch();
            DockPanel.SetDock(arrow, Dock.Right);
            header.Children.Add(arrow);
        }
        else if (catSwitch != null)
        {
            var spacer = new Border { Width = 26, Margin = new Thickness(2, 0, 0, 0) };
            DockPanel.SetDock(spacer, Dock.Right);
            header.Children.Add(spacer);
        }

        if (catSwitch != null)
        {
            DockPanel.SetDock(catSwitch, Dock.Right);
            header.Children.Add(catSwitch);
        }
        header.Children.Add(category);
        var branch = new StackPanel { Tag = page };
        branch.Children.Add(header);
        if (changedCount > 0)
        {
            var changedLine = Txt(T("└ ★ 改动 {0}", changedCount),
                OverrideLocked ? "#F0A848" : (DetailGeekTheme ? "#FAD975" : CGold), 10.5);
            changedLine.Margin = new Thickness(12, 0, 0, 2);
            changedLine.Tag = $"cat-changed:{page}";
            branch.Children.Add(changedLine);
        }
        if (children.Length > 0) branch.Children.Add(list);
        NavList.Children.Add(branch);
    }

    void JumpFromHome(int targetNav)
    {
        int page = targetNav - 2;
        navIndex = targetNav;
        ClearCommonFilters();
        selectedGroup = null;
        NavList.Visibility = Visibility.Visible;
        FoldDirectory.Content = "[-]";
        ListScroll.ScrollToTop();
        ClearCmd();
        // The left rail scrolls independently of the settings list.
        NavList.UpdateLayout();
        NavList.Children.OfType<StackPanel>().FirstOrDefault(b => Equals(b.Tag, page))?.BringIntoView();
    }

    static void AlignRowAction(Button button)
    {
        button.Width = L10n.IsChinese ? 72 : 90;
        button.VerticalAlignment = VerticalAlignment.Center;
    }

    Button SingleSetting(Row row, Value value)
    {
        var edit = MakeBtn(T("[自定义]"), StandbyLocked ? "#828890" : (OverrideLocked ? "#C87878" : value.Changed ? CGold : CBlue), null);
        edit.Tag = value;
        AlignRowAction(edit);
        DescribeButton(edit, row, value, T("自定义"), ConfigLocked ? value.F.Default : value.Current);
        edit.Click += (_, _) => { if (CanInvoke(edit)) EditNumber(row, value, edit); };
        return edit;
    }

    static string foldFile => UserDataStore.PrimaryPath(UserDataStore.GroupsFoldFile);
    readonly HashSet<int> simpleOpen = [];
    readonly HashSet<int> filteredOpen = [];
    string? foldFilter;
    HashSet<int> expanded => foldFilter == null ? simpleOpen : filteredOpen;

    void PrepareFolds(string query, IEnumerable<Row> visible)
    {
        string? filter = quickOnly || onlyChanged || conflictOnly || query.Length > 0
            ? $"{(quickOnly ? "q" : "")}{(onlyChanged ? "c" : "")}{(conflictOnly ? "x" : "")}:{query}"
            : null;
        if (foldFilter == filter) return;
        foldFilter = filter;
        filteredOpen.Clear();
        if (filter != null) filteredOpen.UnionWith(visible.Select(r => r.Id));
        lastView = null;
    }

    static string GroupKey(Row row) => row.Switch.Schema.Section + "/" + row.Switch.F.Key;

    IEnumerable<string> FoldState()
    {
        foreach (var row in rows)
        {
            if (simpleOpen.Contains(row.Id)) yield return "simple/" + GroupKey(row);
            if (detailOpen.GetValueOrDefault(row.Id)) yield return "detail/" + GroupKey(row);
        }
    }

    void RestoreFolds(IEnumerable<string> lines)
    {
        var keys = lines.ToHashSet();
        simpleOpen.Clear();
        detailOpen.Clear();
        foreach (var row in rows)
        {
            if (keys.Contains("simple/" + GroupKey(row))) simpleOpen.Add(row.Id);
            if (keys.Contains("detail/" + GroupKey(row))) detailOpen[row.Id] = true;
        }
    }

    void SaveFolds(string path)
    {
        byte[] payload = System.Text.Encoding.UTF8.GetBytes(
            string.Concat(FoldState().Select(line => line + Environment.NewLine)));
        if (string.Equals(path, foldFile, StringComparison.OrdinalIgnoreCase))
            UserDataStore.SaveNamedPreference(UserDataStore.GroupsFoldFile, payload);
        else
            UserDataStore.SavePreference(Path.GetFullPath(path), payload);
    }

    void LoadFolds(string path)
    {
        string? resolved = string.Equals(path, foldFile, StringComparison.OrdinalIgnoreCase)
            ? UserDataStore.ResolvePreferenceToRead(UserDataStore.GroupsFoldFile, includeLegacy: true)
            : (File.Exists(path) ? path : null);
        if (resolved == null) return;
        using var reader = new StreamReader(FileAccessBoundary.OpenReadShared(resolved));
        var lines = new List<string>();
        while (reader.ReadLine() is string line) lines.Add(line);
        RestoreFolds(lines);
    }

    void BindFolds()
    {
        void ToggleDirectory()
        {
            bool hide = NavList.Visibility == Visibility.Visible;
            if (!hide) UpdateHeaderAndNav(CmdInput.Text.Length > 0 && !IsCommandText(CmdInput.Text));
            NavList.Visibility = hide ? Visibility.Collapsed : Visibility.Visible;
            FoldDirectory.Content = hide ? "[+]" : "[-]";
        }
        FoldDirectory.Click += (_, _) => ToggleDirectory();
        NavHdrCfg.MouseLeftButtonUp += (_, _) => ToggleDirectory();
        if (!host.EnablePreferencePersistence) return;
        try
        {
            LoadFolds(foldFile);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            LogOp(T("提示"), T("无法读取展开记录，本次从收起状态开始"), COrange, ex.Message);
        }
        Closed += (_, _) => {
            if (!host.EnablePreferencePersistence) return;
            try
            {
                SaveFolds(foldFile);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
            {
                System.Diagnostics.Trace.WriteLine(ex.Message);
            }
        };
    }
}
