using System.IO;
using System.Text;

/// <summary>
/// Single source of truth for local user-scoped persistence (preferences, window placement,
/// crash logs, and temporary tool script staging) with unified %LocalAppData% -> %TEMP%
/// fallback, read-only legacy path compatibility, and NoLinkWithin boundary enforcement.
/// </summary>
internal static class UserDataStore
{
    internal const string ViewModeFile = "view.txt";
    internal const string GroupsFoldFile = "groups.txt";
    internal const string BulkPausedFile = "bulk_paused.json";
    internal const string EffectsFile = "effects.json";
    internal const string WindowPlacementFile = "window-placement.json";
    internal const string LanguageFile = "language.txt";
    internal const string CrashLogFile = "srconfig_crash.log";

    internal static string LocalAppDataRoot()
    {
        string root = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        if (!Path.IsPathFullyQualified(root)) throw new IOException(T("无法定位用户数据目录。"));
        return root;
    }

    internal static string TempRoot()
    {
        string root = Path.GetTempPath();
        if (!Path.IsPathFullyQualified(root)) throw new IOException(T("无法定位临时用户数据目录。"));
        return root;
    }

    internal static string UserData(params string[] parts) =>
        Path.Combine([LocalAppDataRoot(), .. parts]);

    internal static string FallbackUserData(params string[] parts) =>
        Path.Combine([TempRoot(), .. parts]);

    internal static string PrimaryRoot() => UserData("SnowRunner", "SRConfig");
    internal static string FallbackRoot() => FallbackUserData("SnowRunner", "SRConfig");
    internal static string LegacyPrimaryRoot() => UserData("SRConfig");
    internal static string LegacyFallbackRoot() => FallbackUserData("SRConfig");

    internal static string PrimaryPath(string fileName) => Path.Combine(PrimaryRoot(), fileName);
    internal static string FallbackPath(string fileName) => Path.Combine(FallbackRoot(), fileName);
    internal static string LegacyPrimaryPath(string fileName) => Path.Combine(LegacyPrimaryRoot(), fileName);
    internal static string LegacyFallbackPath(string fileName) => Path.Combine(LegacyFallbackRoot(), fileName);
    internal static string ScriptFallbackDir() => Path.Combine(PrimaryRoot(), "Temp");

    /// <summary>
    /// 解析可写且满足重解析点边界约束的临时目录（%TEMP% 优先，不可用时回退至 %LocalAppData%\SnowRunner\SRConfig\Temp）。
    /// </summary>
    internal static string ResolveWritableTempDir(
        Func<string>? primary = null,
        Func<string>? fallback = null,
        Func<string>? primaryBoundary = null,
        Func<string>? fallbackBoundary = null)
    {
        Func<string> resolvePrimary = primary ?? TempRoot;
        Func<string> resolveFallback = fallback ?? ScriptFallbackDir;
        Func<string>? resolvePrimaryBoundary = primaryBoundary ?? (primary == null ? TempRoot : null);
        Func<string>? resolveFallbackBoundary = fallbackBoundary ?? (fallback == null ? LocalAppDataRoot : null);

        string CheckDir(string dir, string? boundary)
        {
            if (!Path.IsPathFullyQualified(dir)) throw new IOException(T("无法定位写入目录 ") + dir);
            FileAccessBoundary.PrepareDirectoryWithin(dir, boundary ?? dir);
            return dir;
        }

        try { return CheckDir(resolvePrimary(), resolvePrimaryBoundary?.Invoke()); }
        catch (Exception first) when (first is IOException or UnauthorizedAccessException or ArgumentException)
        {
            try { return CheckDir(resolveFallback(), resolveFallbackBoundary?.Invoke()); }
            catch (Exception second) when (second is IOException or UnauthorizedAccessException or ArgumentException)
            {
                throw new IOException(T("临时目录和用户目录均不可用，请检查权限、占用和可用空间后重试。\n{0}\n{1}", first.Message, second.Message), second);
            }
        }
    }

