using System.IO;
using System.Diagnostics;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Win32;

public partial class EraWindow
{
    void OpenProject(string url, bool isDownload) => RunSettings(() => {
        Process.Start(new ProcessStartInfo(url) { UseShellExecute = true })?.Dispose();
        Report(isDownload ? "已请求浏览器打开下载页" : "已请求浏览器打开反馈页", url + "\n\n没有上传任何文件。");
        ShowSettingsDecor(isDownload ? SettingsDecorKind.DownloadPortal : SettingsDecorKind.SendLogsPortal, lockBanner: true);
        ShowRowToast(isDownload ? DownloadPlugin : SendLogs, isDownload ? "↗ 已打开 Releases" : "↗ 已打开 Issues", CBlue);
        SetSettingsFlavor(isDownload ? "已调用默认浏览器前往 GitHub Releases" : "已调用默认浏览器前往 GitHub Issues · 未上传任何文件", CBlue);
        return Task.CompletedTask;
    });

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
        if (bins.Length == 1) await ShowGameAsync(bins[0], true);
        else
        {
            UpdateBinBadge("○ ", COrange, bins.Length == 0 ? "未找到  " : "多目录  ", COrange);
            BinLabel.Text = (bins.Length == 0 ? "未找到游戏" : "找到多个游戏目录") + "，请点「选择目录」手动指定 Sources\\Bin";
            SetPluginDetected(false, bins.Length == 0 ? "未自动找到 SnowRunner 游戏目录" : "检测到多个游戏目录，请到设置终端指定");
            if (bins.Length > 1) Report("请选择一个游戏目录", string.Join("\n", bins));
        }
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
