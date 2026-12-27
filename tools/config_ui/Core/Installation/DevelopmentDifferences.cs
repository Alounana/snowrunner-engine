internal static partial class PluginTools
{
    internal static IEnumerable<string> DevelopmentDifferences(EngineContract current,EngineContract next)
    {
        if (!next.Accepts(current))
            yield return "接口变化，请联动更新引擎和前端";
        foreach (string name in current.Files.Keys.Union(next.Files.Keys)) {
            var before=current.Files.GetValueOrDefault(name) ?? new();
            var after=next.Files.GetValueOrDefault(name) ?? new();
            foreach (string key in before.Keys.Union(after.Keys).Order())
                if (before.GetValueOrDefault(key)!=after.GetValueOrDefault(key))
                    yield return $"结构联动 · 引擎、前端、{name} · {key} · "+
                        (!before.ContainsKey(key)?"新增":!after.ContainsKey(key)?"移除，保留旧值":"字段规则变化");
        }
    }
}
