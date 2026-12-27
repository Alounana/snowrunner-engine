using System.IO;
using System.Security.Cryptography;
using System.Text.Json;

// Only names from the embedded catalog may become targets. A journal never supplies a path.
sealed class SaveStore
{
    record Entry(string Name, string Old, string New, string? Relative = null);
    record Journal(string Engine, Entry[] Files, bool WithScenes = false, string? EnginePath = null);
    readonly string root, archive;
    readonly ConfigCopy? copy;
    ConfigLayout Layout() => copy?.Layout() ?? PluginTools.ResolveConfig(root);
    public SaveStore(string directory, ConfigCopy? copy = null)
    {
        root = Path.GetFullPath(directory);
        this.copy = copy;
        archive = Path.Combine(root, PluginTools.ResolveLayout(root, copy).Backups);
    }

    void GuardWritePath(string path) => FileAccessBoundary.NoLinkWithin(path, root);
    string Target(string name) => Path.Combine(root, name);

    static string CheckedTarget(ConfigLayout layout, string name, string expected, bool missing)
    {
        if (missing && layout.Ini.TryGetValue(name, out var info) &&
            info.Copies.Length == 0 && info.Relative == expected)
            return Path.Combine(layout.Root, expected);
        return layout.Target(name, expected);
    }

    FileStream? Bind(SavePlan plan)
    {
        if (plan.Root != root) throw new Conflict("目录不一致");
        var layout = Layout();
        foreach (var f in plan.Files) CheckedTarget(layout, f.Name, f.Target, f.Missing);
        if (string.IsNullOrEmpty(plan.EngineHash) || layout.State != "Current" || string.IsNullOrEmpty(layout.Hash))
            return null;
        return Pin(layout.RequireEngine(plan.EngineHash, plan.EnginePath), plan.EngineHash);
    }
    static string Fingerprint(Stream stream) => Convert.ToHexString(SHA256.HashData(stream));
    static bool Busy(IOException ex) => (uint)ex.HResult is 0x80070020 or 0x80070021;
    const int Retries = 3;
    static void Wait(int attempt) => System.Threading.Thread.Sleep(25 << attempt);

    static FileStream Pin(string path, string? expected = null, FileShare share = FileShare.Read)
    {
        for (int attempt = 0; ; attempt++)
        {
            try { return OpenChecked(path, expected, share); }
            catch (IOException ex) when (Busy(ex) && attempt < Retries) { Wait(attempt); }
        }
    }

