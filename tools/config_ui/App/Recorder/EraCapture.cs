using System.Windows;
using System.Windows.Controls;

public partial class EraWindow
{
    bool requesting => coordinator.IsChannelActive(RuntimeChannel.LiveCapture);
    bool reloadingGame => coordinator.IsChannelActive(RuntimeChannel.LiveReload);
    string captureStatus { get => session.CaptureStatus; set => session.CaptureStatus = value; }
    Button? captureButton;
    Button? reloadGameButton;
    TextBlock? captureResult;

    void RenderCapture()
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool geek = DetailGeekTheme;
        string btnTag = sb ? "Standby" : ov ? "Override" : geek ? "Tokyo" : "Normal";
        StageContent.Children.Add(SectionBar(T("运行中快捷操作"),
            sb ? "#8A909A" : ov ? "#F08080" : geek ? "#73E2B8" : "#78C288", 12,
            sb ? "#444850" : ov ? "#6E2626" : geek ? "#2B665F" : "#2A5A3A",
            sb ? "⟦ □ SEALED ⟧" : ov ? "⟦ ▲ OVERRIDE ⟧" : "⟦ LIVE ⟧"));
        var panel = new StackPanel { Margin = new Thickness(6, 2, 0, 0) };
        captureButton = new Button {
            Style = (Style)Resources["CaptureBtn"],
            Tag = btnTag,
            IsEnabled = !requesting,
            HorizontalAlignment = HorizontalAlignment.Stretch,
            Margin = new Thickness(0, 0, 0, 6),
            Content = sb
                ? T("▪ □  [26] 封锁中 · 未识别插件，暂不可抓拍  □ ▪")
                : requesting
                    ? (ov ? T("▲ ▓  [26] 等待游戏导出…  ▓ ▲") : geek ? T("◈ ✦  [26] 等待游戏导出…  ✦ ◈") : T("░▒▓  [26] 等待游戏导出…  ▓▒░"))
                    : (ov ? T("▲ ▓  [26] 立即抓拍 · 保存默认基准快照  ▓ ▲") : geek ? T("◈ ✦  [26] 立即抓拍 · 保存黑匣子快照  ✦ ◈") : T("░▒▓  [26] 立即抓拍 · 保存黑匣子快照  ▓▒░"))
        };
        if (sb) captureButton.Opacity = 0.92;
        captureButton.Click += (_, _) => RequestCapture();
        void Explain() => SetInfo(T("[26] 立即抓拍"), T("运行中的 SnowRunner · 手动黑匣子快照"),
            T("向正在运行的游戏发送一次异步抓拍请求，将当前物理与联机缓冲导出到 Logs\\latest\\anomalies\\，不会改动任何配置开关。"),
            T("即使处于 [666] 覆盖模式也可正常抓拍；未启动游戏时不会生成文件。"));
        captureButton.MouseEnter += (_, _) => Explain();
        captureButton.GotKeyboardFocus += (_, _) => Explain();
        panel.Children.Add(captureButton);

        reloadGameButton = new Button {
            Style = (Style)Resources["CaptureBtn"],
            Tag = btnTag,
            IsEnabled = !reloadingGame,
            HorizontalAlignment = HorizontalAlignment.Stretch,
            Margin = new Thickness(0, 0, 0, 0),
            Content = sb
                ? T("▪ □  [25] 封锁中 · 未识别插件  □ ▪")
                : reloadingGame
                    ? (ov ? T("▲ ↻  [25] 正在通知游戏重载…  ↻ ▲") : geek ? T("◈ ↻  [25] 正在通知游戏重载…  ↻ ◈") : T("░▒▓  [25] 正在通知游戏重载…  ▓▒░"))
                    : (ov ? T("▲ ↻  [25] 立即重载配置 (Ctrl+F9)  ↻ ▲") : geek ? T("◈ ↻  [25] 立即重载配置 (Ctrl+F9)  ↻ ◈") : T("░▒▓  [25] 立即重载配置 (Ctrl+F9)  ▓▒░"))
        };
        if (sb) reloadGameButton.Opacity = 0.92;
        reloadGameButton.Click += (_, _) => RequestReload();
        void ExplainReload() => SetInfo(T("[25] 立即重载配置 (Ctrl+F9)"), T("运行中的 SnowRunner · 当场重新加载全部模块配置"),
            T("向正在运行的游戏发送一次手动重载指令（等同游戏内按 Ctrl+F9），当场重新读取 240Hz / SR_Tweaks / SR_Coop 配置并生效。"),
            T("即使关闭了自动热重载（HotReload=0）或游戏内快捷键（Hotkeys=0），也能通过实时通道一键触发；在配置终端按 Ctrl+F9 同样可用。"));
        reloadGameButton.MouseEnter += (_, _) => ExplainReload();
        reloadGameButton.GotKeyboardFocus += (_, _) => ExplainReload();
        panel.Children.Add(reloadGameButton);

