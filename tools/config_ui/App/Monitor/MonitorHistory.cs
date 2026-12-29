using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Media;
using System.Text.RegularExpressions;

public partial class EraWindow
{
    sealed record MonitorEntryChrome(
        Border Card, Border Pill, TextBlock Time, TextBlock Tag,
        TextBlock Body, TextBlock? Branch, TextBlock? Detail,
        string AccentColor, bool AlertLike);

    const int MonitorHistoryLimit = 500;
    readonly List<string> monitorLogRecords = [];
    readonly StackPanel monitorEntries = new();
    readonly ScrollViewer monitorHistory = new()
    {
        HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled,
        VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
        Focusable = false
    };
    bool followMonitor = true;
    bool exportingIncident;
    TextBlock? lastNotice;
    Action? syncMonitorHistoryMeta;

    void InitMonitorHistory()
    {
        monitorHistory.Content = monitorEntries;
        monitorHistory.ScrollChanged += (_, e) => {
            if (e.OriginalSource != monitorHistory) return;
            if (e.ExtentHeightChange == 0 && e.ViewportHeightChange == 0)
            {
                bool nextFollow = monitorHistory.ScrollableHeight - monitorHistory.VerticalOffset < 1;
                if (nextFollow != followMonitor)
                {
                    followMonitor = nextFollow;
                    syncMonitorHistoryMeta?.Invoke();
                }
            }
            else if (followMonitor) monitorHistory.ScrollToEnd();
        };
        ResetMonitorHistory();
    }

    void ResetMonitorHistory()
    {
        monitorEntries.Children.Clear();
        monitorLogRecords.Clear();
        lastNotice = null;
        followMonitor = true;
        incident = null;
        reading = new(T("等待检测"), T("待确认"), "");
        captureStatus = T("启动游戏后可在这里抓拍黑匣子快照，或立即重载配置（等同游戏内 Ctrl+F9）。");
        if (!EditingCopy)
            RecordMonitor(T("监测"), !monitorStarted && Environment.GetCommandLineArgs().Contains("--standby")
                ? T("待机模式 · 后台监测未启动") : T("等待检测游戏与插件状态"), CBlue);
        syncMonitorHistoryMeta?.Invoke();
    }

    // Elapsed seconds change every poll during a stall. Keep the latest duration on the same row.
    static string StableNotice(PluginTools.Observation value) => value.Stalled
        ? Regex.Replace(value.Notice, T(@"^窗口已连续 \d+ 秒"), T("窗口持续")) : value.Notice;

    void ObserveChange(PluginTools.Observation next) => ObserveChange(reading, next);

    void ObserveChange(PluginTools.Observation prior, PluginTools.Observation next)
    {
        reading = next;
        if (next == prior) return;
        if (next.Stalled && prior.Stalled && next with { Notice = prior.Notice } == prior &&
            StableNotice(next) == StableNotice(prior) && lastNotice != null)
        {
            lastNotice.Text = next.Notice;
            return;
        }
        string tag = next.Alert ? T("退出提醒") : next.Stalled ? T("响应异常") :
            Is(next.Game, "已退出") ? T("游戏退出") : prior.Stalled && Is(next.Game, "运行中") ? T("恢复响应") : T("状态");
        string color = next.Alert ? CRed : next.Stalled || Is(next.Game, "无法确认") ? COrange :
            next.Running ? CGreen : CBlue;
        lastNotice = RecordMonitor(tag, T("游戏 · {0}    插件 · {1}", next.Game, next.Engine), color, next.Notice);
    }

