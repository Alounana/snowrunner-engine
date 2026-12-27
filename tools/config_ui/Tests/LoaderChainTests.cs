#if DEBUG
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text.Json.Nodes;
using Trial = PluginTools.LoadTrial;
using Choice = PluginTools.InstallChoice;

// Offline only. Compile a synthetic EXE; never run an executable from the package or reference folders.
static class LoaderChainTests
{
    const string Version = "version.dll", Input = "dinput8.dll", Power = "powrprof.dll";
    const string Bundled = "BADC560E509EB3DC416B9C0AA9D17541AB297FB38D2FDFAE52D9699D8C8AED1B";
    const string Strap = "50613FA986C38BAE71C6E0D22F95EB29668F272F290B14B22C0AA7F7906DED21";
    const string Tire = "F62D28271D9EEB91E70CBF61C4DAD1D25269D48E2FA55E5F9B158DBEAEB6DCEC";
    record Sample(string Name, string Entry, string? Source, string? Hash, string Expected, bool Neighbor = false);
    const string Plugins = @"plugins\SR_Plugin\SR_Engine.asi", Mods = @"mods\SR_Engine.dll";
    static IEnumerable<Sample> Cases(string package)
    {
        _ = package;
        yield return new("own", Version, null, null, @"SR_Plugin\SR_Engine.asi");
        yield return new("ual974", Input, "build/ual974-test.bin",
            "031A3E5576D91DCE1E438D36B9A3D462C7334AB4791990A8FF1E3DDC0E132DAF", Plugins);
        string Ref(string path) => Path.GetFullPath(Path.Combine("../参考资料", path));
        yield return new("next", Version, Ref("Next-Gen-Gameplay-0.19.1/version.dll"),
            "0F1BD80B5E30B6995D642B09EBC0401C5E0DCB47573680AEED01BF4540452DBA", "SR_Engine.asi");
        yield return new("smt", Input, Ref("SMT.v1.5/dinput8.dll"),
            "66FD34B4F7944C1EF3E67A1B4C5D4973109405F824971CBE19372BB9C9AC6535", Plugins);
        yield return new("spotter", Input, Ref("spotter-modio-097-1tuf/Manual install/dinput8.dll"),
            "69837348C3F33CFAF002EF47BC93BDA5878275AA2F5936C65BB7278288251E36", @"plugins\SR_Engine.asi");
        foreach (var (name, folder, hash) in new[] { ("strap", "cargostrap_v14115-bob3", Strap), ("tire", "tirecoefs_v1310-pcq3", Tire) })
            foreach (string entry in new[] { Version, Power })
                foreach (bool neighbor in new[] { false, true })
                    yield return new(name + "-" + entry + (neighbor ? "-pair" : ""), entry,
                        Ref(folder + "/version.dll"), hash, neighbor ? Mods : Plugins, neighbor);
    }

    static void Check(bool ok, string message)
    {
        if (!ok) throw new IOException(message);
    }

    static void Compile(string root, string entry)
    {
        var info = new ProcessStartInfo(Path.GetFullPath("build/zig/zig-x86_64-windows-0.14.1/zig.exe")) {
            WorkingDirectory = root, UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true,
            ArgumentList = { "cc", "host.c", "-o", entry + ".exe" }
        };
        info.Environment["ZIG_GLOBAL_CACHE_DIR"] = Path.GetFullPath("build/zglobal");
        info.Environment["ZIG_LOCAL_CACHE_DIR"] = Path.GetFullPath("build/zcache");
        foreach (string arg in entry switch {
            Power => new[] { "-DPOWER", "-lpowrprof" }, Input => new[] { "-DCHAIN_DINPUT", "-ldinput8", "-ldxguid" },
            _ => new[] { "-lversion" }
        }) info.ArgumentList.Add(arg);
        using var compiler = Process.Start(info)!;
        var errors = compiler.StandardError.ReadToEndAsync();
        if (!compiler.WaitForExit(60000)) { compiler.Kill(); throw new TimeoutException(entry); }
        Check(compiler.ExitCode == 0, entry + errors.Result);
    }

