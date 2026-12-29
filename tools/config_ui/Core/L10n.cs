global using static L10n;

using System.Globalization;
using System.IO;
using System.Reflection;
using System.Text.Json;

internal sealed record LanguageOption(string Code, string DisplayName, string IniLang, bool IsExternal);

internal sealed record CatalogFieldLoc(
    string? Effect,
    string? Hint,
    string? Search,
    Dictionary<string, string>? Options);

internal sealed class CatalogOverlay
{
    public Dictionary<string, string> Cards { get; } = new(StringComparer.Ordinal);
    public Dictionary<string, CatalogFieldLoc> Fields { get; } = new(StringComparer.Ordinal);
}

internal static class L10n
{
    internal const string AutoCode = "auto";
    internal const string ZhCode = "zh";
    internal const string EnCode = "en";

    sealed class LoadedPack
    {
        public required string Code { get; init; }
        public required string Name { get; init; }
        public required string IniLang { get; init; }
        public bool IsExternal { get; init; }
        public Dictionary<string, string> Strings { get; } = new(StringComparer.Ordinal);
        public CatalogOverlay? Catalog { get; set; }
    }

    static readonly object Sync = new();
    static bool initialized;
    static string preference = ZhCode;
    static string currentCode = ZhCode;
    static Dictionary<string, LoadedPack> packs = new(StringComparer.OrdinalIgnoreCase);
    static LoadedPack? embeddedEnPack;

    public static event Action? LanguageChanged;

    static L10n()
    {
        EnsureLoadedLocked();
    }

    static void EnsureLoadedLocked()
    {
        if (initialized) return;
        initialized = true;
        packs = new Dictionary<string, LoadedPack>(StringComparer.OrdinalIgnoreCase);

        var zh = new LoadedPack { Code = ZhCode, Name = "简体中文", IniLang = ZhCode };
        packs[ZhCode] = zh;

        embeddedEnPack = LoadEmbeddedEnglishPack();
        packs[EnCode] = embeddedEnPack;

        LoadExternalPacksLocked();
    }

    static LoadedPack LoadEmbeddedEnglishPack()
    {
        var pack = new LoadedPack { Code = EnCode, Name = "English", IniLang = EnCode };
        var asm = typeof(L10n).Assembly;
        using (var stream = asm.GetManifestResourceStream("i18n.en.json"))
        {
            if (stream != null)
            {
                using var doc = JsonDocument.Parse(stream);
                MergePackDocument(pack, doc.RootElement);
            }
        }
        using (var catStream = asm.GetManifestResourceStream("catalog.en.json"))
        {
            if (catStream != null)
            {
                using var doc = JsonDocument.Parse(catStream);
                pack.Catalog = ParseCatalogOverlay(doc.RootElement);
            }
        }
        return pack;
    }

    static void LoadExternalPacksLocked()
    {
        var roots = new List<(string Dir, string Boundary)>();
        try
        {
            string appBase = Path.GetFullPath(AppContext.BaseDirectory);
            roots.Add((Path.Combine(appBase, "lang"), appBase));
        }
        catch { }
        try
        {
            string userBase = UserDataStore.PrimaryRoot();
            roots.Add((Path.Combine(userBase, "lang"), UserDataStore.LocalAppDataRoot()));
        }
        catch { }

        foreach (var (dir, boundary) in roots)
        {
            try
            {
                if (!Directory.Exists(dir)) continue;
                FileAccessBoundary.NoLinkWithin(dir, boundary);
                foreach (string file in Directory.EnumerateFiles(dir, "*.json").OrderBy(p => p, StringComparer.OrdinalIgnoreCase))
                {
                    try
                    {
                        FileAccessBoundary.NoLinkWithin(file, dir);
                        var fi = new FileInfo(file);
                        if (fi.Length <= 0 || fi.Length > 4 * 1024 * 1024) continue;
                        string stem = Path.GetFileNameWithoutExtension(file).Trim();
                        if (string.IsNullOrEmpty(stem) || stem.Equals(AutoCode, StringComparison.OrdinalIgnoreCase)) continue;
                        using var fs = PluginTools.OpenReadShared(file);
                        using var doc = JsonDocument.Parse(fs);
                        if (doc.RootElement.ValueKind != JsonValueKind.Object) continue;

                        string code = stem.ToLowerInvariant();
                        string name = stem;
                        string iniLang = code.StartsWith("zh", StringComparison.OrdinalIgnoreCase) ? ZhCode : EnCode;
                        if (doc.RootElement.TryGetProperty("_meta", out var meta) && meta.ValueKind == JsonValueKind.Object)
                        {
                            if (meta.TryGetProperty("code", out var cProp) && cProp.ValueKind == JsonValueKind.String &&
                                !string.IsNullOrWhiteSpace(cProp.GetString()))
                                code = cProp.GetString()!.Trim().ToLowerInvariant();
                            if (meta.TryGetProperty("name", out var nProp) && nProp.ValueKind == JsonValueKind.String &&
                                !string.IsNullOrWhiteSpace(nProp.GetString()))
                                name = nProp.GetString()!.Trim();
                            if (meta.TryGetProperty("ini", out var iProp) && iProp.ValueKind == JsonValueKind.String)
                            {
                                string? iv = iProp.GetString()?.Trim().ToLowerInvariant();
                                if (iv is ZhCode or EnCode) iniLang = iv;
                            }
                        }
                        if (code.Equals(AutoCode, StringComparison.OrdinalIgnoreCase)) continue;

                        if (!packs.TryGetValue(code, out var target))
                        {
                            target = new LoadedPack
                            {
                                Code = code,
                                Name = name,
                                IniLang = iniLang,
                                IsExternal = true
                            };
                            packs[code] = target;
                        }
                        MergePackDocument(target, doc.RootElement);
                    }
                    catch { /* Skip malformed external language files safely */ }
                }
            }
            catch { }
        }
    }

