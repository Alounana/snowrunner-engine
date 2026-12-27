using System.Windows.Input;
using System.Windows;

public partial class EraWindow
{
    void TestBrowse()
    {
        void Side(MouseButton button)
        {
            var e = new MouseButtonEventArgs(Mouse.PrimaryDevice, Environment.TickCount, button)
                { RoutedEvent = Mouse.PreviewMouseDownEvent };
            CmdInput.RaiseEvent(e);
            if (!e.Handled) throw new InvalidOperationException("unhandled side button");
            UpdateLayout();
        }
        void Back() => Side(MouseButton.XButton1);
        void Forward() => Side(MouseButton.XButton2);
        void CheckAt(int page, string query = "")
        {
            if (navIndex != page || CmdInput.Text != query) throw new InvalidOperationException(
                $"browse expected {page}/{query}, got {navIndex}/{CmdInput.Text}");
        }
        Back();
        CheckAt(0);
        JumpFromHome(1);
        UpdateLayout();
        ListScroll.ScrollToVerticalOffset(95);
        UpdateLayout();
        var offset = ListScroll.VerticalOffset;
        MonitorSwitch.RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Button.ClickEvent));
        UpdateLayout();
        if (!Monitoring || ConfigPanel.IsVisible) throw new InvalidOperationException("monitor header");
        Back();
        CheckAt(1);
        if (Monitoring || Math.Abs(ListScroll.VerticalOffset-offset)>1) throw new InvalidOperationException("monitor back");
        Forward();
        if (!Monitoring) throw new InvalidOperationException("monitor forward");
        SetMonitorPage(false);
        UpdateLayout();
        if (Math.Abs(ListScroll.VerticalOffset-offset)>1) throw new InvalidOperationException("monitor return");
        CmdInput.Text = "轮";
        CmdInput.Text = "轮胎";
        OpenEffects();
        Back();
        CheckAt(1, "轮胎");
        Back();
        CheckAt(1);
        if (offset <= 0 || Math.Abs(ListScroll.VerticalOffset - offset) > 1)
            throw new InvalidOperationException($"browse scroll {offset} / {ListScroll.VerticalOffset}");
        Forward();
        CheckAt(1, "轮胎");
        ToggleModule(12);
        Refresh();
        Forward();
        CheckAt(EffectsNavIndex);
        if (modCoop) throw new InvalidOperationException("navigation changed module");
        DoUndo();
        Back();
        JumpFromHome(3);
        Forward();
        CheckAt(3);
        var row = rows.First(r => r.HasBranch);
        selectedGroup = row;
        navIndex = row.Page + 2;
        ClearCmd();
        Back();
        CheckAt(3);
        Forward();
        if (selectedGroup != row) throw new InvalidOperationException("browse branch");
        ToggleSettings();
        Back();
        if (SettingsPanel.IsVisible) throw new InvalidOperationException("settings back");
        Forward();
        if (!SettingsPanel.IsVisible) throw new InvalidOperationException("settings forward");
        Back();
        OpenRedModal();
        Back();
        if (!RedOverlay.IsVisible || selectedGroup != row) throw new InvalidOperationException("browse modal");
        CloseRedModal();
        openCategories.Clear();
        navIndex = 0;
        ClearCmd();
        visits.Clear();
        visitIndex = -1;
        TrackPlace();
    }
}
