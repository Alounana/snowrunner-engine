using System.IO;
using System.Diagnostics;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Win32;

public partial class EraWindow
{
    void OpenProject(string url, bool isDownload)
    {
        try
        {
            Process.Start(new ProcessStartInfo(url) { UseShellExecute = true })?.Dispose();
            Report(isDownload ? "已请求浏览器打开下载页" : "已请求浏览器打开反馈页", url + "\n\n没有上传任何文件。");
            ShowSettingsDecor(isDownload ? SettingsDecorKind.DownloadPortal : SettingsDecorKind.SendLogsPortal, lockBanner: true);
            ShowRowToast(isDownload ? DownloadPlugin : SendLogs, isDownload ? "↗ 已打开 Releases" : "↗ 已打开 Issues", CBlue);
            SetSettingsFlavor(isDownload ? "已调用默认浏览器前往 GitHub Releases" : "已调用默认浏览器前往 GitHub Issues · 未上传任何文件", CBlue);
        }
        catch (Exception ex)
        {
            Report("无法打开浏览器", url + "\n\n" + ex.Message);
            ShowSettingsDecor(SettingsDecorKind.Error, "无法打开浏览器", lockBanner: true);
            SetSettingsFlavor("无法打开默认浏览器，可从右侧复制网址", CRed);
        }
    }

    string? PickFolder(string title) => SystemDialogs.Current.PickFolder(this, title);

    async Task<string?> SelectGameAsync()
    {
        if (PickFolder("选择游戏根目录或含 SnowRunner.exe 的 Sources\\Bin（部分版本在 en_us\\Sources\\Bin）") is not string path) return null;
        return await ShowGameAsync(PluginTools.ResolveUserSelectedBin(path), false);
    }

    async Task DetectGame()
    {
        UpdateBinBadge("⠋ ", "#78CECE", "查找中  ", "#78CECE");
        BinLabel.Text = "正在查找 SnowRunner.exe…";
        string[] bins = await Task.Run(PluginTools.FindGames);
        session.DetectedGameBins = bins;
        if (bins.Length == 1) await ShowGameAsync(bins[0], true);
        else
        {
            UpdateBinBadge("○ ", COrange, bins.Length == 0 ? "未找到  " : "多目录  ", COrange);
            BinLabel.Text = (bins.Length == 0 ? "未找到游戏" : $"找到 {bins.Length} 个游戏目录，请点击下方快捷切换或「选择目录」");
            SetPluginDetected(false, bins.Length == 0 ? "未自动找到 SnowRunner 游戏目录" : $"检测到 {bins.Length} 个游戏目录，请到设置终端快捷切换");
            if (bins.Length > 1) RenderDetectedGamesQuickSwitch(bins);
        }
    }

    void RenderDetectedGamesQuickSwitch(string[] bins)
    {
        Report($"检测到 {bins.Length} 个 SnowRunner 游戏目录 · 点击快捷切换", string.Join("\n", bins));
        Diagnosis.Visibility = SettingsReport.Visibility = CopySettingsReportBtn.Visibility = Visibility.Collapsed;
        BackupRows.Children.Clear();
        BackupScroll.Visibility = Visibility.Visible;
        BackupScroll.ScrollToTop();
        BackupRows.Children.Add(Txt("┏━ ◈ 检测到多个游戏目录 · 点击一键切换 ━━━━━━━━━━━━━━━━━━━━", CGold, 12.5, true));
        BackupRows.Children.Add(Txt("  无需手动翻找文件夹，直接点击下方目标目录即可接入：", "#9AA8AE", 12, wrap: true));
        for (int i = 0; i < bins.Length; i++)
        {
            string candidate = bins[i];
            var row = new DockPanel { Margin = new Thickness(0, 4, 4, 4) };
            var pickBtn = MakeBtn($"[切换至此目录]", CGold,
                () => RunSettings(() => ShowGameAsync(candidate, false)),
                "#221D0D", new Thickness(8, 4, 8, 4));
            pickBtn.FontWeight = FontWeights.Bold;
            DockPanel.SetDock(pickBtn, Dock.Right);
            row.Children.Add(pickBtn);
            var label = Txt($"[{i + 1}] {candidate}", CText, 12.5, wrap: true);
            label.VerticalAlignment = VerticalAlignment.Center;
            label.Margin = new Thickness(0, 0, 10, 0);
            row.Children.Add(label);
            BackupRows.Children.Add(new Border
            {
                Background = Ink("#11161C"),
                BorderBrush = Ink("#2B3B48"),
                BorderThickness = new Thickness(1),
                Padding = new Thickness(10, 6, 10, 6),
                Margin = new Thickness(0, 2, 4, 4),
                Child = row
            });
        }
        ShowSettingsDecor(SettingsDecorKind.Welcome, $"找到 {bins.Length} 个游戏目录，请点击右侧快捷切换按钮进入。", lockBanner: true, pillText: "◈ 多目录切换", pillColor: CGold);
        SetSettingsFlavor($"已列出 {bins.Length} 个游戏目录 · 点击任意目录立即切换", CGold);
    }

    async Task<string> ShowGameAsync(string path, bool detected)
    {
        if (!await AllowDiscardAsync()) throw new IOException("已保留当前草稿。");
        bool changed = EditingCopy || gameBin != path;
        if (changed)
        {
            coordinator.AdvanceEpoch();
            coordinator.InvalidateReadDomain(ReadDomain.Rescue);
            coordinator.InvalidateReadDomain(ReadDomain.Evidence);
        }
        copy = null;
        gameBin = path;
        if (changed) ResetMonitorHistory();
        if (monitorStarted) monitorTimer.Start();
        BinLabel.Text = gameBin;
        BinLabel.ToolTip = gameBin;
        UpdateBinBadge("● ", CGreen, detected ? "已自动定位  " : "已指定  ", "#70C070");
        RefreshPluginStatusFromBin(gameBin);
        SyncSettingsChrome();
        if (!detected)
        {
            Report("已选择游戏目录", gameBin + "\n\n安装或删除前请先检查插件兼容性。");
            ShowSettingsDecor(SettingsDecorKind.Welcome, lockBanner: false, pillText: "● 目录已选", pillColor: CGreen);
            ShowRowToast(ChooseBin, "● 目录已更新", CGold);
        }
        SetSettingsFlavor((detected ? "已自动定位游戏目录：" : "已指定游戏目录：") + gameBin, "#82B888");
        return gameBin;
    }

    async Task<string?> GetBinAsync() => EditingCopy ? null : gameBin ?? await SelectGameAsync();

    async Task<string?> GetTargetRootAsync() => EditingCopy ? copy!.Root : gameBin ?? await SelectGameAsync();

    async Task<string?> GetRealGameBinAsync(string actionName)
    {
        if (!EditingCopy) return gameBin ?? await SelectGameAsync();
        string title = $"仅支持真实游戏目录 · {actionName}";
        Report(title,
            $"当前打开的是独立副本（{copy!.Root}，不含 SnowRunner.exe）。\n\n" +
            $"「{actionName}」涉及真实游戏加载入口与程序文件，不会作用于独立副本。\n" +
            "如需操作真实游戏，请点右上角「选择目录」切回真实游戏 Sources\\Bin；副本内的配置编辑、备份恢复、环境诊断与 [666] 救援演练可直接继续。");
        ShowSettingsDecor(SettingsDecorKind.Welcome, lockBanner: true, pillText: "◇ 副本环境", pillColor: CBlue);
        SetSettingsFlavor($"独立副本不含 SnowRunner.exe，「{actionName}」需切回真实游戏目录", CBlue);
        return null;
    }
}