    static void MergePackDocument(LoadedPack pack, JsonElement root)
    {
        if (root.TryGetProperty("strings", out var stringsObj) && stringsObj.ValueKind == JsonValueKind.Object)
        {
            foreach (var prop in stringsObj.EnumerateObject())
                if (prop.Value.ValueKind == JsonValueKind.String)
                    pack.Strings[prop.Name] = prop.Value.GetString()!;
        }
        else
        {
            // Flat { "中文": "Translation" } community pack format
            foreach (var prop in root.EnumerateObject())
            {
                if (prop.Name is "_meta" or "catalog") continue;
                if (prop.Value.ValueKind == JsonValueKind.String)
                    pack.Strings[prop.Name] = prop.Value.GetString()!;
            }
        }
        if (root.TryGetProperty("catalog", out var catObj) && catObj.ValueKind == JsonValueKind.Object)
        {
            var overlay = ParseCatalogOverlay(catObj);
            pack.Catalog ??= new CatalogOverlay();
            foreach (var (k, v) in overlay.Cards) pack.Catalog.Cards[k] = v;
            foreach (var (k, v) in overlay.Fields) pack.Catalog.Fields[k] = v;
        }
    }

    static CatalogOverlay ParseCatalogOverlay(JsonElement root)
    {
        var overlay = new CatalogOverlay();
        if (root.TryGetProperty("Cards", out var cardsObj) && cardsObj.ValueKind == JsonValueKind.Object)
        {
            foreach (var prop in cardsObj.EnumerateObject())
                if (prop.Value.ValueKind == JsonValueKind.String)
                    overlay.Cards[prop.Name] = prop.Value.GetString()!;
        }
        if (root.TryGetProperty("Fields", out var fieldsObj) && fieldsObj.ValueKind == JsonValueKind.Object)
        {
            foreach (var prop in fieldsObj.EnumerateObject())
            {
                if (prop.Value.ValueKind != JsonValueKind.Object) continue;
                string? eff = prop.Value.TryGetProperty("Effect", out var e) && e.ValueKind == JsonValueKind.String ? e.GetString() : null;
                string? hint = prop.Value.TryGetProperty("Hint", out var h) && h.ValueKind == JsonValueKind.String ? h.GetString() : null;
                string? search = prop.Value.TryGetProperty("Search", out var s) && s.ValueKind == JsonValueKind.String ? s.GetString() : null;
                Dictionary<string, string>? opts = null;
                if (prop.Value.TryGetProperty("Options", out var o) && o.ValueKind == JsonValueKind.Object)
                {
                    opts = new Dictionary<string, string>(StringComparer.Ordinal);
                    foreach (var op in o.EnumerateObject())
                        if (op.Value.ValueKind == JsonValueKind.String)
                            opts[op.Name] = op.Value.GetString()!;
                }
                overlay.Fields[prop.Name] = new CatalogFieldLoc(eff, hint, search, opts);
            }
        }
        return overlay;
    }

    public static string SystemLanguageCode()
    {
        try
        {
            string name = CultureInfo.CurrentUICulture.Name;
            return name.StartsWith("zh", StringComparison.OrdinalIgnoreCase) ? ZhCode : EnCode;
        }
        catch { return ZhCode; }
    }

    public static string Preference
    {
        get { lock (Sync) return preference; }
    }

