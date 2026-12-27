using System.Text.Json;
using System.Text.RegularExpressions;
using System.IO;

internal static partial class PluginTools
{
    static readonly string[] PluginFolders = ["", "plugins", "scripts", "mods"];
    internal static void ValidateHost(string bin, string relative)
    {
        string dir = bin;
        foreach (string part in relative.Split('\\'))
        {
            if (!Regex.IsMatch(part, @"^[\p{L}\p{N}_-][\p{L}\p{N}_. -]*\z") ||
                Regex.IsMatch(part, @"[. ]\z|backup|备份|^(SR_Logs|SR_Plugin)$|^(con|prn|aux|nul|com\d|lpt\d)(\.|$)", RegexOptions.IgnoreCase))
                throw new IOException("请选择 Bin 内现有托管子目录，不能选备份、日志或特殊路径 " + relative);
            dir = Path.Combine(dir, part);
            NoLink(dir);
            if (!Directory.Exists(dir)) throw new IOException("目录不存在 " + dir);
        }
        if (dir.Length + 16 >= 260) throw new IOException("托管路径过长 " + dir);
    }


    const string SpotterBackup = "dinput8.dll.spotter-backup";
    const string PowerProxy = "powrprof.dll";
    static readonly string[] ProxyNames = [Proxy, "version.dll", "dinput8.dll", "hid.dll", "iphlpapi.dll", "wintrust.dll",
        "dxgi.dll", "d3d11.dll", "xinput1_3.dll", PowerProxy, SpotterBackup];

    // File identity and possible loading roles are independent. An engine can even be
    // misnamed as a proxy. Never load a file to identify it.
    internal sealed record InstallIdentity(string Label, string Build);
    internal sealed record PluginFile(string PathName, string Hash, InstallIdentity? Known, string? Standalone = null, string? Blocked = null, bool Declared = false)
    {
        string Name => Path.GetFileName(PathName);
        bool InRoot => Names.Equals(PathName, Name);
        public bool IsAsi => Names.Equals(Path.GetExtension(Name), ".asi");
        public bool IsProxy => InRoot && ProxyNames.Contains(Name, Names);
        public bool IsLegacy => Standalone != null || Legacy.Contains(Path.ChangeExtension(Name, ".asi"), Names);
        public bool IsEngine => Declared || Blocked == EngineName || Known != null || Names.Equals(Path.ChangeExtension(Name, ".asi"), EngineName);
        public bool MayShareProxy => !Names.Equals(PathName, EngineName) &&
            (!InRoot || IsAsi || IsEngine || IsLegacy || Names.Equals(Name, PowerProxy) || Names.Equals(Name, SpotterBackup));

        public string? BlockReason => Blocked != null ? $"加载冲突 · {Blocked}，保留原件" : IsEngine ? Known == null ? "引擎候选身份未知"
            : IsProxy || IsLegacy ? "引擎与入口或独立模块身份冲突" : null
            : Standalone != null ? $"已识别独立模块 {Standalone}" : IsLegacy ? "旧独立模块候选" : null;
    }

    // Same roots and direct loader subdirectories as the first-install census.
    static IEnumerable<string> UninstallCandidates(string bin, string home)
    {
        var roots = LoaderFolders(bin,home,false);
        foreach (string folder in roots)
        {
            string dir = Path.Combine(bin, folder);
            if (!LayoutItem(dir, true)) continue;
            foreach (string path in Directory.EnumerateFiles(dir))
            {
                string name = Path.GetFileName(path);
                if (folder.Length == 0)
                {
                    string ext = Path.GetExtension(name).ToLowerInvariant();
                    if (ext is not (".asi" or ".dll" or ".ini" or ".cxx" or ".lua" or ".cs" or ".bak") &&
                        !name.Contains(".dll.", StringComparison.OrdinalIgnoreCase) &&
                        !name.Contains(".asi.", StringComparison.OrdinalIgnoreCase)) continue;
                }
                if (Names.Equals(folder, home) && (Names.Equals(name, "SRConfig.exe") || Names.Equals(name, "README.txt"))) continue;
                yield return Path.GetRelativePath(bin, path);
            }
        }
    }

