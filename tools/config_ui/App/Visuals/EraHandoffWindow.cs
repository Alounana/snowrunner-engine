using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;

/// <summary>
/// 轻量独立暗色 ERA 交接结果窗（专供 --finish-uninstall / --finish-update 子进程使用，
/// 不初始化主窗体 EraWindow，支持长报告滚动、一键复制与键盘关闭）。
/// </summary>
public sealed class EraHandoffWindow : Window
{
    static Brush BrushOf(string hex)
    {
        var b = (Brush)new BrushConverter().ConvertFromString(hex)!;
        b.Freeze();
        return b;
    }

    static Style CreateHandoffButtonStyle(string hoverBg, string hoverFg, string focusBg, string pressedBg, string accentBorder)
    {
        var style = new Style(typeof(Button));
        style.Setters.Add(new Setter(Control.BorderThicknessProperty, new Thickness(0)));
        style.Setters.Add(new Setter(FrameworkElement.CursorProperty, Cursors.Hand));
        style.Setters.Add(new Setter(FrameworkElement.FocusVisualStyleProperty, null));

        var tpl = new ControlTemplate(typeof(Button));
        var border = new FrameworkElementFactory(typeof(Border), "bd");
        border.SetValue(Border.BackgroundProperty, new TemplateBindingExtension(Control.BackgroundProperty));
        border.SetValue(Border.BorderBrushProperty, Brushes.Transparent);
        border.SetValue(Border.BorderThicknessProperty, new Thickness(1));
        border.SetValue(Border.PaddingProperty, new TemplateBindingExtension(Control.PaddingProperty));
        border.SetValue(UIElement.SnapsToDevicePixelsProperty, true);

        var presenter = new FrameworkElementFactory(typeof(ContentPresenter));
        presenter.SetValue(FrameworkElement.HorizontalAlignmentProperty, HorizontalAlignment.Center);
        presenter.SetValue(FrameworkElement.VerticalAlignmentProperty, VerticalAlignment.Center);
        border.AppendChild(presenter);
        tpl.VisualTree = border;

        var hover = new Trigger { Property = UIElement.IsMouseOverProperty, Value = true };
        hover.Setters.Add(new Setter(Border.BackgroundProperty, BrushOf(hoverBg), "bd"));
        hover.Setters.Add(new Setter(Border.BorderBrushProperty, BrushOf(accentBorder), "bd"));
        hover.Setters.Add(new Setter(Control.ForegroundProperty, BrushOf(hoverFg)));
        tpl.Triggers.Add(hover);

        var focus = new Trigger { Property = UIElement.IsKeyboardFocusedProperty, Value = true };
        focus.Setters.Add(new Setter(Border.BackgroundProperty, BrushOf(focusBg), "bd"));
        focus.Setters.Add(new Setter(Border.BorderBrushProperty, BrushOf(accentBorder), "bd"));
        focus.Setters.Add(new Setter(Control.ForegroundProperty, BrushOf(hoverFg)));
        tpl.Triggers.Add(focus);

        var pressed = new Trigger { Property = System.Windows.Controls.Primitives.ButtonBase.IsPressedProperty, Value = true };
        pressed.Setters.Add(new Setter(Border.BackgroundProperty, BrushOf(pressedBg), "bd"));
        tpl.Triggers.Add(pressed);

        style.Setters.Add(new Setter(Control.TemplateProperty, tpl));
        return style;
    }