    public static string CurrentLanguage
    {
        get { lock (Sync) return currentCode; }
    }

    public static bool IsChinese => string.Equals(CurrentLanguage, ZhCode, StringComparison.OrdinalIgnoreCase);
    public static bool IsEnglish => !IsChinese;

    public static string EffectiveIniLanguage
    {
        get
        {
            lock (Sync)
            {
                EnsureLoadedLocked();
                return packs.TryGetValue(currentCode, out var p) ? p.IniLang : EnCode;
            }
        }
    }

    public static IReadOnlyList<LanguageOption> AvailableLanguages
    {
        get
        {
            lock (Sync)
            {
                EnsureLoadedLocked();
                var list = new List<LanguageOption>
                {
                    new(ZhCode, "简体中文", ZhCode, false),
                    new(EnCode, "English", EnCode, false),
                };
                foreach (var p in packs.Values.Where(x => x.IsExternal).OrderBy(x => x.Code, StringComparer.OrdinalIgnoreCase))
                    list.Add(new LanguageOption(p.Code, p.Name, p.IniLang, true));
                return list;
            }
        }
    }

    public static string DisplayNameFor(string code)
    {
        if (string.Equals(code, AutoCode, StringComparison.OrdinalIgnoreCase))
            return T("跟随系统");
        lock (Sync)
        {
            EnsureLoadedLocked();
            return packs.TryGetValue(code, out var p) ? p.Name : code;
        }
    }

    public static void InitializeFromUserPreference()
    {
        string pref = UserDataStore.LoadLanguagePreference() ?? AutoCode;
        SetPreference(pref, persist: false);
    }

    public static void ReloadExternalPacks()
    {
        lock (Sync)
        {
            initialized = false;
            EnsureLoadedLocked();
            currentCode = ResolveEffectiveCodeLocked(preference);
        }
        LanguageChanged?.Invoke();
    }

    public static void SetPreference(string pref, bool persist = true)
    {
        string normalized = string.IsNullOrWhiteSpace(pref) ? AutoCode : pref.Trim().ToLowerInvariant();
        bool changed;
        lock (Sync)
        {
            EnsureLoadedLocked();
            if (!normalized.Equals(AutoCode, StringComparison.OrdinalIgnoreCase) && !packs.ContainsKey(normalized))
                normalized = AutoCode;
            string next = ResolveEffectiveCodeLocked(normalized);
            changed = !string.Equals(preference, normalized, StringComparison.OrdinalIgnoreCase) ||
                      !string.Equals(currentCode, next, StringComparison.OrdinalIgnoreCase);
            preference = normalized;
            currentCode = next;
        }
        if (persist) UserDataStore.SaveLanguagePreference(normalized);
        if (changed) LanguageChanged?.Invoke();
    }

    public static void TogglePrimaryLanguage(bool persist = true) =>
        SetPreference(IsChinese ? EnCode : ZhCode, persist);

    static string ResolveEffectiveCodeLocked(string pref)
    {
        if (pref.Equals(AutoCode, StringComparison.OrdinalIgnoreCase))
            return SystemLanguageCode();
        return packs.ContainsKey(pref) ? pref : ZhCode;
    }

    public static bool Is(string? value, string zh) =>
        string.Equals(value, zh, StringComparison.Ordinal) ||
        string.Equals(value, T(zh), StringComparison.Ordinal);

    static string? LookupStringLocked(LoadedPack? pack, string key, string? normKey)
    {
        if (pack == null) return null;
        if (pack.Strings.TryGetValue(key, out var hit) && !string.IsNullOrEmpty(hit)) return hit;
        if (normKey != null && pack.Strings.TryGetValue(normKey, out var nhit) && !string.IsNullOrEmpty(nhit)) return nhit;
        return null;
    }

    public static string T(string zh)
    {
        if (string.IsNullOrEmpty(zh)) return zh;
        lock (Sync)
        {
            if (string.Equals(currentCode, ZhCode, StringComparison.OrdinalIgnoreCase)) return zh;
            string? norm = zh.Contains('\r') ? zh.Replace("\r\n", "\n") : null;
            if (packs.TryGetValue(currentCode, out var pack) && LookupStringLocked(pack, zh, norm) is string hit)
                return hit;
            if (LookupStringLocked(embeddedEnPack, zh, norm) is string enHit)
                return enHit;
            return zh;
        }
    }

    public static string T(string zhFormat, params object?[] args)
    {
        string fmt = T(zhFormat);
        if (args.Length == 0) return fmt;
        try { return string.Format(CultureInfo.InvariantCulture, fmt, args); }
        catch (FormatException)
        {
            try { return string.Format(CultureInfo.InvariantCulture, zhFormat, args); }
            catch (FormatException) { return fmt; }
        }
    }

