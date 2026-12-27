record Term(string Key, string Op, float Value);
record Constraint(string source, string target, float gap, float? cap, float? floor);
record RuntimeState(bool? Bypassed = null, bool? TerrainAllowed = null, bool? DiagnosticAttached = null,
                    bool? SuspensionPath = null, bool? Watcher = null, bool? ManualReload = null,
                    bool? ManualAwdOverride = null, bool? Baseline = null);
record Evaluation(bool? Eligible, string Timing, string Effect, string SaveWarning);

partial record Field
{
    // Decimal input after tokenization. Match the parser's single precision and half-up rounding.
    public float? Normalize(float n)
    {
        if (!float.IsFinite(n)) return null;
        if (Kind == "bool") return n is 0 or 1 ? n : null;
        if (n == 0 && Kind is "float_zero_or" or "int_zero_or") return 0;
        if (n < Min || n > Max || (Kind == "int_lt" && n >= Max)) return null;
        if (Kind is "float" or "float_zero_or") return n;
        int i = (int)(n + .5f);
        if (Allowed.Length > 0 && !Allowed.Contains(i)) return null;
        return i == 0 ? 0 : Math.Max(i, RateFloor);
    }

    public bool CanWrite(decimal n) => Normalize((float)n) == (float)n &&
        (Kind is "float" or "float_zero_or" || decimal.Truncate(n) == n);
}

record Schema(string Section, string Name, bool Inline, Dictionary<string, Field> Fields, Constraint[] Constraints, Constraint[] RuntimeConstraints)
{
    // Only explicitly present and accepted values go in supplied. Keep file and preview separate.
    public Dictionary<string, float> Resolve(IReadOnlyDictionary<string, decimal> supplied)
    {
        var values = Fields.ToDictionary(p => p.Key, p => (float)p.Value.Default);
        foreach (var (k, value) in supplied)
            values[k] = Fields[k].Normalize((float)value) ?? throw new ArgumentOutOfRangeException(k);
        foreach (var (k, field) in Fields)
            if (field.Follow is string src && !supplied.ContainsKey(k) && supplied.ContainsKey(src))
                values[k] = Math.Max(values[src], field.Floor);
        Apply(values, Constraints);
        return values;
    }

    static void Apply(Dictionary<string, float> values, Constraint[] rules)
    {
        foreach (var r in rules)
        {
            if (r.floor is float floor) values[r.source] = Math.Max(floor, values[r.source]);
            float low = values[r.source] + r.gap;
            if (values[r.target] < low) values[r.target] = Math.Min(low, r.cap ?? float.MaxValue);
        }
    }

    public Dictionary<string, float> RuntimePreview(Dictionary<string, float> resolved)
    {
        var preview = new Dictionary<string, float>(resolved);
        if (Section == "SR_Coop" && preview["Enabled"] == 1)
        {
            if (preview["CoopSyncFix"] == 1 && preview["CoopTrailerStiffFix"] == 1)
                Apply(preview, RuntimeConstraints);
            if (preview["CoopNetFix"] == 1 && preview["CoopAutoBuffer"] == 1)
            {
                float down = preview["CoopSyncFix"] == 1 ? preview["CoopInterpDelayMs"] : 33;
                preview["CoopAutoBufferMaxMs"] = Math.Max(preview["CoopAutoBufferMaxMs"],
                                                          preview["CoopUpstreamDelayMs"] + down);
            }
        }
        return preview;
    }

    public Evaluation Evaluate(string key, IReadOnlyDictionary<string, float> v, RuntimeState state)
    {
        var f = Fields[key];
        bool? Test(Term term) => term.Op switch
        {
            "=" => v[term.Key] == term.Value,
            "!=" => v[term.Key] != term.Value,
            ">" => v[term.Key] > term.Value,
            "context" => term.Key switch
            {
                "@running" => !state.Bypassed,
                "@automatic" => !state.ManualAwdOverride,
                "@nonBaseline" => !state.Baseline,
                "@terrain" => state.TerrainAllowed,
                "@keepDiag" => state.DiagnosticAttached & (v["CoopDiagKeepOnToggle"] == 1),
                "@suspensionPath" => state.SuspensionPath,
                "@substepCap" => v["MaxSubstepsPerFrame"] < 3 * (v["PhysicsHz"] / 60),
                "@risingSpring" => v["SuspSpringRise"] > v["SuspSpringInitial"],
                _ => throw new InvalidOperationException(term.Key)
            },
            _ => throw new InvalidOperationException(term.Op)
        };
        bool? eligible = f.Kind != "bool" || v[key] == 1;
        foreach (var clause in f.When)
        {
            bool? any = false;
            foreach (var term in clause) any |= Test(term);
            eligible &= any;
        }
        string timing = f.Reload switch
        {
            "重启" or "登记" => "需重启游戏生效",
            "启停" => v[key] == 0 ? "当场热撤" : "当场热挂",
            _ => (state.Watcher | state.ManualReload) switch
            {
                false => "自动监听关闭时请点「立即重载配置」或按 Ctrl+F9（或重启游戏生效）",
                null => "待确认重读入口，" + f.Reload,
                true when state.Bypassed == true => "旁路期间可能延至恢复，" + f.Reload,
                true => "重读成功后，" + f.Reload
            }
        };
        return new(eligible, timing, f.Effect, f.SaveWarning);
    }
}
