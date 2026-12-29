sealed class Value
{
    public readonly Schema Schema;
    public readonly Field F;
    public readonly string Title;
    public readonly IniEntry[] Rows;
    public readonly decimal? Cold, Hot;
    public readonly decimal? RawCold, RawHot;
    public readonly decimal Opening;
    public decimal Current { get; internal set; }
    public bool Append { get; internal set; }
    public bool ForceWrite { get; internal set; }
    public bool CanAppend { get; }
    public bool Changed => Append || ForceWrite || Current != Opening;
    public string? Lock { get; }
    public string? Warning { get; }
    public bool Available => Lock == null;
    public bool HasDuplicates => Rows.Length > 1;
    public bool NeedsRepair => Rows.Length > 1 ||
        (Rows.Length == 1 && (RawCold == null || RawCold != RawHot || Cold == null || !F.CanWrite(Opening)));
    public bool OutOfRange => F.IsOutOfRecommendedRange(Current);
    public string Source { get; internal set; } = "";
    public string Location => (Source.Length == 0 ? Schema.Name : Source) + (Rows.Length == 0 ? "" :
        T(" · 第 ") + string.Join("、", Rows.Select(r => r.Line)) + T(" 行"));

    public Value(Schema schema, Field f, string title, IniSnapshot? file, FileStatus? status)
    {
        Schema = schema;
        Title = title;
        F = f;
        Rows = file?.Entries.GetValueOrDefault(f.Key)?.ToArray() ?? [];
        foreach (var r in Rows)
        {
            Cold = r.Parse(f, false) ?? Cold;
            Hot = r.Parse(f, true) ?? Hot;
            RawCold = r.ParseRaw(f, false) ?? RawCold;
            RawHot = r.ParseRaw(f, true) ?? RawHot;
        }
        Opening = Current = RawCold ?? Cold ?? f.Default;
        if (status == null) return;
        var key = status.Keys[f.Key];
        CanAppend = file!.State == "Present" && Rows.Length == 0;
        Lock = file.Error;

        if (Lock != null) return;

        var notes = new List<string>();
        if (key.Support == "Unknown")
            notes.Add(T("引擎字段声明未完全匹配（仍允许编辑并保存，请核对版本兼容性）"));
        if (Rows.Length > 1)
            notes.Add(T("存在 {0} 处重复键，修改或恢复默认并保存后将自动清理多余重复行", Rows.Length));
        else if (Rows.Length == 0)
            notes.Add(T("当前文件缺少此键，修改或保存后将自动补入"));
        else if (RawCold == null)
            notes.Add(T("当前值无法解析，修改或恢复默认并保存后将覆盖修正"));
        else if (RawCold != RawHot)
            notes.Add(T("启动与热读解析格式不同，修改或恢复默认并保存后将规范化"));
        else if (!f.CanWrite(Opening))
            notes.Add(f.RangeWarning(Opening) ?? T("插件会取整或抬升此值"));

        if (notes.Count > 0) Warning = string.Join("；", notes);
    }
}

sealed class Draft
{
    readonly Stack<(Value v, decimal previous, bool append, bool forceWrite)[]> undo = new();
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
        if (Version != null && Files[schema.Name].State != "Present")
            throw new InvalidOperationException(T("配置文件不可读，无法推算预览"));
        var supplied = new Dictionary<string, decimal>();
        foreach (var v in Values.Values.Where(v => v.Schema == schema))
        {
            decimal? n = v.Changed ? v.Current : hot ? (v.Hot ?? v.RawHot) : (v.Cold ?? v.RawCold);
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
            !(v.Available || (append && v.CanAppend)) || !v.F.CanWriteRaw(n))
            throw new InvalidOperationException(v.F.Key);
        bool nextAppend = v.CanAppend;
        bool nextForce = v.NeedsRepair || v.ForceWrite;
        if (v.Current == n && v.Append == nextAppend && v.ForceWrite == nextForce) return;
        undo.Push([(v, v.Current, v.Append, v.ForceWrite)]);
        v.Append = nextAppend;
        v.ForceWrite = nextForce;
        v.Current = n;
    }
    public int SetMany(IEnumerable<(Value Value, decimal Target)> changes)
    {
        var seen = new HashSet<Value>(ReferenceEqualityComparer.Instance);
        var plan = new List<(Value v, decimal previous, bool append, bool forceWrite, decimal target)>();
        foreach (var (v, n) in changes)
        {
            if (!seen.Add(v)) continue;
            if (Values[(v.Schema.Section, v.F.Key)] != v || !v.Available || !v.F.CanWriteRaw(n)) continue;
            bool nextAppend = v.CanAppend;
            bool nextForce = v.NeedsRepair || v.ForceWrite;
            if (v.Current == n && v.Append == nextAppend && v.ForceWrite == nextForce) continue;
            plan.Add((v, v.Current, v.Append, v.ForceWrite, n));
        }
        if (plan.Count == 0) return 0;
        undo.Push(plan.Select(x => (x.v, x.previous, x.append, x.forceWrite)).ToArray());
        foreach (var item in plan)
        {
            item.v.Append = item.v.CanAppend;
            item.v.ForceWrite = item.v.NeedsRepair || item.v.ForceWrite;
            item.v.Current = item.target;
        }
        return plan.Count;
    }
    public int RestoreDefaults()
    {
        var group = Values.Values
            .Where(v => v.Available && v.F.CanWriteRaw(v.F.Default) &&
                (v.Current != v.F.Default || v.NeedsRepair))
            .Select(v => (v, v.Current, v.Append, v.ForceWrite))
            .ToArray();
        if (group.Length == 0) return 0;
        undo.Push(group);
        foreach (var item in group)
        {
            item.v.Append = item.v.CanAppend;
            item.v.ForceWrite = item.v.NeedsRepair || item.v.ForceWrite;
            item.v.Current = item.v.F.Default;
        }
        return group.Length;
    }

    public void Undo()
    {
        if (undo.TryPop(out var group))
            foreach (var item in group) (item.v.Current, item.v.Append, item.v.ForceWrite) = (item.previous, item.append, item.forceWrite);
    }
    public Draft Reopen(out List<string> conflicts)
    {
        var fresh = new Draft(Version!.DirectoryPath, copy);
        conflicts = [];
        foreach (var v in Changes)
        {
            var next = fresh.Values[(v.Schema.Section, v.F.Key)];
            bool sameRows = v.Rows.Length == next.Rows.Length &&
                v.Rows.Select(r => r.Token).SequenceEqual(next.Rows.Select(r => r.Token));
            if (fresh.Version!.Sha256 == Version.Sha256 && fresh.Version.Layout.EnginePath == Version.Layout.EnginePath &&
                v.Source == next.Source &&
                (v.Append ? next.CanAppend : next.Available && sameRows))
                fresh.Set(next, v.Current, v.Append);
            else
            {
                string diskDesc = next.Lock ?? (next.Rows.Length == 0 ? T("缺键") : string.Join(" / ", next.Rows.Select(r => r.Token)));
                conflicts.Add(T("{0} / {1}  草稿 {2}，磁盘 {3}", v.Schema.Name, v.F.Key, v.Current, diskDesc));
            }
        }
        return fresh;
    }
    public void Reset() { while (CanUndo) Undo(); }
}