    public static string TC(string context, string zh)
    {
        if (string.IsNullOrEmpty(zh)) return zh;
        lock (Sync)
        {
            if (string.Equals(currentCode, ZhCode, StringComparison.OrdinalIgnoreCase)) return zh;
            string ctxKey = $"@{context}|{zh}";
            if (packs.TryGetValue(currentCode, out var pack))
            {
                if (pack.Strings.TryGetValue(ctxKey, out var ch) && !string.IsNullOrEmpty(ch)) return ch;
                if (pack.Strings.TryGetValue(zh, out var h) && !string.IsNullOrEmpty(h)) return h;
            }
            if (embeddedEnPack != null)
            {
                if (embeddedEnPack.Strings.TryGetValue(ctxKey, out var ech) && !string.IsNullOrEmpty(ech)) return ech;
                if (embeddedEnPack.Strings.TryGetValue(zh, out var eh) && !string.IsNullOrEmpty(eh)) return eh;
            }
            return zh;
        }
    }

    internal static string? LookupCardTitle(string section, string key, bool forceEnglish = false)
    {
        string id = $"{section}/{key}";
        lock (Sync)
        {
            if (!forceEnglish && string.Equals(currentCode, ZhCode, StringComparison.OrdinalIgnoreCase)) return null;
            if (!forceEnglish && packs.TryGetValue(currentCode, out var pack) && pack.Catalog != null &&
                pack.Catalog.Cards.TryGetValue(id, out var hit) && !string.IsNullOrEmpty(hit))
                return hit;
            if (embeddedEnPack?.Catalog != null && embeddedEnPack.Catalog.Cards.TryGetValue(id, out var enHit) && !string.IsNullOrEmpty(enHit))
                return enHit;
            return null;
        }
    }

    internal static CatalogFieldLoc? LookupField(string section, string key, bool forceEnglish = false)
    {
        string id = $"{section}/{key}";
        lock (Sync)
        {
            if (!forceEnglish && string.Equals(currentCode, ZhCode, StringComparison.OrdinalIgnoreCase)) return null;
            if (!forceEnglish && packs.TryGetValue(currentCode, out var pack) && pack.Catalog != null &&
                pack.Catalog.Fields.TryGetValue(id, out var hit))
                return hit;
            if (embeddedEnPack?.Catalog != null && embeddedEnPack.Catalog.Fields.TryGetValue(id, out var enHit))
                return enHit;
            return null;
        }
    }

    internal static string NormNumKey(decimal n) =>
        decimal.Truncate(n) == n
            ? decimal.Truncate(n).ToString("0", CultureInfo.InvariantCulture)
            : ((double)n).ToString("G", CultureInfo.InvariantCulture);

    public static string UnitLabel(string zhUnit) => IsChinese ? zhUnit : zhUnit switch
    {
        "开关" => T("开关"),
        "枚举" => T("枚举"),
        "系数" => T("系数"),
        "步/帧" => T("步/帧"),
        "包/秒" => T("包/秒"),
        "位掩码" => T("位掩码"),
        "游戏阈值" => T("游戏阈值"),
        "局" => T("局"),
        "天" => T("天"),
        "次" => T("次"),
        "秒" => T("秒"),
        "点" => T("点"),
        _ => zhUnit
    };

    public static string ReloadLabel(string zhReload) => IsChinese ? zhReload : zhReload switch
    {
        "热读" => T("热读"),
        "重挂" => T("重挂"),
        "重启" => T("重启"),
        "启停" => T("启停"),
        "登记" => T("登记"),
        "派生" => T("派生"),
        _ => zhReload
    };

    public static string DefaultIniResourceName(string iniName, string? forceLang = null)
    {
        string stem = Path.GetFileNameWithoutExtension(iniName);
        string lang = forceLang ?? EffectiveIniLanguage;
        return string.Equals(lang, ZhCode, StringComparison.OrdinalIgnoreCase)
            ? stem + ".default.ini"
            : stem + ".en.default.ini";
    }

    public static byte[] ReadDefaultIniBytes(Assembly asm, string iniName, string? forceLang = null)
    {
        string res = DefaultIniResourceName(iniName, forceLang);
        using var stream = asm.GetManifestResourceStream(res)
            ?? asm.GetManifestResourceStream(Path.GetFileNameWithoutExtension(iniName) + ".default.ini")
            ?? throw new IOException(T("缺少内嵌默认配置：{0}", res));
        using var ms = new MemoryStream();
        stream.CopyTo(ms);
        return ms.ToArray();
    }
}
