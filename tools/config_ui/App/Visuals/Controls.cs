using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Media;

public partial class EraWindow
{
    static readonly Dictionary<string, Brush> palette = [];
    static Brush Ink(string color)
    {
        if (palette.TryGetValue(color, out var brush)) return brush;
        brush = (Brush)new BrushConverter().ConvertFromString(color)!;
        brush.Freeze();
        return palette[color] = brush;
    }

    static TextBlock Txt(string text, string color, double size = 13, bool bold = false, bool wrap = false) => new()
    {
        Text = text,
        Foreground = Ink(color),
        FontSize = size,
        FontWeight = bold ? FontWeights.Bold : FontWeights.Normal,
        VerticalAlignment = VerticalAlignment.Center,
        TextWrapping = wrap ? TextWrapping.Wrap : TextWrapping.NoWrap
    };

    Button MakeBtn(string text, string fg, Action? click, string bg = "Transparent", Thickness? pad = null, string? hoverInfoTitle = null, string? hoverMeta = null, string? hoverBody = null, string? hoverWarn = null)
    {
        var btn = new Button
        {
            FontFamily = FontFamily,
            FontSize = FontSize,
            Style = (Style)Resources["EraBtn"],
            Content = text,
            Foreground = Ink(fg),
            Background = Ink(bg),
            Padding = pad ?? new Thickness(3, 1, 3, 1),
            HorizontalContentAlignment = HorizontalAlignment.Left
        };
        if (click != null) btn.Click += (_, _) => { if (CanInvoke(btn)) click(); };
        if (hoverInfoTitle != null)
        {
            btn.MouseEnter += (_, _) => SetInfo(hoverInfoTitle, hoverMeta ?? "", hoverBody ?? "", hoverWarn);
            btn.GotKeyboardFocus += (_, _) => SetInfo(hoverInfoTitle, hoverMeta ?? "", hoverBody ?? "", hoverWarn);
        }
        return btn;
    }

    bool DetailGeekTheme => detailed && !StandbyLocked && !OverrideLocked && SettingsPanel.Visibility != Visibility.Visible;
    bool DetailTokyoFrame => detailed && !OverrideLocked && !StandbyLocked;

    Button MakeNavBtn(string text, string fg, Action? click, bool active, bool isLast, string? hoverInfoTitle = null, string? hoverMeta = null, string? hoverBody = null, string? hoverWarn = null)
    {
        var btn = new Button
        {
            FontFamily = FontFamily,
            Style = (Style)Resources[DetailGeekTheme ? "NavBtnDetail" : "NavBtn"],
            Content = text,
            Foreground = Ink(fg),
            Background = Brushes.Transparent,
            Tag = isLast ? "last" : null
        };
        AutomationProperties.SetItemStatus(btn, active ? "已选" : "");
        if (click != null) btn.Click += (_, _) => { if (CanInvoke(btn)) click(); };
        if (hoverInfoTitle != null)
        {
            btn.MouseEnter += (_, _) => SetInfo(hoverInfoTitle, hoverMeta ?? "", hoverBody ?? "", hoverWarn);
            btn.GotKeyboardFocus += (_, _) => SetInfo(hoverInfoTitle, hoverMeta ?? "", hoverBody ?? "", hoverWarn);
        }
        return btn;
    }

    static readonly string PureRuleLine = new('━', 260);

    DockPanel SectionBar(string title, string color = "#B0B0B0", double topMargin = 10, string ruleColor = "#3A3A3A", string? tag = null)
    {
        var dock = new DockPanel { Margin = new Thickness(0, topMargin, 0, 5), ClipToBounds = true };
        var head = Txt($"┏━━ ◈ {title} ◈ ", color, 13, true);
        DockPanel.SetDock(head, Dock.Left);
        dock.Children.Add(head);
        var tail = Txt("━━┓", ruleColor, 12);
        DockPanel.SetDock(tail, Dock.Right);
        dock.Children.Add(tail);
        if (!string.IsNullOrEmpty(tag))
        {
            var badge = Txt(" " + tag + " ", StandbyLocked ? "#9CA2AC" : (OverrideLocked ? "#F07878" : "#8E8E8E"), 11.5);
            DockPanel.SetDock(badge, Dock.Right);
            dock.Children.Add(badge);
        }
        var rule = Txt(PureRuleLine, ruleColor, 12);
        rule.TextWrapping = TextWrapping.NoWrap;
        rule.ClipToBounds = true;
        dock.Children.Add(rule);
        return dock;
    }

    enum AdvisoryKind { Copy, Running, Draft, Info, HardBlock }

    sealed record StatusAdvisory(AdvisoryKind Kind, string Seal, string Title, string Body);

