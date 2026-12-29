using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

public partial class EraWindow
{
    // 宽窗极简列头轨（与列对齐参数行严丝合缝，窄窗自动收起，卸载自动退订）
    FrameworkElement BuildDetailColumnLegend()
    {
        var grid = new Grid { Margin = new Thickness(6, 0, 6, 2) };
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(L10n.IsChinese ? (ConfigLocked ? 198 : 226) : (ConfigLocked ? 228 : 254)) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(L10n.IsChinese ? 80 : 66) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(L10n.IsChinese ? 88 : 96) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });

        void AddCol(int col, string text, HorizontalAlignment align = HorizontalAlignment.Left, Thickness? pad = null)
        {
            var tb = Txt(text, "#6777A3", 11);
            tb.HorizontalAlignment = align;
            tb.TextTrimming = TextTrimming.CharacterEllipsis;
            tb.Margin = pad ?? new Thickness(0, 2, 4, 3);
            Grid.SetColumn(tb, col);
            grid.Children.Add(tb);
        }
        AddCol(0, T("编号 / 功能与原键"));
        AddCol(1, T("当前值"), HorizontalAlignment.Left, new Thickness(4, 2, 0, 3));
        AddCol(2, T("刻度 · 基准"));
        AddCol(3, T("默认值 / 生效时机"));
        AddCol(4, T("操作"), HorizontalAlignment.Right, new Thickness(8, 2, 18, 3));

        var host = new Border
        {
            BorderBrush = Ink("#25304A"),
            BorderThickness = new Thickness(0, 0, 0, 1),
            Margin = new Thickness(0, 0, 0, 2),
            Child = grid
        };
        void SyncVis(double w) => host.Visibility = w >= 560 ? Visibility.Visible : Visibility.Collapsed;
        SizeChangedEventHandler onResize = (_, e) => SyncVis(e.NewSize.Width);
        SyncVis(StageContent.ActualWidth > 0 ? StageContent.ActualWidth : ListScroll.ViewportWidth);
        StageContent.SizeChanged += onResize;
        host.Unloaded += (_, _) => StageContent.SizeChanged -= onResize;
        return host;
    }

    // 方案 2 · 东京晴夜分页章头：蜂蜜黄菱标 + 矢车菊亮蓝标题 + 紫藤统计标
    DockPanel DetailSectionBar(string title, string statsTag, bool hasChanged, bool hasNonDef)
    {
        var dock = new DockPanel { Margin = new Thickness(0, 7, 0, 4), ClipToBounds = true };

        var lead = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
        lead.Children.Add(Txt("◆ ", "#FAD975", 12));
        lead.Children.Add(Txt(title + " ", "#7AA2F7", 13.5, true));
        DockPanel.SetDock(lead, Dock.Left);
        dock.Children.Add(lead);

        var badge = Txt(" " + statsTag, hasChanged || hasNonDef ? "#FAD975" : "#CBA6F7", 11.5);
        DockPanel.SetDock(badge, Dock.Right);
        dock.Children.Add(badge);

        var rule = Txt(PureRuleLine, "#25304A", 12);
        rule.TextWrapping = TextWrapping.NoWrap;
        rule.ClipToBounds = true;
        dock.Children.Add(rule);
        return dock;
    }
}