    void StyleMonitorEntry(MonitorEntryChrome c, MagiMode mode)
    {
        bool sb = mode == MagiMode.Standby;
        bool ov = mode == MagiMode.Override;
        bool tokyo = mode == MagiMode.Detailed;

        string accent = sb ? "#8E94A0" : (ov && !c.AlertLike ? "#E08888" : c.AccentColor);
        string cardBg = c.AlertLike
            ? (sb ? "#1A1B1E" : ov ? "#2B0C0C" : tokyo ? "#241922" : "#18100A")
            : (sb ? "#16191F" : ov ? "#220A0A" : tokyo ? "#161F33" : "#0D1114");
        string pillBg = c.AlertLike
            ? (sb ? "#22252C" : ov ? "#3D1212" : tokyo ? "#311E28" : "#26160A")
            : (sb ? "#1E222A" : ov ? "#2E1010" : tokyo ? "#1C2842" : "#13191D");

        c.Card.Background = Ink(cardBg);
        c.Card.BorderBrush = Ink(accent);
        c.Pill.Background = Ink(pillBg);
        c.Pill.BorderBrush = Ink(sb ? "#464B54" : ov ? "#7A2828" : tokyo ? "#2E4068" : "#2D383C");
        c.Tag.Foreground = Ink(accent);
        c.Time.Foreground = Ink(sb ? "#7A808C" : ov ? "#B47A7A" : tokyo ? "#7989B0" : "#6F8088");
        c.Body.Foreground = Ink(sb ? "#BCC2CC" : ov ? "#F0D2D2" : tokyo ? "#DCE6FF" : "#D6E0E4");
        if (c.Branch != null) c.Branch.Foreground = Ink(sb ? "#5A606C" : ov ? "#8E3838" : tokyo ? "#4E6290" : "#4A5860");
        if (c.Detail != null) c.Detail.Foreground = Ink(sb ? "#9298A4" : ov ? "#D0A0A0" : tokyo ? "#9BB0DC" : "#A2B0B8");
    }

    void RefreshMonitorHistoryTheme()
    {
        var mode = CurrentMonitorMode();
        foreach (FrameworkElement item in monitorEntries.Children)
            if (item.Tag is MonitorEntryChrome chrome) StyleMonitorEntry(chrome, mode);
        syncMonitorHistoryMeta?.Invoke();
    }

    internal string FormatMonitorLogsText() => string.Join(Environment.NewLine, monitorLogRecords);

    void CopyMonitorLogs()
    {
        string text = FormatMonitorLogsText();
        if (string.IsNullOrEmpty(text)) return;
        try
        {
            Clipboard.SetText(text);
            RecordMonitor(T("复制"), T("已复制全部 {0} 条运行记录到剪贴板", monitorLogRecords.Count), CGreen);
        }
        catch (System.Runtime.InteropServices.ExternalException)
        {
            RecordMonitor(T("提示"), T("剪贴板忙，可点 ⟨导出⟩ 保存为文本文件"), COrange);
        }
    }

    void ExportMonitorLogs()
    {
        string text = FormatMonitorLogsText();
        if (string.IsNullOrEmpty(text)) return;
        if (PickFolder(T("选择运行监测记录 TXT 导出目录")) is not string folder) return;
        try
        {
            string path = System.IO.Path.Combine(folder, T("SRConfig_运行记录_{0:yyyyMMdd_HHmmss}.txt", DateTime.Now));
            System.IO.File.WriteAllText(path, text, new System.Text.UTF8Encoding(true));
            RecordMonitor(T("导出"), T("已导出 {0} 条运行记录", monitorLogRecords.Count), CGreen, path);
            RecordLocalSave(T("运行记录"), T("已导出 {0} 条运行记录", monitorLogRecords.Count), path, CGreen);
        }
        catch (Exception ex) when (ex is System.IO.IOException or UnauthorizedAccessException)
        {
            RecordMonitor(T("导出失败"), ex.Message, CRed);
        }
    }