    (string Bg, string Border, string Accent, string PillBg, string TitleFg, string BodyFg) AdvisoryPalette(AdvisoryKind kind)
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool tokyo = DetailTokyoFrame;
        return kind switch
        {
            AdvisoryKind.Copy => sb
                ? ("#161B24", "#445064", "#9AC4E8", "#1E2532", "#B0D2F0", "#C4CCD8")
                : ov
                    ? ("#151422", "#485880", "#7CC4F8", "#1C2236", "#8CD0FF", "#D2E0F2")
                    : tokyo
                        ? ("#101D2E", "#284B70", "#7DCFFF", "#142840", "#7DCFFF", "#C8E0F8")
                        : ("#09161E", "#26546A", "#70C8E8", "#0E2430", "#7CD8F4", "#C4DEE8"),
            AdvisoryKind.Running => sb
                ? ("#181E1B", "#46584E", "#98D8B0", "#202824", "#B0DFC2", "#C6D2CA")
                : ov
                    ? ("#22150A", "#8A5E24", "#FFD778", "#321F0C", "#FFE08A", "#F2DFC2")
                    : tokyo
                        ? ("#102320", "#2A6658", "#73E2B8", "#14322C", "#73E2B8", "#CBEFE2")
                        : ("#091C12", "#2A6B44", "#7CE098", "#102B1C", "#88E8A4", "#C8E8D2"),
            AdvisoryKind.Draft => sb
                ? ("#1C1B18", "#585242", "#D8C890", "#26241E", "#E2D4A0", "#CFCBC0")
                : ov
                    ? ("#24160C", "#7A5628", "#F5C469", "#342010", "#FAD280", "#F0DABC")
                    : tokyo
                        ? ("#1B192C", "#52447C", "#CBA6F7", "#262140", "#D4B4FF", "#DBD4F6")
                        : ("#161308", "#6A5824", "#F0CC68", "#241E0C", "#FAD878", "#E6DAB6"),
            AdvisoryKind.HardBlock => sb
                ? ("#24181A", "#844448", "#E88888", "#342022", "#F0A0A0", "#E2CCCC")
                : tokyo
                    ? ("#26121C", "#9E3E58", "#F38BA8", "#381826", "#FF98B4", "#F4CED8")
                    : ("#2A0B0B", "#A83232", "#FF6E6E", "#3E1212", "#FF8484", "#F4CECE"),
            _ => sb
                ? ("#15181E", "#3E4450", "#9CA2AC", "#1E222A", "#C4C8D0", "#B4BAC4")
                : ov
                    ? ("#1E0A0A", "#5C2222", "#D88888", "#2A1010", "#E8B0B0", "#D8BABA")
                    : tokyo
                        ? ("#131929", "#273658", "#7AA2F7", "#19233A", "#A8C0F8", "#C4D0F2")
                        : ("#0F1114", "#30363E", "#8EA4B4", "#171C22", "#B8C6D0", "#B8C0C8")
        };
    }

    Border BuildAdvisoryCard(StatusAdvisory item) => BuildAdvisoryCard(item.Kind, item.Seal, item.Title, item.Body);

    Border BuildAdvisoryCard(AdvisoryKind kind, string seal, string title, string body)
    {
        var p = AdvisoryPalette(kind);
        var stack = new StackPanel();
        var head = new DockPanel { Margin = new Thickness(0, 0, 0, 3) };
        if (!string.IsNullOrWhiteSpace(seal))
        {
            var pill = new Border
            {
                Background = Ink(p.PillBg),
                BorderBrush = Ink(p.Border),
                BorderThickness = new Thickness(1),
                Padding = new Thickness(5, 0, 5, 1),
                Margin = new Thickness(8, 0, 0, 0),
                VerticalAlignment = VerticalAlignment.Center,
                Child = Txt(seal, p.Accent, 11, true)
            };
            DockPanel.SetDock(pill, Dock.Right);
            head.Children.Add(pill);
        }
        var titleTxt = Txt(title, p.TitleFg, 12.5, true, true);
        head.Children.Add(titleTxt);
        stack.Children.Add(head);

        if (!string.IsNullOrWhiteSpace(body))
        {
            var bodyTxt = Txt(body, p.BodyFg, 12.5, false, true);
            bodyTxt.LineHeight = 19;
            stack.Children.Add(bodyTxt);
        }

        var inner = new Border
        {
            Background = Ink(p.Bg),
            BorderBrush = Ink(p.Border),
            BorderThickness = new Thickness(0, 1, 1, 1),
            Padding = new Thickness(10, 6, 10, 6),
            Child = stack
        };
        var accentStrip = new Border
        {
            Width = 3,
            Background = Ink(p.Accent)
        };
        var dock = new DockPanel();
        DockPanel.SetDock(accentStrip, Dock.Left);
        dock.Children.Add(accentStrip);
        dock.Children.Add(inner);

        return new Border
        {
            Margin = new Thickness(0, 0, 0, 6),
            Tag = new StatusAdvisory(kind, seal, title, body),
            Child = dock
        };
    }
}
