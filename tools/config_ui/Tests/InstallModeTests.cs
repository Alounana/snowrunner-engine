#if DEBUG
using System.IO;
using System.IO.Compression;
using System.Text.Json;

static class InstallModeTests
{
    [System.Runtime.InteropServices.DllImport("kernel32.dll", CharSet = System.Runtime.InteropServices.CharSet.Unicode)]
    static extern bool CreateHardLink(string path, string original, IntPtr reserved);

    public static async Task Run(string root, string bin, string pkg)
    {
        static void Check(bool value, string reason)
        {
            if (!value) throw new InvalidOperationException(reason);
        }
        static async Task Reject(Func<Task> work)
        {
            try { await work(); } catch (IOException) { return; }
            throw new InvalidOperationException("unsafe install accepted");
        }
        string At(string path) => Path.Combine(bin, path);
        var version = await PluginTools.PreviewInstall(bin, pkg);
        Check(version.Preview.Contains("兼容 version.dll"), "recommend version");
        File.WriteAllText(At("version.dll"), "foreign");
        await Reject(() => PluginTools.Install(version));
        var dinput = await PluginTools.PreviewInstall(bin, pkg);
        Check(dinput.Preview.Contains("兼容 dinput8.dll"), "recommend dinput");
        File.WriteAllText(At("dinput8.dll"), "third");
        await Reject(() => PluginTools.PreviewInstall(bin, pkg));
        Check(!Directory.Exists(At("_backups")), "no writes on conflict");
        File.Delete(At("version.dll"));
        File.Delete(At("dinput8.dll"));

        foreach (string mode in new[] { "version", "dinput8", "HostedDll", "HostedAsi" })
        {
            string target = Directory.CreateDirectory(Path.Combine(root, mode, "Sources", "Bin")).FullName;
            string FileAt(string path) => Path.Combine(target, path);
            foreach (var file in new[] { "SnowRunner.exe", "steam_api64.dll", "winmm.dll" }) File.Copy(At(file), FileAt(file));
            bool hosted = mode.StartsWith("Hosted");
            string folder = mode == "HostedDll" ? @"加载器\我的 mods" : "plugins";
            if (hosted)
            {
                foreach (string bad in new[] { @"..\Bin", @"_backups", @"mods\backup", @"C:\", "SR_Logs", "." })
                    await Reject(() => PluginTools.PreviewInstall(target, pkg, new(mode, bad)));
                Directory.CreateDirectory(FileAt(folder));
                string renamed = FileAt(folder + @"\existing.dll");
                File.Copy(Path.Combine(pkg, "SR_Engine.asi"), renamed);
                File.Copy(renamed, FileAt("SR_Engine.asi"));
                await Reject(() => PluginTools.PreviewInstall(target, pkg, new(mode, folder)));
                File.Delete(FileAt("SR_Engine.asi"));
                File.Delete(renamed);
                File.WriteAllText(FileAt(folder + @"\240Hz.ini"), "mock=44\r\n");
                File.WriteAllText(FileAt("240Hz.ini"), "mock=99\r\n");
            }
            if (!hosted) File.WriteAllText(FileAt("收集日志_CollectLogs.bat"), "foreign");
            var choice = new PluginTools.InstallChoice(mode, hosted ? folder : "");
            var plan = await PluginTools.PreviewInstall(target, pkg, choice);
            File.WriteAllText(FileAt("SR_Coop.ini"), "changed");
            await Reject(() => PluginTools.Install(plan));
            File.Delete(FileAt("SR_Coop.ini"));
            Check(!Directory.Exists(FileAt("_backups")), "stale preview wrote backup");
            await PluginTools.Install(plan);
            Check(File.ReadAllText(FileAt("winmm.dll")) == "other", "foreign proxy changed");
            var layout = PluginTools.ResolveConfig(target);
            Check(layout.State == "Current", layout.Description);
            if (!hosted)
            {
                Check(File.ReadAllText(FileAt("收集日志_CollectLogs.bat")) == "foreign", "foreign collector");
                Check(PluginTools.Digest(FileAt(mode + ".dll")) == PluginTools.Digest(Path.Combine(pkg, "winmm.dll")), mode);
                continue;
            }
            Check(!File.Exists(FileAt("SR_Engine.asi")) && !File.Exists(FileAt("收集日志_CollectLogs.bat")) &&
                !File.Exists(FileAt("version.dll")) && !File.Exists(FileAt("dinput8.dll")), "hosted extras");
            Check(layout.EnginePath == Path.Combine(folder, mode == "HostedDll" ? "SR_Engine.dll" : "SR_Engine.asi") &&
                layout.Target("240Hz.ini") == FileAt(folder + @"\240Hz.ini") &&
                File.ReadAllText(layout.Target("240Hz.ini")).Contains("newkey") &&
                File.ReadAllText(FileAt("240Hz.ini")) == "mock=99\r\n", layout.Description);
            string oldTool = FileAt("收集日志_CollectLogs.bat");
            File.WriteAllText(oldTool, "old collector");
            var upgrade = await PluginTools.PreviewInstall(target, pkg);
            Check(upgrade.Preview.Contains("原位置升级"), upgrade.Preview);
            await PluginTools.Install(upgrade);
            Check(PluginTools.ResolveConfig(target).EnginePath == layout.EnginePath, "hosted reinstall");
            Check(File.ReadAllText(oldTool) == "old collector", "old collector overwritten");
            string logs = Directory.CreateDirectory(FileAt(@"SR_Logs\latest")).FullName;
            File.WriteAllText(Path.Combine(logs, "safe.txt"), "safe");
            string outside = Path.Combine(root, mode + "-outside.txt");
            File.WriteAllText(outside, "outside");
            Check(CreateHardLink(Path.Combine(logs, "linked.txt"), outside, IntPtr.Zero), "hardlink fixture");
            using (var link = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("cmd.exe")
            {
                UseShellExecute = false, CreateNoWindow = true,
                ArgumentList = { "/c", "mklink", "/J", Path.Combine(logs, "redirect"), Directory.CreateDirectory(Path.Combine(root, mode + "-outside")).FullName }
            })!)
            {
                await link.WaitForExitAsync();
                Check(link.ExitCode == 0, "junction fixture");
            }
            File.WriteAllText(Path.Combine(root, mode + "-outside", "private.txt"), "outside");
            string report = await PluginTools.Collect(target, target);
            Check(report.Contains("部分内容未收集"), report);
            using var zip = ZipFile.OpenRead(Directory.GetFiles(target, "*.zip").Single());
            using var meta = JsonDocument.Parse(zip.GetEntry("meta.json")!.Open());
            Check(meta.RootElement.GetProperty("ini_sources").GetProperty("240Hz.ini").GetString() ==
                Path.Combine(folder, "240Hz.ini"), "hosted collector source");
            Check(meta.RootElement.GetProperty("config_evidence").GetString() == "SRConfig" &&
                zip.Entries.Any(e => e.Name == "safe.txt") &&
                !zip.Entries.Any(e => e.Name == "linked.txt" || e.Name == "private.txt"), "zip boundaries");
            var warnings = meta.RootElement.GetProperty("warnings").EnumerateArray().Select(e => e.GetString()!).ToArray();
            Check(warnings.Any(w => w.Contains("硬链接")) && warnings.Any(w => w.Contains("redirect")), "skip reasons");
            using (var input = new StreamReader(zip.Entries.Single(e => e.Name == "240Hz.ini").Open()))
                Check(input.ReadToEnd() == File.ReadAllText(layout.Target("240Hz.ini")), "wrong INI bytes");
            File.Copy("build/SR_Tweaks.asi", FileAt(Path.Combine(folder, "renamed.dll")));
            string mixed = Directory.CreateDirectory(Path.Combine(root, mode + "-mixed")).FullName;
            await PluginTools.Collect(target, mixed);
            using (var conflict = ZipFile.OpenRead(Directory.GetFiles(mixed, "*.zip").Single()))
                Check(!conflict.Entries.Any(e => e.Name.EndsWith(".ini")), "mixed config collected");
            File.Delete(FileAt(Path.Combine(folder, "renamed.dll")));
            string record = FileAt(@"_backups\last_deploy.json");
            File.WriteAllText(record, JsonSerializer.Serialize(new { host_folder = @"..\Bin" }));
            Check(PluginTools.ResolveConfig(target).State == "Unreadable", "untrusted record");
        }
    }
}
#endif
