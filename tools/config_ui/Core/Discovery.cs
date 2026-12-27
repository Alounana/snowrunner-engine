using Microsoft.Win32;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

internal static partial class PluginTools
{
    static readonly string[] GameSuffixes =
    [
        "",
        @"Sources\Bin",
        @"en_us\Sources\Bin",
        @"Content\Sources\Bin",
        @"SnowRunner\Sources\Bin",
        @"SnowRunner\en_us\Sources\Bin",
        @"SnowRunner\Content\Sources\Bin",
        @"SnowRunner - Windows 10\Content\Sources\Bin",
        @"steamapps\common\SnowRunner\Sources\Bin"
    ];

    static readonly string[] ManualBinSubpaths =
    [
        @"Sources\Bin",
        @"en_us\Sources\Bin",
        @"Content\Sources\Bin",
        "Bin"
    ];

    /// <summary>
    /// 解析玩家手动选择的游戏目录：支持直接选中含 SnowRunner.exe 的 Bin 目录，
    /// 或选中游戏根目录 / en_us / Content 目录时自动向下补全唯一的 Sources\Bin。
    /// </summary>
    internal static string ResolveUserSelectedBin(string path)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(path);
        var root = new DirectoryInfo(path);
        if (!root.Exists)
            throw new IOException("目录不存在，请选中游戏根目录或含 SnowRunner.exe 的 Sources\\Bin（部分版本在 en_us\\Sources\\Bin）。");

        string directExe = Path.Combine(root.FullName, "SnowRunner.exe");
        if (File.Exists(directExe))
            return Bin(root.FullName);

        var hits = new List<string>();
        foreach (string sub in ManualBinSubpaths)
        {
            string candidate = Path.Combine(root.FullName, sub);
            if (!File.Exists(Path.Combine(candidate, "SnowRunner.exe"))) continue;
            FileAccessBoundary.NoLinkWithin(candidate, root.FullName);
            hits.Add(Bin(candidate));
        }

