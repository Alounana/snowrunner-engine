using System.Windows;
using System.Windows.Controls;

public partial class EraWindow
{
    void TestDetailedView(string stem)
    {
        void Click(Button b)
        {
            b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            UpdateLayout();
        }
        void Check(bool ok, string label)
        {
            if (!ok) throw new InvalidOperationException("ERA detailed " + label);
        }
        Button FilterChip(string tag) => FilterBar.Children.OfType<Button>().Single(b => Equals(b.Tag, tag));
        FrameworkElement[] Fields() => StageContent.Children.OfType<FrameworkElement>().Where(e => e.Tag is Value).ToArray();

        navIndex = 1;
        ClearCmd();
        Click(FilterBar.Children.OfType<Button>().Single(b => b.Content?.ToString() == "⟨快捷调节⟩"));
        Check(quickOnly, "simple shortcuts active");
        ToggleSettings();
        UpdateLayout();
        Check(SettingActions.IsAncestorOf(SimpleViewBtn) && SettingActions.IsAncestorOf(DetailedViewBtn), "view buttons in config group");
        CaptureElement((FrameworkElement)Content, stem + "_view_switch.png");
        Click(DetailedViewBtn);
        Check(detailed && !quickOnly && !detailExpanded && navIndex == 1 && SettingsPanel.IsVisible, "switch in settings");
        Click(DetailedViewBtn);
        Check(SettingsPanel.IsVisible && !ConfigPanel.IsVisible, "repeat selection stays in settings");
        Click(SettingsSwitch);
        Check(!SettingsPanel.IsVisible && ConfigPanel.IsVisible && detailed, "return to detailed view");
        FillLines(int.MaxValue);
        UpdateLayout();

        FrameworkElement MainLine(Row r) => Fields().Single(e => e.Tag == r.Switch);
        Button Fold(Row r) => RowButtons(MainLine(r)).Single(b => ReferenceEquals(b.Tag, r));
        bool Visible(Value v) => Fields().Any(e => e.Tag == v);

        var five = rows.First(r => r.Values.Length == 6);
        Check(rows.All(r => r.Values.Skip(1).All(v => !Visible(v))), "initially folded");
        Check(rows.All(r => Visible(r.Switch)), "all switches");
        Check(rows.Where(r => r.Values.Length > 5).All(r => r.Values.Skip(1).All(v => !Visible(v))), "collapsed");
        CaptureElement((FrameworkElement)Content, stem + "_groups.png");

        // Toggle compact <-> expanded density mode and capture expanded view
        Click(FilterChip("density"));
        Check(detailExpanded, "density expand");
        FillLines(int.MaxValue);
        UpdateLayout();
        CaptureElement((FrameworkElement)Content, stem + "_expanded.png");
        Click(FilterChip("density"));
        Check(!detailExpanded, "density compact");
        FillLines(int.MaxValue);
        UpdateLayout();

        MainLine(five).BringIntoView();
        UpdateLayout();
        Click(Fold(five));
        Check(five.Values.All(Visible) && ListScroll.VerticalOffset > 0, "expand at position");
        var before = five.Values.Skip(1).Select(v => v.Current).ToArray();
        Click(RowButtons(MainLine(five)).Single(b => ReferenceEquals(b.Tag, five.Switch)));
        Check(five.Switch.Changed && before.SequenceEqual(five.Values.Skip(1).Select(v => v.Current)), "master toggle");
        DoUndo();
        Click(Fold(five));
        Check(!Visible(five.Values[1]), "collapse");

        CmdInput.Text = five.Values[1].F.Key;
        UpdateLayout();
        Check(Visible(five.Switch) && Visible(five.Values[1]), "child search");
        Check(FilterBar.Children.OfType<Button>().Any(b => Equals(b.Tag, "clear")), "clear chip on search");
        Click(FilterChip("clear"));
        Check(CmdInput.Text == "" && !Visible(five.Values[1]), "clear chip restore fold");

        openCategories.Add(five.Page);
        Refresh();
        UpdateLayout();
        var branch = NavList.Children.OfType<StackPanel>().Single(e => Equals(e.Tag, five.Page));
        var navItems = RowButtons(branch).Where(b => b.Tag is Row).ToArray();
        var pageRows = rows.Where(r => r.Page == five.Page).ToArray();
        Check(navItems.Length == pageRows.Length, "all groups in detailed nav");
        Check(navItems.All(b => ((string)b.Content).StartsWith("└ [240] ") || ((string)b.Content).StartsWith("└ [Ts] ") || ((string)b.Content).StartsWith("└ [Cp] ")), "module prefix in detailed nav");
        // Verify [106] & [108] stay single-line even when another category is expanded and scrollbar appears.
        var nav106 = RowButtons(NavList).Single(b => ((string)b.Content).StartsWith("[106]"));
        var nav108 = RowButtons(NavList).Single(b => ((string)b.Content).StartsWith("[108]"));
        Check(nav106.ActualHeight < 30 && nav108.ActualHeight < 30, "nav [106]/[108] single line with scrollbar");
        Click(navItems.Single(b => ReferenceEquals(b.Tag, five)));
        Check(Fields().Length == 6 && five.Values.All(Visible), "navigation branch");

        Click(FilterChip("all"));
        Click(FilterChip("fold"));
        FillLines(int.MaxValue);
        UpdateLayout();
        var fields = Fields();
        Check(fields.Length == draft.Values.Count && fields.Select(e => (Value)e.Tag).ToHashSet().SetEquals(draft.Values.Values), "coverage");
        Check(fields.All(e => RowButtons(e).Any()), "controls");
        foreach (var field in fields.Where(e => ((Value)e.Tag).F.Options.Count > 0))
        {
            var buttons = RowButtons(field).ToArray();
            var f = ((Value)field.Tag).F;
            if (f.Unit == "枚举" || f.Allowed.Length > 0)
                Check(buttons.Select(b => b.Tag).OfType<decimal>().SequenceEqual(f.Options.Values), "choices " + f.Key);
            else
                Check(buttons.All(b => b.Tag is not decimal) && buttons.Any(b => ReferenceEquals(b.Tag, field.Tag)),
                    "precise editor " + f.Key);
        }
        CaptureElement((FrameworkElement)Content, stem + "_detailed.png");

        var tail = fields.Last(e => ((Value)e.Tag).F.Kind == "bool");
        var toggle = (Value)tail.Tag;
        tail.BringIntoView();
        UpdateLayout();
        Click(RowButtons(tail).Single(b => ReferenceEquals(b.Tag, toggle)));
        Check(toggle.Changed && ListScroll.VerticalOffset > 0 && Fields().Last() is not DeferredLine, "deep edit");
        DoUndo();

        ListScroll.ScrollToTop();
        var torque = draft.Values[("240Hz", "DriveTorque")];
        CmdInput.Text = torque.F.Key;
        UpdateLayout();
        var edit = RowButtons(Fields().Single(e => e.Tag == torque)).Single(b => ReferenceEquals(b.Tag, torque));
        Click(edit);
        numberInput!.Text = "6.25";
        finishNumber!();
        Check(torque.Current == 6.25m, "exact");
        ClearCmd();
        UpdateLayout();

        Click(FilterChip("nondefault"));
        Check(Fields().Length == 2 && Visible(torque) && Visible(draft.Values[("240Hz", "Drive")]), "non-default");
        Click(RowButtons(Fields().Single(e => e.Tag == torque)).Single(b => Equals(b.Content, "[恢复默认]")));
        Check(!Fields().Any() && torque.Current == torque.F.Default, "restore");
        DoUndo();

        Click(FilterChip("all"));
        Click(FilterChip("mod:SR_Tweaks"));
        Check(Fields().Length > 0 && Fields().All(e => ((Value)e.Tag).Schema.Section == "SR_Tweaks"), "module");
        Click(FilterChip("clear"));
        Click(FilterChip("changed"));
        Check(Fields().Length == 2 && Visible(torque) && Visible(draft.Values[("240Hz", "Drive")]), "changed");

        ToggleSettings();
        UpdateLayout();
        Click(SimpleViewBtn);
        Check(!detailed && SettingsPanel.IsVisible && torque.Current == 6.25m, "shared draft");
        Click(SettingsSwitch);
        DoUndo();
        Check(!draft.Changes.Any(), "shared undo");

        detailOpen.Clear();
        detailExpanded = false;
        openCategories.Clear();
        onlyChanged = false;
        navIndex = 0;
        ClearCmd();
        visits.Clear();
        visitIndex = -1;
        TrackPlace();
    }
}
