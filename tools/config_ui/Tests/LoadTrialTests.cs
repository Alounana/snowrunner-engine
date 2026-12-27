#if DEBUG
using System.Diagnostics;
using System.IO;
using Trial = PluginTools.LoadTrial;

static class LoadTrialTests
{
    [System.Runtime.InteropServices.DllImport("kernel32.dll", CharSet = System.Runtime.InteropServices.CharSet.Unicode)]
    static extern bool CreateHardLink(string path, string original, IntPtr reserved);

    // Synthetic game, compiled from this literal. Load only the test's own newly placed files.
    const string Host = "#include <windows.h>\n#include <stdio.h>\n" + """
        int wmain(int argc, wchar_t **argv) {
            for (int i=1; i<argc; i++) if (!LoadLibraryW(argv[i])) return 2;
            puts("ready");
            fflush(stdout);
            return getchar() == 'x' ? 0 : 1;
        }
        """;

    static void Check(bool ok, string message)
    {
        if (!ok) throw new InvalidOperationException(message);
    }

    static void Reject(Action action)
    {
        try { action(); } catch (IOException) { return; }
        throw new InvalidOperationException("Unexpected trial success");
    }

    public static void Run(string root, string? archive)
    {
        var bin = Directory.CreateDirectory(Path.Combine(root, "试加载", Guid.NewGuid().ToString("N"))).FullName;
        string exe = Path.Combine(bin, "SnowRunner.exe");
        Check(PluginTools.GamePath(bin, bin + @"\.\SnowRunner.exe"), "Steam dot component");
        Check(!PluginTools.GamePath(bin, bin + @"\other\SnowRunner.exe"), "wrong game directory");
        Check(!PluginTools.GamePath(bin, bin + @"\other\..\SnowRunner.exe"), "traversal");
        using (var self = Process.GetCurrentProcess())
        {
            string? image = PluginTools.ProcessImagePath(self);
            Check(image != null && string.Equals(image, Environment.ProcessPath, StringComparison.OrdinalIgnoreCase),
                "query process image path");
            Check(GameProcessLocator.IsSameSession(self, self.SessionId), "same session probe works");
        }
        string source = Path.Combine(bin, "host.c");
        File.WriteAllText(source, Host);
        var compile = new ProcessStartInfo(Path.GetFullPath("build/zig/zig-x86_64-windows-0.14.1/zig.exe")) {
            UseShellExecute = false, CreateNoWindow = true,
            ArgumentList = { "cc", source, "-municode", "-o", exe }
        };
        compile.Environment["ZIG_GLOBAL_CACHE_DIR"] = Path.GetFullPath("build/zglobal");
        compile.Environment["ZIG_LOCAL_CACHE_DIR"] = Path.GetFullPath("build/zcache");
        using var compiler = Process.Start(compile)!;
        Check(compiler.WaitForExit(60000) && compiler.ExitCode == 0, "compile trial host");
        string package = Path.Combine(Path.GetDirectoryName(bin)!, "包-" + Guid.NewGuid().ToString("N"));
        if (archive != null)
        {
            System.IO.Compression.ZipFile.ExtractToDirectory(archive, package);
            string manifest = Path.Combine(package, "RELEASE_MANIFEST.json");
            var data = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(manifest))!;
            data["steam_exe_sha256"] = PluginTools.Digest(exe);
            File.WriteAllText(manifest, data.ToJsonString());
            File.WriteAllText(Path.Combine(bin, "steam_api64.dll"), "");
        }
        Trial.PrepareFolders(bin);
        PluginTools.InstallPlan Preview(PluginTools.InstallChoice choice) =>
            PluginTools.PreviewInstall(bin, package, choice).GetAwaiter().GetResult();
        var before = archive == null ? null : Preview(new("HostedRoot"));
        string[] Files() => Directory.GetFiles(bin, "SR_Probe_*", SearchOption.AllDirectories);
        using (var trial = new Trial(bin)) Reject(trial.Observe);
        Check(Trial.Pending(bin), "lost recovery");
        string changed = Files().First();
        File.AppendAllText(changed, "changed");
        Reject(() => Trial.Cleanup(bin));
        Check(File.Exists(changed) && Trial.Pending(bin), "removed changed probe");
        File.Delete(changed);
        Trial.Cleanup(bin);
        Check(!Trial.Pending(bin) && Files().Length == 0, "recovery");
        string inner = Path.Combine(bin, @"plugins\SR_Plugin");
        Directory.CreateDirectory(inner);
        Reject(() => new Trial(bin).Dispose());
        Check(Directory.Exists(inner) && !Trial.Pending(bin), "pre-existing home");
        Directory.Delete(inner);
        using (new Trial(bin)) { }
        string probe = Directory.GetFiles(inner).Single();
        string saved = Path.Combine(bin, "saved.bin");
        Check(CreateHardLink(saved, probe, IntPtr.Zero), "hard link");
        Reject(() => Trial.Cleanup(bin));
        Check(File.Exists(saved) && File.Exists(probe), "hard link removed");
        File.Delete(saved);
        // #36: Replacing probe with identical bytes (new FileId / disk move) is now allowed to clean up by SHA-256.
        File.Move(probe, saved);
        File.Copy(saved, probe);
        File.Delete(saved);
        Trial.Cleanup(bin);
        Check(!Trial.Pending(bin) && Files().Length == 0, "cleanup succeeds after probe FileId change");

