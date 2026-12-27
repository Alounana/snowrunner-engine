using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Media;

public partial class EraWindow
{
    async Task DetectPluginOnStartupAsync()
    {
        try
        {
            var outcome = await workspace.DetectPluginOnStartupAsync();
            if (stopped || !outcome.Applied) return;
            if (outcome.Bin != null)
            {
                BinLabel.Text = outcome.Bin;
                BinLabel.ToolTip = outcome.Bin;
                UpdateBinBadge("● ", CGreen, "已自动定位  ", "#70C070");
                if (outcome.LoadOutcome != null) ApplyLiveLoadUi(outcome.LoadOutcome);
            }
            else
            {
                SetPluginDetected(false, outcome.Reason);
            }
        }
        finally
        {
            startupProbeDone = true;
            lastAnnouncedMode = LockMode;
        }
    }

    void RefreshPluginStatusFromBin(string? bin)
    {
        if (string.IsNullOrWhiteSpace(bin) || !Directory.Exists(bin))
        {
            SetPluginDetected(false, "未指定有效的游戏 Sources\\Bin 目录");
            return;
        }
        if (host.EnableLiveDiskWorkflow) { LoadLive(bin); return; }
        bool hasEngine = File.Exists(Path.Combine(bin, "SR_Engine.asi"));
        SetPluginDetected(hasEngine, hasEngine ? null : "所选游戏目录中未检测到 SR_Engine.asi");
    }

    internal void SetPluginDetected(bool detected, string? reason = null)
    {
        bool standbyChanged = session.SetPluginDetectedState(detected, reason);
        string primary = detected ? "Update" : "Install";
        if (!detected && gameBin != null && !EditingCopy)
        {
            try { primary = host.PrimaryMaintenance(gameBin); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        }
        InstallPlugin.Content = primary switch {
            "RecoverUpdate" => "[恢复更新]", "RecoverUninstall" => "[恢复卸载]", "Reinstall" => "[重新安装]",
            "Restore" => "[恢复引擎]", "RepairPrograms" => "[修复插件]", "Update" => "[更新插件]", _ => "[安装插件]"
        };
        RepairPlugin.Visibility = primary is "Install" or "Update" ? Visibility.Visible : Visibility.Collapsed;
        SyncSettingsFrontendPreviewButton();
        if (standbyChanged)
        {
            if (StandbyLocked)
                LogOp("未识别", "未识别到插件，配置终端已切入灰色待启动锁定态", "#9CA2AC", "请前往右上角「设置终端」安装插件或指定游戏目录");
            else
                LogOp("已识别", "已识别到插件，配置终端已解锁", CGreen);
        }
        Refresh();
        NotifyLockModeTransition();
    }
}