    static Style CreateDarkScrollBarStyle(string trackHex, string thumbHex, string thumbHoverHex, string thumbDragHex)
    {
        string xaml = $$"""
            <Style xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
                   xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml"
                   TargetType="ScrollBar">
             <Setter Property="MinWidth" Value="0"/>
             <Setter Property="Width" Value="10"/>
             <Setter Property="Template">
              <Setter.Value>
               <ControlTemplate TargetType="ScrollBar">
                <Border Background="Transparent" Padding="2">
                 <Border Background="{{trackHex}}" CornerRadius="3">
                  <Track x:Name="PART_Track" IsDirectionReversed="True" Orientation="Vertical">
                   <Track.DecreaseRepeatButton>
                    <RepeatButton Focusable="False" Command="ScrollBar.PageUpCommand">
                     <RepeatButton.Template>
                      <ControlTemplate TargetType="RepeatButton"><Border Background="Transparent"/></ControlTemplate>
                     </RepeatButton.Template>
                    </RepeatButton>
                   </Track.DecreaseRepeatButton>
                   <Track.Thumb>
                    <Thumb MinHeight="26" Cursor="Hand">
                     <Thumb.Template>
                      <ControlTemplate TargetType="Thumb">
                       <Border x:Name="handle" Background="{{thumbHex}}" CornerRadius="3"/>
                       <ControlTemplate.Triggers>
                        <Trigger Property="IsMouseOver" Value="True"><Setter TargetName="handle" Property="Background" Value="{{thumbHoverHex}}"/></Trigger>
                        <Trigger Property="IsDragging" Value="True"><Setter TargetName="handle" Property="Background" Value="{{thumbDragHex}}"/></Trigger>
                       </ControlTemplate.Triggers>
                      </ControlTemplate>
                     </Thumb.Template>
                    </Thumb>
                   </Track.Thumb>
                   <Track.IncreaseRepeatButton>
                    <RepeatButton Focusable="False" Command="ScrollBar.PageDownCommand">
                     <RepeatButton.Template>
                      <ControlTemplate TargetType="RepeatButton"><Border Background="Transparent"/></ControlTemplate>
                     </RepeatButton.Template>
                    </RepeatButton>
                   </Track.IncreaseRepeatButton>
                  </Track>
                 </Border>
                </Border>
               </ControlTemplate>
              </Setter.Value>
             </Setter>
            </Style>
            """;
        return (Style)System.Windows.Markup.XamlReader.Parse(xaml);
    }