        using (new Trial(bin)) { }
        probe = Directory.GetFiles(inner).Single();
        Directory.Move(inner, inner + ".old");
        using (var link = Process.Start(new ProcessStartInfo("cmd.exe") {
            UseShellExecute = false, CreateNoWindow = true, ArgumentList = { "/c", "mklink", "/J", inner, inner + ".old" }
        })!) Check(link.WaitForExit(5000) && link.ExitCode == 0, "junction");
        Reject(() => Trial.Cleanup(bin));
        Check(File.Exists(probe), "junction followed");
        Directory.Delete(inner);
        Directory.CreateDirectory(inner);
        // #36: Empty recreated inner directory (new DirectoryId) cleans up cleanly while old directory is untouched.
        Trial.Cleanup(bin);
        Check(!Trial.Pending(bin) && !Directory.Exists(inner), "cleanup succeeds after empty dir DirectoryId change");
        Directory.Delete(inner + ".old", true);

        using (new Trial(bin)) { }
        string keep = Path.Combine(inner, "keep");
        File.WriteAllText(keep, "test");
        Reject(() => Trial.Cleanup(bin));
        Check(File.Exists(keep) && Trial.Pending(bin), "unexpected file");
        File.Delete(keep);
        Trial.Cleanup(bin);
        using (new Trial(bin)) { }
        string journal = Path.Combine(bin, ".sr-trial.json");
        // #36: Simulate moved Bin path + missing Created + upgraded tool hash -> Cleanup still succeeds by recorded hash!
        var migrated = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(journal))!;
        migrated["Bin"] = @"Z:\Moved\SnowRunner\Sources\Bin";
        migrated.AsObject().Remove("Created");
        File.WriteAllText(journal, migrated.ToJsonString());
        Trial.Cleanup(bin);
        Check(!Trial.Pending(bin) && Files().Length == 0, "moved bin & legacy journal cleaned");

        // #36: Corrupted .sr-trial.json rejects standard Cleanup but ForceCleanup clears remnants safely.
        using (new Trial(bin)) { }
        string userFile = Path.Combine(bin, "user_keep.txt");
        File.WriteAllText(userFile, "keep");
        File.WriteAllText(journal, "{corrupted-json");
        Reject(() => Trial.Cleanup(bin));
        string forcedMsg = Trial.ForceCleanup(bin);
        Check(forcedMsg.Contains("已强制清理") && !Trial.Pending(bin) && Files().Length == 0 && File.Exists(userFile),
            "force cleanup clears corrupted trial and keeps user files");
        File.Delete(userFile);
        foreach (var (slots, mode, folder) in new[] {
            ("ABCDEFGH", "NestedAsi", "plugins"), ("BF", "NestedAsi", "scripts"),
            ("BG", "NestedDll", "mods"), ("BH", "NestedRoot", ""),
            ("ABCD", "HostedAsi", "plugins"), ("ACD", "HostedAsi", "scripts"),
            ("AD", "HostedDll", "mods"), ("A", "HostedRoot", ""), ("", "Auto", ""), ("fail", "", "")
        })
        {
            using var trial = new Trial(bin);
            var files = Files();
            Check(files.Length == 8, "incomplete trial");
            var info = new ProcessStartInfo(exe) { WorkingDirectory = bin, UseShellExecute = false,
                CreateNoWindow = true, RedirectStandardInput = true, RedirectStandardOutput = true };
            foreach (var slot in slots == "fail" ? "B" : slots)
                info.ArgumentList.Add(files.Single(p => Path.GetFileName(p).StartsWith($"SR_Probe_{slot}_")));
            using var host = Process.Start(info)!;
            try
            {
                Check(host.StandardOutput.ReadLine() == "ready", "host load");
                Reject(() => Trial.Cleanup(bin));
                trial.Observe();
            }
            finally
            {
                if (!host.HasExited) host.StandardInput.WriteLine(slots == "fail" ? "f" : "x");
                Check(host.WaitForExit(5000), "host timeout");
            }
            if (slots == "fail")
            {
                Reject(() => trial.Finish());
                trial.Dispose();
                Trial.Cleanup(bin);
            }
            else {
                var choice = trial.Finish();
                Check(choice == new PluginTools.InstallChoice(mode, folder), "priority " + slots);
                Check(choice.Data == Path.Combine(folder, "SR_Plugin"), "home " + slots);
                Check(choice.Engine == Path.Combine(mode == "Auto" || slots.Any("EFGH".Contains) ? choice.Data : folder,
                    folder == "mods" ? "SR_Engine.dll" : "SR_Engine.asi"), "engine " + slots);
            }
            Check(!Directory.EnumerateDirectories(bin, "SR_Plugin", SearchOption.AllDirectories).Any(), "home residue");
            Check(!Trial.Pending(bin) && Files().Length == 0, "cleanup " + slots);
        }
        if (before == null) return;
        var plan = Preview(new("HostedAsi", "plugins"));
        Check(Trial.EnvironmentKey(before) == Trial.EnvironmentKey(plan), "trial changed environment");
        string foreign = Path.Combine(bin, "global.ini");
        File.WriteAllText(foreign, "changed");
        Check(Trial.EnvironmentKey(before) != Trial.EnvironmentKey(Preview(plan.Choice)), "missed changed host");
        Reject(() => PluginTools.Install(plan).GetAwaiter().GetResult());
        File.Delete(foreign);
        PluginTools.Install(Preview(plan.Choice)).GetAwaiter().GetResult();
        Check(PluginTools.ResolveLayout(bin).Engine == @"plugins\SR_Engine.asi", "wrong installation");
        Check(!File.Exists(Path.Combine(bin, "version.dll")), "second loader");
        Check(PluginTools.Diagnose(bin).Summary.Contains("已安装"), "hosted diagnosis");
        string layout = Path.Combine(bin, "plugins", PluginLayout.RecordPath);
        var receipt = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(layout))!;
        receipt["proxy_entry"] = new System.Text.Json.Nodes.JsonObject();
        File.WriteAllText(layout, receipt.ToJsonString());
        Check(PluginTools.Diagnose(bin).Summary.Contains("暂停"), "development receipt");
        receipt["proxy_entry"]!["unexpected"] = true;
        File.WriteAllText(layout, receipt.ToJsonString());
        Check(PluginTools.Diagnose(bin).Summary.Contains("暂停"), "invalid receipt");
    }
}
#endif
