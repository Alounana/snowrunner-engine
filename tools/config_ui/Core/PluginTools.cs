using System.Diagnostics;
using System.IO;
using System.Text.Json;
using Microsoft.Win32.SafeHandles;

internal static partial class PluginTools
{
    internal const string Releases = "https://github.com/Alounana/snowrunner-engine/releases";
    internal const string Issues = "https://github.com/Alounana/snowrunner-engine/issues";
    const string EngineName = "SR_Engine.asi";
    const string Proxy = "winmm.dll";
    const string Collector = "收集日志_CollectLogs.bat";
    static readonly string[] Managed = [EngineName, Proxy, "version.dll", "dinput8.dll", "hid.dll", "iphlpapi.dll", Collector];
    static readonly string[] Legacy = ["240Hz.asi", "SR_Tweaks.asi", "SR_Coop.asi"];
    static readonly StringComparer Names = StringComparer.OrdinalIgnoreCase;

    internal static FileStream OpenReadShared(string path) => FileAccessBoundary.OpenReadShared(path);
    internal static byte[] ReadAllBytesShared(string path) => FileAccessBoundary.ReadAllBytesShared(path);
    internal static string ReadAllTextShared(string path) => FileAccessBoundary.ReadAllTextShared(path);
    internal static FileStream OpenPinnedForCommit(string path) => FileAccessBoundary.OpenPinnedForCommit(path);
    internal static string Digest(string path) => FileAccessBoundary.Digest(path);

    static void NoLink(string path) => FileAccessBoundary.NoLink(path);
    static string NormalizeDir(string path) => FileAccessBoundary.NormalizeDir(path);
    static void NoLinkWithin(string path, string boundaryRoot) => FileAccessBoundary.NoLinkWithin(path, boundaryRoot);
    static string NativePath(string path) => FileAccessBoundary.NativePath(path);
    static bool GetFileInformationByHandle(SafeFileHandle file, out FileAccessBoundary.FileInfoByHandle info) =>
        FileAccessBoundary.GetFileInfo(file, out info);