    static void Launch(string bin, Action<Process,string[]> inspect)
    {
        using var p = Process.Start(new ProcessStartInfo(Path.Combine(bin, "SnowRunner.exe")) {
            WorkingDirectory = bin, UseShellExecute = false, CreateNoWindow = true,
            RedirectStandardInput = true, RedirectStandardOutput = true
        })!;
        try
        {
            var line = p.StandardOutput.ReadLineAsync();
            Check(line.Wait(15000) && line.Result == "ready", "startup failed");
            inspect(p, p.Modules.Cast<ProcessModule>().Select(m => PluginTools.ModulePath(m.FileName)).ToArray());
        }
        finally
        {
            if (!p.HasExited) p.StandardInput.WriteLine("x");
            if (!p.WaitForExit(5000)) { p.Kill(); p.WaitForExit(); }
            Check(p.ExitCode == 0, $"host exit {p.ExitCode:X8}");
        }
    }

    static void Exercise(string root, string package, Sample sample, Action<string> log)
    {
        string bin = Directory.CreateDirectory(Path.Combine(root, sample.Name, "Sources", "Bin")).FullName;
        string At(string path) => Path.Combine(bin, path);
        File.Copy(Path.Combine(root, sample.Entry + ".exe"), At("SnowRunner.exe"));
        File.WriteAllText(At("steam_api64.dll"), "");
        string manifest = Path.Combine(package, "RELEASE_MANIFEST.json");
        var data = JsonNode.Parse(File.ReadAllText(manifest))!;
        data["steam_exe_sha256"] = PluginTools.Digest(At("SnowRunner.exe"));
        File.WriteAllText(manifest, data.ToJsonString());
        if (sample.Source != null)
        {
            byte[] bytes = File.ReadAllBytes(sample.Source);
            Check(Convert.ToHexString(SHA256.HashData(bytes)) == sample.Hash, "unrecognized sample");
            File.WriteAllBytes(At(sample.Entry), bytes);
        }
        if (sample.Neighbor)
        {
            using var marker = typeof(Trial).Assembly.GetManifestResourceStream("load_marker.dll")!;
            using var neighbor = File.Create(At(Input));
            marker.CopyTo(neighbor);
        }
        PluginTools.InstallPlan Preview(Choice c) => PluginTools.PreviewInstall(bin, package, c).GetAwaiter().GetResult();
        Trial.PrepareFolders(bin);
        if (sample.Entry == Power && !sample.Neighbor)
        {
            try { Preview(new("HostedRoot")); }
            catch (IOException ex) when (ex.Message.Contains(Power)) {
                Check(!Trial.Pending(bin) && PluginTools.Digest(At(Power)) == sample.Hash, "power changed");
                return;
            }
            throw new IOException("accepted powrprof as sole host");
        }
        var before = Preview(new("HostedRoot"));
        using var trial = new Trial(bin);
        Launch(bin, (_, paths) => {
            Check(paths.Contains(At(sample.Entry), StringComparer.OrdinalIgnoreCase) == (sample.Source != null), "wrong trial host");
            trial.Observe();
            log(trial.Observation);
            string expected = sample.Name switch {
                "own" => "", "next" => "A", "smt" or "ual974" => "ABCEF",
                "spotter" => "ABCD", _ => sample.Neighbor ? "D" : "ABCDEF"
            };
            const string prefix = "SR_Probe_";
            var hits = paths.Select(Path.GetFileName).Where(s => s!.StartsWith(prefix, StringComparison.Ordinal))
                .Select(s => s![prefix.Length]).Order().ToArray();
            Check(new string(hits) == expected, "unexpected probe set " + new string(hits));
        });
        if (sample.Entry == Power)
        {
            try { trial.Finish(); }
            catch (IOException ex) when (ex.Message.Contains(Power)) {
                Check(!Trial.Pending(bin) && !Directory.EnumerateFiles(bin, "SR_Probe_*", SearchOption.AllDirectories).Any(), "power residue");
                return;
            }
            throw new IOException("attributed probe hits to a mixed powrprof chain");
        }
        var choice = trial.Finish();
        Check(!Trial.Pending(bin) && !Directory.EnumerateFiles(bin, "SR_Probe_*", SearchOption.AllDirectories).Any(), "trial residue");
        Check((choice.Entry == "Auto") == (sample.Source == null), "wrong host decision");
        var plan = Preview(choice);
        Check(Trial.EnvironmentKey(before) == Trial.EnvironmentKey(plan), "changed trial environment");
        PluginTools.Install(plan).GetAwaiter().GetResult();
        Check(PluginTools.ResolveLayout(bin).Engine == sample.Expected, "wrong target");
        Check(Directory.GetFiles(bin, "SR_Engine.*", SearchOption.AllDirectories).Single() == At(sample.Expected), "extra engine");
        foreach (string entry in new[] { Input, Version, Power, "winmm.dll" })
            Check(File.Exists(At(entry)) == (sample.Entry == entry || (sample.Neighbor && entry == Input)), "unexpected entry " + entry);
        string home = PluginTools.ResolveLayout(bin).Data;
        var saved = new Dictionary<string, string>();
        for (int round = 1; round <= 2; round++)
        {
            Launch(bin, (p, paths) => {
                Check(paths.Contains(At(sample.Entry), StringComparer.OrdinalIgnoreCase), "missing host");
                var engines = paths.Where(x => Path.GetFileNameWithoutExtension(x).Equals("SR_Engine", StringComparison.OrdinalIgnoreCase));
                Check(engines.Single() == At(sample.Expected), "wrong mapping");
                var diagnosis = PluginTools.Diagnose(bin);
                Check(diagnosis.Summary.Contains("路径已映射"), diagnosis.Summary + diagnosis.Detail);
                log($"start {round} PID {p.Id} {sample.Expected} watcher={PluginTools.HasWatcher(p.Id)}");
            });
            foreach (var ini in new[] { "SR_Coop.ini", "SR_Tweaks.ini", "240Hz.ini" })
            {
                string path = At(home + "/Config/" + ini);
                Check(File.Exists(path) && !File.Exists(At(ini)), "wrong config " + ini);
                if (round == 1)
                {
                    File.AppendAllText(path, "\r\n; user comment " + sample.Name + "\r\n");
                    saved[ini] = PluginTools.Digest(path);
                }
                else Check(PluginTools.Digest(path) == saved[ini], "config changed " + ini);
            }
            Check(Directory.Exists(At(home + "/Logs/latest")) && !Directory.Exists(At("SR_Logs")), "wrong logs");
            if (round == 2) Check(Directory.Exists(At(home + "/Logs/prev")), "no rotation");
            if (sample.Source != null) Check(PluginTools.Digest(At(sample.Entry)) == sample.Hash, "host changed");
        }
    }

