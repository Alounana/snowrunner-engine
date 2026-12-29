using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Media;

public partial class EraWindow
{
    string? lastSavedTag;
    string? lastSavedSummary;
    string? lastSavedPath;
    string lastSavedColor = CGreen;

    internal string? LastSavedPathForTest => lastSavedPath;

    static string ExtractFirstLine(string? text, string fallback = "")
    {
        if (string.IsNullOrWhiteSpace(text)) return fallback;
        foreach (string raw in text.Replace("\r\n", "\n").Split('\n'))
        {
            string line = raw.Trim();
            if (line.Length > 0) return line;
        }
        return fallback;
    }

    static string ExtractSavedZipPath(string? text, string fallback)
    {
        if (!string.IsNullOrWhiteSpace(text))
        {
            foreach (string raw in text.Replace("\r\n", "\n").Split('\n'))
            {
                string line = raw.Trim();
                int zipIdx = line.LastIndexOf(".zip", StringComparison.OrdinalIgnoreCase);
                if (zipIdx <= 0) continue;
                int driveIdx = line.IndexOf(":\\", StringComparison.Ordinal);
                if (driveIdx >= 1 && driveIdx < zipIdx)
                {
                    int start = driveIdx - 1;
                    string candidate = line[start..(zipIdx + 4)].Trim().Trim('"', '\'');
                    if (candidate.Length > 4) return candidate;
                }
            }
        }
        return fallback;
    }

    internal void RecordLocalSave(string tag, string summary, string savedPath, string color = CGreen)
    {
        string cleanPath = (savedPath ?? "").Trim();
        if (cleanPath.Length == 0)
        {
            LogOp(tag, summary, color);
            return;
        }
        lastSavedTag = tag;
        lastSavedSummary = summary;
        lastSavedPath = cleanPath;
        lastSavedColor = color;
        LogOp(tag, summary, color, T("保存位置：{0}", cleanPath));
        SyncSettingsLastSavedBar();
    }

    void SyncSettingsLastSavedBar()
    {
        if (SettingsLastSavedBar == null) return;
        if (string.IsNullOrWhiteSpace(lastSavedPath))
        {
            SettingsLastSavedBar.Visibility = Visibility.Collapsed;
            return;
        }
        SettingsLastSavedBar.Visibility = Visibility.Visible;
        SettingsLastSavedTag.Text = T("▣ 最近保存 [{0}] ", lastSavedTag ?? T("本地文件"));
        SettingsLastSavedPath.Text = lastSavedPath;
        SettingsLastSavedBar.ToolTip = SettingsLastSavedPath.ToolTip = string.IsNullOrWhiteSpace(lastSavedSummary)
            ? lastSavedPath
            : lastSavedSummary + "\n" + lastSavedPath;
        StyleSettingsLastSavedBar();
    }

    void CopyLastSavedPath()
    {
        if (string.IsNullOrWhiteSpace(lastSavedPath)) return;
        try
        {
            Clipboard.SetText(lastSavedPath);
            ShowRowToast(CopyLastSavedPathBtn, T("✦ 已复制路径"), DetailTokyoFrame ? "#73E2B8" : CGreen);
            SetSettingsFlavor(T("已复制保存路径：{0}", lastSavedPath), DetailTokyoFrame ? "#73E2B8" : CGreen);
        }
        catch (System.Runtime.InteropServices.ExternalException)
        {
            SetSettingsFlavor(T("剪贴板忙，可从右侧信息栏或报告中手动复制路径"), COrange);
        }
    }

    void OpenLastSavedLocation()
    {
        if (string.IsNullOrWhiteSpace(lastSavedPath)) return;
        try
        {
            if (File.Exists(lastSavedPath))
            {
                Process.Start(new ProcessStartInfo("explorer.exe", $"/select,\"{lastSavedPath}\"") { UseShellExecute = true })?.Dispose();
                SetSettingsFlavor(T("已在资源管理器中定位文件：{0}", lastSavedPath), CGreen);
                return;
            }
            string? dir = Directory.Exists(lastSavedPath) ? lastSavedPath : Path.GetDirectoryName(lastSavedPath);
            if (!string.IsNullOrWhiteSpace(dir) && Directory.Exists(dir))
            {
                Process.Start(new ProcessStartInfo(dir) { UseShellExecute = true })?.Dispose();
                SetSettingsFlavor(T("已打开保存目录：{0}", dir), CGreen);
                return;
            }
            SetSettingsFlavor(T("目标路径不存在或已被移动：{0}", lastSavedPath), COrange);
        }
        catch (Exception ex)
        {
            SetSettingsFlavor(T("无法打开保存目录：{0}", ex.Message), CRed);
        }
    }
    (string Label, string Color) IdleInfoStateTag() => StandbyLocked ? (T("未识别"), "#8C929C")
        : OverrideLocked ? (T("覆盖锁"), CRed)
        : PreviewWithoutPlugin ? (T("预览"), "#78CECE")
        : DetailGeekTheme ? (T("● 就绪"), "#73E2B8")
        : (T("就绪"), "#666666");