        var unique = hits.Distinct(Names).ToArray();
        if (unique.Length == 1) return unique[0];
        if (unique.Length > 1)
            throw new IOException("所选目录下存在多个 SnowRunner.exe，请直接选中目标 Sources\\Bin 目录。");
        throw new IOException("未找到 SnowRunner.exe，请选中游戏根目录或含 SnowRunner.exe 的 Sources\\Bin（部分版本在 en_us\\Sources\\Bin）。");
    }

    // An installed terminal follows its own copy. Never fall back to a still-writable old library.
    internal static string[]? LocalGame(string directory)
    {
        var local=new DirectoryInfo(directory);
        if (!Names.Equals(local.Name,PluginLayout.Home)) return null;
        var parent=local.Parent;
        // A loader folder is never a new data parent. A Bin itself can also be named plugins.
        if (parent!=null && PluginFolders.Contains(parent.Name,Names)) {
            bool direct=File.Exists(Path.Combine(parent.FullName,"SnowRunner.exe"));
            if (!direct) parent=parent.Parent;
            else if (parent.Parent!=null && File.Exists(Path.Combine(parent.Parent.FullName,"SnowRunner.exe"))) return [];
        }
        if (parent==null) return [];
        try {
            NoLink(local.FullName);
            if (local.Parent!=null) NoLink(local.Parent.FullName);
            return [Bin(parent.FullName)];
        } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return []; }
    }

    internal static string[] FindGames()
    {
        if (LocalGame(AppContext.BaseDirectory) is {} local) return local;
        var roots = new List<string> { AppContext.BaseDirectory };
        foreach (var (key, value) in new[] {
            (@"HKEY_CURRENT_USER\Software\Valve\Steam", "SteamPath"),
            (@"HKEY_LOCAL_MACHINE\SOFTWARE\WOW6432Node\Valve\Steam", "InstallPath"),
            (@"HKEY_LOCAL_MACHINE\SOFTWARE\Valve\Steam", "InstallPath") })
        {
            try { if (Registry.GetValue(key, value, null) is string path) roots.Add(path); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or System.Security.SecurityException) { }
        }
        var epicManifestDirs = new List<string>();
        string programData = Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData);
        if (!string.IsNullOrWhiteSpace(programData))
            epicManifestDirs.Add(Path.Combine(programData, @"Epic\EpicGamesLauncher\Data\Manifests"));
        foreach (var key in new[] {
            @"HKEY_LOCAL_MACHINE\SOFTWARE\WOW6432Node\Epic Games\EpicGamesLauncher",
            @"HKEY_LOCAL_MACHINE\SOFTWARE\Epic Games\EpicGamesLauncher" })
        {
            try
            {
                if (Registry.GetValue(key, "AppDataPath", null) is string appData && !string.IsNullOrWhiteSpace(appData))
                    epicManifestDirs.Add(Path.Combine(appData, "Manifests"));
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or System.Security.SecurityException) { }
        }
        foreach (var drive in DriveInfo.GetDrives().Where(d => d.DriveType == DriveType.Fixed))
        {
            roots.Add(drive.Name);
            foreach (string relative in new[] {
                "Steam", "SteamLibrary", @"Program Files (x86)\Steam", @"Program Files\Steam",
                "Games", "Epic Games", @"Program Files\Epic Games", "XboxGames" })
                roots.Add(Path.Combine(drive.Name, relative));
        }
        return FindGames(roots, epicManifestDirs);
    }

    static string? TryReadGamingRoot(string rootPath)
    {
        try
        {
            var file = new FileInfo(Path.Combine(rootPath, ".GamingRoot"));
            if (!file.Exists || file.Length < 10 || file.Length > 4096) return null;
            using var stream = OpenReadShared(file.FullName);
            byte[] bytes = new byte[file.Length];
            int read = stream.Read(bytes, 0, bytes.Length);
            if (read < 10 || bytes[0] != (byte)'R' || bytes[1] != (byte)'G' ||
                bytes[2] != (byte)'B' || bytes[3] != (byte)'X') return null;
            int payloadLen = (read - 8) & ~1;
            if (payloadLen <= 0) return null;
            string rel = Encoding.Unicode.GetString(bytes, 8, payloadLen).TrimEnd('\0').Trim();
            if (string.IsNullOrWhiteSpace(rel) || Path.IsPathRooted(rel)) return null;
            return Path.Combine(rootPath, rel);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException)
        {
            return null;
        }
    }

    internal static string[] FindGames(IEnumerable<string> roots) => FindGames(roots, null);

    internal static string[] FindGames(IEnumerable<string> roots, IEnumerable<string>? epicManifestDirs)
    {
        bool Local(string path) => !string.IsNullOrWhiteSpace(path) && Path.IsPathFullyQualified(path) && !path.StartsWith(@"\\");
        var libraries = roots.Where(Local).ToHashSet(Names);
        foreach (var path in libraries.ToArray())
        {
            try
            {
                var file = new FileInfo(Path.Combine(path, @"steamapps\libraryfolders.vdf"));
                if (file.Exists && file.Length <= 1024 * 1024)
                {
                    using var reader = new StreamReader(OpenReadShared(file.FullName), Encoding.UTF8, true);
                    foreach (Match m in Regex.Matches(reader.ReadToEnd(), "\"path\"\\s+\"([^\"]+)\"", RegexOptions.IgnoreCase))
                    {
                        string library = m.Groups[1].Value.Replace(@"\\", @"\");
                        if (Local(library)) libraries.Add(library);
                    }
                }
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException) { }

            if (TryReadGamingRoot(path) is string gamingRoot && Local(gamingRoot))
                libraries.Add(gamingRoot);
        }

        if (epicManifestDirs != null)
        {
            foreach (string manifestDir in epicManifestDirs.Where(Local).Distinct(Names))
            {
                try
                {
                    if (!Directory.Exists(manifestDir)) continue;
                    foreach (string itemPath in Directory.EnumerateFiles(manifestDir, "*.item"))
                    {
                        try
                        {
                            var info = new FileInfo(itemPath);
                            if (!info.Exists || info.Length > 1024 * 1024) continue;
                            using var stream = OpenReadShared(info.FullName);
                            using var doc = JsonDocument.Parse(stream);
                            if (doc.RootElement.ValueKind == JsonValueKind.Object &&
                                doc.RootElement.TryGetProperty("InstallLocation", out var locProp) &&
                                locProp.ValueKind == JsonValueKind.String &&
                                locProp.GetString() is string loc && Local(loc))
                            {
                                libraries.Add(loc);
                            }
                        }
                        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or ArgumentException) { }
                    }
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException) { }
            }
        }

        var found = new HashSet<string>(Names);
        foreach (string root in libraries)
            foreach (string suffix in GameSuffixes)
            {
                string path = Path.Combine(root, suffix);
                if (!File.Exists(Path.Combine(path, "SnowRunner.exe"))) continue;
                try { found.Add(Path.TrimEndingDirectorySeparator(Bin(path))); }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException) { }
            }
        return found.ToArray();
    }

    internal static string FindRelease(string root)
    {
        var matches = new[] { "", "正式版", "release", @"release\正式版" }
            .Select(s => Path.Combine(root, s))
            .Where(p => File.Exists(Path.Combine(p, "RELEASE_MANIFEST.json"))).ToArray();
        return matches.Length switch
        {
            1 => matches[0],
            0 => throw new IOException("在配置工具旁及其 release、正式版目录中没有找到解压后的发行包。"),
            _ => throw new IOException("发现多个发行包，无法确定安装版本。")
        };
    }
}
