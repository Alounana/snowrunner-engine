using System.IO;
using System.Diagnostics;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Win32;

public partial class EraWindow
{
    async Task ExportConfigFiles(bool backup, string? only)
    {
        var activeCopy = copy;
        if (await GetTargetRootAsync() is not string bin) return;
        string? output = backup ? null : PickFolder(T("选择导出位置，将创建独立文件夹"));
        if (!backup && output == null) return;
        string targetLabel = activeCopy != null ? T("独立副本") : T("游戏");
        StartSettingsBusyVisual(backup ? T("正在按原字节备份{0} INI…", targetLabel) : T("正在按原字节导出{0} INI…", targetLabel));
        Report(T("正在复制{0} INI…", targetLabel), bin);
        string done = await Task.Run(() => PluginTools.ExportIni(bin, output, only, activeCopy));
        StopSettingsBusyVisual();
        string scopeNote = activeCopy != null ? T("（仅作用于当前副本，不影响真实游戏）") : "";
        Report((backup ? T("备份完成") : T("导出完成")) + scopeNote, done);
        ShowSettingsDecor(backup ? SettingsDecorKind.BackupDone : SettingsDecorKind.ExportDone, lockBanner: true);
        ScrambleTo(SettingsStatus, (backup ? T("备份完成 · 已存至 Backups\\INI") : T("导出完成 · 原字节已校验")) + scopeNote, 500);
        ShowRowToast(backup ? BackupConfig : ExportConfig, backup ? T("▣ 备份已保存") : T("❖ 导出完成"), backup ? CGold : CBlue);
        SetSettingsFlavor((backup ? T("当前{0} INI 已原字节备份至 Backups\\INI", targetLabel) : T("当前{0} INI 已按原字节导出到目标目录", targetLabel)) + scopeNote, backup ? CGold : CBlue);
    }

    async Task PreviewConfig(bool files)
    {
        var activeCopy = copy;
        if (await GetTargetRootAsync() is not string bin) return;
        string source;
        string[]? selected = null;
        if (files)
        {
            if (SystemDialogs.Current.PickFiles(this, T("选择要导入的 INI（支持任意 *.ini，可按 Ctrl 多选）"),
                T("INI 配置文件 (*.ini)|*.ini|插件标准配置|240Hz.ini;SR_Tweaks.ini;SR_Coop.ini|所有文件 (*.*)|*.*"), true) is not { } picked) return;
            source = picked.Directory;
            selected = picked.SafeFileNames;
        }
        else
        {
            if (PickFolder(T("选择包含插件 INI 的文件夹")) is not string folder) return;
            source = folder;
        }
        StartSettingsBusyVisual(T("正在核对配置差异…"));
        Report(T("正在核对配置…"), source);
        var plan = await Task.Run(() => PluginTools.PreviewIni(bin, source, selected, activeCopy));
        StopSettingsBusyVisual();
        string note = activeCopy != null ? T("◇ 目标为独立副本，写入仅影响当前副本，不影响真实游戏。\n\n") : "";
        if (OverrideLocked) note = T("▲ 当前处于 [666] 救援模式：个人 INI 改动将于解除救援后生效。\n\n") + note;
        ShowImport(plan, note);
    }

    void ShowImport(PluginTools.ImportPlan plan, string note = "")
    {
        Report(plan.Count == 0 ? T("没有可导入的变更") : T("导入预览 · 尚未写入"), note + plan.Details);
        if (plan.Count == 0)
        {
            ShowSettingsDecor(SettingsDecorKind.ImportSame, lockBanner: true);
            SetSettingsFlavor(T("所选文件与{0}一致，无需写入", Destination), CGreen);
            return;
        }
        pendingSave = plan.Save;
        importSummary = T("变更 {0} 项，跳过 {1} 项。", plan.Count, plan.Skipped);
        ApplyImport.Content = EditingCopy ? T("▪▫■ [备份并导入副本] ■▫▪") : T("▪▫■ [备份并导入游戏] ■▫▪");
        ApplyImport.Visibility = Visibility.Visible;
        ShowSettingsDecor(SettingsDecorKind.ImportPreview, T("待写入变更 {0} 项，跳过 {1} 项；确认后点底栏按钮执行。", plan.Count, plan.Skipped), lockBanner: true);
        SetSettingsFlavor(T("导入预览就绪：变更 {0} 项，跳过 {1} 项（尚未写入磁盘）", plan.Count, plan.Skipped), CGold);
    }

