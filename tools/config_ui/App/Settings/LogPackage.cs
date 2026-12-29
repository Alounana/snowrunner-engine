using System.IO;
using System.Diagnostics;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Win32;

public partial class EraWindow
{
    async Task PackageLogs(bool automatic)
    {
        string? sourceDir = EditingCopy
            ? copy!.Root
            : gameBin;
        if (sourceDir == null)
        {
            string? picked = PickFolder(T("选择游戏根目录、Sources\\Bin、配置副本或任意含日志的目录"));
            if (picked == null) return;
            sourceDir = PluginTools.TryResolveLogSourceDirectory(picked);
        }
        string? AutomaticDestination()
        {
            try
            {
                if (EditingCopy && copy != null)
                    return Path.Combine(copy.Root, PluginTools.ResolveLayout(copy.Root, copy).Feedback);
                if (File.Exists(Path.Combine(sourceDir, "SnowRunner.exe")))
                    return Path.Combine(sourceDir, PluginTools.ResolveLayout(sourceDir).Feedback);
                string srFeedback = Path.Combine(sourceDir, "SR_Plugin", "Feedback");
                Directory.CreateDirectory(srFeedback);
                return srFeedback;
            }
            catch (IOException) { return PickFolder(T("选择日志 ZIP 保存位置（可能包含本机路径、配置与联机信息）")); }
        }
        string? output = automatic ? AutomaticDestination()
            : PickFolder(T("选择日志 ZIP 保存位置（可能包含本机路径、配置与联机信息）"));
        if (output == null) return;
        StartSettingsBusyVisual(T("正在收集本地日志与配置并生成 ZIP…"));
        Report(T("正在打包，本地保存…"), output);
        var collected = await Task.Run(() => PluginTools.CollectStructured(sourceDir, output));
        StopSettingsBusyVisual();
        bool partial = collected.Partial;
        string savedPath = !string.IsNullOrWhiteSpace(collected.ArchivePath)
            ? collected.ArchivePath!
            : ExtractSavedZipPath(collected.Output, output);
        string title = automatic && partial
            ? T("部分内容未收集，请核对警告，选「手动」后再点「打包日志」重试") : T("日志收集结果 · 未上传");
        Report(title, output + "\n\n" + collected.Output);
        ShowSettingsDecor(partial ? SettingsDecorKind.LogsPartial : SettingsDecorKind.LogsDone,
            T("保存位置：{0}", savedPath), lockBanner: true);
        ShowRowToast(PackLogs, partial ? T("▲ 部分未收集") : T("░▒▓ 打包完成"), partial ? COrange : "#C4B4F0");
        SetSettingsFlavor(partial
            ? T("日志压缩包已生成（部分未收集）：{0}", savedPath)
            : T("日志压缩包已保存（未上传）：{0}", savedPath), partial ? COrange : "#C4B4F0");
        RecordLocalSave(T("打包日志"),
            partial ? T("日志压缩包已生成（部分未收集 · 未上传）") : T("日志压缩包已保存在本地（未上传）"),
            savedPath, partial ? COrange : "#C4B4F0");
    }
}