    internal static string? ResolvePreferenceToRead(string fileName, bool includeLegacy = false)
    {
        var candidates = new List<string>(includeLegacy ? 4 : 2);
        try { candidates.Add(PrimaryPath(fileName)); } catch { }
        try { candidates.Add(FallbackPath(fileName)); } catch { }
        if (includeLegacy)
        {
            try { candidates.Add(LegacyPrimaryPath(fileName)); } catch { }
            try { candidates.Add(LegacyFallbackPath(fileName)); } catch { }
        }
        return ResolveNewestExisting(candidates);
    }

    internal static string? ResolvePreferenceToRead(string primaryPath, string fallbackPath, params string[] legacyPaths)
    {
        var candidates = new List<string>(2 + legacyPaths.Length) { primaryPath, fallbackPath };
        candidates.AddRange(legacyPaths);
        return ResolveNewestExisting(candidates);
    }

    static string? ResolveNewestExisting(IEnumerable<string> candidates)
    {
        string? best = null;
        DateTime bestTime = DateTime.MinValue;
        foreach (string path in candidates)
        {
            if (string.IsNullOrWhiteSpace(path)) continue;
            try
            {
                if (!File.Exists(path)) continue;
                DateTime stamp = File.GetLastWriteTimeUtc(path);
                if (best == null || stamp > bestTime)
                {
                    best = path;
                    bestTime = stamp;
                }
            }
            catch { }
        }
        return best;
    }

    internal static void SaveNamedPreference(string fileName, byte[] bytes) =>
        SaveUserPreference(
            PrimaryPath(fileName),
            FallbackPath(fileName),
            bytes,
            primaryBoundary: SafeRoot(LocalAppDataRoot),
            fallbackBoundary: SafeRoot(TempRoot));

    internal static void SaveUserPreference(
        string primaryPath,
        string fallbackPath,
        byte[] bytes,
        string? primaryBoundary = null,
        string? fallbackBoundary = null)
    {
        try
        {
            SavePreference(primaryPath, bytes, boundaryRoot: primaryBoundary);
        }
        catch (Exception first) when (first is UnauthorizedAccessException or IOException)
        {
            try
            {
                SavePreference(fallbackPath, bytes, boundaryRoot: fallbackBoundary);
            }
            catch (Exception second) when (second is UnauthorizedAccessException or IOException)
            {
                throw new IOException(T("{0}（备用目录亦不可写：{1}）", first.Message, second.Message), first);
            }
        }
    }

    internal static string? WriteCrashLog(
        string source,
        Exception? ex,
        string? primaryPath = null,
        string? fallbackPath = null,
        string? primaryBoundary = null,
        string? fallbackBoundary = null)
    {
        string text = $"[{DateTimeOffset.Now:O}] {source}\r\n{ex}\r\n";
        (string? Path, string? Boundary)[] targets =
        [
            (primaryPath ?? SafePath(() => PrimaryPath(CrashLogFile)),
                primaryBoundary ?? (primaryPath == null ? SafeRoot(LocalAppDataRoot) : null)),
            (fallbackPath ?? SafePath(() => FallbackPath(CrashLogFile)),
                fallbackBoundary ?? (fallbackPath == null ? SafeRoot(TempRoot) : null))
        ];

        foreach (var (path, boundary) in targets)
        {
            if (string.IsNullOrWhiteSpace(path)) continue;
            try
            {
                string parent = Path.GetDirectoryName(path) ?? "";
                FileAccessBoundary.PrepareDirectoryWithin(parent, boundary);
                if (File.Exists(path)) FileAccessBoundary.NoLink(path);
                File.WriteAllText(path, text, new UTF8Encoding(false));
                return path;
            }
            catch { }
        }
        return null;
    }

    internal static void SavePreference(
        string path,
        byte[] bytes,
        Action<Stream, byte[]>? write = null,
        string? boundaryRoot = null)
    {
        string parent = Path.GetDirectoryName(path) ?? "";
        FileAccessBoundary.PrepareDirectoryWithin(parent, boundaryRoot ?? parent);
        if (File.Exists(path)) FileAccessBoundary.NoLink(path);
        string temp = path + "." + Guid.NewGuid().ToString("N");
        bool created = false;
        try
        {
            WriteNew(temp, bytes, write, out created);
            File.Move(temp, path, true);
        }
        finally
        {
            if (created && File.Exists(temp)) RemoveScratch(temp);
        }
    }