    internal static void Run(string archive)
    {
        string root = Directory.CreateDirectory(Path.GetFullPath("build/chain-" + Guid.NewGuid().ToString("N"))).FullName;
        void Log(string text) => File.AppendAllText(Path.Combine(root, "result.txt"), text + "\n");
        try
        {
            var package = Path.Combine(root, "package");
            ZipFile.ExtractToDirectory(archive, package);
            Check(PluginTools.Digest(Path.Combine(package, "SR_Engine.asi")) == PluginTools.Digest(Path.Combine("build", "SR_Engine.asi")), "SR_Engine.asi");
            Check(PluginTools.Digest(Path.Combine(package, "proxies/version.dll")) == PluginTools.Digest(Path.Combine("build", "winmm.dll")), "proxies/version.dll");
            Check(PluginTools.Digest(Path.Combine(package, "proxies/hid.dll")) == PluginTools.Digest(Path.Combine("build/candidates", "hid.dll")), "proxies/hid.dll");
            Check(PluginTools.Digest(Path.Combine(package, "proxies/iphlpapi.dll")) == PluginTools.Digest(Path.Combine("build/candidates", "iphlpapi.dll")), "proxies/iphlpapi.dll");
            File.Copy("tools/config_ui/Tests/loader_chain_host.c", Path.Combine(root, "host.c"));
            foreach (var entry in new[] { Version, Power, Input }) Compile(root, entry);
            foreach (var sample in Cases(package))
            {
                Log(sample.Name);
                try { Exercise(root, package, sample, Log); Log("PASS"); }
                catch (Exception ex) { Log(ex.ToString()); Environment.ExitCode = 1; }
            }
        }
        catch (Exception ex) { Log(ex.ToString()); Environment.ExitCode = 1; }
    }
}
#endif
