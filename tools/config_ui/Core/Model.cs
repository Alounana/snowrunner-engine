using System.Reflection;
using System.Text.Json;

record Catalog(Dictionary<string, Schema> Files, Card[] Cards, Engine Current,
    Dictionary<string, string> Blocked, string ProxyHash, string CollectorHash,
    Dictionary<string, string> Standalone, EngineContract Contract)
{
    public Dictionary<string,string> Alternatives { get; init; } = new();

    public static Catalog Load()
    {
        using var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream("catalog.json");
        var cat = JsonSerializer.Deserialize<Catalog>(stream!)!;
        foreach (var (section, schema) in cat.Files)
            foreach (var field in schema.Fields.Values)
                field.Section = section;
        return cat;
    }
}

record Card(string Section, string Key, string Title, string[] Children)
{
    public string DisplayTitle => L10n.LookupCardTitle(Section, Key) ?? Title;
    public string EnglishTitle => L10n.LookupCardTitle(Section, Key, forceEnglish: true) ?? Title;
}

partial record Field(string Key, decimal Default, string Kind, float Min, float Max,
    int[] Allowed, int RateFloor, string? Follow, float Floor, string Parent, string Owner, int Page, bool Restart,
    string Unit, string Reload, Term[][] When, string Effect, string SaveWarning,
    Dictionary<string, decimal> Options, string? Search, string? Hint)
{
    internal string Section { get; set; } = "";

    public string DisplayUnit => L10n.UnitLabel(Unit);
    public string DisplayReload => L10n.ReloadLabel(Reload);

    public string DisplayEffect =>
        string.IsNullOrEmpty(Section) ? Effect : (L10n.LookupField(Section, Key)?.Effect ?? Effect);

    public string? DisplayHint =>
        string.IsNullOrEmpty(Section) ? Hint : (L10n.LookupField(Section, Key)?.Hint ?? Hint);

    public string? DisplaySearch =>
        string.IsNullOrEmpty(Section) ? Search : (L10n.LookupField(Section, Key)?.Search ?? Search);

    public string DisplaySaveWarning =>
        string.IsNullOrEmpty(SaveWarning) ? "" : DisplayEffect;

    public string EnglishEffect =>
        string.IsNullOrEmpty(Section) ? Effect : (L10n.LookupField(Section, Key, forceEnglish: true)?.Effect ?? Effect);

    public string? EnglishHint =>
        string.IsNullOrEmpty(Section) ? Hint : (L10n.LookupField(Section, Key, forceEnglish: true)?.Hint ?? Hint);

    public string? EnglishSearch =>
        string.IsNullOrEmpty(Section) ? Search : (L10n.LookupField(Section, Key, forceEnglish: true)?.Search ?? Search);

    public string OptionLabel(decimal value, string zhLabel)
    {
        if (L10n.IsChinese || string.IsNullOrEmpty(Section)) return zhLabel;
        var loc = L10n.LookupField(Section, Key);
        if (loc?.Options != null && loc.Options.TryGetValue(L10n.NormNumKey(value), out var hit) && !string.IsNullOrEmpty(hit))
            return hit;
        return zhLabel;
    }

    public IEnumerable<string> AllOptionLabels()
    {
        foreach (var kv in Options)
        {
            yield return kv.Key;
            if (!string.IsNullOrEmpty(Section))
            {
                var enLoc = L10n.LookupField(Section, Key, forceEnglish: true);
                if (enLoc?.Options != null && enLoc.Options.TryGetValue(L10n.NormNumKey(kv.Value), out var enLabel))
                    yield return enLabel;
            }
        }
    }

    public string Label(decimal n)
    {
        if (Kind == "bool") return n == 1 ? TC("bool", "开") : TC("bool", "关");
        if (Options.Count == 0) return $"{n} {DisplayUnit}";
        foreach (var kv in Options)
            if (kv.Value == n)
                return OptionLabel(n, kv.Key);
        return T("自定义 {0}", n.ToString("G29", System.Globalization.CultureInfo.InvariantCulture));
    }
}