    internal static string Bin(string path)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(path);
        var root = new DirectoryInfo(path);
        if (!root.Exists) throw new IOException(T("请选中含 SnowRunner.exe 的 Sources\\Bin。"));
        string exe = Path.Combine(root.FullName, "SnowRunner.exe");
        if (!File.Exists(exe)) throw new IOException(T("请选中含 SnowRunner.exe 的 Sources\\Bin。"));
        return root.FullName;
    }

    internal static string? ProcessImagePath(Process process) => GameProcessLocator.QueryImagePath(process);
    internal static string? NtQueryProcessImagePath(int pid) => GameProcessLocator.NtQueryImagePath(pid);
    internal static bool TryQueryProcessInfoNoHandle(int pid, out long createTimeFt, out double cpuMs) =>
        GameProcessLocator.TryQueryInfoNoHandle(pid, out createTimeFt, out cpuMs);
    internal static bool IsSameSession(Process process, int sessionId) =>
        GameProcessLocator.IsSameSession(process, sessionId);
    internal static bool IsProcessExited(Process process, SafeProcessHandle? limited = null) =>
        GameProcessLocator.IsExited(process, limited);
    internal static bool TryGetProcessStartTimeUtc(Process process, out DateTime startUtc, SafeProcessHandle? limited = null) =>
        GameProcessLocator.TryGetStartTimeUtc(process, out startUtc, limited);
    internal static bool TryGetProcessExitInfo(Process process, SafeProcessHandle? limited, out uint exitCode, out DateTime exitUtc) =>
        GameProcessLocator.TryGetExitInfo(process, limited, out exitCode, out exitUtc);
    internal static double TryGetProcessCpuMs(Process process, SafeProcessHandle? limited) =>
        GameProcessLocator.TryGetCpuMs(process, limited);
    internal static bool HasRunningGameInSession() => GameProcessLocator.HasRunningGameInSession();
    internal static bool TryQueryGameWindowState(int pid, out bool hasWindow, out bool isHung) =>
        GameProcessLocator.TryQueryWindowState(pid, out hasWindow, out isHung);
    internal static bool IsGameProcess(Process process, string bin) => GameProcessLocator.IsGameProcess(process, bin);
    internal static void WaitForParentExit(int parentId, int timeoutMs = 30000) =>
        GameProcessLocator.WaitForParentExit(parentId, timeoutMs);

    internal static bool SameFileObject(string pathA, string pathB) => FileAccessBoundary.SameFileObject(pathA, pathB);
    internal static bool SameDirectoryObject(string dirA, string dirB) => FileAccessBoundary.SameDirectoryObject(dirA, dirB);
    internal static bool IsPathInsideDirectory(string filePath, string dirPath) =>
        FileAccessBoundary.IsPathInsideDirectory(filePath, dirPath);

    static void PrepareStaleBusyFile(string busyPath)
    {
        try
        {
            var attr = File.GetAttributes(busyPath);
            if ((attr & FileAttributes.Directory) != 0 || FileAccessBoundary.IsPathRedirectReparsePoint(busyPath))
                throw new IOException(T("锁文件位置异常 ") + busyPath);
            if (new FileInfo(busyPath).Length > 0)
                throw new IOException(T("发现非空锁文件，请核对后移除 ") + busyPath);
            if ((attr & (FileAttributes.ReadOnly | FileAttributes.Hidden | FileAttributes.System)) != 0)
            {
                try { File.SetAttributes(busyPath, FileAttributes.Normal); }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
            }
        }
        catch (Exception ex) when (ex is FileNotFoundException or DirectoryNotFoundException) { }
    }

    // Acquire an exclusive Backups\busy lease. Stale 0-byte leftover files from a
    // crash/BSOD/copy (including ReadOnly/Hidden attributes) are self-healed via
    // OpenOrCreate + FileShare.None + DeleteOnClose, with bounded retry for transient
    // STATUS_DELETE_PENDING / sharing windows.
    internal static FileStream AcquireBusyLease(string backupsDir)
    {
        try
        {
            Directory.CreateDirectory(backupsDir);
            NoLink(backupsDir);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            throw new IOException(FileAccessBoundary.FormatAccessFailure(T("准备备份锁目录"), backupsDir, ex), ex);
        }
        string busyPath = Path.Combine(backupsDir, "busy");
        int[] waits = [25, 50, 75];
        for (int attempt = 0; ; attempt++)
        {
            PrepareStaleBusyFile(busyPath);
            try
            {
                return new FileStream(busyPath, FileMode.OpenOrCreate, FileAccess.Write,
                    FileShare.None, 1, FileOptions.DeleteOnClose);
            }
            catch (UnauthorizedAccessException ex)
            {
                if (attempt < waits.Length && !FileAccessBoundary.IsLowerIntegrityThanTarget(busyPath))
                {
                    System.Threading.Thread.Sleep(waits[attempt]);
                    continue;
                }
                throw new IOException(FileAccessBoundary.FormatAccessFailure(T("获取目录独占锁 (Backups\\busy)"), busyPath, ex), ex);
            }
            catch (IOException ex) when ((uint)ex.HResult is 0x80070020 or 0x80070021)
            {
                if (attempt < waits.Length)
                {
                    System.Threading.Thread.Sleep(waits[attempt]);
                    continue;
                }
                throw new IOException(FileAccessBoundary.FormatAccessFailure(T("获取目录独占锁 (Backups\\busy)"), busyPath, ex), ex);
            }
        }
    }

    internal static bool IsBusyLeaseHeld(string backupsDir)
    {
        string busyPath = Path.Combine(backupsDir, "busy");
        int[] waits = [25, 50];
        for (int attempt = 0; ; attempt++)
        {
            try
            {
                var attr = File.GetAttributes(busyPath);
                if ((attr & FileAttributes.Directory) != 0 || FileAccessBoundary.IsPathRedirectReparsePoint(busyPath))
                    throw new IOException(T("锁文件位置异常 ") + busyPath);
                if (new FileInfo(busyPath).Length > 0)
                    throw new IOException(T("发现非空锁文件，请核对后移除 ") + busyPath);
                if ((attr & (FileAttributes.ReadOnly | FileAttributes.Hidden | FileAttributes.System)) != 0)
                {
                    try { File.SetAttributes(busyPath, FileAttributes.Normal); }
                    catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
                }
            }
            catch (Exception ex) when (ex is FileNotFoundException or DirectoryNotFoundException) { return false; }
            try
            {
                using var probe = new FileStream(busyPath, FileMode.Open, FileAccess.Write,
                    FileShare.None, 1, FileOptions.DeleteOnClose);
                return false; // stale leftover cleaned up on Dispose
            }
            catch (FileNotFoundException) { return false; }
            catch (IOException ex) when ((uint)ex.HResult is 0x80070020 or 0x80070021) { return true; }
            catch (UnauthorizedAccessException ex)
            {
                if (attempt < waits.Length && !FileAccessBoundary.IsLowerIntegrityThanTarget(busyPath))
                {
                    System.Threading.Thread.Sleep(waits[attempt]);
                    continue;
                }
                throw new IOException(FileAccessBoundary.FormatAccessFailure(T("检测目录独占锁 (Backups\\busy)"), busyPath, ex), ex);
            }
        }
    }

    internal static string DescribeBusyLeaseHolders(string backupsDir)
    {
        string[] holders = FileAccessBoundary.FindFileLockHolders(Path.Combine(backupsDir, "busy"));
        return holders.Length > 0 ? T("（实际占用进程：") + string.Join("、", holders) + "）" : "";
    }

    internal static string TargetRoot(string path, ConfigCopy? copy = null)
    {
        if (copy == null) return Bin(path);
        ArgumentException.ThrowIfNullOrWhiteSpace(path);
        string full = Path.TrimEndingDirectorySeparator(Path.GetFullPath(path));
        if (!Names.Equals(full, copy.Root)) throw new IOException(T("副本目录不匹配。"));
        ResolveLayout(copy.Root, copy);
        return copy.Root;
    }

    internal static void CheckClosedForConfig(string root) { string bin = Bin(root); GameClosed(bin); }

    static void GameClosed(string? bin = null) => GameProcessLocator.EnsureGameClosed(bin);

    static Dictionary<string, string> RecordedHashes(JsonElement record)
    {
        var result = new Dictionary<string, string>(Names);
        if (!record.TryGetProperty("files", out var files)) return result;
        foreach (var entry in files.EnumerateArray())
        {
            string? name = entry.GetProperty("rel_dest").GetString();
            if (name != null && (Managed.Contains(name, Names) || Names.Equals(Path.GetExtension(name), ".asi") ||
                Names.Equals(Path.GetExtension(name), ".dll")))
                result.Add(name, entry.GetProperty("sha256").GetString() ?? "");
        }
        return result;
    }

    const string LastDeploy = @"_backups\last_deploy.json";
}
