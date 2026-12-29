using System.Globalization;
using System.Windows.Input;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

public partial class EraWindow
{
    Border BuildRow(Row r)
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool locked = ConfigLocked;
        bool effOn = locked ? LockedValue(r.Switch.F) == 1 : r.On;
        var panel = new DockPanel();
        bool open = IsExpanded(r);
        var more = r.ExtraCount;
        var right = new StackPanel { Orientation = Orientation.Horizontal };
        DockPanel.SetDock(right, Dock.Right);
        panel.Children.Add(right);
        if (ov && !ForcedOff(r.Switch.F) && r.Extra.Any(v => ForcedOff(v.F)))
            right.Children.Add(Txt(T("★ 子项改动 "), CGold, 11.5));
        else if (ov && !ForcedOff(r.Switch.F) && r.Changed)
        {
            string origText = r.Quick is { } qv && qv.Changed
                ? T("已覆盖(原本为 {0})", qv.F.Label(qv.Current))
                : (r.Switch.Current == 0 && LockedValue(r.Switch.F) == 1 ? T("强制开启(原本关闭)") : T("已覆盖(原本改动)"));
            var orig = Txt(origText + " ", "#F0A848", 11.5);
            right.Children.Add(orig);
        }
        if (more > 0 && selectedGroup == null)
        {
            var moreButton = MakeBtn(open ? T("[收起]") : T("[更多 {0}]", more), sb ? "#828890" : (open ? CGold : CBlue), () => {
                if (open) expanded.Remove(r.Id); else expanded.Add(r.Id);
                Refresh();
            });
            moreButton.Tag = r;
            AlignRowAction(moreButton);
            right.Children.Add(moreButton);
        }
        var star = Txt(sb ? T(" ⟦待⟧") : (ov ? T(" ⟦锁⟧") : " ★"), sb ? "#7E848E" : (ov ? "#D85858" : CGold));
        star.Visibility = locked || r.Changed ? Visibility.Visible : Visibility.Hidden;
        right.Children.Add(star);
        var heading = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
        panel.Children.Add(heading);
        bool picked = !locked && selectedRowIds.Contains(r.Id);
        bool modHighlight = !locked && IsSpecialModHighlight(r.Switch.F);
        bool hzBase = IsHighHzNormalizationBase(r.Switch.F);
        string? hzOffWarn = HighHzNormalizationOffWarning(r.Switch.F);
        string rowBg = sb ? "#14161A" : (ov ? "#200909" : (picked ? "#1A170C" : (modHighlight ? "#241D08" : "")));
        string rowHoverBg = sb ? "#1C1F24" : (ov ? "#2E0E0E" : (picked ? "#241F10" : (modHighlight ? "#32270B" : "#141414")));
        var rowConflictTarget = r.Quick ?? r.Switch;
        var rowHintLines = new List<string>();
        if (modHighlight) rowHintLines.Add(SpecialModHighlightNote);
        if (hzBase) rowHintLines.Add(HighHzNormalizationNote);
        if (hzOffWarn != null) rowHintLines.Add(hzOffWarn);
        string? primaryHint = r.Quick?.F.DisplayHint ?? r.Switch.F.DisplayEffect;
        if (!string.IsNullOrWhiteSpace(primaryHint)) rowHintLines.Add(primaryHint);
        if (r.Quick != null && !string.IsNullOrWhiteSpace(r.Switch.F.DisplayEffect) &&
            (primaryHint == null || !primaryHint.Contains(r.Switch.F.DisplayEffect, StringComparison.Ordinal)))
            rowHintLines.Add(T("主开关「{0}」：{1}", r.Title, r.Switch.F.DisplayEffect));
        if (PossibleConflictNote(rowConflictTarget) is { } rowConflict)
            rowHintLines.Add(rowConflict);
        var rowHint = string.Join("\n", rowHintLines);
        var line = new Border { Child = panel, Tag = r, ToolTip = rowHint, Padding = new Thickness(modHighlight ? 6 : 2, 4, 2, 4),
            BorderThickness = modHighlight ? new Thickness(3, 0, 0, 0) : new Thickness(0),
            BorderBrush = modHighlight ? Ink(CGold) : Brushes.Transparent,
            Background = rowBg == "" ? Brushes.Transparent : Ink(rowBg) };
        void Toggle()
        {
            if (locked) { DenyEdit(line, $"[{r.Id:00}] {r.Title}"); return; }
            ApplyChoice(r);
            Refresh();
            var fresh = StageContent.Children.OfType<Border>().FirstOrDefault(b => ReferenceEquals(b.Tag, r));
            if (fresh != null)
            {
                var swBtn = RowButtons(fresh).FirstOrDefault(b => ReferenceEquals(b.Tag, r.Switch));
                if (swBtn != null) ScrambleTo(swBtn, r.On ? T("[开]") : T("[关]"), 650);
                ShowRowToast(fresh, r.On ? "▸ ON" : "▸ OFF", r.On ? CGreen : COrange);
            }
        }
        if (!locked)
            heading.Children.Add(IsBatchSelectable(r) ? (UIElement)MakeRowSelectButton(r) : new Border { Width = 28 });
        var id = MakeBtn($"[{r.Id:00}]", sb ? "#686C74" : (ov ? "#8C4A4A" : "#999999"), Toggle);
        DescribeSwitch(id, r, r.Switch);
        id.Width = 46;
        id.VerticalAlignment = VerticalAlignment.Center;
        heading.Children.Add(id);
        var rowConflictInline = PossibleConflictInline(rowConflictTarget);
        if (modHighlight || hzBase || rowConflictInline != null)
        {
            var nameStack = new StackPanel { Width = L10n.IsChinese ? 172 : 210, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 4, 0) };
            var titleTxt = Txt(r.Title, sb ? "#888C94" : (ov ? "#B88888" : (modHighlight ? CGold : (effOn ? "#DEDEDE" : "#999999"))), 14, bold: modHighlight, wrap: true);
            titleTxt.LineHeight = 18;
            titleTxt.LineStackingStrategy = LineStackingStrategy.BlockLineHeight;
            nameStack.Children.Add(titleTxt);

