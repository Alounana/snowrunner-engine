using System.IO;
using System.Globalization;
using System.Text.Json;

internal static partial class PluginTools
{
    internal static string ExportIni(string folder, string? destination = null, string? only = null, ConfigCopy? copy = null)
    {
        string bin = TargetRoot(folder, copy);
        // External copies never need a writable installation or a lock file in Bin.
        var store = destination == null ? new SaveStore(bin, copy) : null;
        using var lease = store?.Enter();
        store?.RequireNoPending(true);
        ConfigLayout Source()
        {
            if (copy != null) return copy.Layout();
            if (destination == null) return ResolveConfig(bin);
            try { return ResolveConfig(bin); }
            catch (IOException)
            {
                // Do not trust a receipt or choose between competing data directories.
                var home=UpdateHome(bin);
                if (home==null) throw;
                var paths = PluginLayout.Dedicated("", "只读导出", home);
                if (!LayoutItem(Path.Combine(bin,paths.Config), true)) throw;
                return DedicatedConfig(bin, paths with { Status = "仅导出" }) with { State = "Unknown" };
            }
        }
        var layout = Source();
        var files = Catalog.Load().Files.Values.Select(s => s.Name)
            .Where(n => (only == null || Names.Equals(n, only)) && layout.Ini[n].Error == null && File.Exists(layout.Target(n))).ToArray();
        if (only != null && files.Length == 0) throw new IOException("目录中找不到所选配置 " + only);
        if (files.Length == 0) throw new IOException("目录里没有找到插件 INI。");
        string parent = destination ?? Path.Combine(bin, Writable(bin, copy).Backups, "INI");
        if (destination == null) NoLinkWithin(parent, bin);
        else if (Directory.Exists(parent)) NoLink(parent);
        string stamp = $"SRConfig-{DateTime.Now:yyyyMMdd-HHmmss}-{Guid.NewGuid():N}";
        string temp = Directory.CreateDirectory(Path.Combine(parent, stamp + ".partial")).FullName;
        foreach (string name in files)
        {
            string source = layout.Target(name);
            NoLink(source);
            using var input = FileAccessBoundary.OpenReadShared(source);
            CheckSingle(input);
            string copyFile = Path.Combine(temp, name);
            using (var output = new FileStream(copyFile, FileMode.CreateNew, FileAccess.Write))
                input.CopyTo(output);
            if (Digest(source) != Digest(copyFile)) throw new IOException("副本校验失败 " + name);
        }
        var fresh = Source();
        if (fresh.EnginePath != layout.EnginePath || fresh.Hash != layout.Hash || fresh.State != layout.State)
            throw new IOException("引擎来源已变化，请重新导出。");
        foreach (string name in files)
            if (Digest(fresh.Target(name, layout.Ini[name].Relative)) != Digest(Path.Combine(temp, name)))
                throw new IOException("导出时配置已变化 " + name);
        if (destination == null)
        {
            var index = new BackupIndex(layout.Hash, files.ToDictionary(n => n, n => Digest(Path.Combine(temp, n))),
                layout.EnginePath, files.ToDictionary(n => n, n => layout.Ini[n].Relative));
            File.WriteAllBytes(Path.Combine(temp, "backup.json"), JsonSerializer.SerializeToUtf8Bytes(index));
        }
        string final = Path.Combine(parent, stamp);
        Directory.Move(temp, final);
        string differences = Differences(layout,Path.Combine(final,"仅改动"),files,final);
        return final + "\n" + differences + "\n\n" + string.Join("\n", files.Select(n => layout.Ini[n].Relative));
    }

    sealed record BackupIndex(string? Engine, Dictionary<string, string> Files,
        string? EnginePath = null, Dictionary<string, string>? Paths = null);

    internal sealed record BackupRow(string Directory, DateTime TimeUtc, string Kind, string[] Files);