    // Retry only staging. Once a tool starts it may have committed changes.
    internal static FileStream StageScript(
        string script,
        Func<string>? primary = null,
        Func<string>? fallback = null,
        Action<Stream, byte[]>? write = null,
        Func<string>? primaryBoundary = null,
        Func<string>? fallbackBoundary = null)
    {
        Func<string> resolvePrimary = primary ?? TempRoot;
        Func<string> resolveFallback = fallback ?? ScriptFallbackDir;
        Func<string>? resolvePrimaryBoundary = primaryBoundary ?? (primary == null ? TempRoot : null);
        Func<string>? resolveFallbackBoundary = fallbackBoundary ?? (fallback == null ? LocalAppDataRoot : null);

        byte[] bytes = [.. Encoding.UTF8.GetPreamble(), .. Encoding.UTF8.GetBytes(script)];

        FileStream Stage(string dir, string? boundary)
        {
            if (!Path.IsPathFullyQualified(dir)) throw new IOException(T("无法定位写入目录 ") + dir);
            // Allow the root TEMP or LocalAppData mount/junction itself while strictly rejecting
            // any reparse point strictly below the boundary root or on the staged file itself.
            FileAccessBoundary.PrepareDirectoryWithin(dir, boundary ?? dir);
            string path = Path.Combine(dir, $"SRConfig_{Guid.NewGuid():N}.ps1");
            bool created = false;
            try
            {
                WriteNew(path, bytes, write, out created);
                FileAccessBoundary.NoLink(path);
                var input = FileAccessBoundary.OpenReadShared(path);
                try
                {
                    FileAccessBoundary.CheckSingle(input);
                    if (input.Length != bytes.Length)
                        throw new IOException(T("临时脚本校验失败 ") + path);
                    byte[] verify = new byte[bytes.Length];
                    input.ReadExactly(verify);
                    if (!verify.SequenceEqual(bytes))
                        throw new IOException(T("临时脚本校验失败 ") + path);
                    input.Position = 0;
                    return input;
                }
                catch { input.Dispose(); throw; }
            }
            catch { if (created) RemoveScratch(path); throw; }
        }

        try { return Stage(resolvePrimary(), resolvePrimaryBoundary?.Invoke()); }
        catch (Exception first) when (first is IOException or UnauthorizedAccessException or ArgumentException)
        {
            try { return Stage(resolveFallback(), resolveFallbackBoundary?.Invoke()); }
            catch (Exception second) when (second is IOException or UnauthorizedAccessException or ArgumentException)
            {
                throw new IOException(T("临时目录和用户目录均不可用，请检查权限、占用和可用空间后重试。\n{0}\n{1}", first.Message, second.Message), second);
            }
        }
    }

    static void WriteNew(string path, byte[] bytes, Action<Stream, byte[]>? write, out bool created)
    {
        using var output = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None);
        created = true;
        if (write == null) output.Write(bytes);
        else write(output, bytes);
        output.Flush(true);
        if (output.Length != bytes.Length) throw new IOException(T("写入不完整 ") + path);
    }

    static void RemoveScratch(string path)
    {
        try { File.Delete(path); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
    }

    internal static string? LoadLanguagePreference()
    {
        try
        {
            string? path = ResolvePreferenceToRead(LanguageFile);
            if (path == null) return null;
            string raw = File.ReadAllText(path, Encoding.UTF8).Trim();
            return string.IsNullOrEmpty(raw) ? null : raw;
        }
        catch { return null; }
    }

    internal static void SaveLanguagePreference(string code)
    {
        try
        {
            byte[] bytes = Encoding.UTF8.GetBytes((code ?? "").Trim() + "\n");
            SaveNamedPreference(LanguageFile, bytes);
        }
        catch { }
    }

    static string? SafeRoot(Func<string> getter)
    {
        try { return getter(); } catch { return null; }
    }

    static string? SafePath(Func<string> getter)
    {
        try { return getter(); } catch { return null; }
    }
}