    TextBlock? RecordMonitor(string tag, string summary, string color, string? detail = null)
    {
        bool alertLike = color == COrange || color == CRed || Is(tag, "响应异常") || Is(tag, "退出提醒");
        var stack = new StackPanel();

        var top = new DockPanel { Margin = new Thickness(0, 0, 0, 4) };
        string timestamp = DateTime.Now.ToString("HH:mm:ss");
        var time = Txt(timestamp, "#6F8088", 11.5);
        time.FontFamily = new FontFamily("Consolas");
        DockPanel.SetDock(time, Dock.Right);
        top.Children.Add(time);

        var tagText = Txt($"⟦{tag}⟧", color, 11.5, true);
        var pill = new Border
        {
            BorderThickness = new Thickness(1),
            Padding = new Thickness(5, 0, 5, 1),
            HorizontalAlignment = HorizontalAlignment.Left,
            Child = tagText
        };
        top.Children.Add(pill);
        stack.Children.Add(top);

        var body = Txt("", "#D6E0E4", 13, wrap: true);
        body.LineHeight = 20;
        const string splitMark = "    插件 · ";
        int splitIdx = summary.IndexOf(splitMark, StringComparison.Ordinal);
        if (summary.StartsWith(T("游戏 · "), StringComparison.Ordinal) && splitIdx > 0)
        {
            string gameVal = summary[5..splitIdx];
            string engVal = summary[(splitIdx + splitMark.Length)..];
            body.Inlines.Add(new Run(T("游戏 ")) { Foreground = Ink("#7E8E98"), FontSize = 12 });
            body.Inlines.Add(new Run(gameVal) { FontWeight = FontWeights.SemiBold });
            body.Inlines.Add(new Run("   │   ") { Foreground = Ink("#46525C"), FontSize = 12 });
            body.Inlines.Add(new Run(T("插件 ")) { Foreground = Ink("#7E8E98"), FontSize = 12 });
            body.Inlines.Add(new Run(engVal) { FontWeight = FontWeights.SemiBold });
        }
        else
        {
            body.Text = summary;
        }
        stack.Children.Add(body);

        TextBlock? branch = null;
        TextBlock? notice = null;
        if (!string.IsNullOrWhiteSpace(detail))
        {
            var detailRow = new DockPanel { Margin = new Thickness(0, 4, 0, 0) };
            branch = Txt("└ ", "#4A5860", 12);
            branch.VerticalAlignment = VerticalAlignment.Top;
            branch.Margin = new Thickness(2, 2, 2, 0);
            DockPanel.SetDock(branch, Dock.Left);
            detailRow.Children.Add(branch);

            notice = Txt(detail, "#A2B0B8", 12.5, wrap: true);
            notice.LineHeight = 19;
            detailRow.Children.Add(notice);
            stack.Children.Add(detailRow);
        }

        var card = new Border
        {
            BorderThickness = new Thickness(2, 0, 0, 0),
            Padding = new Thickness(10, 6, 8, 6),
            Margin = new Thickness(0, 0, 6, 8),
            Child = stack
        };
        var chrome = new MonitorEntryChrome(card, pill, time, tagText, body, branch, notice, color, alertLike);
        card.Tag = chrome;
        StyleMonitorEntry(chrome, CurrentMonitorMode());

        string plainRecord = string.IsNullOrWhiteSpace(detail)
            ? $"[{timestamp}] [{tag}] {summary}"
            : $"[{timestamp}] [{tag}] {summary} | {detail.Replace('\r', ' ').Replace('\n', ' ')}";
        monitorLogRecords.Add(plainRecord);
        if (monitorLogRecords.Count > MonitorHistoryLimit) monitorLogRecords.RemoveAt(0);
        monitorEntries.Children.Add(card);
        if (monitorEntries.Children.Count > MonitorHistoryLimit)
        {
            var oldest = (FrameworkElement)monitorEntries.Children[0];
            if (!followMonitor) monitorHistory.ScrollToVerticalOffset(Math.Max(0,
                monitorHistory.VerticalOffset - oldest.ActualHeight - oldest.Margin.Top - oldest.Margin.Bottom));
            if (lastNotice != null && oldest.IsAncestorOf(lastNotice)) lastNotice = null;
            monitorEntries.Children.RemoveAt(0);
        }
        if (followMonitor) monitorHistory.ScrollToEnd();
        syncMonitorHistoryMeta?.Invoke();
        return notice;
    }
}