    public static Grid BuildContent(string message, string caption, Action onClose, out Button copyBtn, out TextBlock copyNote)
    {
        bool warn = caption.Contains(T("未完成")) || caption.Contains(T("失败")) || caption.Contains(T("错误")) || caption.Contains(T("核对"));
        string frameHex = warn ? "#B84040" : "#3E8A58";
        string titleHex = warn ? "#F08080" : "#7AD896";
        string cardHex = warn ? "#140606" : "#07110C";
        string boxHex = warn ? "#1D0B0B" : "#0B1812";
        string boxBdHex = warn ? "#5C2424" : "#26543A";
        string sepHex = warn ? "#4A1C1C" : "#1E462C";
        string lead = warn ? "▲" : "✦";
        string seal = warn ? T("⟦ 请核对 ⟧") : T("⟦ 已完成 ⟧");

        var font = new FontFamily("Sarasa Mono SC, 等距更纱黑体 SC, SimHei, Consolas, NSimSun");
        var frameBrush = BrushOf(frameHex);

        var card = new Grid
        {
            Background = BrushOf(cardHex),
            UseLayoutRounding = true
        };
        card.Resources[typeof(System.Windows.Controls.Primitives.ScrollBar)] = CreateDarkScrollBarStyle(
            warn ? "#1A0A0A" : "#0A1410",
            warn ? "#6E2E2E" : "#2D6444",
            warn ? "#984242" : "#428C62",
            warn ? "#C25656" : "#5CB480");
        var primaryBtnStyle = CreateHandoffButtonStyle(
            warn ? "#4E1B1B" : "#1C4027",
            "#FFFFFF",
            warn ? "#5A2020" : "#214A2E",
            warn ? "#6A2626" : "#285838",
            titleHex);
        var secondaryBtnStyle = CreateHandoffButtonStyle(
            warn ? "#2E1616" : "#1A2E26",
            warn ? "#FFE0B0" : "#A8F0C4",
            warn ? "#361A1A" : "#20362D",
            warn ? "#442020" : "#264236",
            frameHex);
        TextElement.SetFontFamily(card, font);
        TextElement.SetFontSize(card, 13.5);
        card.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        card.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        card.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });

        var top = new DockPanel { ClipToBounds = true };
        var topL = new TextBlock { Text = "╔═ ", Foreground = frameBrush, FontSize = 15 };
        var title = new TextBlock { Text = $"{lead} □ {caption} □ {lead}", Foreground = BrushOf(titleHex), FontSize = 15, FontWeight = FontWeights.Bold };
        var topR = new TextBlock { Text = "╗", Foreground = frameBrush, FontSize = 15 };
        var tag = new TextBlock { Text = $" {seal} ", Foreground = BrushOf(titleHex), FontSize = 12, VerticalAlignment = VerticalAlignment.Center };
        var topM = new TextBlock { Text = " " + new string('═', 110), Foreground = frameBrush, FontSize = 15, ClipToBounds = true };
        DockPanel.SetDock(topL, Dock.Left);
        DockPanel.SetDock(title, Dock.Left);
        DockPanel.SetDock(topR, Dock.Right);
        DockPanel.SetDock(tag, Dock.Right);
        top.Children.Add(topL); top.Children.Add(title); top.Children.Add(topR); top.Children.Add(tag); top.Children.Add(topM);
        Grid.SetRow(top, 0);

        var mid = new Grid();
        mid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        mid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        mid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });

        string rails = string.Join("\n", Enumerable.Repeat("║", 60));
        var railL = new Canvas { Width = 15, ClipToBounds = true, IsHitTestVisible = false };
        railL.Children.Add(new TextBlock { Text = rails, Foreground = frameBrush, FontSize = 15, LineHeight = 15 });
        var railR = new Canvas { Width = 15, ClipToBounds = true, IsHitTestVisible = false };
        var railRTxt = new TextBlock { Text = rails, Foreground = frameBrush, FontSize = 15, LineHeight = 15 };
        Canvas.SetRight(railRTxt, 0);
        railR.Children.Add(railRTxt);
        Grid.SetColumn(railL, 0);
        Grid.SetColumn(railR, 2);

        var body = new DockPanel { Margin = new Thickness(14, 10, 14, 10) };
        var footer = new StackPanel { Margin = new Thickness(0, 8, 0, 0) };
        footer.Children.Add(new TextBlock
        {
            Text = new string('┄', 96),
            Foreground = BrushOf(sepHex),
            FontSize = 11,
            Margin = new Thickness(0, 0, 0, 8),
            ClipToBounds = true
        });
        var actions = new DockPanel();
        var okBtn = new Button
        {
            Style = primaryBtnStyle,
            Content = T("⟦ 0 确定关闭 ⟧"),
            Background = BrushOf(warn ? "#3A1414" : "#142E1B"),
            Foreground = BrushOf(warn ? "#FFD780" : "#88E098"),
            FontWeight = FontWeights.Bold,
            FontFamily = font,
            FontSize = 13.5,
            Padding = new Thickness(14, 6, 14, 6),
            IsDefault = true
        };
        okBtn.Click += (_, _) => onClose();
        DockPanel.SetDock(okBtn, Dock.Right);

        var localCopyNote = new TextBlock
        {
            Text = T("快捷键：[Enter / Esc] 关闭"),
            Foreground = BrushOf("#8A9490"),
            FontSize = 12,
            VerticalAlignment = VerticalAlignment.Center,
            Margin = new Thickness(10, 0, 8, 0)
        };
        copyNote = localCopyNote;

        var localCopyBtn = new Button
        {
            Style = secondaryBtnStyle,
            Content = T("⟦ 复制结果 ⟧"),
            Background = BrushOf(warn ? "#221010" : "#14221C"),
            Foreground = BrushOf(warn ? "#E8C8C8" : "#C8E0D4"),
            FontFamily = font,
            FontSize = 13,
            Padding = new Thickness(10, 6, 10, 6)
        };
        localCopyBtn.Click += (_, _) =>
        {
            try
            {
                Clipboard.SetText(message);
                localCopyNote.Text = T("✦ 已复制到剪贴板");
                localCopyNote.Foreground = BrushOf("#7AD896");
            }
            catch (ExternalException)
            {
                localCopyNote.Text = T("剪贴板忙，可在上方框内 Ctrl+C 手动复制");
                localCopyNote.Foreground = BrushOf("#F0A040");
            }
        };
        copyBtn = localCopyBtn;
        DockPanel.SetDock(localCopyBtn, Dock.Left);

        actions.Children.Add(okBtn);
        actions.Children.Add(localCopyBtn);
        actions.Children.Add(localCopyNote);
        footer.Children.Add(actions);
        DockPanel.SetDock(footer, Dock.Bottom);

        var report = new TextBox
        {
            Text = message,
            IsReadOnly = true,
            TextWrapping = TextWrapping.Wrap,
            VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
            Background = BrushOf(boxHex),
            Foreground = BrushOf("#E2EAE6"),
            BorderBrush = BrushOf(boxBdHex),
            BorderThickness = new Thickness(1),
            CaretBrush = BrushOf(titleHex),
            SelectionBrush = BrushOf(warn ? "#4A1C1C" : "#1E462C"),
            Padding = new Thickness(10, 8, 10, 8),
            FontFamily = font,
            FontSize = 13,
            MinHeight = 120
        };
        body.Children.Add(footer);
        body.Children.Add(report);
        Grid.SetColumn(body, 1);

        mid.Children.Add(railL); mid.Children.Add(body); mid.Children.Add(railR);
        Grid.SetRow(mid, 1);

        var bot = new DockPanel { ClipToBounds = true };
        var botL = new TextBlock { Text = "╚", Foreground = frameBrush, FontSize = 15 };
        var botR = new TextBlock { Text = "╝", Foreground = frameBrush, FontSize = 15 };
        var botM = new TextBlock { Text = new string('═', 110), Foreground = frameBrush, FontSize = 15, ClipToBounds = true };
        DockPanel.SetDock(botL, Dock.Left);
        DockPanel.SetDock(botR, Dock.Right);
        bot.Children.Add(botL); bot.Children.Add(botR); bot.Children.Add(botM);
        Grid.SetRow(bot, 2);

        card.Children.Add(top); card.Children.Add(mid); card.Children.Add(bot);
        return card;
    }

    public EraHandoffWindow(string message, string caption)
    {
        Title = caption;
        Icon = BitmapFrame.Create(new Uri(
            $"pack://application:,,,/{typeof(EraHandoffWindow).Assembly.GetName().Name};component/Assets/sr_engine.ico"));
        WindowStyle = WindowStyle.None;
        ResizeMode = ResizeMode.CanResizeWithGrip;
        WindowStartupLocation = WindowStartupLocation.CenterScreen;
        MinWidth = 480;
        MinHeight = 280;
        Width = Math.Min(680, SystemParameters.WorkArea.Width - 40);
        Height = Math.Min(480, SystemParameters.WorkArea.Height - 60);
        System.Windows.Shell.WindowChrome.SetWindowChrome(this, new System.Windows.Shell.WindowChrome
        {
            CaptionHeight = 0,
            ResizeBorderThickness = new Thickness(6),
            GlassFrameThickness = new Thickness(0),
            CornerRadius = new CornerRadius(0)
        });
        Background = BrushOf("#050706");
        Content = BuildContent(message, caption, Close, out _, out _);
        MouseLeftButtonDown += (_, e) =>
        {
            if (e.ButtonState != MouseButtonState.Pressed) return;
            DependencyObject? cur = e.OriginalSource as DependencyObject;
            while (cur != null)
            {
                if (cur is System.Windows.Controls.Primitives.TextBoxBase or
                    System.Windows.Controls.Primitives.ButtonBase or
                    System.Windows.Controls.Primitives.Thumb)
                    return;
                cur = VisualTreeHelper.GetParent(cur);
            }
            DragMove();
        };
        PreviewKeyDown += (_, e) =>
        {
            if (e.Key == Key.Escape)
            {
                e.Handled = true;
                Close();
                return;
            }
            if (e.Key is Key.D0 or Key.NumPad0)
            {
                if (Keyboard.FocusedElement is not System.Windows.Controls.Primitives.TextBoxBase)
                {
                    e.Handled = true;
                    Close();
                }
                return;
            }
            if (e.Key == Key.Enter &&
                Keyboard.FocusedElement is not System.Windows.Controls.Primitives.ButtonBase &&
                System.Windows.Input.FocusManager.GetFocusedElement(this) is not System.Windows.Controls.Primitives.ButtonBase &&
                e.OriginalSource is not System.Windows.Controls.Primitives.ButtonBase)
            {
                e.Handled = true;
                Close();
            }
        };
    }

    public static void ShowResult(string message, string caption)
    {
        var window = new EraHandoffWindow(message, caption);
        window.ShowDialog();
    }
}
