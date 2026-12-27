using System.IO;
using System.Windows;

static class Entry
{
    [STAThread]
    static void Main(string[] args)
    {
        if (args.FirstOrDefault() == "--manage")
        {
            string summary;
            try
            {
                if (args is ["--manage",var statusBin,"Status"]) {
                    summary="[STATUS] "+PluginTools.ManagementStatus(statusBin);
                } else if (args.Length is 3 or 4 &&
                    args[2] is "Update" or "UpdateModified" or "RepairPrograms" or "RecoverUpdate") {
                    var source = args[2]=="RepairPrograms" && !File.Exists(Path.Combine(AppContext.BaseDirectory,"RELEASE_MANIFEST.json"))
                        ? "" : AppContext.BaseDirectory;
                    var result = PluginTools.UpdatePrograms(args[1],source,args[2],args.ElementAtOrDefault(3));
                    summary = result.Report+(args.Length==3 ? "\n[SNAPSHOT] "+result.Token : "");
                } else if (args.Length is 3 or 4 && args[2] is "Withdraw" or "Restore") {
                    summary=PluginTools.ToggleEngine(args[1],args[2]=="Restore",args.ElementAtOrDefault(3));
                } else if (args.Length is 3 or 4 && args[2] is "PreviewUninstall" or "Uninstall" or "UninstallEntry" or "RecoverUninstall") {
                    if (args[2]=="PreviewUninstall" && args.Length!=3) throw new IOException("仅预演");
                    summary = PluginTools.Manage(args[1],args[2]=="UninstallEntry",
                        args[2]=="RecoverUninstall",args.Length == 4 ? args[3] : null);
                } else {
                    throw new IOException("请核对游戏 Bin 路径、管理动作和预演凭据");
                }
            }
            catch (Exception e)
            {
                Environment.ExitCode = 1;
                summary = "[BLOCKED] 保留现场，请核对目录和操作状态 · " + e.Message;
            }
            using var reportWriter = new StreamWriter(Console.OpenStandardOutput(), new System.Text.UTF8Encoding(false));
            reportWriter.WriteLine(summary);
            return;
        }
        if (args is ["--capabilities", var folder, var report]) {
            Environment.ExitCode = Compatibility.Export(folder, report);
            return;
        }
        RunWindow(args);
    }

    // Keep WPF and its mixed-mode shutdown handlers out of management processes.
    [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.NoInlining)]
    static void RunWindow(string[] args)
    {
        if (args is ["--finish-uninstall",var folderPath,var snapshot,var parentId] && int.TryParse(parentId,out int previousId)) {
            try {
                GameProcessLocator.WaitForParentExit(previousId);
                SystemDialogs.Current.ShowMessage(PluginTools.Manage(folderPath,false,false,snapshot)+
                    "\n可从此终端恢复卸载 "+Environment.ProcessPath,"卸载结果");
            } catch (Exception e) {
                Environment.ExitCode=1;
                SystemDialogs.Current.ShowMessage(e.Message,"卸载未完成，请核对现场");
            }
            return;
        }
        if (args is ["--finish-update",var root,var token,var pid,var hosted,.. var selected] && int.TryParse(pid,out int parent)) {
            try {
                GameProcessLocator.WaitForParentExit(parent);
                var done = PluginTools.UpdatePrograms(root,Path.TrimEndingDirectorySeparator(AppContext.BaseDirectory),"Update",token,selected,hosted);
                SystemDialogs.Current.ShowMessage(done.Report,"程序更新");
            } catch (Exception e) {
                Environment.ExitCode=1;
                SystemDialogs.Current.ShowMessage(e.Message,"更新未完成，请从发行包核对或恢复");
            }
            return;
        }
        if (args is [] or ["--era"] or ["--standby"]) {
            var app = new Application();
            int handlingError = 0;
            AppDomain.CurrentDomain.UnhandledException += (_, ev) =>
                UserDataStore.WriteCrashLog("AppDomain.UnhandledException", ev.ExceptionObject as Exception);
            TaskScheduler.UnobservedTaskException += (_, ev) =>
            {
                UserDataStore.WriteCrashLog("TaskScheduler.UnobservedTaskException", ev.Exception);
                ev.SetObserved();
            };
            app.DispatcherUnhandledException += (_, ev) =>
            {
                string? logPath = UserDataStore.WriteCrashLog("DispatcherUnhandledException", ev.Exception);
                if (ev.Exception is OutOfMemoryException or StackOverflowException) return;
                ev.Handled = true;
                if (Interlocked.Exchange(ref handlingError, 1) == 0)
                {
                    try
                    {
                        string detail = "SRConfig 发生未预期错误，已拦截避免直接闪退。\n\n" +
                            ev.Exception.Message +
                            (logPath != null ? "\n\n详细堆栈已写入：\n" + logPath : "");
                        SystemDialogs.Current.ShowMessage(detail, "SRConfig 异常提示");
                    }
                    finally { Interlocked.Exchange(ref handlingError, 0); }
                }
            };
            app.Run(new EraWindow());
            return;
        }
        using var error = new StreamWriter(Console.OpenStandardError(), new System.Text.UTF8Encoding(false));
        error.WriteLine("SRConfig 参数无效。");
        Environment.ExitCode = 2;
    }
}