        bool positiveStatus = captureStatus.StartsWith(T("发现")) || captureStatus.StartsWith(T("已触发")) || captureStatus.StartsWith(T("已确认"));
        string resCol = sb ? "#828894" : ov ? (positiveStatus ? "#FFD780" : "#C49090") : geek ? (positiveStatus ? "#73E2B8" : "#8FA0CC") : (positiveStatus ? CGreen : CText);
        captureResult = Txt(captureStatus, resCol, 13, wrap: true);
        captureResult.Margin = new Thickness(0, 6, 0, 0);
        panel.Children.Add(captureResult);
        StageContent.Children.Add(panel);
    }

    internal void RequestReload() => coordinator.FireAndForget(RequestReloadAsync);

    async Task RequestReloadAsync()
    {
        if (reloadingGame || !RequireGame(T("立即重载配置"))) return;
        if (reloadGameButton != null)
        {
            reloadGameButton.IsEnabled = false;
            reloadGameButton.Content = DetailGeekTheme
                ? T("◈ ↻  [25] 正在通知游戏重载…  ↻ ◈")
                : T("░▒▓  [25] 正在通知游戏重载…  ▓▒░");
        }
        if (captureResult != null) captureResult.Text = T("正在通知游戏当场重载配置…");

        LiveCommandOutcome outcome;
        try { outcome = await workspace.RequestReloadAsync(); }
        finally
        {
            if (!stopped && reloadGameButton != null)
            {
                reloadGameButton.IsEnabled = true;
                reloadGameButton.Content = StandbyLocked
                    ? T("▪ □  [25] 封锁中 · 未识别插件  □ ▪")
                    : OverrideLocked ? T("▲ ↻  [25] 立即重载配置 (Ctrl+F9)  ↻ ▲")
                    : (DetailGeekTheme ? T("◈ ↻  [25] 立即重载配置 (Ctrl+F9)  ↻ ◈") : T("░▒▓  [25] 立即重载配置 (Ctrl+F9)  ▓▒░"));
            }
        }
        if (!outcome.Executed || outcome.Stale || stopped) return;
        RecordMonitor(T("重载"), outcome.Message, outcome.Ok ? CGreen : COrange);
        if (captureResult != null)
        {
            captureResult.Foreground = Ink(outcome.Ok ? CGreen : COrange);
            ScrambleTo(captureResult, captureStatus, 480);
        }
        if (outcome.Ok)
        {
            PlayScreenSweep("green");
            ShowRowToast(reloadGameButton, "▸ RELOAD OK", CGreen);
            ShowCmdEcho(T("[重载] {0}", outcome.Message), CGreen);
        }
        else
        {
            ShowCmdEcho(T("[重载] {0}", outcome.Message), COrange);
        }
        LogOp(T("重载"), outcome.Message, outcome.Ok ? CGreen : COrange);
    }

    void RequestCapture() => coordinator.FireAndForget(RequestCaptureAsync);

    async Task RequestCaptureAsync()
    {
        if (requesting || !RequireGame(T("抓拍"))) return;
        var pending = workspace.RequestCaptureAsync();
        UpdateSignalLoop();
        if (captureButton != null)
        {
            captureButton.IsEnabled = false;
            captureButton.Content = T("░▒▓  [26] 等待游戏导出…  ▓▒░");
        }
        if (captureResult != null) captureResult.Text = captureStatus;
        monitorCapturePulse?.Invoke();
        drawMonitor?.Invoke();

        LiveCommandOutcome outcome;
        try { outcome = await pending; }
        finally
        {
            UpdateSignalLoop();
            if (!stopped && captureButton != null)
            {
                captureButton.IsEnabled = true;
                captureButton.Content = StandbyLocked
                    ? T("▪ □  [26] 封锁中 · 未识别插件，暂不可抓拍  □ ▪")
                    : OverrideLocked ? T("▲ ▓  [26] 立即抓拍 · 保存默认基准快照  ▓ ▲")
                    : (DetailGeekTheme ? T("◈ ✦  [26] 立即抓拍 · 保存黑匣子快照  ✦ ◈") : T("░▒▓  [26] 立即抓拍 · 保存黑匣子快照  ▓▒░"));
            }
        }
        if (!outcome.Executed || outcome.Stale || stopped) return;
        drawMonitor?.Invoke();
        RecordMonitor(T("抓拍"), captureStatus, outcome.Ok ? CGreen : COrange);
        if (captureResult != null)
        {
            captureResult.Foreground = Ink(outcome.Ok ? CGreen : COrange);
            ScrambleTo(captureResult, captureStatus, 580);
        }
        if (outcome.Ok)
        {
            PlayScreenSweep("green");
            ShowRowToast(captureButton, "▸ SNAPSHOT OK", CGreen);
            ShowCmdEcho(T("[抓拍完成] {0}", captureStatus), CGreen);
        }
        else
        {
            ShowCmdEcho(T("[抓拍] {0}", captureStatus), COrange);
        }
        LogOp(T("抓拍"), captureStatus, outcome.Ok ? CGreen : COrange);
    }
}