    internal static BackupRow[] ListBackups(string folder, ConfigCopy? copy = null)
    {
        string bin = TargetRoot(folder, copy);
        var paths = Writable(bin, copy);
        var rows = new List<BackupRow>();
        var names = Catalog.Load().Files.Values.Select(s => s.Name).Order().ToArray();
        void Add(string path, bool automatic)
        {
            var dir = new DirectoryInfo(path);
            if (dir.Attributes.HasFlag(FileAttributes.ReparsePoint)) return;
            string[] files = names.Where(n => File.Exists(Path.Combine(path, n))).ToArray();
            if (files.Length == 0) return;
            string stamp = automatic ? dir.Name : dir.Name["SRConfig-".Length..];
            string format = automatic ? "yyyyMMdd-HHmmss-fffffff" : "yyyyMMdd-HHmmss";
            var style = automatic ? DateTimeStyles.AssumeUniversal : DateTimeStyles.AssumeLocal;
            DateTime time = dir.CreationTimeUtc;
            if (stamp.Length >= format.Length && DateTime.TryParseExact(stamp[..format.Length], format,
                CultureInfo.InvariantCulture, style | DateTimeStyles.AdjustToUniversal, out var parsed))
                time = parsed;
            if (!automatic && !File.Exists(Path.Combine(path, "backup.json"))) return;
            string kind = automatic ? "自动" : "手动";
            rows.Add(new(path, time, kind, files));
        }
        string parent = Path.Combine(bin, paths.Backups);
        string root = Path.Combine(parent, "INI");
        if (Directory.Exists(root))
        {
            NoLink(parent);
            NoLink(root);
            foreach (var path in Directory.EnumerateDirectories(root, "SRConfig-*"))
                if (!path.EndsWith(".partial", StringComparison.OrdinalIgnoreCase)) Add(path, false);
        }
        foreach (string path in new SaveStore(bin, copy).Groups(false)) Add(path, true);
        try {
            var j=RescueJournal.Open(bin,paths);
            if (!j.Inspect().Locked && LastNormal(j) is { } normal) {
                var files=NormalFiles(j,normal);
                rows.Add(new(Path.Combine(parent,$"normal-{normal.Time.UtcTicks:D19}-{RescueHash(JsonSerializer.SerializeToUtf8Bytes(normal))}.json"),
                    normal.Time.UtcDateTime,"正常 · "+normal.Scope,files.Keys.ToArray()));
            }
        } catch(Exception) { /* A damaged baseline is reported by Health, not a reason to hide other backups. */ }
        return rows.OrderByDescending(r => r.TimeUtc).ThenByDescending(r => Directory.GetCreationTimeUtc(r.Directory)).ToArray();
    }

    internal static SavePlan? PreviewRestore(string folder, string directory, string? only = null, ConfigCopy? copy = null)
    {
        string bin = TargetRoot(folder, copy);
        var paths = Writable(bin, copy);
        if (Path.GetFileName(directory).StartsWith("normal-") && directory.EndsWith(".json")) {
            var j=RescueJournal.Open(bin,paths);
            if (j.Inspect().Locked || LastNormal(j) is not { } normal ||
                directory!=Path.Combine(bin,paths.Backups,$"normal-{normal.Time.UtcTicks:D19}-{RescueHash(JsonSerializer.SerializeToUtf8Bytes(normal))}.json"))
                throw new IOException("请先解除救援并重新选择正常基准");
            var currentLayout=copy?.Layout() ?? ResolveConfig(bin);
            currentLayout.RequireEngine(j.EngineHash,j.Paths.Engine);
            var replacements=new List<Replacement>();
            foreach(var (name,bytes) in NormalFiles(j,normal)) {
                if (only!=null && only!=name) continue;
                string relative=Path.Combine(paths.Config,name);
                var before=Read(currentLayout.Target(name,relative));
                if (!before.AsSpan().SequenceEqual(bytes)) replacements.Add(new(name,before,bytes,Relative:relative));
            }
            return new(bin,j.EngineHash,replacements.ToArray(),currentLayout.EnginePath);
        }
        var dir = new DirectoryInfo(directory);
        if (!dir.Exists || dir.Parent == null) throw new IOException("请选择一次备份的文件夹。");
        NoLink(dir.FullName);
        if (Names.Equals(dir.Parent.FullName, Path.Combine(bin, paths.Backups)))
            return new SaveStore(bin, copy).Preview(Path.Combine(bin, paths.Backups, dir.Name), false, only);

        string root = Path.Combine(bin, paths.Backups, "INI");
        if (!Names.Equals(dir.Parent.FullName, root) || !dir.Name.StartsWith("SRConfig-") ||
            dir.Name.EndsWith(".partial", StringComparison.OrdinalIgnoreCase))
            throw new IOException("请选择 Backups\\INI 下的一次完整备份，其他来源请使用「导入配置」。");
        NoLink(root);
        NoLink(Path.Combine(bin, paths.Backups));
        string indexPath = Path.Combine(dir.FullName, "backup.json");
        if (!File.Exists(indexPath)) throw new IOException("缺少备份清单");
        NoLink(indexPath);
        using var stream = FileAccessBoundary.OpenReadShared(indexPath);
        if (stream.Length > 8192) throw new IOException("备份清单过大。");
        var index = JsonSerializer.Deserialize<BackupIndex>(stream);
        var catalog = Catalog.Load();
        if (index?.Files is not { Count: > 0 } || index.Engine == null || index.EnginePath == null || index.Paths == null)
            throw new IOException("备份与当前引擎版本不匹配或版本未知。请用「导入配置」核对兼容的值。");

        var layout = copy?.Layout() ?? ResolveConfig(bin);
        layout.RequireEngine(index.Engine, index.EnginePath);
        catalog.Contract.RequireComplete(layout, index.Files.Keys);
        byte[] Read(string file)
        {
            NoLink(file);
            using var input = FileAccessBoundary.OpenReadShared(file);
            CheckSingle(input);
            if (input.Length > 4194304) throw new IOException("配置超过 4 MiB " + file);
            byte[] bytes = new byte[input.Length];
            input.ReadExactly(bytes);
            return bytes;
        }
        if (only != null && !index.Files.ContainsKey(only)) throw new IOException("备份中没有所选配置。");
        var changes = new List<Replacement>();
        foreach (var (name, hash) in index.Files)
        {
            if (!catalog.Files.Values.Any(s => s.Name == name)) throw new IOException("备份文件名异常。");
            if (only != null && only != name) continue;
            var data = Read(Path.Combine(dir.FullName, name));
            if (Replacement.Hash(data) != hash) throw new IOException("备份已被修改 " + name);
            string relative = index.Paths[name];
            var current = Read(layout.Target(name, relative));
            if (!current.AsSpan().SequenceEqual(data)) changes.Add(new(name, current, data, Relative: relative));
        }
        return new(bin, index.Engine, changes.ToArray(), layout.EnginePath);
    }

