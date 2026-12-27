using System.IO;
using System.Text.Json;

static class PluginInventoryTests
{
    internal static void CheckModuleSources()
    {
        const string bin = @"D:\游戏\Bin";
        string[] names = ["winmm.dll", "version.dll", "dinput8.dll", "hid.dll", "iphlpapi.dll", "dbghelp.dll"];
        var empty = PluginTools.ModuleSources(bin, []).Split('\n');
        foreach (string name in names)
        {
            void Expect(string path, string origin)
            {
                if (!PluginTools.ModuleSources(bin, [path]).Split('\n').Contains(name + " · " + origin))
                    throw new InvalidOperationException(name + " expected " + origin);
            }
            Expect(bin + @"\.\" + name.ToUpperInvariant(), "游戏目录");
            Expect(Path.Combine(Environment.SystemDirectory, name), "系统目录");
            Expect(Path.Combine(bin, "private", name), "其他路径");
            var report = PluginTools.ModuleSources(bin, [
                bin + @"\.\" + name.ToUpperInvariant(),
                Path.Combine(Environment.SystemDirectory, name),
                Path.Combine(bin, "private", name), Path.Combine(bin, "private", name + ".bak")
            ]);
            var row = report.Split('\n').Single(line => line.StartsWith(name + " · "));
            if (!empty.Contains(name + " · 未见映射") || !row.Contains("游戏目录") ||
                !row.Contains("系统目录") || !row.Contains("其他路径") || report.Contains("private") ||
                PluginTools.ModuleSources(bin, [Path.Combine(bin, name + ".bak")]) != string.Join("\n", empty))
                throw new InvalidOperationException(name + " module evidence");
        }
    }

    internal static void CheckIdentities()
    {
        CheckModuleSources();
        var catalog = Catalog.Load();
        void Check(bool ok, string message)
        {
            if (!ok) throw new InvalidOperationException(message);
        }
        var current = PluginTools.Identify(catalog, "other.dll", catalog.Current.Sha256);
        Check(current.IsEngine && current.Known != null, "renamed current");
        foreach (var digest in catalog.Standalone.Keys)
            Check(PluginTools.Identify(catalog, "other.dll", digest).IsLegacy, "renamed module");
        foreach (var (digest, name) in catalog.Blocked)
        {
            var candidate = PluginTools.Identify(catalog, "other.dll", digest);
            Check(candidate.BlockReason != null && candidate.Known == null, name);
            Check(candidate.IsEngine == (name == "SR_Engine.asi"), name);
            Check(candidate.IsLegacy == (name.EndsWith(".asi") && !candidate.IsEngine), name);
        }
        Check(PluginTools.Identify(catalog, "SR_Engine.dll", "unknown").BlockReason != null, "unknown");
        JsonElement Package(string engine, Dictionary<string,string> blocked) => JsonSerializer.SerializeToElement(new {
            build_id = catalog.Current.Build,
            files = new[] { new { arc_path = "SR_Engine.asi", sha256 = engine },
                            new { arc_path = "winmm.dll", sha256 = catalog.ProxyHash } }.Concat(catalog.Alternatives.Select(p=>new { arc_path=p.Key, sha256=p.Value })),
            standalone_hashes = catalog.Standalone, blocked_binaries = blocked
        });
        PluginTools.RequireCurrentPackage(Package(catalog.Current.Sha256, catalog.Blocked));
        // #37: Allow installing newer or older releases (different non-blocked engine hash), while still rejecting blocked binaries.
        PluginTools.RequireCurrentPackage(Package(new string('A', 64), new()));
        var blockedEngine = Package(catalog.Blocked.First(p => p.Value == "SR_Engine.asi").Key, catalog.Blocked);
        bool rejectedBlocked = false;
        try { PluginTools.RequireCurrentPackage(blockedEngine); }
        catch (IOException) { rejectedBlocked = true; }
        Check(rejectedBlocked, "blocked binary must still be rejected");
    }

    internal static void Run(string bin)
    {
        string At(string path) => Path.Combine(bin, path);
        void Check(bool ok, string scenario)
        {
            if (!ok) throw new InvalidOperationException(scenario);
        }
        void Blocked(params string[] paths)
        {
            try { PluginTools.CheckExistingPlugins(bin); }
            catch (PluginTools.InstallConflict ex)
            {
                Check(paths.All(p => ex.Message.Contains(At(p))), "missing path: " + ex.Message);
                return;
            }
            throw new InvalidOperationException("missed conflict");
        }
        Directory.CreateDirectory(At("mods"));
        var standaloneCopies = new List<string>();
        foreach (var name in new[] { "240Hz", "SR_Tweaks", "SR_Coop" })
        {
            var path = $@"mods\standaloneCopies-{standaloneCopies.Count}.dll";
            File.Copy(Path.GetFullPath($"build/{name}.asi"), At(path));
            standaloneCopies.Add(path);
        }
        Blocked(standaloneCopies.ToArray());
        foreach (var path in standaloneCopies) File.Delete(At(path));
        var known = new PluginTools.PluginFile("mods\\SR_Engine.dll", "hash", new("Current", "test"));
        Check(!PluginTools.Evidence([], true, true).Contains("已就绪"), "absent");
        Check(!PluginTools.Evidence([known, known], true, true).Contains("路径已映射"), "ambiguous");
        Check(!PluginTools.Evidence([known with { Known = null }], true, true).Contains("已安装"), "unknown");
        Check(!PluginTools.Evidence([known], false, true).Contains("已就绪"), "pipe alone");
        Check(!PluginTools.Evidence([known], true, false).Contains("已就绪"), "mapped only");
        Check(PluginTools.Evidence([known], true, true).Contains("已就绪"), "watcher");
        int pid = Environment.ProcessId;
        Check(!PluginTools.HasWatcher(pid), "no pipe before open");
        using (var probe = new System.IO.Pipes.NamedPipeServerStream(
            EngineIpcClient.PipeShortName(pid),
            System.IO.Pipes.PipeDirection.InOut, 1,
            System.IO.Pipes.PipeTransmissionMode.Byte,
            System.IO.Pipes.PipeOptions.Asynchronous))
        {
            var waitTask = probe.WaitForConnectionAsync();
            Check(PluginTools.HasWatcher(pid) && !waitTask.IsCompleted, "probe must not consume pipe");
        }
        Check(!PluginTools.HasWatcher(pid), "no pipe after close");
        string source = Path.GetFullPath("build/SR_Engine.asi");
        foreach (string dir in new[] { "", "mods", "plugins", "scripts" })
        {
            Directory.CreateDirectory(At(dir));
            foreach (string ext in new[] { ".asi", ".DLL" })
            {
                string path = Path.Combine(dir, "SR_Engine" + ext);
                File.Copy(source, At(path));
                var candidate = PluginTools.ScanPlugins(bin).Single(m => m.IsEngine);
                Check(candidate.Known?.Label == "Current" && candidate.PathName == path, path);
                Blocked(path);
                File.Delete(At(path));
            }
        }
        const string root = "SR_Engine.asi", renamed = @"mods\custom.Dll";
        File.WriteAllText(At(root), "unrecognized");
        Blocked(root);
        File.Delete(At(root));
        File.Copy(source, At(root));
        File.Copy(source, At(renamed));
        Blocked(root, renamed);
        File.Delete(At(root));
        Blocked(renamed);
        File.Delete(At(renamed));

        Directory.CreateDirectory(At(@"mods\backup"));
        File.Copy(source, At(@"mods\backup\SR_Engine.dll"));
        string[] thirdParty = ["PowrProf.DLL", "dinput8.dll.Spotter-Backup", "version.dll", "dinput8.dll", "wintrust.dll", "dxgi.dll", "d3d11.dll",
            "xinput1_3.dll", @"mods\CargoStrap.dll", @"mods\SnowRunnerNativeAutopilot.dll"];
        PluginTools.PluginFile FileAt(string name) => new(name, "test", null);
        var power = FileAt("PowrProf.DLL");
        Check(PluginTools.PowerOnly([power, FileAt("powrprof.ini"), FileAt(@"mods\friend.dll"), FileAt("steam_api64.dll")]), "sole power");
        Check(!PluginTools.PowerOnly([power, FileAt("DINPUT8.DLL")]), "other host");
        Check(!PluginTools.PowerOnly([FileAt(@"plugins\powrprof.dll")]), "subfolder");
        foreach (string path in thirdParty) File.WriteAllText(At(path), "foreign");
        PluginTools.CheckExistingPlugins(bin);
        foreach (string entry in thirdParty.Take(2))
            Check(PluginTools.ScanPlugins(bin).Single(m => m.PathName == entry) is { IsProxy: true, MayShareProxy: true }, entry);
        Check(PluginTools.ScanPlugins(bin).Single(m => m.PathName == thirdParty[^1]).MayShareProxy, "protect proxy");
        foreach (string path in thirdParty) File.Delete(At(path));
    }
}
