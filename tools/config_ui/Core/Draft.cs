sealed class Value
{
    public readonly Schema Schema;
    public readonly Field F;
    public readonly string Title;
    public readonly IniEntry[] Rows;
    public readonly decimal? Cold, Hot;
    public readonly decimal Opening;
    public decimal Current { get; internal set; }
    public bool Append { get; internal set; }
    public bool CanAppend { get; }
    public bool Changed => Append || Current != Opening;
    public string? Lock { get; }
    public bool Available => Lock == null;
    public string Source { get; internal set; } = "";
    public string Location => (Source.Length == 0 ? Schema.Name : Source) + (Rows.Length == 0 ? "" :
        " · 第 " + string.Join("、", Rows.Select(r => r.Line)) + " 行");

    public Value(Schema schema, Field f, string title, IniSnapshot? file, FileStatus? status)
    {
        Schema = schema;
        Title = title;
        F = f;
        Rows = file?.Entries.GetValueOrDefault(f.Key)?.ToArray() ?? [];
        // Keep the last accepted occurrence for each parser, even when duplicates block edits.
        foreach (var r in Rows)
        {
            Cold = r.Parse(f, false) ?? Cold;
            Hot = r.Parse(f, true) ?? Hot;
        }
        Opening = Current = Cold ?? f.Default;
        if (status == null) return;
        var key = status.Keys[f.Key];
        CanAppend = file!.State == "Present" && Rows.Length == 0 && key.Support == "Supported" &&
            !f.When.SelectMany(c => c).Any(t =>
                status.Keys.TryGetValue(t.Key, out var k) && k.Support != "Supported");
        Lock = file!.Error ?? (key.Support switch {
            "Unknown" => "缺少兼容的引擎或字段声明",
            _ when Rows.Length > 1 => "跨行重复",
            _ when Rows.Length == 0 => CanAppend ? "缺键，可明确补入" : "缺键，仅预览推算值",
            _ when Cold == null => "值无效或超出精度",
            _ when Cold != Hot => "启动与热读解析不同",
            _ when !f.CanWrite(Opening) => "插件会取整或抬升此值",
            _ when !key.CanEdit => "仅供查看",
            _ => null
        });
    }
}

sealed class Draft
{
    readonly Stack<(Value v, decimal previous, bool append)[]> undo = new();
    public readonly Dictionary<(string Section, string Key), Value> Values = [];
    public readonly Dictionary<string, IniSnapshot> Files = [];
    public readonly Compatibility? Version;
    readonly ConfigCopy? copy;
    public Draft(string? folder = null, ConfigCopy? copy = null)
    {
        var catalog = Catalog.Load();
        this.copy = copy;
        if (folder != null) Version = Compatibility.Inspect(folder, catalog, Files, copy);
        foreach (var card in catalog.Cards)
        {
            var schema = catalog.Files[card.Section];
            foreach (var key in card.Children.Prepend(card.Key))
                Values.Add((card.Section, key), new(schema, schema.Fields[key], card.Title,
                    Files.GetValueOrDefault(schema.Name), Version?.Files[schema.Name]) { Source = Version?.Layout.Ini[schema.Name].Relative ?? schema.Name });
        }
    }

    // Separate effective preview from the opening token and the undo history.
    public Dictionary<string, float> Preview(Schema schema, bool hot = false,
        IReadOnlyDictionary<string, float>? running = null)
    {
        if (Version != null && (Version.EngineState != "Current" || Files[schema.Name].State != "Present"))
            throw new InvalidOperationException("当前规则不能推算此版本或文件");
        if (hot && Version != null && !Files[schema.Name].HotAccepted)
            throw new InvalidOperationException("文件未通过热读检查");
        var supplied = new Dictionary<string, decimal>();
        foreach (var v in Values.Values.Where(v => v.Schema == schema))
        {
            decimal? n = v.Changed ? v.Current : hot ? v.Hot : v.Cold;
            if (n.HasValue) supplied.Add(v.F.Key, n.Value);
        }
        if (hot)
            foreach (var f in schema.Fields.Values.Where(f => f.Restart))
                supplied[f.Key] = running == null ? Values[(schema.Section, f.Key)].Opening : (decimal)running[f.Key];
        return schema.Resolve(supplied);
    }

    public IEnumerable<Value> Changes => Values.Values.Where(v => v.Changed);
    public bool CanUndo => undo.Count > 0;
    public int UndoDepth => undo.Count;
    public void Set(Value v, decimal n, bool append = false)
    {
        if (Values[(v.Schema.Section, v.F.Key)] != v ||
            !(v.Available || append && v.CanAppend) || !v.F.CanWrite(n))
            throw new InvalidOperationException(v.F.Key);
        if (v.Current == n && (!v.CanAppend || v.Append)) return;
        undo.Push([(v, v.Current, v.Append)]);
        v.Append = v.CanAppend;
        v.Current = n;
    }
    public int SetMany(IEnumerable<(Value Value, decimal Target)> changes)
    {
        var seen = new HashSet<Value>(ReferenceEqualityComparer.Instance);
        var plan = new List<(Value v, decimal previous, bool append, decimal target)>();
        foreach (var (v, n) in changes)
        {
            if (!seen.Add(v)) continue;
            if (Values[(v.Schema.Section, v.F.Key)] != v || !v.Available || !v.F.CanWrite(n)) continue;
            if (v.Current == n && (!v.CanAppend || v.Append)) continue;
            plan.Add((v, v.Current, v.Append, n));
        }
        if (plan.Count == 0) return 0;
        undo.Push(plan.Select(x => (x.v, x.previous, x.append)).ToArray());
        foreach (var item in plan)
        {
            item.v.Append = item.v.CanAppend;
            item.v.Current = item.target;
        }
        return plan.Count;
    }
    public int RestoreDefaults()
    {
        var group = Values.Values.Where(v => (v.Available || v.Append) && v.F.CanWrite(v.F.Default) &&
            v.Current != v.F.Default).Select(v => (v, v.Current, v.Append)).ToArray();
        if (group.Length == 0) return 0;
        undo.Push(group);
        foreach (var item in group) item.v.Current = item.v.F.Default;
        return group.Length;
    }

    public void Undo()
    {
        if (undo.TryPop(out var group))
            foreach (var item in group) (item.v.Current, item.v.Append) = (item.previous, item.append);
    }
    public Draft Reopen(out List<string> conflicts)
    {
        var fresh = new Draft(Version!.DirectoryPath, copy);
        conflicts = [];
        foreach (var v in Changes)
        {
            var next = fresh.Values[(v.Schema.Section, v.F.Key)];
            if (fresh.Version!.Sha256 == Version.Sha256 && fresh.Version.Layout.EnginePath == Version.Layout.EnginePath &&
                v.Source == next.Source &&
                (v.Append ? next.CanAppend : next.Available && next.Rows.Single().Token == v.Rows.Single().Token))
                fresh.Set(next, v.Current, v.Append);
            else conflicts.Add($"{v.Schema.Name} / {v.F.Key}  草稿 {v.Current}，磁盘 {next.Lock ?? next.Rows.Single().Token}");
        }
        return fresh;
    }
    public void Reset() { while (CanUndo) Undo(); }
}
