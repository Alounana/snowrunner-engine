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
        string? output = backup ? null : PickFolder("选择导出位置，将创建独立文件夹");
        if (!backup && output == null) return;
        string targetLabel = activeCopy != null ? "独立副本" : "游戏";
        StartSettingsBusyVisual(backup ? $"正在按原字节备份{targetLabel} INI…" : $"正在按原字节导出{targetLabel} INI…");
        Report($"正在复制{targetLabel} INI…", bin);
        string done = await Task.Run(() => PluginTools.ExportIni(bin, output, only, activeCopy));
        StopSettingsBusyVisual();
        string scopeNote = activeCopy != null ? "（仅作用于当前副本，不影响真实游戏）" : "";
        Report((backup ? "备份完成" : "导出完成") + scopeNote, done);
        ShowSettingsDecor(backup ? SettingsDecorKind.BackupDone : SettingsDecorKind.ExportDone, lockBanner: true);
        ScrambleTo(SettingsStatus, (backup ? "备份完成 · 已存至 Backups\\INI" : "导出完成 · 原字节已校验") + scopeNote, 500);
        ShowRowToast(backup ? BackupConfig : ExportConfig, backup ? "▣ 备份已保存" : "❖ 导出完成", backup ? CGold : CBlue);
        SetSettingsFlavor((backup ? $"当前{targetLabel} INI 已原字节备份至 Backups\\INI" : $"当前{targetLabel} INI 已按原字节导出到目标目录") + scopeNote, backup ? CGold : CBlue);
    }

    async Task PreviewConfig(bool files)
    {
        var activeCopy = copy;
        if (await GetTargetRootAsync() is not string bin) return;
        string source;
        string[]? selected = null;
        if (files)
        {
            if (SystemDialogs.Current.PickFiles(this, "选择要导入的 INI（支持任意 *.ini，可按 Ctrl 多选）",
                "INI 配置文件 (*.ini)|*.ini|插件标准配置|240Hz.ini;SR_Tweaks.ini;SR_Coop.ini|所有文件 (*.*)|*.*", true) is not { } picked) return;
            source = picked.Directory;
            selected = picked.SafeFileNames;
        }
        else
        {
            if (PickFolder("选择包含插件 INI 的文件夹") is not string folder) return;
            source = folder;
        }
        StartSettingsBusyVisual("正在核对配置差异…");
        Report("正在核对配置…", source);
        var plan = await Task.Run(() => PluginTools.PreviewIni(bin, source, selected, activeCopy));
        StopSettingsBusyVisual();
        string note = activeCopy != null ? "◇ 目标为独立副本，写入仅影响当前副本，不影响真实游戏。\n\n" : "";
        if (OverrideLocked) note = "▲ 当前处于 [666] 救援模式：个人 INI 改动将于解除救援后生效。\n\n" + note;
        ShowImport(plan, note);
    }

    void ShowImport(PluginTools.ImportPlan plan, string note = "")
    {
        Report(plan.Count == 0 ? "没有可导入的变更" : "导入预览 · 尚未写入", note + plan.Details);
        if (plan.Count == 0)
        {
            ShowSettingsDecor(SettingsDecorKind.ImportSame, lockBanner: true);
            SetSettingsFlavor($"所选文件与{Destination}一致，无需写入", CGreen);
            return;
        }
        pendingSave = plan.Save;
        importSummary = $"变更 {plan.Count} 项，跳过 {plan.Skipped} 项。";
        ApplyImport.Content = EditingCopy ? "▪▫■ [备份并导入副本] ■▫▪" : "▪▫■ [备份并导入游戏] ■▫▪";
        ApplyImport.Visibility = Visibility.Visible;
        ShowSettingsDecor(SettingsDecorKind.ImportPreview, $"待写入变更 {plan.Count} 项，跳过 {plan.Skipped} 项；确认后点底栏按钮执行。", lockBanner: true);
        SetSettingsFlavor($"导入预览就绪：变更 {plan.Count} 项，跳过 {plan.Skipped} 项（尚未写入磁盘）", CGold);
    }

    async Task CommitConfig()
    {
        if (pendingSave is not { } plan || !await AllowDiscardAsync()) return;
        var activeCopy = copy;
        string action = importSummary == null ? "恢复" : "导入";
        string summary = importSummary ?? "将按备份整份替换下列文件。";
        bool isRestore = action == "恢复";
        string rescueTip = OverrideLocked
            ? "\n\n▲ 当前处于 [666] 救援模式：本次写入仅更新个人 INI，将在解除救援后生效。"
            : "";
        string scopeTip = activeCopy != null
            ? "\n\n◇ 当前为独立副本：本次写入仅作用于副本目录，不影响真实游戏。"
            : (PluginTools.RescuePhase(seenRescueGame) == GamePhase.Running
                ? "\n\n⚡ 检测到游戏正在运行：写入后将当场热重载生效（仅历史日志轮转参数需重启游戏生效）。"
                : "");
        if (!await ConfirmAsync(action + Destination, $"{plan.Root}\n\n{summary}\n" +
            string.Join("\n", plan.Files.Select(f => f.Target)) + "\n\n确认先备份上述原文件，再写入预览中的改动？" + rescueTip + scopeTip,
            isRestore ? EraDialogTone.Restore : EraDialogTone.Confirm,
            $"备份并{action}", "取消返回", isRestore ? "⟦ 恢复确认 ⟧" : "⟦ 导入确认 ⟧")) return;
        string details = SettingsReport.Text;
        StartSettingsBusyVisual($"正在备份当前文件并{action}…");
        Report($"正在备份并{action}…", plan.Root);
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
        string doneScope = activeCopy != null ? "（仅作用于当前副本，不影响真实游戏）" : "";
        Report(action + "完成 · 配置终端已重读" + doneScope, "原文件备份\n" + backup + "\n\n" + details);
        if (action == "恢复")
        {
            ShowSettingsDecor(SettingsDecorKind.RestoreDone, lockBanner: true);
            ScrambleTo(SettingsStatus, "恢复完成 · 配置终端已重读" + doneScope, 540);
            PlayScreenSweep("rewind");
            ShowRowToast(RestoreConfig, "◄◄ 恢复完成", "#7CD0CC");
            SetSettingsFlavor("备份已恢复 · 恢复前的原文件已提前备份" + doneScope, "#7CD0CC");
        }
        else
        {
            ShowSettingsDecor(SettingsDecorKind.ImportDone, lockBanner: true);
            ScrambleTo(SettingsStatus, "导入完成 · 配置终端已重读" + doneScope, 540);
            PlayScreenSweep("green");
            ShowRowToast(ImportConfig, "▪▫■ 导入完成", CGreen);
            SetSettingsFlavor($"配置已导入{Destination} · 原文件已提前备份" + doneScope, CGreen);
        }
    }
}
