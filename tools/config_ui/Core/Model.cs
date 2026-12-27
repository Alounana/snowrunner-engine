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
        return JsonSerializer.Deserialize<Catalog>(stream!)!;
    }
}

record Card(string Section, string Key, string Title, string[] Children);
partial record Field(string Key, decimal Default, string Kind, float Min, float Max,
    int[] Allowed, int RateFloor, string? Follow, float Floor, string Parent, string Owner, int Page, bool Restart,
    string Unit, string Reload, Term[][] When, string Effect, string SaveWarning,
    Dictionary<string, decimal> Options, string? Search, string? Hint)
{
    public string Label(decimal n) => Kind == "bool" ? (n == 1 ? "开" : "关") :
        Options.Count == 0 ? $"{n} {Unit}" :
        Options.FirstOrDefault(x => x.Value == n).Key ?? $"自定义 {n:G29}";
}
