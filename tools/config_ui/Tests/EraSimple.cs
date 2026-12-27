using System.Windows;
using System.Windows.Controls;

public partial class EraWindow
{
    void CheckNavigation(string stem)
    {
        void Click(Button button)
        {
            if (!button.IsVisible) throw new InvalidOperationException("hidden " + button.Content);
            button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            UpdateLayout();
        }
        Button Arrow(int page) => RowButtons(NavList).Single(b => b.Tag is int p && p == page);
        Button Item(Row row) => RowButtons(NavList).Single(b => ReferenceEquals(b.Tag, row));
        Button Filter(string title) => FilterBar.Children.OfType<Button>().Single(b =>
            b.Content?.ToString() == $"⟨{title}⟩");
        int Count() => StageContent.Children.OfType<FrameworkElement>().Count(e => e.Tag is Row);
        var root = (FrameworkElement)Content;
        void CheckAlignment()
        {
            FillLines(int.MaxValue);
            UpdateLayout();
            var captions = RowButtons(NavList).Where(b => ReferenceEquals(b.Style, Resources["NavBtn"]))
                .Select(b => (TextBlock)b.Template.FindName("Caption", b))
                .Select(t => t.TranslatePoint(new Point(), NavList).X).ToArray();
            if (captions.Length != configPageNames.Length + 2 || captions.Max() - captions.Min() > 1)
                throw new InvalidOperationException("category labels misaligned");
            var actions = RowButtons(StageContent).Where(b => b.Tag is Row).ToArray();
            if (actions.Length != rows.Count(r => r.ExtraCount > 0) ||
                actions.Any(b => Math.Abs(b.ActualWidth - 72) > 1))
                throw new InvalidOperationException("custom action controls");
        }
        CheckAlignment();
        foreach (var page in rows.GroupBy(r => r.Page))
        {
            var large = page.Where(r => r.Extra.Count() >= 5).ToArray();
            if (large.Length == 0)
            {
                if (RowButtons(NavList).Any(b => b.Tag is int p && p == page.Key))
                    throw new InvalidOperationException("empty branch");
                continue;
            }
            Click(Arrow(page.Key));
            if (Count() != rows.Count || RowButtons(NavList).Count(b => b.Tag is Row && b.IsVisible) != large.Length)
                throw new InvalidOperationException("branch changed list");
            if (page.Key == 0) CaptureElement(root, stem + "_branch.png");
            foreach (var row in large)
            {
                Click(Item(row));
                if (Count() != 1 || selectedGroup != row ||
                    StageContent.Children.OfType<DockPanel>().Count(p => p.Tag is Value) != row.Extra.Count())
                    throw new InvalidOperationException("single group " + row.Title);
                if (row.Switch.F.Key == "AutoAWD") CaptureElement(root, stem + "_group.png");
                Click(Filter("返回分类"));
                if (Count() != page.Count() || selectedGroup != null) throw new InvalidOperationException("return category");
            }
            Click(Arrow(page.Key));
            Click(Filter("全部"));
        }
        if (Count() != rows.Count) throw new InvalidOperationException("all groups");
        Click(Arrow(rows.First(r => r.HasBranch).Page));
        Click(FoldDirectory);
        Click(FoldDirectory);
        if (openCategories.Count != 0 || RowButtons(NavList).Any(b => b.Tag is Row && b.IsVisible))
            throw new InvalidOperationException("directory reset");
        for (int i = 0; i < configPageNames.Length; i++)
        {
            Click(RowButtons(MainNavList).Single());
            Click(RowButtons(StageContent).Single(b => b.Content.ToString() == $"⟨{100 + i}⟩ {configPageNames[i]}"));
            int page = i - 1;
            if (Count() != rows.Count(r => i == 0 || r.Page == page) || selectedGroup != null ||
                openCategories.Count != 0)
                throw new InvalidOperationException("home jump " + configPageNames[i]);
            if (i == 1) CaptureElement(root, stem + "_jump.png");

        }
        Click(Filter("全部"));
        CheckAlignment();
        if (draft.Changes.Any()) throw new InvalidOperationException("navigation changed draft");
        ListScroll.ScrollToTop();
        UpdateLayout();
    }

