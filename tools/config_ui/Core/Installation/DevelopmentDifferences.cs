internal static partial class PluginTools
{
    internal static IEnumerable<string> DevelopmentDifferences(EngineContract current,EngineContract next)
    {
        if (!next.Accepts(current))
            yield return T("接口变化，请联动更新引擎和前端");
        foreach (string name in current.Files.Keys.Union(next.Files.Keys)) {
            var before=current.Files.GetValueOrDefault(name) ?? new();
            var after=next.Files.GetValueOrDefault(name) ?? new();
            foreach (string key in before.Keys.Union(after.Keys).Order())
                if (before.GetValueOrDefault(key)!=after.GetValueOrDefault(key))
                    yield return T("结构联动 · 引擎、前端、{0} · {1} · ", name, key)+
                        (!before.ContainsKey(key)?T("新增"):!after.ContainsKey(key)?T("移除，保留旧值"):T("字段规则变化"));
        }
    }
}