    async Task CommitConfig()
    {
        if (pendingSave is not { } plan || !await AllowDiscardAsync()) return;
        var activeCopy = copy;
        bool isRestore = importSummary == null;
        string action = isRestore ? T("恢复") : T("导入");
        string summary = importSummary ?? T("将按备份整份替换下列文件。");
        string rescueTip = OverrideLocked
            ? T("\n\n▲ 当前处于 [666] 救援模式：本次写入仅更新个人 INI，将在解除救援后生效。")
            : "";
        string scopeTip = activeCopy != null
            ? T("\n\n◇ 当前为独立副本：本次写入仅作用于副本目录，不影响真实游戏。")
            : (PluginTools.RescuePhase(seenRescueGame) == GamePhase.Running
                ? T("\n\n⚡ 检测到游戏正在运行：写入后将当场热重载生效（仅历史日志轮转参数需重启游戏生效）。")
                : "");
        if (!await ConfirmAsync(action + Destination, $"{plan.Root}\n\n{summary}\n" +
            string.Join("\n", plan.Files.Select(f => f.Target)) + T("\n\n确认先备份上述原文件，再写入预览中的改动？") + rescueTip + scopeTip,
            isRestore ? EraDialogTone.Restore : EraDialogTone.Confirm,
            T("备份并{0}", action), T("取消返回"), isRestore ? T("⟦ 恢复确认 ⟧") : T("⟦ 导入确认 ⟧"))) return;
        string details = SettingsReport.Text;
        StartSettingsBusyVisual(T("正在备份当前文件并{0}…", action));
        Report(T("正在备份并{0}…", action), plan.Root);
        string diff = "";
        string backup = await Task.Run(() => PluginTools.ApplyConfig(plan, text => diff = text, activeCopy));
        backup += "\n" + diff;
        if (activeCopy != null && activeCopy == copy)
        {
            var (rescue, reloaded) = await Task.Run(() => (PluginTools.InspectRescue(activeCopy.Root, activeCopy), activeCopy.Read()));
            if (stopped || activeCopy != copy) return;
            BindDraft(reloaded, rescue.Locked);
            rescueState = rescue;
            ReadTrialPreview();
            Refresh();
        }
        else await LoadLiveAsync(plan.Root);
        StopSettingsBusyVisual();
        string doneScope = activeCopy != null ? T("（仅作用于当前副本，不影响真实游戏）") : "";
        Report(action + T("完成 · 配置终端已重读") + doneScope, T("原文件备份\n") + backup + "\n\n" + details);
        if (isRestore)
        {
            ShowSettingsDecor(SettingsDecorKind.RestoreDone, lockBanner: true);
            ScrambleTo(SettingsStatus, T("恢复完成 · 配置终端已重读") + doneScope, 540);
            PlayScreenSweep("rewind");
            ShowRowToast(RestoreConfig, T("◄◄ 恢复完成"), "#7CD0CC");
            SetSettingsFlavor(T("备份已恢复 · 恢复前的原文件已提前备份") + doneScope, "#7CD0CC");
        }
        else
        {
            ShowSettingsDecor(SettingsDecorKind.ImportDone, lockBanner: true);
            ScrambleTo(SettingsStatus, T("导入完成 · 配置终端已重读") + doneScope, 540);
            PlayScreenSweep("green");
            ShowRowToast(ImportConfig, T("▪▫■ 导入完成"), CGreen);
            SetSettingsFlavor(T("配置已导入{0} · 原文件已提前备份", Destination) + doneScope, CGreen);
        }
    }
}