    void CheckSimpleControls(string stem)
    {
        static void Require(bool ok, string message)
        {
            if (!ok) throw new InvalidOperationException("ERA simple " + message);
        }
        void Click(Button b)
        {
            Require(b.IsEnabled && b.IsVisible, b.Content.ToString()!);
            b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }
        FrameworkElement Line(object tag)
        {
            var item = StageContent.Children.OfType<FrameworkElement>().Single(e => ReferenceEquals(e.Tag, tag));
            if (item is not DeferredLine) return item;
            FillLines(int.MaxValue);
            return StageContent.Children.OfType<FrameworkElement>().Single(e => ReferenceEquals(e.Tag, tag));
        }
        Button Switch(Row row, Value v) => RowButtons(Line(v == row.Switch ? row : v)).Single(b => ReferenceEquals(b.Tag, v));
        Button Choice(Row row, Value v, decimal n) => RowButtons(Line(row.Quick == v ? row : v))
            .Single(b => b.Tag is decimal value && value == n);
        var root = (FrameworkElement)Content;
        FillLines(int.MaxValue);
        int mainQuickButtons = rows.Where(r => r.Quick != null).Sum(r => r.Quick!.F.Options.Count);
        Require(RowButtons(StageContent).Count(b => b.Tag is decimal) == mainQuickButtons &&
            !StageContent.Children.OfType<FrameworkElement>().Any(e => e.Tag is Value), "main quick always visible while children folded");
        var expand = FilterBar.Children.OfType<Button>().Single(b =>
            b.Content?.ToString() is "⟨全部展开⟩" or "⟨收起参数⟩");
        Click(expand);
        FillLines(int.MaxValue);
        var displayedFields = StageContent.Children.OfType<FrameworkElement>().SelectMany(e => e.Tag switch
        {
            Row r => r.Values.Except(r.Extra),
            Value v => new[] { v },
            _ => Array.Empty<Value>()
        }).ToArray();
        Require(displayedFields.Length == draft.Values.Count && displayedFields.ToHashSet().SetEquals(draft.Values.Values),
            "all fields after expanding");
        var switches = draft.Values.Values.Where(v => v.F.Kind == "bool").ToHashSet();
        var options = draft.Values.Values.Where(v => v.F.Options.Count > 0).ToHashSet();
        var buttons = RowButtons(StageContent).Where(b => b.Tag is Value { F.Kind: "bool" }).ToArray();
        Require(buttons.Length == switches.Count && switches.SetEquals(buttons.Select(b => (Value)b.Tag)), "all switches");
        foreach (var row in rows)
        {
            foreach (var v in row.Values.Where(switches.Contains))
            {
                if (v != row.Switch) Require(SimpleName(v) != v.F.Key, v.F.Key);
                Click(Switch(row, v));
                Require(draft.Changes.Single() == v && v.Current == 1 - v.Opening, v.F.Key);
                draft.Undo();
                Refresh();
            }
            foreach (var v in row.Values.Where(options.Contains))
            {
                if (row.Quick != v) Require(SimpleName(v) != v.F.Key, v.F.Key);
                bool enable = row.Quick == v && !row.On;
                if (enable) Click(Switch(row, row.Switch));
                foreach (var n in v.F.Options.Values)
                {
                    Click(Choice(row, v, n));
                    Require(v.Current == n && draft.Changes.Count() == (enable ? 1 : 0) + (n == v.Opening ? 0 : 1), v.F.Key);
                    if (n != v.Opening) { draft.Undo(); Refresh(); }
                }
                if (enable) { draft.Undo(); Refresh(); }
            }
        }
        Require(!draft.CanUndo && !draft.Changes.Any(), "undo all");
        var awd = rows.Single(r => r.Switch.F.Key == "AutoAWD");
        var mud = awd.Values.Single(v => v.F.Key == "AutoAwdMud");
        if (awd.On) Click(Switch(awd, awd.Switch));
        if (mud.Current == 0) Click(Switch(awd, mud));
        Require(Switch(awd, mud).Content.ToString()!.Contains("待启用"), "pending child");
        Click(Switch(awd, mud));
        Require(!awd.On && mud.Current == 0, "independent child");
        draft.Reset();
        Refresh();
        var core = rows.Single(r => r.Switch.F.Key == "Core");
        var hz = core.Values.Single(v => v.F.Key == "PhysicsHz");
        OpenRedModal();
        ApplyRedConfirm();
        FillLines(int.MaxValue);
        UpdateLayout();
        var awdLockedBtn = Switch(awd, awd.Switch);
        var mudLockedBtn = Switch(awd, mud);
        var iceRow = rows.Single(r => r.Switch.F.Key == "IceTerrainRestore");
        var iceLockedBtn = Switch(iceRow, iceRow.Switch);
        Require(awdLockedBtn.Content?.ToString()?.EndsWith("· 锁定]") == true &&
            mudLockedBtn.Content?.ToString()?.EndsWith("· 锁定]") == true &&
            iceLockedBtn.Content?.ToString() == "[关 · 改动 · 强制关闭]", "simple override switch aligned with detailed");
        CaptureElement(root, stem + "_simple_override.png");
        Click(Choice(core, hz, hz.F.Options.Values.First(n => n != hz.Current)));
        Click(mudLockedBtn);
        Require(!draft.CanUndo && !draft.Changes.Any(), "override");
        OpenRedModal();
        ApplyRedConfirm();
        CmdInput.Text = "压缩阻尼";
        UpdateLayout();
        Require(StageContent.Children.OfType<DockPanel>().Any(p => p.Tag is Value { F.Key: "SuspCompCurve" }), "search");
        ClearCmd();
        ListScroll.ScrollToTop();
        UpdateLayout();
        Click(FilterBar.Children.OfType<Button>().Single(b =>
            b.Content?.ToString() is "⟨全部展开⟩" or "⟨收起参数⟩"));
        FillLines(int.MaxValue);
        Require(RowButtons(StageContent).Count(b => b.Tag is decimal) == mainQuickButtons &&
            !StageContent.Children.OfType<FrameworkElement>().Any(e => e.Tag is Value), "fold child presets keep main quick");
        var saved = new[] { "simple/" + GroupKey(awd), "detail/" + GroupKey(core) };
        RestoreFolds(saved);
        SaveFolds(stem + "_groups.txt");
        RestoreFolds([]);
        LoadFolds(stem + "_groups.txt");
        Require(FoldState().ToHashSet().SetEquals(saved) && IsExpanded(awd) && !IsExpanded(core) &&
            DetailOpen(core) && !DetailOpen(awd), "independent fold state");
        RestoreFolds([]);
        CaptureElement(root, stem + "_simple.png");
        Click(FilterBar.Children.OfType<Button>().Single(b => b.Content?.ToString() == "⟨快捷调节⟩"));
        UpdateLayout();
        Require(options.All(v => StageContent.Children.OfType<FrameworkElement>()
            .Any(e => ReferenceEquals(e.Tag, v) || e.Tag is Row row && row.Quick == v)), "all presets");
        CaptureElement(root, stem + "_choices.png");
        Click(FilterBar.Children.OfType<Button>().Single(b => b.Content?.ToString() == "⟨全部⟩"));
        UpdateLayout();
    }
}