            if (modHighlight)
            {
                var hlSub = Txt(SpecialModHighlightBadge, "#FFE266", 10, bold: true);
                hlSub.LineHeight = 11.5;
                hlSub.LineStackingStrategy = LineStackingStrategy.BlockLineHeight;
                hlSub.TextTrimming = TextTrimming.CharacterEllipsis;
                hlSub.Margin = new Thickness(0, 1, 0, 0);
                hlSub.ToolTip = SpecialModHighlightNote;
                nameStack.Children.Add(hlSub);
            }
            if (hzBase)
            {
                var hzSub = Txt(HighHzNormalizationBadge, sb ? "#74808A" : (ov ? "#B88888" : "#62C8D8"), 9.5);
                hzSub.LineHeight = 10.5;
                hzSub.LineStackingStrategy = LineStackingStrategy.BlockLineHeight;
                hzSub.TextTrimming = TextTrimming.CharacterEllipsis;
                hzSub.Margin = new Thickness(0, 1, 0, 0);
                hzSub.ToolTip = HighHzNormalizationNote;
                nameStack.Children.Add(hzSub);
            }
            if (rowConflictInline != null)
            {
                var conflictSub = Txt(rowConflictInline, sb ? "#8E8468" : (ov ? "#B88460" : "#E8C060"), 9);
                conflictSub.LineHeight = 9.5;
                conflictSub.LineStackingStrategy = LineStackingStrategy.BlockLineHeight;
                conflictSub.TextTrimming = TextTrimming.CharacterEllipsis;
                conflictSub.Margin = new Thickness(0, 1, 0, 0);
                conflictSub.ToolTip = PossibleConflictNote(rowConflictTarget);
                nameStack.Children.Add(conflictSub);
            }
            heading.Children.Add(nameStack);
        }
        else
        {
            var name = Txt(r.Title, sb ? "#888C94" : (ov ? "#B88888" : (effOn ? "#DEDEDE" : "#999999")), 14, wrap: true);
            name.Width = L10n.IsChinese ? 172 : 210;
            name.Margin = new Thickness(0, 0, 4, 0);
            heading.Children.Add(name);
        }
        string toggleText = sb ? T("[○待]")
            : ov ? $"[{r.Switch.F.Label(LockedValue(r.Switch.F))} · {(ForcedOff(r.Switch.F) ? T("改动 · 强制关闭") : T("锁定"))}]"
            : (r.On ? T("[开]") : T("[关]"));
        var toggle = MakeBtn(toggleText,
            sb ? "#8E949E" : (ov ? "#C87878" : (r.On ? CGreen : "#999999")),
            Toggle,
            ov ? "#2A0C0C" : "Transparent",
            ov ? new Thickness(3, 1, 3, 1) : null);
        DescribeSwitch(toggle, r, r.Switch);
        toggle.Tag = r.Switch;
        if (ov)
        {
            toggle.FontSize = 12.5;
            toggle.Margin = new Thickness(0, 0, 6, 0);
        }
        else
        {
            toggle.MinWidth = L10n.IsChinese ? 46 : 56;
        }
        toggle.VerticalAlignment = VerticalAlignment.Center;
        heading.Children.Add(toggle);
        var options = new WrapPanel { VerticalAlignment = VerticalAlignment.Center };
        panel.Children.Add(options);
        if (r.Quick is { } q)
        {
            // When the list is narrow, give the presets their own line.
            void ArrangeHeading(double width) => DockPanel.SetDock(heading, width < 620 ? Dock.Top : Dock.Left);
            ArrangeHeading(StageContent.ActualWidth);
            panel.SizeChanged += (_, e) => ArrangeHeading(e.NewSize.Width);
            decimal effVal = locked ? LockedValue(q.F) : q.Current;
            int index = 0, selected = 0;
            foreach (var (zhCaption, n) in q.F.Options)
            {
                string caption = q.F.OptionLabel(n, zhCaption);
                index++;
                bool hit = n == effVal;
                if (hit) selected = index;
                var b = MakeBtn($"[{caption}]", sb ? "#82868E" : (ov ? "#B87070" : CText), () => {
                    if (locked) { DenyEdit(line, $"[{r.Id:00}] {r.Title}"); return; }
                    decimal prev = q.Current;
                    ApplyChoice(r, n);
                    Refresh();
                    var fresh = StageContent.Children.OfType<Border>().FirstOrDefault(b2 => ReferenceEquals(b2.Tag, r));
                    if (fresh != null && prev != n) ShowRowToast(fresh, $"{NumberText(prev)} → {NumberText(n)}", CGold);
                });
                b.Tag = n;
                MarkChoice(b, !locked && hit);
                if (locked && hit) b.Background = Ink(sb ? "#22252B" : "#2E0E0E");
                DescribeButton(b, r, q, caption, n);
                b.FontSize = 13;
                b.Margin = new Thickness(0, 1, 6, 1);
                options.Children.Add(b);
            }
            var custom = MakeBtn(selected == 0 ? T("[自定义 {0:G29}]", effVal) : T("[自定义]"), sb ? "#82868E" : (ov ? "#B87070" : CText), null);
            MarkChoice(custom, !locked && selected == 0);
            custom.Click += (_, _) => {
                if (locked) { DenyEdit(line, $"[{r.Id:00}] {r.Title}"); return; }
                if (CanInvoke(custom)) EditNumber(r, q, custom);
            };
            DescribeButton(custom, r, q, T("自定义"), effVal);
            custom.Tag = q;
            custom.FontSize = 13;
            custom.Margin = new Thickness(0, 1, 6, 1);
            options.Children.Add(custom);
            if (selected > 0)
            {
                options.Children.Add(new PresetMeter(index, selected, !locked && r.On));
            }
            if (hzOffWarn != null)
                options.Children.Add(Txt(" " + hzOffWarn, "#FF9A48", 11.5, bold: true, wrap: true));
            else if (!locked && !r.On)
                options.Children.Add(Txt(T(" 待启用 · 当前 {0}", q.F.Label(q.Current)), COrange, 12));
        }
        else
        {
            var f = r.Switch.F;
            string msg = f.DisplaySaveWarning.Length > 0 ? f.DisplaySaveWarning : f.DisplayEffect;
            if (hzOffWarn != null) msg = hzOffWarn + "  ·  " + msg;
            if (StandardRescue.Terrain(f.Key)) msg = (ov ? T("救援模式已暂停 · ") : LocalGateBlocked ? T("监测已关闭 · ") : T("联机可能影响存档 · ")) + msg;
            if (sb) msg = T("未识别锁定 · ") + msg;
            else if (ov) msg = T("默认锁定 · ") + msg;
            var hint = Txt(msg, sb ? "#787E88" : (ov ? "#A87070" : (hzOffWarn != null ? "#FF9A48" : (modHighlight ? "#FFE280" : (f.SaveWarning.Length > 0 ? COrange : "#9C9C9C")))), 12, bold: hzOffWarn != null, wrap: true);
            if (f.SaveWarning.Length == 0) hint.ToolTip = msg;
            options.Children.Add(hint);
        }
        line.MouseEnter += (_, _) => { ShowInfo(r, r.Quick ?? r.Switch); line.Background = Ink(rowHoverBg); };
        line.MouseLeave += (_, _) => line.Background = rowBg == "" ? Brushes.Transparent : Ink(rowBg);

        return line;
    }

    DockPanel BuildExtra(Row r, Value v)
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool locked = ConfigLocked;
        string bgHex = sb ? "#121418" : (ov ? "#1B0808" : "");
        string hoverHex = sb ? "#1A1D22" : (ov ? "#2A0C0C" : "#141414");
        var p = new DockPanel { Tag = v, Margin = new Thickness(16, 3, 4, 3), Background = bgHex == "" ? Brushes.Transparent : Ink(bgHex) };
        var f = v.F;
        p.MouseEnter += (_, _) => { ShowInfo(r, v); p.Background = Ink(hoverHex); };
        p.MouseLeave += (_, _) => p.Background = bgHex == "" ? Brushes.Transparent : Ink(bgHex);
        if (f.Key == "CoopDiagMask")
        {
            p.Children.Add(Txt(T("└ 联机范围  "), CText, 13));
            p.Children.Add(DiagnosticDomains(r, v));
            return p;
        }
        if (f.Options.Count > 0)
        {
            if (ForcedOff(f))
            {
                var badge = Txt(T("★ 改动 · 强制关闭 "), CGold, 11.5);
                DockPanel.SetDock(badge, Dock.Right);
                p.Children.Add(badge);
            }
            AddChildOptions(p, r, v);
            return p;
        }
        decimal eff = locked ? LockedValue(f) : v.Current;
        string effText = f.Kind == "bool" ? f.Label(eff) : $"{eff:G29}";
        string caption = sb
            ? $"[○ {effText}]"
            : ov
                ? $"[{effText} · {(ForcedOff(f) ? T("改动 · 强制关闭") : T("锁定"))}]"
                : (f.Kind == "bool" ? $"[{f.Label(v.Current)}]" : T("[自定义 {0:G29}]", v.Current));
        var edit = MakeBtn(caption, sb ? "#828890" : (ov ? "#C87878" : (v.Changed ? CGold : "#78BE78")), null,
            ov ? "#2A0C0C" : "Transparent", ov ? new Thickness(3, 1, 3, 1) : null);
        if (ov) edit.FontSize = 12.5;
        edit.Tag = v;
        if (f.Kind == "bool" && !locked && eff == 1 && WaitingForGroup(r, v)) edit.Content = T("[待启用]");
        if (f.Kind == "bool") DescribeSwitch(edit, r, v);
        else DescribeButton(edit, r, v, T("自定义"), eff);
        edit.Click += (_, _) => {
            if (locked) { DenyEdit(p, f.Key); return; }
            if (!CanInvoke(edit)) return;
            if (f.Kind != "bool") { EditNumber(r, v, edit); return; }
            ChangeChild(r, v, 1 - v.Current);
        };
        DockPanel.SetDock(edit, Dock.Right);
        p.Children.Add(edit);
        string title = ChildLabel(v);
        var effect = f.DisplayEffect;
        string extraCol = sb ? "#7A8088" : (ov ? "#A07070" : (v.Changed ? CGold : "#9E9E9E"));
        if (PossibleConflictInline(v) is { } childConflict)
        {
            var bodyDock = new DockPanel { VerticalAlignment = VerticalAlignment.Center };
            var nameStack = new StackPanel { VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 8, 0) };
            var titleTxt = Txt($"└ {title}", extraCol, 12.5);
            titleTxt.LineHeight = 16;
            titleTxt.LineStackingStrategy = LineStackingStrategy.BlockLineHeight;
            nameStack.Children.Add(titleTxt);

            var conflictSub = Txt("  " + childConflict, sb ? "#8E8468" : (ov ? "#B88460" : "#E8C060"), 9.5);
            conflictSub.LineHeight = 9.5;
            conflictSub.LineStackingStrategy = LineStackingStrategy.BlockLineHeight;
            conflictSub.TextTrimming = TextTrimming.CharacterEllipsis;
            conflictSub.Margin = new Thickness(0, 1, 0, 0);
            conflictSub.ToolTip = PossibleConflictNote(v);
            nameStack.Children.Add(conflictSub);

            DockPanel.SetDock(nameStack, Dock.Left);
            bodyDock.Children.Add(nameStack);
            if (!string.IsNullOrWhiteSpace(effect))
                bodyDock.Children.Add(Txt($"·  {effect}", extraCol, 12, wrap: true));
            p.Children.Add(bodyDock);
        }
        else
        {
            p.Children.Add(Txt($"└ {title}  ·  {effect}", extraCol, 12, wrap: true));
        }
        return p;
    }
}