    void SetInfo(string title, string meta, string body, string? warn = null)
    {
        twToken++;
        int token = twToken;
        twTimer?.Stop();
        twTimer = null;

        InfoMeta.Text = meta;
        if (!string.IsNullOrWhiteSpace(warn))
        {
            var lines = warn.Split('\n', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries)
                .Select(l => l.StartsWith("※") ? l : "※ " + l);
            InfoWarn.Text = string.Join("\n", lines);
            InfoWarn.Visibility = Visibility.Visible;
        }
        else
        {
            InfoWarn.Text = "";
            InfoWarn.Visibility = Visibility.Collapsed;
        }

        ScrambleTo(InfoTitle, title, 320);
        var (idleTag, idleColor) = IdleInfoStateTag();
        if (!Play(StageEffect.Typing))
        {
            InfoBody.Text = body;
            InfoStateTag.Text = idleTag;
            InfoStateTag.Foreground = Ink(idleColor);
            return;
        }

        InfoStateTag.Text = T("输出中");
        InfoStateTag.Foreground = Ink(DetailGeekTheme ? "#73E2B8" : CGoldDim);
        string text = body ?? "";
        int i = 0;
        int step = Math.Max(2, (int)Math.Ceiling(text.Length / 18.0));
        InfoBody.Text = "";
        twTimer = new System.Windows.Threading.DispatcherTimer { Interval = TimeSpan.FromMilliseconds(14) };
        twTimer.Tick += (_, _) => {
            if (token != twToken) { twTimer?.Stop(); return; }
            i = Play(StageEffect.Typing) ? Math.Min(text.Length, i + step) : text.Length;
            InfoBody.Text = i < text.Length ? text[..i] + "▊" : text;
            if (i >= text.Length)
            {
                twTimer?.Stop();
                twTimer = null;
                var (doneTag, doneColor) = IdleInfoStateTag();
                InfoStateTag.Text = doneTag;
                InfoStateTag.Foreground = Ink(doneColor);
            }
        };
        twTimer.Start();
    }

    sealed record OpLogEntryChrome(
        Border Card, Border Pill, TextBlock Time, TextBlock Tag,
        TextBlock Body, TextBlock? Branch, TextBlock? Detail,
        string AccentColor, bool AlertLike);

    const int OpLogLimit = 500;
    readonly List<string> opLogRecords = [];
    bool followLog = true;

    internal string FormatOpLogsText() => string.Join(Environment.NewLine, opLogRecords);

    void CopyOpLogs()
    {
        string text = FormatOpLogsText();
        if (string.IsNullOrEmpty(text)) return;
        try
        {
            Clipboard.SetText(text);
            ShowCmdEcho(T("[操作记录] 已复制全部 {0} 条记录到剪贴板。", opLogRecords.Count), CGreen);
        }
        catch (System.Runtime.InteropServices.ExternalException)
        {
            ShowCmdEcho(T("[操作记录] 剪贴板忙，请稍后重试或点 ⟨导出⟩ 保存为文件。"), COrange);
        }
    }

    void ExportOpLogs()
    {
        string text = FormatOpLogsText();
        if (string.IsNullOrEmpty(text)) return;
        if (PickFolder(T("选择操作记录 TXT 导出目录")) is not string folder) return;
        try
        {
            string path = Path.Combine(folder, T("SRConfig_操作记录_{0:yyyyMMdd_HHmmss}.txt", DateTime.Now));
            File.WriteAllText(path, text, new System.Text.UTF8Encoding(true));
            RecordLocalSave(T("操作记录"), T("已导出 {0} 条操作记录", opLogRecords.Count), path, CGreen);
            ShowCmdEcho(T("[操作记录] 已导出 {0} 条记录至 {1}", opLogRecords.Count, path), CGreen);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            ShowCmdEcho(T("[操作记录] 导出失败：{0}", ex.Message), CRed);
        }
    }

    void StyleOpLogEntry(OpLogEntryChrome c)
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool geek = DetailGeekTheme;

        string accent = sb ? "#9096A2" : (ov && !c.AlertLike ? "#E08888" : c.AccentColor);
        string cardBg = c.AlertLike
            ? (sb ? "#1A1B1F" : ov ? "#2B0C0C" : geek ? "#231922" : "#16100A")
            : (sb ? "#15181E" : ov ? "#200909" : geek ? "#131A2C" : "#0A0C0E");
        string pillBg = c.AlertLike
            ? (sb ? "#23262E" : ov ? "#3D1212" : geek ? "#301E28" : "#24160A")
            : (sb ? "#1E222A" : ov ? "#2E1010" : geek ? "#1A2540" : "#12161A");
        string pillBd = sb ? "#424752" : ov ? "#702626" : geek ? "#2A3B62" : "#283036";