    internal static PluginFile Identify(Catalog catalog, string path, string hash)
    {
        bool current = Names.Equals(hash, catalog.Current.Sha256);
        string? blocked = current ? null : catalog.Blocked.GetValueOrDefault(hash);
        return new(path, hash, current ? new("Current", catalog.Current.Build) : null,
            catalog.Standalone.GetValueOrDefault(hash) ?? (Legacy.Contains(blocked, Names) ? blocked : null),
            blocked);
    }

    internal static PluginFile[] ScanPlugins(string bin, string? additional = null, bool inspectOnly = false, bool dedicated = false, string data = PluginLayout.Home)
    {
        var catalog = Catalog.Load();
        var result = new List<PluginFile>();
        bool preview = dedicated && inspectOnly;
        var roots = dedicated ? LoaderFolders(bin,data,preview) : PluginFolders.ToHashSet(Names);
        if (additional is { Length: > 0 } && !(dedicated && Names.Equals(additional, data)))
        {
            ValidateHost(bin, additional);
            roots.Add(additional);
        }
        foreach (string folder in roots)
        {
            string dir = Path.Combine(bin, folder);
            try { NoLink(dir); }
            catch (FileNotFoundException) when (folder.Length != 0) { continue; }
            catch (DirectoryNotFoundException) when (folder.Length != 0) { continue; }
            foreach (string path in Directory.EnumerateFileSystemEntries(dir))
            {
                string ext = Path.GetExtension(path);
                if (!Names.Equals(ext, ".asi") && !Names.Equals(ext, ".dll") &&
                    (folder.Length != 0 || !Names.Equals(Path.GetFileName(path), SpotterBackup))) continue;
                string relative=Path.GetRelativePath(bin,path);
                string normalized=Path.ChangeExtension(Path.GetFileName(path),".asi");
                bool required=Names.Equals(normalized,EngineName) || Legacy.Contains(normalized,Names);
                if (required && !LayoutItem(path,false)) throw new IOException("候选已变化，请重新检查 "+path);
                bool declared=false;
                try {
                    NoLink(path);
                    if ((File.GetAttributes(path) & FileAttributes.Directory)!=0) continue;
                    if (!required) declared=EngineContract.Candidate(path);
                    string hash = Digest(path);
                    var file=Identify(catalog,relative,hash);
                    result.Add(!file.IsEngine && declared
                        ? file with { Declared=true } : file);
                } catch (Exception e) when (preview && !required && !declared &&
                    e is IOException or UnauthorizedAccessException) {
                    // Unreadable unrelated images cannot establish a second engine or authorize maintenance.
                }
            }
        }
        return result.OrderBy(m => m.PathName, Names).ToArray();
    }

    // Include loader configurations and the immediate subdirectories scanned by common hosts.
    // Keep loader configuration files out of the configuration reader and uninstall ownership list.
    internal static PluginFile[] InstallInventory(string bin,string home)
    {
        var files=ScanPlugins(bin,dedicated:true,data:home).ToList();
        var known=files.Select(f=>f.PathName).ToHashSet(Names);
        var catalog=Catalog.Load();
        foreach (var folder in PluginFolders.Append("update")) {
            string dir=Path.Combine(bin,folder);
            if (!LayoutItem(dir,true)) continue;
            var dirs=new List<string>{dir};
            if (folder is "plugins" or "scripts" or "update")
                dirs.AddRange(Directory.EnumerateDirectories(dir));
            foreach (var sub in dirs) {
                NoLink(sub);
                foreach (var path in Directory.EnumerateFiles(sub)) {
                    string rel=Path.GetRelativePath(bin,path);
                    if (known.Contains(rel)) continue;
                    string name=Path.GetFileName(path).ToLowerInvariant();
                    if (folder!="update" && Path.GetExtension(name) is not (".asi" or ".dll" or ".cxx") &&
                        name is not ("powrprof.ini" or "dinput8.ini" or "global.ini" or "winmm.ini" or "version.ini")) continue;
                    NoLink(path);
                    files.Add(Identify(catalog,rel,Digest(path)));
                }
            }
        }
        return files.OrderBy(f=>f.PathName,Names).ToArray();
    }