    static FileStream OpenChecked(string path, string? expected, FileShare share)
    {
        var stream = File.Open(path, FileMode.Open, FileAccess.Read, share);
        try
        {
            if (expected != null && Fingerprint(stream) != expected)
                throw new Conflict("文件已变化 " + path);
            return stream;
        }
        catch { stream.Dispose(); throw; }
    }
    public sealed class Conflict(string text) : IOException(text);
    static void Write(string path, byte[] bytes)
    {
        try
        {
            using (var file = File.Open(path, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
                file.Write(bytes);
                file.Flush(true);
            }
            using var check = Pin(path, Replacement.Hash(bytes));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException && ex is not Conflict)
        {
            throw new IOException(FileAccessBoundary.FormatAccessFailure("写入配置备份/临时文件", path, ex), ex);
        }
    }
    internal void RequireIdleLayout()
    {
        PluginTools.WritableForConfig(root, copy);
    }

    internal void RequireNoPending(bool locked = false)
    {
        RequireIdleLayout();
        if (!locked && PluginTools.IsBusyLeaseHeld(archive))
            throw new IOException("另有操作进行中，请稍后重试" + PluginTools.DescribeBusyLeaseHolders(archive) + "。");
        if (Groups(true).Length != 0) throw new IOException("请先处理未完成保存 " + archive);
    }

    internal FileStream Enter()
    {
        if (Path.Combine(root, PluginTools.WritableForConfig(root, copy).Backups) != archive) throw new Conflict("登记目录已变化");
        return PluginTools.AcquireBusyLease(archive);
    }
    public string[] Groups(bool pending)
    {
        if (!Directory.Exists(archive)) return [];
        var groups = new List<string>();
        foreach (string dir in Directory.EnumerateDirectories(archive))
        {
            if (Directory.EnumerateFileSystemEntries(dir, pending ? "pending.json" : "saved.json").Any())
                groups.Add(dir);
        }
        return groups.OrderDescending(StringComparer.Ordinal).ToArray();
    }

    // A preview binds the exact bytes that can subsequently be restored.
    public SavePlan Preview(string dir, bool pending, string? only = null)
    {
        if (pending && only != null) throw new IOException("未完成事务必须整组处理。");
        if (!Groups(pending).Contains(dir)) throw new IOException("备份状态已变 " + dir);
        using var input = Pin(Path.Combine(dir, pending ? "pending.json" : "saved.json"));
        if (input.Length > 8192) throw new IOException("备份清单过大 " + dir);
        var journal = JsonSerializer.Deserialize<Journal>(input);
        var catalog = Catalog.Load();
        if (journal?.Files is not { Length: > 0 } || !journal.WithScenes || journal.EnginePath == null ||
            string.IsNullOrEmpty(journal.Engine))
            throw new IOException("备份版本无法识别 " + dir);
        var layout = Layout();
        var notices = new List<string>();
        string boundEngineHash = journal.Engine;
        string boundEnginePath = layout.EnginePath;
        if (pending)
        {
            if (layout.State == "Current" && !string.IsNullOrEmpty(layout.Hash) &&
                StringComparer.OrdinalIgnoreCase.Equals(layout.Hash, journal.Engine))
            {
                using var engine = Pin(layout.RequireEngine(journal.Engine, journal.EnginePath), journal.Engine);
            }
            else
            {
                boundEngineHash = layout.State == "Current" ? (layout.Hash ?? "") : "";
                notices.Add("提示：当前引擎状态与未完成保存记录不同，已按配置原件继续核对恢复。");
            }
        }
        else
        {
            if (layout.State == "Current" && !string.IsNullOrEmpty(layout.Hash))
            {
                boundEngineHash = layout.Hash;
                using var engine = Pin(layout.RequireEngine(layout.Hash, layout.EnginePath), layout.Hash);
                if (!StringComparer.OrdinalIgnoreCase.Equals(layout.Hash, journal.Engine))
                    notices.Add("提示：该自动备份来自其他引擎版本，已按当前引擎校验恢复（恢复前会先备份当前文件）。");
            }
            else
            {
                boundEngineHash = "";
                notices.Add("提示：当前引擎已撤回或版本未完全匹配，仍允许恢复个人 INI（恢复引擎或重启后生效）。");
            }
        }
        var files = new List<Replacement>();
        var seen = new HashSet<string>();
        bool matchedSelected = false;
        static byte[] ReadBytes(FileStream stream)
        {
            if (stream.Length > 4194304) throw new IOException("文件过大 " + stream.Name);
            stream.Position = 0;
            var data = new byte[stream.Length];
            stream.ReadExactly(data);
            return data;
        }
        foreach (var e in journal.Files)
        {
            if (e == null || !seen.Add(e.Name) || !catalog.Files.Values.Any(s => s.Name == e.Name) ||
                e.Old == null || e.New == null) throw new IOException("备份清单异常 " + dir);
            if (only != null && e.Name != only) continue;
            matchedSelected = true;
            using var original = Pin(Path.Combine(dir, e.Name), e.Old);
            string? scene = HashAt(Scene(dir, e.Name));
            if (scene != null && scene != e.Old)
                throw new Conflict("现场原件与成组备份不一致，请人工核对 " + dir);
            string relative = e.Relative ?? throw new IOException("缺少登记配置位置");
            if (pending)
            {
                using var live = Optional(CheckedTarget(layout, e.Name, relative, scene == e.Old));
                if (live == null && scene == e.Old)
                {
                    files.Add(new(e.Name, [], ReadBytes(original), Missing: true, Relative: relative));
                    continue;
                }
                string? hash = live == null ? null : Fingerprint(live);
                if (hash == e.Old) continue;
                if (scene == null) throw new Conflict("缺少现场原件 " + dir);
                if (live == null || hash != e.New) throw new Conflict("检测到外部改写，保留原状 " + Target(relative) + "\n备份 " + dir);
                files.Add(new(e.Name, ReadBytes(live), ReadBytes(original), Relative: relative));
            }
            else
            {
                string targetRelative = layout.Ini.TryGetValue(e.Name, out var info) ? info.Relative : relative;
                using var live = Optional(CheckedTarget(layout, e.Name, targetRelative, missing: true));
                if (live == null)
                {
                    notices.Add($"提示：{e.Name} 当前缺失，将直接从该备份补回。");
                    files.Add(new(e.Name, [], ReadBytes(original), Missing: true, Relative: targetRelative));
                    continue;
                }
                string hash = Fingerprint(live);
                if (hash == e.Old) continue;
                if (hash != e.New)
                    notices.Add($"提示：{e.Name} 相对该次保存已有后续保存或外部改写，确认恢复时会先自动备份当前现场再覆盖。");
                files.Add(new(e.Name, ReadBytes(live), ReadBytes(original), Relative: targetRelative));
            }
        }
        if (only != null && !matchedSelected) throw new IOException("备份中没有所选配置。");
        string? notice = notices.Count > 0 ? string.Join("\n", notices) : null;
        return new(root, boundEngineHash, files.ToArray(), boundEnginePath, notice);
    }

    static void Finish(string dir, string state) =>
        File.Move(Path.Combine(dir, "pending.json"), Path.Combine(dir, state + ".json"));

    static FileStream? Optional(string path)
    {
        try { return Pin(path); }
        catch (FileNotFoundException) { return null; }
    }

    static string? HashAt(string path)
    {
        using var file = Optional(path);
        return file == null ? null : Fingerprint(file);
    }

    static string Scene(string dir, string name) => Path.Combine(dir, name + ".scene");

    // Test seam for failures that Windows can report after renaming one or both files.
    internal Action<string, string, string> Replace { get; init; } = File.Replace;

    internal void CreateDefault(ConfigLayout preview, string name)
    {
        if (copy == null) PluginTools.Bin(root);
        using var busy = Enter();
        RequireNoPending(true);
        var layout = Layout();
        using var pin = !string.IsNullOrEmpty(preview.Hash) && layout.State == "Current"
            ? Pin(layout.RequireEngine(preview.Hash, preview.EnginePath), preview.Hash)
            : null;
        if (!Catalog.Load().Files.Values.Any(s => s.Name == name) || preview.Root != root ||
            preview.Ini[name].Copies.Length != 0 || layout.Ini[name].Relative != preview.Ini[name].Relative)
            throw new Conflict("配置位置变化");
        string target = Target(layout.Ini[name].Relative);
        GuardWritePath(target);
        if (PluginTools.LayoutItem(target,false)) throw new Conflict("配置已经存在 " + target);
        using var stream = typeof(SaveStore).Assembly.GetManifestResourceStream(Path.GetFileNameWithoutExtension(name)+".default.ini")
            ?? throw new IOException("缺少内嵌默认配置");
        using var data = new MemoryStream();
        stream.CopyTo(data);
        Directory.CreateDirectory(Path.GetDirectoryName(target)!);
        if (Layout().Ini[name].Relative != preview.Ini[name].Relative) throw new Conflict("目录变化");
        FillMissing(target,data.ToArray());
    }

    internal static byte[]? VerifiedOriginal(string dir,string relative)
    {
        string name=Path.GetFileName(relative);
        string path=Path.Combine(dir,"saved.json");
        if (!PluginTools.LayoutItem(path,false)) return null;
        using var input=Pin(path);
        if (input.Length>8192) throw new IOException(path);
        var journal=JsonSerializer.Deserialize<Journal>(input);
        if (journal is not { WithScenes:true, EnginePath:not null, Files.Length:>0 and <=3 } ||
            journal.Files.Any(f=>f==null) || journal.Files.Select(f=>f.Name).Distinct().Count()!=journal.Files.Length)
            throw new IOException(path);
        var entry=journal.Files.SingleOrDefault(f=>f.Name==name && f.Relative==relative);
        if (entry==null) return null;
        if (entry.Old is not { Length:64 }) throw new IOException(path);
        using var original=Pin(Path.Combine(dir,name),entry.Old);
        if (HashAt(Scene(dir,name)) is string scene && scene!=entry.Old) throw new IOException(dir);
        if (original.Length>4194304) throw new IOException(dir);
        original.Position=0;
        using var data=new MemoryStream();
        original.CopyTo(data);
        return data.ToArray();
    }

    void FillMissing(string path, byte[] data)
    {
        string tmp = Temp();
        try
        {
            Write(tmp, data);
            File.Move(tmp, path); // never overwrite a file recreated during recovery
            using var check = Pin(path, Replacement.Hash(data));
        }
        finally { RemoveVerified(tmp, Replacement.Hash(data)); }
    }

    void Swap(string dir, string tmp, Replacement file, bool undo = false)
    {
        string path = Target(file.Target);
        string old = file.Old, next = file.New;
        string scene = undo ? Path.Combine(dir, file.Name + ".undo-" + Guid.NewGuid().ToString("N"))
                            : Scene(dir, file.Name);
        for (int attempt = 0; ; attempt++)
        {
            bool invoked = false;
            try
            {
                if (HashAt(scene) != null) throw new Conflict("现场备份已存在 " + scene);
                using var destination = OpenChecked(path, old, FileShare.Read | FileShare.Delete);
                using (OpenChecked(tmp, next, FileShare.Read)) { }
                invoked = true;
                Replace(tmp, path, scene);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
            {
                if (ex is Conflict) throw;
                // Release the old handle before opening the displaced file. Failure does
                // not imply that either rename was undone (ReplaceFileW 1176/1177).
                string? live = HashAt(path);
                string? displaced = HashAt(scene);
                if (displaced != null && displaced != old)
                    throw new Conflict("现场原件已变化，请人工核对 " + scene);
                if (invoked && live == null && (displaced == old || (uint)ex.HResult is 0x80070498 or 0x80070499))
                {
                    using var backup = Pin(Path.Combine(dir, file.Name), undo ? next : old);
                    FillMissing(path, undo ? file.After : file.Before);
                    if (undo) return;
                    throw;
                }
                if (live != old && live != next) throw new Conflict("目标已变化 " + path);
                if (live == next && displaced == old && undo) return;
                if (live != old || displaced != null || ex is not IOException io ||
                    !Busy(io) || attempt >= Retries)
                    throw new IOException(FileAccessBoundary.FormatAccessFailure("替换配置文件", path, ex), ex);
                if (HashAt(tmp) != next) throw new Conflict("临时文件已变化 " + tmp);
                Wait(attempt);
                continue;
            }
            using var original = Pin(scene, old);
            using var check = Pin(path, next);
            return;
        }
    }

    static void RemoveVerified(string path, string expected)
    {
        try
        {
            using var verified = Pin(path, expected, FileShare.Read | FileShare.Delete);
            File.Delete(path);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
    }

    string Staged(string dir, int index) => Target($".sr-{Path.GetFileName(dir)}-{index}.tmp");

    void CleanStaged(string dir)
    {
        // Derive names from the group, never accept paths from the journal.
        using var input = Pin(Path.Combine(dir, "pending.json"));
        var journal = JsonSerializer.Deserialize<Journal>(input)!;
        for (int i = 0; i < journal.Files.Length; i++)
        {
            RemoveVerified(Staged(dir, i), journal.Files[i].New);
        }
    }

    string Temp() => Target(".sr-" + Guid.NewGuid().ToString("N") + ".tmp");

    void Rollback(string dir, IEnumerable<Replacement> files, bool recovery = false)
    {
        var errors = new List<string>();
        foreach (var f in files.Reverse())
        {
            try
            {
                using var backup = Pin(Path.Combine(dir, f.Name), f.Old);
                GuardWritePath(Path.GetDirectoryName(Target(f.Target))!);
                string? live = HashAt(Target(f.Target)), scene = HashAt(Scene(dir, f.Name));
                if (scene != null && scene != f.Old) throw new Conflict("现场原件指纹不符 " + dir);
                if (live == f.Old) continue;
                if (live == null && scene == f.Old && (!recovery || f.Missing))
                {
                    if (!recovery && f.Missing) continue;
                    FillMissing(Target(f.Target), f.Before);
                    continue;
                }
                if (!recovery && f.Missing)
                {
                    if (live == f.New)
                    {
                        RemoveVerified(Target(f.Target), f.New);
                        continue;
                    }
                    throw new Conflict("外部变更，保留现场 " + dir);
                }
                if (live != f.New || f.Missing || (!recovery && scene == null))
                    throw new Conflict("外部变更或缺少替换证据，保留现场 " + dir);
                string tmp = Temp();
                try
                {
                    Write(tmp, f.Before);
                    Swap(dir, tmp, new(f.Name, f.After, f.Before, Relative: f.Target), undo: true);
                }
                finally { RemoveVerified(tmp, f.Old); }
            }
            catch (Exception ex) { errors.Add(f.Name + " " + ex.Message); }
        }
        if (errors.Count > 0) throw new IOException(string.Join("\n", errors));
    }

    public void Recover(string dir, SavePlan preview)
    {
        using var guard = Enter();
        RequireIdleLayout();
        using var engine = Bind(preview);
        var current = Preview(dir, true);
        if (!current.Files.Select(f => (f.Name, f.Target, f.Old, f.New, f.Missing))
                .SequenceEqual(preview.Files.Select(f => (f.Name, f.Target, f.Old, f.New, f.Missing))))
            throw new Conflict("恢复预览已过期 " + dir);
        Rollback(dir, current.Files.Select(f => new Replacement(f.Name, f.After, f.Before, f.Missing, f.Target)), recovery: true);
        CleanStaged(dir);
        Finish(dir, "reverted");
    }

    // Run only after a successful commit, while the archive writer lock is held.
    // A cleanup failure must never trigger rollback of an already verified save.
    void RotateBackups(string newest)
    {
        try
        {
            var older = Groups(false).Where(d => d != newest &&
                System.Text.RegularExpressions.Regex.IsMatch(Path.GetFileName(d),
                    @"^[0-9]{8}-[0-9]{6}-[0-9]{7}-[0-9a-f]{32}$")).Skip(4).ToArray();
            foreach (var dir in older)
            {
                try { RetireBackup(dir); }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException) { }
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
    }

    static void RetireBackup(string dir)
    {
        if (FileAccessBoundary.IsPathRedirectReparsePoint(dir)) return;
        string manifest = Path.Combine(dir, "saved.json");
        var files = new Dictionary<string, string>();
        using (var input = Pin(manifest))
        {
            if (input.Length > 8192) return;
            var journal = JsonSerializer.Deserialize<Journal>(input);
            if (journal?.Files is not { Length: > 0 and <= 3 } || !journal.WithScenes || journal.EnginePath == null) return;
            foreach (var e in journal.Files)
            {
                if (e == null || e.Name is not ("240Hz.ini" or "SR_Tweaks.ini" or "SR_Coop.ini") ||
                    e.Old is not { Length: 64 } || !files.TryAdd(Path.Combine(dir, e.Name), e.Old)) return;
                files.Add(Scene(dir, e.Name), e.Old);
            }
            files.Add(manifest, Replacement.Hash(FileAccessBoundary.ReadAllBytesShared(manifest)));
        }
        if (!files.Keys.ToHashSet().SetEquals(Directory.EnumerateFileSystemEntries(dir))) return;
        var handles = new List<FileStream>();
        try
        {
            foreach (var (path, hash) in files)
                handles.Add(Pin(path, hash, FileShare.Read | FileShare.Delete));
            foreach (var path in files.Keys) File.Delete(path);
        }
        finally { foreach (var handle in handles) handle.Dispose(); }
        Directory.Delete(dir);
    }

    // A completed backup restore goes through the same protocol as a new save.
    public string DifferenceResult { get; private set; } = "";
    public string? Commit(SavePlan plan, Action<string, int>? probe = null)
    {
        if (plan.Files.Length == 0) return null;
        using var engine = Bind(plan);
        foreach (var f in plan.Files)
        {
            GuardWritePath(Target(f.Target));
            if (f.Missing)
            {
                if (HashAt(Target(f.Target)) != null) throw new Conflict("目标文件已重新出现，请重新预览 " + Target(f.Target));
            }
            else
            {
                using var check = Pin(Target(f.Target), f.Old);
            }
        }
        using var guard = Enter();
        RequireIdleLayout();
        if (Groups(true).Length != 0) throw new IOException("先重新打开目录处理未完成保存 " + archive);
        string dir = Path.Combine(archive, DateTime.UtcNow.ToString("yyyyMMdd-HHmmss-fffffff") + "-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(dir);
        var temps = new List<string>();
        var manifest = new Journal(plan.EngineHash, plan.Files.Select(f => new Entry(f.Name, f.Old, f.New, f.Target)).ToArray(),
            WithScenes: true, EnginePath: plan.EnginePath);
        bool armed = false;
        int attempted = 0;
        try
        {
            for (int i = 0; i < plan.Files.Length; i++)
            {
                probe?.Invoke("backup", i);
                var f = plan.Files[i];
                Write(Path.Combine(dir, f.Name), f.Before);
            }
            foreach (var f in plan.Files)
            {
                probe?.Invoke("stage", temps.Count);
                temps.Add(Staged(dir, temps.Count));
                Write(temps[^1], f.After);
            }
            // Recheck the whole set before arming. A previous backup may have
            // become inaccessible while staging a later file.
            foreach (var f in plan.Files) { using var check = Pin(Path.Combine(dir, f.Name), f.Old); }
            Write(Path.Combine(dir, "ready"), JsonSerializer.SerializeToUtf8Bytes(manifest));
            File.Move(Path.Combine(dir, "ready"), Path.Combine(dir, "pending.json"));
            armed = true;
            for (int i = 0; i < plan.Files.Length; i++)
            {
                probe?.Invoke("replace", i);
                using var verified = Bind(plan);
                attempted = i + 1;
                var f = plan.Files[i];
                if (f.Missing)
                {
                    string targetPath = Target(f.Target);
                    Directory.CreateDirectory(Path.GetDirectoryName(targetPath)!);
                    Write(Scene(dir, f.Name), f.Before);
                    FillMissing(targetPath, f.After);
                }
                else
                {
                    Swap(dir, temps[i], f);
                }
                probe?.Invoke("after", i);
            }
            foreach (var f in plan.Files)
            {
                using var check = Pin(Target(f.Target), f.New);
                using var original = Pin(Path.Combine(dir, f.Name), f.Old);
                using var displaced = Pin(Scene(dir, f.Name), f.Old);
            }
            using var finalCheck = Bind(plan);
            Finish(dir, "saved");
        }
        catch (Exception ex)
        {
            if (armed)
            {
                try
                {
                    Rollback(dir, plan.Files.Take(attempted));
                    foreach (var f in plan.Files.Skip(attempted))
                    {
                        if (f.Missing)
                        {
                            if (HashAt(Target(f.Target)) != null) throw new Conflict("目标文件已变化 " + Target(f.Target));
                        }
                        else
                        {
                            using var unchanged = Pin(Target(f.Target), f.Old);
                        }
                    }
                    Finish(dir, "reverted");
                }
                catch (Exception failure)
                {
                    throw new IOException($"{ex.Message}\n未能完整回退，请检查备份 {dir}\n{failure.Message}", failure);
                }
            }
            throw new IOException($"{ex.Message}\n保存未完成，备份目录 {dir}", ex);
        }
        finally
        {
            for (int i = 0; i < temps.Count; i++) RemoveVerified(temps[i], manifest.Files[i].New);
        }
        try
        {
            var layout = Layout();
            DifferenceResult = PluginTools.Differences(layout,Path.Combine(archive,"仅改动-" + Path.GetFileName(dir)),
                layout.Ini.Keys.ToArray(),plan:plan);
        }
        catch (Exception error) { DifferenceResult = "差异未完成，请重新导出 " + error.Message; }
        RotateBackups(dir);
        return dir;
    }
}
