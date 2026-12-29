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
                var home = UpdateHome(bin);
                if (home == null) throw;
                var paths = PluginLayout.Dedicated("", T("只读导出"), home);
                if (!LayoutItem(Path.Combine(bin, paths.Config), true)) throw;
                return DedicatedConfig(bin, paths with { Status = T("仅导出") }) with { State = "Unknown" };
            }
        }
        var layout = Source();
        var files = Catalog.Load().Files.Values.Select(s => s.Name)
            .Where(n => (only == null || Names.Equals(n, only)) && layout.Ini[n].Error == null && File.Exists(layout.Target(n))).ToArray();
        if (only != null && files.Length == 0) throw new IOException(T("目录中找不到所选配置 ") + only);
        if (files.Length == 0) throw new IOException(T("目录里没有找到插件 INI。"));
        string parent = destination ?? Path.Combine(bin, WritableForConfig(bin, copy).Backups, "INI");
        if (destination == null) NoLinkWithin(parent, bin);
        string stamp = $"SRConfig-{DateTime.Now:yyyyMMdd-HHmmss}-{Guid.NewGuid():N}";
        string temp = Directory.CreateDirectory(Path.Combine(parent, stamp + ".partial")).FullName;
        foreach (string name in files)
        {
            string source = layout.Target(name);
            using var input = FileAccessBoundary.OpenReadShared(source);
            string copyFile = Path.Combine(temp, name);
            using (var output = new FileStream(copyFile, FileMode.CreateNew, FileAccess.Write))
                input.CopyTo(output);
            if (Digest(source) != Digest(copyFile)) throw new IOException(T("副本校验失败 ") + name);
        }
        var fresh = Source();
        if (fresh.EnginePath != layout.EnginePath || fresh.Hash != layout.Hash || fresh.State != layout.State)
            throw new IOException(T("引擎来源已变化，请重新导出。"));
        foreach (string name in files)
            if (Digest(fresh.Target(name, layout.Ini[name].Relative)) != Digest(Path.Combine(temp, name)))
                throw new IOException(T("导出时配置已变化 ") + name);
        if (destination == null)
        {
            var index = new BackupIndex(layout.Hash, files.ToDictionary(n => n, n => Digest(Path.Combine(temp, n))),
                layout.EnginePath, files.ToDictionary(n => n, n => layout.Ini[n].Relative));
            File.WriteAllBytes(Path.Combine(temp, "backup.json"), JsonSerializer.SerializeToUtf8Bytes(index));
        }
        string final = Path.Combine(parent, stamp);
        Directory.Move(temp, final);
        string differences = Differences(layout, Path.Combine(final, T("仅改动")), files, final);
        return final + "\n" + differences + "\n\n" + string.Join("\n", files.Select(n => layout.Ini[n].Relative));
    }

    sealed record BackupIndex(string? Engine, Dictionary<string, string> Files,
        string? EnginePath = null, Dictionary<string, string>? Paths = null);

    internal sealed record BackupRow(string Directory, DateTime TimeUtc, string Kind, string[] Files);

    internal static BackupRow[] ListBackups(string folder, ConfigCopy? copy = null)
    {
        string bin = TargetRoot(folder, copy);
        var paths = ResolveLayout(bin, copy);
        var rows = new List<BackupRow>();
        var names = Catalog.Load().Files.Values.Select(s => s.Name).Order().ToArray();
        void Add(string path, bool automatic)
        {
            var dir = new DirectoryInfo(path);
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
            string kind = automatic ? T("自动") : T("手动");
            rows.Add(new(path, time, kind, files));
        }
        string parent = Path.Combine(bin, paths.Backups);
        string root = Path.Combine(parent, "INI");
        if (Directory.Exists(root))
        {
            foreach (var path in Directory.EnumerateDirectories(root, "SRConfig-*"))
                if (!path.EndsWith(".partial", StringComparison.OrdinalIgnoreCase)) Add(path, false);
        }
        foreach (string path in new SaveStore(bin, copy).Groups(false)) Add(path, true);
        try
        {
            var j = RescueJournal.Open(bin, paths);
            if (LastNormal(j) is { } normal)
            {
                var files = NormalFiles(j, normal);
                rows.Add(new(Path.Combine(parent, $"normal-{normal.Time.UtcTicks:D19}-{RescueHash(JsonSerializer.SerializeToUtf8Bytes(normal))}.json"),
                    normal.Time.UtcDateTime, T("正常 · ") + normal.Scope, files.Keys.ToArray()));
            }
        }
        catch (Exception) { /* A damaged baseline is reported by Health, not a reason to hide other backups. */ }
        return rows.OrderByDescending(r => r.TimeUtc).ThenByDescending(r => Directory.GetCreationTimeUtc(r.Directory)).ToArray();
    }

    internal static SavePlan? PreviewRestore(string folder, string directory, string? only = null, ConfigCopy? copy = null)
    {
        string bin = TargetRoot(folder, copy);
        var paths = ResolveLayout(bin, copy);
        bool inRescue = false;
        try { inRescue = ReadOverride(bin, copy); } catch { }
        if (Path.GetFileName(directory).StartsWith("normal-") && directory.EndsWith(".json"))
        {
            var j = RescueJournal.Open(bin, paths);
            if (LastNormal(j) is not { } normal ||
                directory != Path.Combine(bin, paths.Backups, $"normal-{normal.Time.UtcTicks:D19}-{RescueHash(JsonSerializer.SerializeToUtf8Bytes(normal))}.json"))
                throw new IOException(T("请重新选择正常基准"));
            var currentLayout = copy?.Layout() ?? ResolveConfig(bin);
            var replacements = new List<Replacement>();
            var normalNotices = new List<string>();
            if (inRescue)
                normalNotices.Add(T("提示：当前处于 [666] 救援模式，恢复个人 INI 不会破坏救援状态，改动将在解除救援后生效。"));
            foreach (var (name, bytes) in NormalFiles(j, normal))
            {
                if (only != null && only != name) continue;
                string relative = Path.Combine(paths.Config, name);
                string targetFull = Path.Combine(bin, relative);
                if (!File.Exists(targetFull))
                {
                    normalNotices.Add(T("提示：{0} 当前缺失，将从正常基准直接补回。", name));
                    replacements.Add(new(name, [], bytes, Missing: true, Relative: relative));
                    continue;
                }
                var before = Read(currentLayout.Target(name, relative));
                if (!before.AsSpan().SequenceEqual(bytes)) replacements.Add(new(name, before, bytes, Relative: relative));
            }
            string engineHash = currentLayout.State == "Current" ? (currentLayout.Hash ?? "") : "";
            return new(bin, engineHash, replacements.ToArray(), currentLayout.EnginePath,
                normalNotices.Count > 0 ? string.Join("\n", normalNotices) : null);
        }
        var dir = new DirectoryInfo(directory);
        if (!dir.Exists || dir.Parent == null) throw new IOException(T("请选择一次备份的文件夹。"));
        if (Names.Equals(dir.Parent.FullName, Path.Combine(bin, paths.Backups)))
            return new SaveStore(bin, copy).Preview(Path.Combine(bin, paths.Backups, dir.Name), false, only);

        string root = Path.Combine(bin, paths.Backups, "INI");
        if (!Names.Equals(dir.Parent.FullName, root) || !dir.Name.StartsWith("SRConfig-") ||
            dir.Name.EndsWith(".partial", StringComparison.OrdinalIgnoreCase))
            throw new IOException(T("请选择 Backups\\INI 下的一次完整备份，其他来源请使用「导入配置」。"));
        string indexPath = Path.Combine(dir.FullName, "backup.json");
        if (!File.Exists(indexPath)) throw new IOException(T("缺少备份清单"));
        using var stream = FileAccessBoundary.OpenReadShared(indexPath);
        if (stream.Length > 8192) throw new IOException(T("备份清单过大。"));
        var index = JsonSerializer.Deserialize<BackupIndex>(stream);
        var catalog = Catalog.Load();
        if (index?.Files is not { Count: > 0 } || index.EnginePath == null || index.Paths == null)
            throw new IOException(T("备份清单不完整。请用「导入配置」核对兼容的值。"));

        var layout = copy?.Layout() ?? ResolveConfig(bin);
        byte[] Read(string file)
        {
            using var input = FileAccessBoundary.OpenReadShared(file);
            if (input.Length > 4194304) throw new IOException(T("配置超过 4 MiB ") + file);
            byte[] bytes = new byte[input.Length];
            input.ReadExactly(bytes);
            return bytes;
        }
        if (only != null && !index.Files.ContainsKey(only)) throw new IOException(T("备份中没有所选配置。"));
        var selectedNames = index.Files.Keys.Where(name => only == null || name == only).ToArray();
        foreach (string name in selectedNames)
        {
            if (!catalog.Files.Values.Any(s => s.Name == name)) throw new IOException(T("备份文件名异常。"));
            var checkBytes = Read(Path.Combine(dir.FullName, name));
            if (Replacement.Hash(checkBytes) != index.Files[name]) throw new IOException(T("备份已被修改 ") + name);
        }

        bool sameEngine = !string.IsNullOrEmpty(layout.Hash) && !string.IsNullOrEmpty(index.Engine) && Names.Equals(index.Engine, layout.Hash);
        bool contractComplete = !string.IsNullOrEmpty(layout.Hash) && layout.State == "Current";
        if (contractComplete)
        {
            try { catalog.Contract.RequireComplete(layout, selectedNames); }
            catch (IOException) { contractComplete = false; }
        }
        bool anyTargetMissing = selectedNames.Any(name => !File.Exists(Path.Combine(bin, layout.Ini[name].Relative)));

        if ((!sameEngine || !contractComplete) && !anyTargetMissing)
        {
            try
            {
                var imported = PreviewIni(folder, dir.FullName, selectedNames, copy);
                string header = !sameEngine
                    ? T("提示：该备份来自其他引擎版本或当前引擎未完全匹配，已按可用字段恢复（不兼容项已跳过并保留现有其他内容）：")
                    : T("提示：当前版本字段声明与备份不完全一致，已按可用字段恢复（变更明细如下）：");
                if (inRescue) header = T("提示：当前处于 [666] 救援模式，个人 INI 改动将于解除救援后生效。\n") + header;
                return imported.Save with { Notice = header + "\n" + imported.Details };
            }
            catch (Exception ex) when (ex is IOException or InvalidDataException)
            {
                // Fall back to direct file restore with an explicit cross-version warning below.
            }
        }

        var notices = new List<string>();
        if (inRescue)
            notices.Add(T("提示：当前处于 [666] 救援模式，恢复个人 INI 不会破坏救援状态，改动将于解除救援后生效。"));
        if (!sameEngine)
            notices.Add(T("提示：该备份来自其他引擎版本（或当前引擎已撤回），已按文件完整内容恢复（恢复前将先备份当前现场）。"));
        else if (!contractComplete)
            notices.Add(T("提示：当前配置字段声明不完整，已按备份文件完整内容恢复。"));

        var changes = new List<Replacement>();
        foreach (string name in selectedNames)
        {
            var data = Read(Path.Combine(dir.FullName, name));
            string relative = layout.Ini.TryGetValue(name, out var info) ? info.Relative : index.Paths[name];
            string targetFull = Path.Combine(bin, relative);
            if (!File.Exists(targetFull))
            {
                notices.Add(T("提示：{0} 当前缺失，将从备份直接补回。", name));
                changes.Add(new(name, [], data, Missing: true, Relative: relative));
                continue;
            }
            var current = Read(layout.Target(name, relative));
            if (!current.AsSpan().SequenceEqual(data)) changes.Add(new(name, current, data, Relative: relative));
        }
        string saveEngineHash = layout.State == "Current" ? (layout.Hash ?? "") : "";
        return new(bin, saveEngineHash, changes.ToArray(), layout.EnginePath,
            notices.Count > 0 ? string.Join("\n", notices) : null);
    }

    internal sealed record ImportPlan(SavePlan Save, string Details, int Count, int Skipped);

    static Schema[] MatchSchemasForFile(string filePath, IReadOnlyCollection<Schema> schemas)
    {
        string fileName = Path.GetFileName(filePath);
        var byName = schemas.FirstOrDefault(s => Names.Equals(s.Name, fileName));
        if (byName != null) return [byName];

        // Arbitrary *.ini file: match by [Section] headers or known keys inside the file.
        var matched = new List<Schema>();
        foreach (var schema in schemas)
        {
            var probe = new IniSnapshot(filePath, schema);
            if (probe.Error != null) continue;
            if (probe.HasTargetSection || probe.Entries.Keys.Any(k => schema.Fields.ContainsKey(k)))
                matched.Add(schema);
        }
        return matched.ToArray();
    }

    internal static ImportPlan PreviewIni(string folder, string source, string[]? selected = null, ConfigCopy? copy = null)
    {
        string bin = TargetRoot(folder, copy);
        var draft = copy != null ? copy.Read() : new Draft(bin);
        if (draft.Version == null)
            throw new IOException(T("无法读取目标配置目录。"));

        var skipped = new List<string>();
        var warnings = new List<string>();
        var schemas = Catalog.Load().Files.Values.ToArray();
        var seen = new List<string>();

        var filesToInspect = new List<(string DisplayName, string FilePath, Schema[] TargetSchemas)>();
        if (selected is { Length: > 0 })
        {
            foreach (string rawName in selected)
            {
                string fullPath = Path.IsPathRooted(rawName) ? rawName : Path.Combine(source, rawName);
                if (!File.Exists(fullPath))
                {
                    skipped.Add(rawName + T(" · 文件不存在"));
                    continue;
                }
                var matched = MatchSchemasForFile(fullPath, schemas);
                if (matched.Length == 0)
                {
                    skipped.Add(Path.GetFileName(fullPath) + T(" · 未匹配到 240Hz / SR_Tweaks / SR_Coop 配置节或已知键"));
                    continue;
                }
                filesToInspect.Add((Path.GetFileName(fullPath), fullPath, matched));
            }
        }
        else if (File.Exists(source))
        {
            var matched = MatchSchemasForFile(source, schemas);
            if (matched.Length > 0)
                filesToInspect.Add((Path.GetFileName(source), source, matched));
        }
        else if (Directory.Exists(source))
        {
            // Prefer exact standard names first, then fall back to any other *.ini in the folder.
            var pickedPaths = new HashSet<string>(Names);
            foreach (var schema in schemas)
            {
                string path = Path.Combine(source, schema.Name);
                if (File.Exists(path))
                {
                    pickedPaths.Add(path);
                    filesToInspect.Add((schema.Name, path, [schema]));
                }
            }
            if (filesToInspect.Count == 0)
            {
                foreach (string path in Directory.EnumerateFiles(source, "*.ini"))
                {
                    if (!pickedPaths.Add(path)) continue;
                    var matched = MatchSchemasForFile(path, schemas);
                    if (matched.Length > 0)
                        filesToInspect.Add((Path.GetFileName(path), path, matched));
                }
            }
        }

        foreach (var (displayName, path, targetSchemas) in filesToInspect)
        {
            foreach (var schema in targetSchemas)
            {
                var input = new IniSnapshot(path, schema);
                if (input.Error != null)
                {
                    skipped.Add(T("{0} ({1}) · 无法读取：{2}", displayName, schema.Name, input.Error));
                    continue;
                }
                string tag = Names.Equals(displayName, schema.Name) ? schema.Name : $"{displayName} → {schema.Name}";
                if (!seen.Contains(tag, Names)) seen.Add(tag);
                if (input.Notice != null) warnings.Add($"{displayName}：{input.Notice}");

                var known = schema.Fields.Keys.ToDictionary(k => k, Names);
                foreach (var (key, rows) in input.Entries)
                {
                    string label = $"{displayName} / {key}";
                    if (!known.TryGetValue(key, out var canonical) ||
                        !draft.Values.TryGetValue((schema.Section, canonical), out var v))
                    {
                        skipped.Add(label + T(" · 未识别"));
                        continue;
                    }
                    if (!v.Available && !v.CanAppend)
                    {
                        skipped.Add(label + " · " + (v.Lock ?? T("不可写")));
                        continue;
                    }

                    // Per-key tolerant parsing: invalid entries are skipped individually rather than aborting the whole import.
                    IniEntry? chosen = null;
                    decimal? parsedVal = null;
                    for (int i = rows.Count - 1; i >= 0; i--)
                    {
                        decimal? candidate = rows[i].ParseRaw(v.F, true) ?? rows[i].ParseRaw(v.F, false);
                        if (candidate is decimal c && v.F.CanWriteRaw(c))
                        {
                            chosen = rows[i];
                            parsedVal = c;
                            break;
                        }
                    }
                    if (chosen == null || parsedVal is not decimal n)
                    {
                        skipped.Add(label + T(" · 值无效或无法解析（已跳过）"));
                        continue;
                    }
                    if (rows.Count > 1)
                        warnings.Add(T("{0} 在源文件中重复出现 {1} 次，已采用末条有效值 {2}", label, rows.Count, n));
                    if (v.F.RangeWarning(n) is string rw)
                        warnings.Add($"{label}={n}：{rw}");

                    draft.Set(v, n, v.CanAppend);
                }
            }
        }

        if (seen.Count == 0)
            throw new IOException(T("所选文件或文件夹中未找到可识别的插件 INI 配置（240Hz / SR_Tweaks / SR_Coop）。"));

        var save = SavePlan.Create(draft);
        var changes = draft.Changes.ToArray();
        bool inRescue = false;
        try { inRescue = ReadOverride(bin, copy); } catch { }
        var detailLines = new List<string>
        {
            T("来源 {0}", source),
            T("已识别 {0}", string.Join("、", seen)),
            T("目标 {0}", bin)
        };
        if (inRescue)
            detailLines.Add(T("提示：当前处于 [666] 救援模式，导入仅更新个人 INI，将在解除救援后生效。"));
        if (warnings.Count > 0)
        {
            detailLines.Add(T("提示与告警："));
            detailLines.AddRange(warnings.Select(w => "  · " + w));
        }
        detailLines.AddRange(save.Files.Select(f => f.Target));
        detailLines.Add(T("变更 {0} 项，跳过 {1} 项。保留其他内容。", changes.Length, skipped.Count));
        detailLines.Add("");
        detailLines.AddRange(changes.Select(v =>
            $"{v.Schema.Name} / {v.F.Key}    {(v.Append ? "补入" : v.Opening.ToString())} → {v.Current}" +
            (v.OutOfRange ? T("  [超推荐范围]") : "")));
        if (skipped.Count != 0)
        {
            detailLines.Add("");
            detailLines.Add(T("跳过以下项目"));
            detailLines.AddRange(skipped);
        }
        return new(save, string.Join("\n", detailLines), changes.Length, skipped.Count);
    }

    internal static string ApplyConfig(SavePlan plan, Action<string>? report = null, ConfigCopy? copy = null)
    {
        string root = TargetRoot(plan.Root, copy);
        var store = new SaveStore(root, copy);
        string backup = store.Commit(plan) ?? throw new IOException(T("没有可写入的改动。"));
        report?.Invoke(store.DifferenceResult);
        return backup;
    }
}
