using System.IO;
using System.Text.Json;

record Engine(string Build, string Sha256);
record KeyStatus(string Support, int? Occurrences, bool CanEdit, string Presence);
record FileStatus(string State, Dictionary<string, KeyStatus> Keys);
record Compatibility(string DirectoryPath, string EngineState, string? Build, string? Sha256,
                     bool ReadOnly, Dictionary<string, FileStatus> Files, ConfigLayout Layout,
                     string? VersionNotice = null)
{
    // Version gate only. A later reader must still validate tokens, rules and file identity.
    public static Compatibility Inspect(string folder) => Inspect(folder, Catalog.Load(), new());

    public static Compatibility Inspect(string folder, Catalog catalog, Dictionary<string, IniSnapshot> snapshots, ConfigCopy? copy = null)
    {
        string root = Path.GetFullPath(folder);
        if (!Directory.Exists(root)) throw new DirectoryNotFoundException(root);
        var layout = copy?.Layout() ?? PluginTools.ResolveConfig(root);
        if (layout.Root != root) throw new IOException(T("副本目录不一致"));
        string state = layout.State;
        var declaration = state == "Current" && layout.Hash != null
            ? EngineContract.Read(Path.Combine(root, layout.EnginePath), layout.Hash) : null;
        bool current = catalog.Contract.Accepts(declaration);
        string? versionNotice = state switch
        {
            "Withdrawn" => T("当前引擎已撤回：仍可编辑并保存个人 INI，恢复引擎后生效。"),
            "Current" when !current => T("当前引擎接口或字段声明与前端不完全一致：仍允许编辑个人 INI，保存后请核对插件兼容性。"),
            "Current" => null,
            _ => T("未识别完全匹配的引擎版本：仍允许编辑个人 INI，保存后请核对兼容性。")
        };
        var files = new Dictionary<string, FileStatus>();
        foreach (var schema in catalog.Files.Values)
        {
            string name = schema.Name;
            snapshots[name] = layout.Ini[name].Error is string error ? new IniSnapshot(error, layout.Ini[name].Missing) :
                new IniSnapshot(layout.Target(name), schema);
            files[name] = InspectFile(snapshots[name], schema, current,
                key => declaration == null || catalog.Contract.Supports(declaration, name, key));
        }
        bool anyEditable = files.Values.Any(f => f.State == "Present" && f.Keys.Values.Any(k => k.CanEdit));
        return new(root, state, declaration?.Build, layout.Hash, !anyEditable, files, layout, versionNotice);
    }

    static FileStatus InspectFile(IniSnapshot snapshot, Schema schema, bool current, Func<string, bool> supports)
    {
        var comparer = StringComparer.OrdinalIgnoreCase;
        var counts = snapshot.Entries.ToDictionary(p => p.Key, p => p.Value.Count, comparer);
        string state = snapshot.State;
        var keys = new Dictionary<string, KeyStatus>(comparer);
        foreach (string key in schema.Fields.Keys)
        {
            int? n = state == "Present" ? counts.GetValueOrDefault(key) : null;
            bool known = supports(key);
            keys.Add(key, new(known ? "Supported" : "Unknown", n, state == "Present",
                n switch { null => state == "Missing" ? "MissingFile" : "Unreadable",
                           0 => "MissingKey", 1 => "Present", _ => "Duplicate" }));
        }
        foreach (var (key, count) in counts)
        {
            keys.TryAdd(key, new(current ? "Unlisted" : "Unknown", count, false, count == 1 ? "Present" : "Duplicate"));
        }
        return new(state, keys);
    }

    public static int Export(string folder, string destination)
    {
        try
        {
            if (Path.GetFileName(destination).Contains(':') ||
                !string.Equals(Path.GetExtension(destination), ".json", StringComparison.OrdinalIgnoreCase))
                return 2;
            var report = Inspect(folder);
            using var stream = File.Open(destination, FileMode.CreateNew, FileAccess.Write);
            JsonSerializer.Serialize(stream, report, new JsonSerializerOptions { WriteIndented = true });
            return 0;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException
                                    or NotSupportedException) { return 1; }
    }
}
