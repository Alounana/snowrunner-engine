using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

public partial class EraWindow
{
    FrameworkElement BuildDetail(Row row, Value v)
    {
        var f = v.F;
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool locked = ConfigLocked;
        bool geek = DetailGeekTheme;
        decimal current = locked ? LockedValue(f) : v.Current;
        bool main = row.Switch == v;
        bool isLast = !main && detailLastChildren.Contains(v);
        bool waiting = !locked && WaitingForGroup(row, v);
        bool isNonDefault = !locked && current != f.Default;
        bool groupNonDefault = !locked && row.Values.Any(x => x.Current != x.F.Default);
        bool marked = main ? row.Changed : v.Changed;
        string ValueText(decimal n) => f.Kind == "bool" ? f.Label(n) :
            f.Unit == "枚举" ? $"{NumberText(n)} · {f.Label(n)}" : NumberText(n) + UnitSuffix(f);

        bool rowPicked = main && !locked && selectedRowIds.Contains(row.Id);
        bool modHighlight = main && !locked && IsSpecialModHighlight(f);
        bool hzBase = main && IsHighHzNormalizationBase(f);
        string? hzOffWarn = main ? HighHzNormalizationOffWarning(f) : null;
        bool rowDirty = !locked && (marked || isNonDefault);
        string rowBg = sb ? (main ? "#14161A" : "#111317")
            : ov ? (main ? "#200909" : "#190808")
            : rowPicked ? (geek ? "#1A2742" : "#1A170C")
            : modHighlight ? (geek ? "#242112" : "#1F1908")
            : geek ? (rowDirty ? "#221D12" : (main ? "#131929" : ""))
            : (main ? "#0A0A0A" : "");
        string hoverBg = sb ? "#1C1F24" : (ov ? "#2E0E0E" : (rowPicked ? (geek ? "#223354" : "#241F10") : (modHighlight ? (geek ? "#302B16" : "#2C230B") : (geek ? (rowDirty ? "#2B2416" : "#1A2338") : "#151515"))));

        var container = new StackPanel();
        var outer = new Border
        {
            Tag = v,
            Child = container,
            Background = rowBg == "" ? Brushes.Transparent : Ink(rowBg),
            BorderBrush = modHighlight ? Ink(geek ? "#FAD975" : CGold) : (geek && rowDirty ? Ink("#FAD975") : (geek && main ? Ink("#25304A") : Brushes.Transparent)),
            BorderThickness = modHighlight ? new Thickness(3, 0, 0, 0) : (geek && rowDirty ? new Thickness(2, 0, 0, 0) : (geek && main ? new Thickness(0, 0, 0, 1) : new Thickness(0))),
            Padding = new Thickness(modHighlight ? 6 : (geek && rowDirty ? 4 : 6), main ? 5 : 3, 4, main ? 4 : 3),
            Margin = new Thickness(0, main ? 4 : 0, 0, 0)
        };
        outer.MouseEnter += (_, _) => { ShowInfo(row, v); outer.Background = Ink(hoverBg); };
        outer.MouseLeave += (_, _) => outer.Background = rowBg == "" ? Brushes.Transparent : Ink(rowBg);

        void SetVal(decimal n, FrameworkElement? anchor = null)
        {
            if (locked) { DenyEdit(anchor ?? outer, $"[{row.Id:00}] {row.Title}"); return; }
            if (ActiveScope != null || !TryChange(v, n)) return;
            LogOp(T("详细版"), $"{row.Title} · {f.Key} → {ValueText(n)}", CGold);
            Refresh();
            ShowInfo(row, v);
        }

        // Right-side aligned utility actions + fixed-width status mark (prevents row jitter)
        var right = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
        if (!locked && v.Available)
        {
            if ((current != f.Default || v.NeedsRepair) && f.CanWriteRaw(f.Default))
            {
                var defBtn = MakeBtn(v.NeedsRepair ? T("[修复默认]") : T("[恢复默认]"), geek ? "#FAB387" : "#A8A8A8", () => SetVal(f.Default, outer), pad: new Thickness(3, 1, 3, 1));
                defBtn.FontSize = 12;
                defBtn.Margin = new Thickness(0, 1, 5, 1);
                DescribeButton(defBtn, row, v, v.NeedsRepair ? T("修正并恢复默认") : T("恢复默认"), f.Default);
                right.Children.Add(defBtn);
            }
            if (v.Changed && f.CanWriteRaw(v.Opening))
            {
                var openBtn = MakeBtn(T("[还原原值]"), geek ? "#FAD975" : "#D8B060", () => SetVal(v.Opening, outer), pad: new Thickness(3, 1, 3, 1));
                openBtn.FontSize = 12;
                openBtn.Margin = new Thickness(0, 1, 5, 1);
                DescribeButton(openBtn, row, v, T("还原打开时的值"), v.Opening);
                right.Children.Add(openBtn);
            }
        }
        if (main && BranchCount(row) > 0)
        {
            bool open = DetailOpen(row);
            var fold = MakeBtn(open ? T("[收起]") : T("[更多 {0}]", BranchCount(row)), sb ? "#828890" : (open ? (geek ? "#FAD975" : CGold) : (geek ? "#7AA2F7" : CBlue)), () => {
                DismissInlineEditor(commit: true, refresh: false);
                if (detailFiltering || selectedGroup != null)
                {
                    detailFilterOpen[row.Id] = !open;
                    lastView = null;
                    Refresh();
                    return;
                }
                int index = StageContent.Children.IndexOf(outer) + 1;
                detailOpen[row.Id] = !open;
                if (open) StageContent.Children.RemoveRange(index, BranchCount(row));
                else
                {
                    var kids = row.Values.Skip(1).ToArray();
                    if (kids.Length > 0) detailLastChildren.Add(kids[^1]);
                    foreach (var child in kids)
                        StageContent.Children.Insert(index++, BuildDetail(row, child));
                }
                displayed.Remove(v);
                Refresh();
            });
            fold.FontSize = 12.5;
            fold.Tag = row;
            AlignRowAction(fold);
            right.Children.Add(fold);
        }

        string markText = sb ? "○" : (ov ? "▣" : (marked ? "★" : ((main ? groupNonDefault : isNonDefault) ? "◆" : "")));
        string markCol = sb ? "#7E848E" : (ov ? "#D85858" : (marked ? (geek ? "#FAD975" : CGold) : (geek ? "#7DCFFF" : "#98A8B8")));
        var mark = Txt(markText, markCol, 12);
        mark.Width = 18;
        mark.TextAlignment = TextAlignment.Right;
        right.Children.Add(mark);

        var top = new DockPanel();
        DockPanel.SetDock(right, Dock.Right);
        top.Children.Add(right);

        // Left fixed-width heading block（主行 240Hz::Key 与中文别名子行原键叠放在中文下方：中文占 2/3 高、原键占 1/3 高）
        bool hasChineseAlias = !main && SimpleName(v) != f.Key;
        string keyCol = sb ? "#585C64" : (ov ? "#7E4C4C" : (geek ? (marked || isNonDefault ? "#CBA6F7" : "#9E84D4") : (marked || isNonDefault ? "#9A9A9A" : "#626262")));
        var head = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
        if (main)
        {
            void ToggleMain()
            {
                if (locked) { DenyEdit(outer, $"[{row.Id:00}] {row.Title}"); return; }
                ApplyChoice(row);
                Refresh();
                ShowInfo(row, v);
            }
            if (!locked)
                head.Children.Add(IsBatchSelectable(row) ? (UIElement)MakeRowSelectButton(row) : new Border { Width = 28 });
            var idBtn = MakeBtn($"[{row.Id:00}]", sb ? "#686C74" : (ov ? "#8C4A4A" : (marked ? (geek ? "#FAD975" : CGold) : (geek ? "#7AA2F7" : "#888888"))), ToggleMain, pad: new Thickness(1, 1, 1, 1));
            idBtn.Width = 46;
            idBtn.FontSize = 13;
            idBtn.VerticalAlignment = VerticalAlignment.Top;
            DescribeSwitch(idBtn, row, v);
            head.Children.Add(idBtn);

            bool effOn = locked ? LockedValue(f) == 1 : row.On;
            var nameStack = new StackPanel { Width = L10n.IsChinese ? 152 : 186, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 6, 0) };
            var titleTxt = Txt(row.Title,
                sb ? "#8C9098" : (ov ? "#B88888" : (modHighlight ? (geek ? "#FAD975" : CGold) : (marked ? (geek ? "#FAD975" : CGold) : (effOn ? (geek ? "#E6EEFF" : "#E4E4E4") : (geek ? "#6777A3" : "#929292"))))),
                13.5, bold: !sb && (effOn || marked || modHighlight), wrap: true);
            titleTxt.LineHeight = 18;
            titleTxt.LineStackingStrategy = LineStackingStrategy.BlockLineHeight;
            nameStack.Children.Add(titleTxt);

            var keySub = Txt($"{v.Schema.Section}::{f.Key}", keyCol, 9.5);
            keySub.LineHeight = 10;
            keySub.LineStackingStrategy = LineStackingStrategy.BlockLineHeight;
            keySub.TextTrimming = TextTrimming.CharacterEllipsis;
            keySub.Margin = new Thickness(0, 1, 0, 0);
            nameStack.Children.Add(keySub);
            head.Children.Add(nameStack);
        }
        else
        {
            var trunk = Txt(isLast ? "  └─ " : "  ├─ ", sb ? "#3E424A" : (ov ? "#522020" : (geek ? "#3B4C73" : "#4A4A4A")), 12.5);
            trunk.Width = 36;
            trunk.Margin = new Thickness(locked ? 0 : 28, 0, 0, 0);
            trunk.VerticalAlignment = VerticalAlignment.Top;
            head.Children.Add(trunk);

            var nameStack = new StackPanel { Width = L10n.IsChinese ? 162 : 196, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 6, 0) };
            var nameTxt = Txt(SimpleName(v),
                sb ? "#82868E" : (ov ? "#A87878" : (marked || isNonDefault ? (geek ? "#FAD975" : (marked ? CGold : "#E6E6E6")) : (waiting ? (geek ? "#6777A3" : "#747474") : (geek ? "#C4D0F2" : "#B8B8B8")))),
                12.5, bold: marked || (geek && isNonDefault), wrap: true);
            if (hasChineseAlias)
            {
                nameTxt.LineHeight = 16;
                nameTxt.LineStackingStrategy = LineStackingStrategy.BlockLineHeight;
            }
            nameStack.Children.Add(nameTxt);
            if (hasChineseAlias)
            {
                var keySub = Txt(f.Key, keyCol, 9.5);
                keySub.LineHeight = 10;
                keySub.LineStackingStrategy = LineStackingStrategy.BlockLineHeight;
                keySub.TextTrimming = TextTrimming.CharacterEllipsis;
                keySub.Margin = new Thickness(0, 1, 0, 0);
                nameStack.Children.Add(keySub);
            }
            head.Children.Add(nameStack);
        }

        // Control + compact metadata wrap area（详细版数值/布尔按列宽对齐，使刻度条竖向拉成直线）
        var bodyWrap = new WrapPanel { VerticalAlignment = VerticalAlignment.Center };

        void AddBoolPair(Action<decimal> onPick, bool isMainSwitch)
        {
            string onLabel = f.Label(1);
            string offLabel = f.Label(0);
            bool isOn = current == 1;

            var bOn = MakeBtn($"[{onLabel}]", isOn ? (geek ? "#73E2B8" : CGreen) : (geek ? "#58658A" : "#5C5C5C"), () => {
                if (isOn && !isMainSwitch) return;
                if (isOn && isMainSwitch) return;
                onPick(1m);
            }, isOn ? (geek ? "#122B29" : "#122618") : "Transparent", new Thickness(3, 1, 3, 1));
            if (geek) bOn.Style = (Style)Resources["DetailSwitchBtn"];
            bOn.FontSize = 12.5;
            bOn.Margin = new Thickness(0, 1, 6, 1);
            bOn.Tag = isMainSwitch ? (object)(isOn ? 1m : v) : (isOn ? 1m : v);
            MarkChoice(bOn, isOn);
            DescribeButton(bOn, row, v, isOn ? T("当前已") + onLabel : T("改为") + onLabel, 1m);

            var bOff = MakeBtn($"[{offLabel}]", !isOn ? (geek ? "#FAB387" : "#D89858") : (geek ? "#58658A" : "#5C5C5C"), () => {
                if (!isOn) return;
                onPick(0m);
            }, !isOn ? (geek ? "#2B1E1A" : "#26180C") : "Transparent", new Thickness(3, 1, 3, 1));
            if (geek) bOff.Style = (Style)Resources["DetailSwitchBtn"];
            bOff.FontSize = 12.5;
            bOff.Margin = new Thickness(0, 1, 6, 1);
            bOff.Tag = isMainSwitch ? (object)(!isOn ? 0m : v) : (!isOn ? 0m : v);
            MarkChoice(bOff, !isOn);
            DescribeButton(bOff, row, v, !isOn ? T("当前已") + offLabel : T("改为") + offLabel, 0m);

            var pair = new StackPanel { Orientation = Orientation.Horizontal, MinWidth = geek ? 168 : 0 };
            pair.Children.Add(bOn);
            pair.Children.Add(bOff);
            bodyWrap.Children.Add(pair);
        }

        if (!locked && v.CanAppend && !v.Append && f.CanWrite(f.Default))
        {
            bodyWrap.Children.Add(MakeBtn(T("[补入默认值]"), CGold, () => {
                if (ConfigLocked || ActiveScope != null) return;
                draft.Set(v, f.Default, true);
                LogOp(T("补入"), $"{v.Source} · {f.Key} → {ValueText(f.Default)}", CGold);
                Refresh();
            }));
        }
        else if (locked || !(v.Available || v.Append))
        {
            var lockBtn = MakeBtn($"[{ValueText(current)} · {(sb ? T("待启动") : ForcedOff(f) ? T("改动 · 强制关闭") : ov ? T("锁定") : T("只读"))}]",
                sb ? "#828890" : (ov ? "#C87878" : COrange),
                () => { if (locked) DenyEdit(outer, $"[{row.Id:00}] {row.Title}"); },
                sb ? "#1C1F24" : (ov ? "#2A0C0C" : "Transparent"),
                new Thickness(3, 1, 3, 1));
            lockBtn.FontSize = 12.5;
            bodyWrap.Children.Add(lockBtn);
        }
        else if (main)
        {
            AddBoolPair(target => {
                if ((target == 1m) != row.On)
                {
                    ApplyChoice(row);
                    Refresh();
                    ShowInfo(row, v);
                }
            }, isMainSwitch: true);
        }
        else if (f.Kind == "bool")
        {
            AddBoolPair(target => SetVal(target, outer), isMainSwitch: false);
        }
        else if (f.Key == "CoopDiagMask")
        {
            bodyWrap.Children.Add(DiagnosticDomains(row,v));
        }
        else if (f.Unit == "枚举" || f.Allowed.Length > 0)
        {
            foreach (var (zhName, n) in f.Options)
            {
                string name = f.OptionLabel(n, zhName);
                bool hit = n == current;
                var optBtn = MakeBtn($"[{name}]", hit ? (geek ? "#FAD975" : CGold) : (geek ? "#6777A3" : "#6E6E6E"), () => SetVal(n, outer),
                    hit ? (geek ? "#221D12" : CGoldBg) : "Transparent", new Thickness(3, 1, 3, 1));
                optBtn.FontSize = 12.5;
                optBtn.Margin = new Thickness(0, 1, 6, 1);
                optBtn.Tag = n;
                MarkChoice(optBtn, hit);
                DescribeButton(optBtn, row, v, name, n);
                bodyWrap.Children.Add(optBtn);
            }
        }
        else
        {
            var edit = MakeBtn($"[{ValueText(current)}]",
                marked || (geek && isNonDefault) ? (geek ? "#FAD975" : CGold) : (isNonDefault ? "#E6E6E6" : (waiting ? (geek ? "#6777A3" : "#7A947E") : (geek ? "#9ECE6A" : CGreen))),
                null, marked || (geek && isNonDefault) ? (geek ? "#2A2210" : "#221D0C") : "Transparent", new Thickness(4, 1, 4, 1));
            edit.Tag = v;
            edit.FontSize = 12.5;
            if (geek) edit.FontWeight = FontWeights.Bold;
            DescribeButton(edit, row, v, T("精确输入"), current);
            edit.Click += (_, _) => { if (CanInvoke(edit)) EditNumber(row, v, edit); };

            if (geek)
            {
                var valCell = new StackPanel { Orientation = Orientation.Horizontal, MinWidth = 80, VerticalAlignment = VerticalAlignment.Center };
                valCell.Children.Add(edit);
                bodyWrap.Children.Add(valCell);

                var gaugeCell = new StackPanel { Orientation = Orientation.Horizontal, MinWidth = 88, VerticalAlignment = VerticalAlignment.Center };
                var gauge = BuildRangeGauge(f, current, !waiting);
                if (gauge != null) gaugeCell.Children.Add(gauge);
                bodyWrap.Children.Add(gaugeCell);
            }
            else
            {
                bodyWrap.Children.Add(edit);
                var gauge = BuildRangeGauge(f, current, !waiting);
                if (gauge != null) bodyWrap.Children.Add(gauge);
            }
        }

        // Compact inline default & delta tags（原键已移至左侧中文下方占 1/3 高度，右区更清爽）
        if (!main && f.Kind != "bool")
        {
            bodyWrap.Children.Add(Txt((geek ? "" : "  ") + T("默认 {0}", ValueText(f.Default)),
                geek ? (isNonDefault ? "#8FA0CC" : "#6777A3") : (isNonDefault ? "#A4A4A4" : "#666666"), 11.5));
            if (geek && isNonDefault && f.Allowed.Length == 0)
            {
                decimal delta = current - f.Default;
                if (delta != 0)
                {
                    string sign = delta > 0 ? "↑+" : "↓";
                    bodyWrap.Children.Add(Txt($" {sign}{NumberText(delta)}", delta > 0 ? "#73E2B8" : "#FAB387", 11.5, bold: true));
                }
            }
        }

        // Line 2: apply-timing / singleplayer / waiting / lock hints on their own clean line
        var hintWrap = new WrapPanel { VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 1, 0, 0) };
        string timingCol = sb ? "#6E747E" : (ov ? "#9A6868" : (geek ? DetailReloadColor(f.Reload) : ReloadColor(f.Reload)));
        hintWrap.Children.Add(Txt(ReloadExplain(f.Reload), timingCol, 11.5, bold: geek && LiveReloadFeedback.IsRestartField(f)));

        if (modHighlight)
            hintWrap.Children.Add(Txt("  · " + SpecialModHighlightBadge, geek ? "#FAD975" : CGold, 11.5, bold: true));
        if (hzBase)
            hintWrap.Children.Add(Txt("  · " + HighHzNormalizationBadge, sb ? "#74808A" : (ov ? "#B88888" : (geek ? "#7DCFFF" : "#62C8D8")), 11.5));
        if (hzOffWarn != null)
            hintWrap.Children.Add(Txt("  · " + hzOffWarn, geek ? "#FAB387" : "#FF9A48", 11.5, bold: true, wrap: true));
        if (StandardRescue.Terrain(f.Key))
            hintWrap.Children.Add(Txt(ov ? T("  · 救援模式已暂停") : LocalGateBlocked ? T("  · 监测已关闭") : T("  · 联机可能影响存档"),
                LocalGateBlocked ? COrange : (geek ? "#CBA6F7" : "#78A8B0"), 11.5));
        if (waiting)
            hintWrap.Children.Add(Txt(T("  · 本组关闭 · 待启用"), geek ? "#FAB387" : "#B88848", 11.5));
        else if (v.Append) hintWrap.Children.Add(Txt(T("  · 待补入"), CGold, 11.5));
        else if (!locked && v.Lock != null)
            hintWrap.Children.Add(Txt(T("  · 只读：{0}", v.Lock), geek ? "#FAB387" : COrange, 11.5));
        else if (!locked && v.OutOfRange)
            hintWrap.Children.Add(Txt(T("  · ⚠ 超出推荐范围"), geek ? "#FAB387" : COrange, 11.5));
        else if (!locked && v.Warning != null)
            hintWrap.Children.Add(Txt($"  · ⚠ {v.Warning}", geek ? "#FAB387" : COrange, 11.5, wrap: true));
        if (ov && ForcedOff(f))
            hintWrap.Children.Add(Txt(T("  · 救援临时暂停（可改个人 INI）"), "#E89888", 11.5));
        if (PossibleConflictInline(v) is { } conflict)
            hintWrap.Children.Add(Txt("  · " + conflict, geek ? "#E8C060" : "#C8A85A", 11.5, wrap: true));

        var bodyCol = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
        bodyCol.Children.Add(bodyWrap);
        bodyCol.Children.Add(hintWrap);

        void ArrangeHead(double w) => DockPanel.SetDock(head, w < 540 ? Dock.Top : Dock.Left);
        ArrangeHead(StageContent.ActualWidth);
        top.SizeChanged += (_, e) => ArrangeHead(e.NewSize.Width);
        top.Children.Add(head);
        top.Children.Add(bodyCol);
        container.Children.Add(top);

        // Expanded mode: aligned metadata + Chinese description with pixel-aligned tree trunk
        if (detailExpanded)
        {
            string trunkChar = main ? "  │  " : (isLast ? "     " : "  │  ");
            string trunkCol = sb ? "#3E424A" : (ov ? "#522020" : (geek ? "#3B4C73" : "#4A4A4A"));
            string state = locked ? (sb ? T("未识别") : T("救援锁定")) : (v.Lock ?? (waiting ? T("待启用") : ""));
            string metaHead = T("{0} · 键 {1} · 当前 {2} · 默认 {3} · 范围 {4} · ", v.Schema.Section, f.Key, ValueText(current), ValueText(f.Default), LimitsText(f));

            void AddDetailSubElement(UIElement content)
            {
                var subRow = new DockPanel { Margin = new Thickness(0, 1, 0, 0) };
                var tr = Txt(trunkChar, trunkCol, 12.5);
                tr.Width = 36;
                tr.VerticalAlignment = VerticalAlignment.Top;
                DockPanel.SetDock(tr, Dock.Left);
                subRow.Children.Add(tr);
                subRow.Children.Add(content);
                container.Children.Add(subRow);
            }

            var metaTb = new TextBlock { FontSize = 12, TextWrapping = TextWrapping.Wrap, VerticalAlignment = VerticalAlignment.Center };
            metaTb.Inlines.Add(new System.Windows.Documents.Run(metaHead) { Foreground = Ink(geek ? "#6777A3" : "#828282") });
            metaTb.Inlines.Add(new System.Windows.Documents.Run(ReloadExplain(f.Reload)) { Foreground = Ink(timingCol) });
            if (state != "") metaTb.Inlines.Add(new System.Windows.Documents.Run($" · {state}") { Foreground = Ink(geek ? "#FAB387" : COrange) });
            AddDetailSubElement(metaTb);

            string desc = f.DisplayHint ?? f.DisplayEffect;
            if (!string.IsNullOrWhiteSpace(desc))
                AddDetailSubElement(Txt(desc, geek ? "#8FA0CC" : "#A0A0A0", 12, wrap: true));
        }

        return outer;
    }
}
