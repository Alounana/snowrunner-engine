internal static class StandardRescue
{
    internal const string Entry = "[666] 出了问题？点这里";
    internal const string Policy = "恢复插件默认设置，并暂停两项地形相关功能";
    internal const string Risk = "普通模式允许单机、房主和客机按个人开关使用。可能改变共享地形和存档，请先征得同意并备份。";
    internal const string Pending = "救援中（标准救援）· 恢复默认设置，暂停两项地形功能 · 当场生效";
    internal const string ModeGuide =
        "■ 三种救援模式说明：\n" +
        "• 标准救援：临时恢复插件默认设置并暂停两项地形相关功能，不会改动你的个人配置，切换后当场生效。\n" +
        "• 保守救援：在标准救援基础上进一步停用高阶驾驶与悬挂辅助，仅保留基础物理与常用辅助，适合排查复杂操控、悬挂或联机异常；进入救援后可随时在左栏「保守功能配置」或本页切换，当场生效。\n" +
        "• 正常配置试用：临时套用你此前标记过“玩起来正常”的那套个人配置做对照；如需长期换回，请先结束救援，再到「恢复备份」里恢复。";
    internal static bool Terrain(string key) => key is "IceTerrainRestore" or "SoilRutLimit";
    internal static decimal Target(Field field) => Terrain(field.Key) ? 0 : field.Default;
}