    internal sealed record ImportPlan(SavePlan Save, string Details, int Count, int Skipped);

    internal static ImportPlan PreviewIni(string folder, string source, string[]? selected = null, ConfigCopy? copy = null)
    {
        string bin = TargetRoot(folder, copy);
        var paths = Writable(bin, copy);
        var draft = copy != null ? copy.Read() : new Draft(bin);
        if (draft.Version is not { ReadOnly: false })
            throw new IOException("无法识别唯一配套引擎，已禁止写入。");
        var skipped = new List<string>();
        var schemas = Catalog.Load().Files.Values;
        var filter = selected?.ToHashSet(Names);
        if (filter != null && (filter.Count == 0 || filter.Except(schemas.Select(s => s.Name), Names).Any()))
            throw new IOException("请选择 240Hz.ini、SR_Tweaks.ini 或 SR_Coop.ini。");
        var seen = new List<string>();
        foreach (var schema in schemas)
        {
            if (filter != null && !filter.Contains(schema.Name)) continue;
            string path = Path.Combine(source, schema.Name);
            var input = new IniSnapshot(path, schema);
            if (filter == null && input.State == "Missing") continue;
            if (input.Error != null) throw new IOException(path + " " + input.Error);
            seen.Add(schema.Name);
            var known = schema.Fields.Keys.ToDictionary(k => k, Names);
            foreach (var (key, rows) in input.Entries)
            {
                string label = schema.Name + " / " + key;
                if (!known.TryGetValue(key, out var canonical) ||
                    !draft.Values.TryGetValue((schema.Section, canonical), out var v))
                {
                    skipped.Add(label + " · 未识别");
                    continue;
                }
                if (!v.Available && !v.CanAppend)
                {
                    skipped.Add(label + " · " + v.Lock);
                    continue;
                }
                if (rows.Count != 1 || rows[0].Parse(v.F, false) is not decimal n ||
                    rows[0].Parse(v.F, true) != n || !v.F.CanWrite(n))
                    throw new InvalidDataException(label + " 重复、无效或越界，请修正后重试。");
                draft.Set(v, n, v.CanAppend);
            }
        }
        if (seen.Count == 0) throw new IOException("所选文件夹中未找到 240Hz.ini、SR_Tweaks.ini 或 SR_Coop.ini。");
        var save = SavePlan.Create(draft);
        var changes = draft.Changes.ToArray();
        string detail = $"来源 {source}\n仅导入 {string.Join("、", seen)}\n目标 {bin}\n{string.Join("\n", save.Files.Select(f => f.Target))}\n变更 {changes.Length} 项，跳过 {skipped.Count} 项。保留其他内容。\n\n" +
            string.Join("\n", changes.Select(v => $"{v.Schema.Name} / {v.F.Key}    {(v.Append ? "补入" : v.Opening.ToString())} → {v.Current}"));
        if (skipped.Count != 0) detail += "\n\n跳过以下项目\n" + string.Join("\n", skipped);
        return new(save, detail, changes.Length, skipped.Count);
    }

    internal static string ApplyConfig(SavePlan plan, Action<string>? report = null, ConfigCopy? copy = null)
    {
        string root = TargetRoot(plan.Root, copy);
        if (ReadOverride(root, copy)) throw new IOException("请先解除紧急覆盖再写入配置。");
        var store = new SaveStore(root, copy);
        string backup = store.Commit(plan) ?? throw new IOException("没有可写入的改动。");
        report?.Invoke(store.DifferenceResult);
        return backup;
    }
}