    static bool HostRisk(PluginFile file) => file.IsProxy || file.IsAsi || file.IsEngine || file.IsLegacy ||
        !Names.Equals(Path.GetFileName(file.PathName),file.PathName) ||
        !Names.Equals(Path.GetExtension(file.PathName),".dll") ||
        System.Text.RegularExpressions.Regex.IsMatch(file.PathName,
            @"^(d3d9|d3d10|d3d12|dsound|wininet|winhttp|binkw64|bink2w64|xinput.*|openal32|x3daudio1_7|xapofx1_5|dbghelp|cryptbase|msacm32|winspool|hid|xidi\.64)\.dll$",
            System.Text.RegularExpressions.RegexOptions.IgnoreCase);

    internal const string PowerWarning = "暂不使用 powrprof.dll，系统可能先加载同名库。保留原件，请核对其他可用宿主后重试。";

    internal static bool PowerOnly(PluginFile[] files) =>
        files.Any(f => Names.Equals(f.PathName, PowerProxy)) &&
        !files.Any(f => !Names.Equals(f.PathName, PowerProxy) && Names.Equals(Path.GetFileName(f.PathName), f.PathName) &&
            Names.Equals(Path.GetExtension(f.PathName), ".dll") && HostRisk(f));

    internal static string[] FreeCoexistProxies(string bin)
    {
        var free = new List<string>();
        foreach (string slot in new[] { "version", "hid", "iphlpapi", "dinput8" })
        {
            string path = Path.Combine(bin, slot + ".dll");
            if (!Path.Exists(path)) free.Add(slot);
        }
        return free.ToArray();
    }

    internal static InstallChoice ResolveTrialNoHitChoice(string bin, InstallChoice selected)
    {
        if (selected.Entry != "Auto") return selected;
        string[] freeSlots = FreeCoexistProxies(bin);
        return freeSlots.Length > 0 ? new(freeSlots[0]) : selected;
    }

    internal static bool NeedsHostChoice(string bin) => InstallInventory(bin,PluginLayout.Home).Any(HostRisk);

    static string LastLoaded(string bin, PluginLayout layout)
    {
        try {
            string session=LastAttempt(bin,layout);
            string logs=Path.Combine(bin,layout.Logs);
            string latest=Path.Combine(logs,"latest");
            string file=Path.Combine(latest,"plugin_conflicts.jsonl");
            if (session!="" && LayoutItem(logs,true) && LayoutItem(latest,true) && LayoutItem(file,false) &&
                new FileInfo(file).Length<=4194304) {
                using var stream = OpenReadShared(file);
                using var reader = new StreamReader(stream);
                using var first=System.Text.Json.JsonDocument.Parse(reader.ReadLine() ?? "");
                string? build=first.RootElement.GetProperty("build").GetString();
                if (!string.IsNullOrWhiteSpace(build) &&
                    Response(bin,layout,session,build).StartsWith("引擎已响应 · ",StringComparison.Ordinal))
                    return build+" · "+layout.Engine+" · "+session;
            }
        } catch (Exception e) when (e is IOException or UnauthorizedAccessException or System.Text.Json.JsonException
            or InvalidOperationException or KeyNotFoundException or FormatException or OverflowException) { }
        return "尚未验证";
    }

    internal static string Inspect(string folder)
    {
        string bin = Bin(folder);
        return ResolveConfig(bin).Description;
    }
}
