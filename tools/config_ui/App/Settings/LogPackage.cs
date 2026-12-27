using System.IO;
using System.Diagnostics;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Win32;

public partial class EraWindow
{
    async Task PackageLogs(bool automatic)
    {
        string? bin = EditingCopy
            ? PickFolder("当前为独立副本；请选择游戏根目录或含 SnowRunner.exe 的 Sources\\Bin（部分版本在 en_us\\Sources\\Bin）")
            : await GetBinAsync();
        if (bin == null) return;
        if (EditingCopy) bin = PluginTools.ResolveUserSelectedBin(bin);
        string? AutomaticDestination()
        {
            try { return Path.Combine(bin, PluginTools.ResolveLayout(bin).Feedback); }
            catch (IOException) { return PickFolder("无法确认登记位置，选择游戏目录外的反馈包保存位置"); }
        }
        string? output = automatic ? AutomaticDestination()
            : PickFolder("选择日志 ZIP 保存位置（可能包含本机路径、配置与联机信息）");
        if (output == null) return;
        StartSettingsBusyVisual("正在收集本地日志与配置并生成 ZIP…");
        Report("正在打包，本地保存…", output);
        var collected = await Task.Run(() => PluginTools.CollectStructured(bin, output));
        StopSettingsBusyVisual();
        bool partial = collected.Partial;
        string title = automatic && partial
            ? "部分内容未收集，请核对警告，选「手动」后再点「打包日志」重试" : "日志收集结果 · 未上传";
        Report(title, output + "\n\n" + collected.Output);
        ShowSettingsDecor(partial ? SettingsDecorKind.LogsPartial : SettingsDecorKind.LogsDone, lockBanner: true);
        ShowRowToast(PackLogs, partial ? "▲ 部分未收集" : "░▒▓ 打包完成", partial ? COrange : "#C4B4F0");
        SetSettingsFlavor(partial ? "日志压缩包已生成，但有部分文件未能收集" : "日志压缩包已保存在本地，未自动上传", partial ? COrange : "#C4B4F0");
    }
}
