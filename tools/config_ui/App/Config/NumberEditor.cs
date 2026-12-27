using System.Globalization;
using System.Windows.Input;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

public partial class EraWindow
{
    StackPanel? editor;
    TextBox? numberInput;
    Action? finishNumber;

    static void MarkChoice(Button button, bool selected) =>
        System.Windows.Automation.AutomationProperties.SetItemStatus(button, selected ? "已选" : "");

    // Editing temporarily owns the marker. The draft still owns the value until Apply.
    void MarkEditor(Button origin, bool editing)
    {
        if (detailed || origin.Tag is not Value value || origin.Parent is not WrapPanel options)
        {
            MarkChoice(origin, editing);
            return;
        }
        bool preset = false;
        foreach (var button in options.Children.OfType<Button>())
        {
            if (button.Tag is not decimal n) continue;
            bool hit = !editing && n == value.Current;
            MarkChoice(button, hit);
            preset |= hit;
        }
        MarkChoice(origin, !preset);
        foreach (var meter in options.Children.OfType<PresetMeter>())
            meter.Visibility = editing ? Visibility.Hidden : Visibility.Visible;
    }

    void CloseEditor()
    {
        if (editor == null) return;
        MarkEditor(editOrigin!, false);
        StageContent.Children.Remove(editor);
        editor = null;
        editOrigin = null;
        numberInput = null;
        finishNumber = null;
    }

    void EditNumber(Row row, Value v, Button origin)
    {
        if (ConfigLocked)
        {
            DenyEdit(origin, $"[{row.Id:00}] {row.Title}");
            return;
        }
        if (origin == editOrigin)
        {
            finishNumber?.Invoke();
            return;
        }
        CloseEditor();
        decimal opening = v.Current;
        string initialText = NumberText(opening);
        var f = v.F;
        var anchor = StageContent.Children.OfType<FrameworkElement>().Single(e =>
            e.IsAncestorOf(origin));
        bool geek = DetailGeekTheme;
        var line = new WrapPanel { VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(4, 3, 4, 3) };
        var box = new TextBox { Text = initialText, Width = 112, FontSize = 14,
            Style = (Style)Resources[geek ? "EraTextBoxDetail" : "EraTextBox"], Margin = new Thickness(6, 0, 6, 0) };
        var error = Txt("", geek ? "#F38BA8" : CRed, 13, wrap: true);
        error.Margin = new Thickness(6, 0, 6, 3);
        error.Visibility = Visibility.Collapsed;
        line.Children.Add(Txt("└ 自定义", geek ? "#7DCFFF" : CGold, 13, bold: geek));
        line.Children.Add(box);
        void Cancel()
        {
            CloseEditor();
            origin.Focus();
        }
        void Apply()
        {
            if (!IniEntry.Number(box.Text.Trim(), out decimal n) || !f.CanWrite(n))
            {
                error.Visibility = Visibility.Visible;
                error.Text = "请按范围输入有效数值，小数用点分隔，整数项不能带小数。";
                box.Focus();
                box.SelectAll();
                return;
            }
            if (!TryChange(v, n)) return;
            LogOp("自定义", $"{row.Title} · {f.Key} → {NumberText(n)} {f.Unit}", CGold);
            Refresh();
            ShowInfo(row, v);
        }
        var apply = MakeBtn("[确定]", geek ? "#73E2B8" : CGold, Apply, geek ? "#122B29" : CGoldBg);
        apply.Margin = new Thickness(0, 1, 6, 1);
        line.Children.Add(apply);
        var reset = MakeBtn($"[默认 {NumberText(f.Default)}]", geek ? "#CBA6F7" : CText, () => {
            box.Text = NumberText(f.Default);
            box.Focus();
            box.SelectAll();
        });
        reset.Margin = new Thickness(0, 1, 6, 1);
        DescribeButton(reset, row, v, "填入默认值", f.Default);
        line.Children.Add(reset);
        var cancel = MakeBtn("[取消]", geek ? "#8FA0CC" : CText, Cancel);
        cancel.Margin = new Thickness(0, 1, 6, 1);
        line.Children.Add(cancel);
        line.Children.Add(Txt($"  {f.Unit}  ·  范围 {LimitsText(f)}", geek ? "#73E2B8" : CGreen, 13, wrap: true));
        var host = new StackPanel { Background = Ink(geek ? "#161F33" : "#141414"), Margin = new Thickness(2, 2, 2, 6) };
        if (geek) host.Children.Add(new Border { Height = 1, Background = Ink("#3B4C73") });
        host.Children.Add(line);
        host.Children.Add(error);
        if (geek) host.Children.Add(new Border { Height = 1, Background = Ink("#3B4C73") });
        void PreviewNumber()
        {
            string body = IniEntry.Number(box.Text.Trim(), out decimal n) && f.CanWrite(n)
                ? DetailsFor(v, "待确认", n) : DetailsFor(v, "输入无效");
            apply.ToolTip = body;
            ShowInfo(row, v, body);
        }
        box.TextChanged += (_, _) => { error.Visibility = Visibility.Collapsed; PreviewNumber(); };
        box.GotKeyboardFocus += (_, _) => PreviewNumber();
        apply.MouseEnter += (_, _) => PreviewNumber();
        box.PreviewKeyDown += (_, e) => {
            if (e.Key == Key.Enter) { e.Handled = true; Apply(); }
        };
        host.PreviewKeyDown += (_, e) => {
            if (e.Key == Key.Escape) { e.Handled = true; Cancel(); }
        };
        KeyboardNavigation.SetTabNavigation(host, KeyboardNavigationMode.Cycle);
        KeyboardNavigation.SetControlTabNavigation(host, KeyboardNavigationMode.Cycle);
        finishNumber = () => {
            string input = box.Text.Trim();
            if (input == initialText || (IniEntry.Number(input, out decimal n) && n == opening))
                Cancel();
            else
                Apply();
        };
        editOrigin = origin;
        MarkEditor(origin, true);
        editor = host;
        numberInput = box;
        StageContent.Children.Insert(StageContent.Children.IndexOf(anchor) + 1, host);
        host.UpdateLayout();
        host.BringIntoView();
        box.Focus();
        box.SelectAll();
        PreviewNumber();
    }
}
