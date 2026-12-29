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

    /// <summary>
    /// Permissive syntax-only check: accepts any finite numeric value (integers for int fields,
    /// 0/1 for bool fields) regardless of Schema Min/Max/Allowed/RateFloor bounds.
    /// </summary>
    public bool CanWriteRaw(decimal n)
    {
        float f = (float)n;
        if (!float.IsFinite(f)) return false;
        if (Kind == "bool") return n is 0 or 1;
        if (Kind is "float" or "float_zero_or") return true;
        return decimal.Truncate(n) == n;
    }

    public bool IsOutOfRecommendedRange(decimal n) => CanWriteRaw(n) && !CanWrite(n);

    public string? RangeWarning(decimal n)
    {
        if (!CanWriteRaw(n)) return T("数值无效或类型不匹配");
        if (CanWrite(n)) return null;
        float f = (float)n;
        if (Allowed.Length > 0)
            return T("超出推荐档位（推荐：{0}），插件运行时可能截断、取整或忽略", string.Join(" / ", Allowed));
        if (RateFloor > 0 && f > 0 && f < RateFloor)
            return T("低于插件下限（插件将抬升至 {0}）", RateFloor);
        string bound = Kind switch
        {
            "float_zero_or" or "int_zero_or" => T("0 或 {0:G} ~ {1:G}", Min, Max),
            "int_lt" => T("{0:G} ~ {1:G}（不含上限）", Min, Max),
            _ => $"{Min:G} ~ {Max:G}"
        };
        return T("超出推荐范围（推荐 {0}），插件运行时可能截断、取整或按边界处理", bound);
    }
}

record Schema(string Section, string Name, bool Inline, Dictionary<string, Field> Fields, Constraint[] Constraints, Constraint[] RuntimeConstraints)
{
    // Only explicitly present and accepted values go in supplied. Keep file and preview separate.
    public Dictionary<string, float> Resolve(IReadOnlyDictionary<string, decimal> supplied)
    {
        var values = Fields.ToDictionary(p => p.Key, p => (float)p.Value.Default);
        foreach (var (k, value) in supplied)
        {
            var field = Fields[k];
            float raw = (float)value;
            values[k] = field.Normalize(raw) ?? (float.IsFinite(raw) ? raw : (float)field.Default);
        }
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
            "重启" or "登记" => T("需重启游戏生效"),
            "启停" => v[key] == 0 ? T("当场热撤") : T("当场热挂"),
            _ => (state.Watcher | state.ManualReload) switch
            {
                false => T("自动监听与游戏内 Ctrl+F9 均已关闭，请在配置终端点「立即重载配置」(Ctrl+F9) 或重启游戏生效"),
                null => T("待确认重读入口，") + f.Reload,
                true when state.Bypassed == true => T("旁路期间可能延至恢复，") + f.Reload,
                true => T("重读成功后，") + f.Reload
            }
        };
        return new(eligible, timing, f.Effect, f.SaveWarning);
    }
}