        c.Card.Background = Ink(cardBg);
        c.Card.BorderBrush = Ink(accent);
        c.Pill.Background = Ink(pillBg);
        c.Pill.BorderBrush = Ink(pillBd);
        c.Tag.Foreground = Ink(accent);
        c.Time.Foreground = Ink(sb ? "#7A808C" : ov ? "#B47A7A" : geek ? "#7989B0" : "#6A767E");
        c.Body.Foreground = Ink(sb ? "#C4C8D0" : ov ? "#F0D2D2" : geek ? "#DCE6FF" : "#D2D8DC");
        if (c.Branch != null) c.Branch.Foreground = Ink(sb ? "#5A606C" : ov ? "#8E3838" : geek ? "#4E6290" : "#4A5860");
        if (c.Detail != null) c.Detail.Foreground = Ink(sb ? "#9298A4" : ov ? "#CFA0A0" : geek ? "#95A8D4" : "#96A2AA");
    }

    void RefreshOpLogTheme()
    {
        foreach (FrameworkElement item in OpLog.Children)
            if (item.Tag is OpLogEntryChrome chrome) StyleOpLogEntry(chrome);
    }

    void LogOp(string tag, string msg, string color = CGreen, string? sub = null)
    {
        bool alertLike = color == COrange || color == CRed || Is(tag, "锁定") || Is(tag, "拦截") || Is(tag, "只读") || Is(tag, "外部变更");
        var box = new StackPanel();
        var head = new DockPanel { Margin = new Thickness(0, 0, 0, 3) };

        string timestamp = DateTime.Now.ToString("HH:mm:ss");
        var time = Txt(timestamp, "#6A767E", 11);
        time.FontFamily = new FontFamily("Consolas");
        time.VerticalAlignment = VerticalAlignment.Center;
        DockPanel.SetDock(time, Dock.Right);
        head.Children.Add(time);

        var leftHead = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
        var tagBlock = Txt($"⟦{tag}⟧", color, 11, true);
        var pill = new Border
        {
            BorderThickness = new Thickness(1),
            Padding = new Thickness(4, 0, 4, 1),
            Child = tagBlock
        };
        leftHead.Children.Add(pill);

        TextBlock? arrow = null;
        if (Play(StageEffect.Log))
        {
            arrow = Txt(" ◂", CGold, 11);
            arrow.VerticalAlignment = VerticalAlignment.Center;
            leftHead.Children.Add(arrow);
        }
        head.Children.Add(leftHead);
        box.Children.Add(head);

        var body = Txt(msg, "#D2D8DC", 12.5, false, true);
        body.LineHeight = 18;
        box.Children.Add(body);

        TextBlock? branch = null;
        TextBlock? detail = null;
        if (!string.IsNullOrWhiteSpace(sub))
        {
            var detailRow = new DockPanel { Margin = new Thickness(0, 3, 0, 0) };
            branch = Txt("└ ", "#4A5860", 11.5);
            branch.VerticalAlignment = VerticalAlignment.Top;
            DockPanel.SetDock(branch, Dock.Left);
            detailRow.Children.Add(branch);

            detail = Txt(sub, "#96A2AA", 11.5, false, true);
            detail.LineHeight = 17;
            detailRow.Children.Add(detail);
            box.Children.Add(detailRow);
        }

        var card = new Border
        {
            BorderThickness = new Thickness(2, 0, 0, 0),
            Padding = new Thickness(8, 5, 6, 5),
            Margin = new Thickness(0, 0, 4, 6),
            Child = box
        };
        var chrome = new OpLogEntryChrome(card, pill, time, tagBlock, body, branch, detail, color, alertLike);
        card.Tag = chrome;
        StyleOpLogEntry(chrome);

        RecentResult.Text = $"[{tag}] {msg}";
        RecentResult.Foreground = Ink(color);
        RecentResult.ToolTip = string.IsNullOrWhiteSpace(sub) ? RecentResult.Text : RecentResult.Text + "\n" + sub;
        string plainRecord = string.IsNullOrWhiteSpace(sub)
            ? $"[{timestamp}] [{tag}] {msg}"
            : $"[{timestamp}] [{tag}] {msg} | {sub.Replace('\r', ' ').Replace('\n', ' ')}";
        opLogRecords.Add(plainRecord);
        if (opLogRecords.Count > OpLogLimit) opLogRecords.RemoveAt(0);
        OpLog.Children.Add(card);
        FlashLogTag(tagBlock, arrow);
        if (OpLog.Children.Count > OpLogLimit)
        {
            var oldest = (FrameworkElement)OpLog.Children[0];
            if (!followLog) LogScroll.ScrollToVerticalOffset(Math.Max(0,
                LogScroll.VerticalOffset - oldest.ActualHeight - oldest.Margin.Top - oldest.Margin.Bottom));
            OpLog.Children.RemoveAt(0);
        }
        if (followLog) LogScroll.ScrollToEnd();
    }
}
