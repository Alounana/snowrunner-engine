using System.IO;
using System.Security.Cryptography;
using System.Threading;

/// <summary>
/// 外部磁盘配置变更检测结果。
/// </summary>
internal sealed record ExternalConfigChangeSnapshot(
    bool Changed,
    string[] ChangedFiles,
    string Signature)
{
    internal static readonly ExternalConfigChangeSnapshot Unchanged = new(false, [], "");

    internal string Summary => ChangedFiles.Length == 0 ? "" : string.Join("、", ChangedFiles);
}

/// <summary>
/// 轻量磁盘配置变更感知器（零 WPF 依赖）：
/// 1) 基于纯只读共享打开（OpenReadShared）对比三份 INI 的存在性与 SHA-256 指纹；
/// 2) 对当前接入目录/副本的 INI 所在目录挂接节流 FileSystemWatcher，自动防抖合并写入风暴；
/// 3) 兼容单目录（Config）与多目录布局，任何监听异常均安全降级不崩。
/// </summary>
internal sealed class ConfigChangeMonitor : IDisposable
{
    readonly object gate = new();
    readonly List<FileSystemWatcher> watchers = [];
    readonly int debounceMs;
    Timer? debounceTimer;
    bool disposed;

    internal ConfigChangeMonitor(int debounceMs = 350)
    {
        this.debounceMs = Math.Max(50, debounceMs);
    }

    internal event Action? ChangeDetected;

    internal static ExternalConfigChangeSnapshot DetectExternalChanges(Draft draft)
    {
        if (draft.Version == null) return ExternalConfigChangeSnapshot.Unchanged;
        string root = draft.Version.DirectoryPath;
        var changed = new List<string>();
        var sigParts = new List<string>();

        foreach (var (name, location) in draft.Version.Layout.Ini)
        {
            var baseline = draft.Files.GetValueOrDefault(name);
            string path = Path.Combine(root, location.Relative);
            var (diskState, diskFingerprint) = ProbeFileState(path);

            string baseState = baseline?.State ?? "Missing";
            string baseFingerprint = baseline?.Fingerprint ?? "";

            bool differs = !string.Equals(baseState, diskState, StringComparison.Ordinal) ||
                (diskState == "Present" && !string.Equals(baseFingerprint, diskFingerprint, StringComparison.OrdinalIgnoreCase));
            if (differs)
            {
                changed.Add(name);
                sigParts.Add($"{name}:{diskState}:{diskFingerprint}");
            }
        }

        if (changed.Count == 0) return ExternalConfigChangeSnapshot.Unchanged;
        return new ExternalConfigChangeSnapshot(true, changed.ToArray(), string.Join("|", sigParts));
    }

    static (string State, string Fingerprint) ProbeFileState(string path)
    {
        try
        {
            using var stream = FileAccessBoundary.OpenReadShared(path);
            if (stream.Length <= 0 || stream.Length > 4 * 1024 * 1024)
                return ("Unreadable", "");
            byte[] raw = new byte[stream.Length];
            stream.ReadExactly(raw);
            return ("Present", Convert.ToHexString(SHA256.HashData(raw)));
        }
        catch (Exception ex) when (ex is FileNotFoundException or DirectoryNotFoundException)
        {
            return ("Missing", "");
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            return ("Unreadable", "");
        }
    }

    internal void Watch(Draft? draft)
    {
        var dirs = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        if (draft?.Version != null)
        {
            string root = draft.Version.DirectoryPath;
            foreach (var location in draft.Version.Layout.Ini.Values)
            {
                string full = Path.Combine(root, location.Relative);
                string? dir = Path.GetDirectoryName(full);
                if (!string.IsNullOrWhiteSpace(dir)) dirs.Add(dir);
            }
        }
        WatchDirectories(dirs);
    }

    internal void WatchDirectories(IEnumerable<string> directories)
    {
        lock (gate)
        {
            ClearWatchersLocked();
            if (disposed) return;

            foreach (string dir in directories)
            {
                if (string.IsNullOrWhiteSpace(dir) || !Directory.Exists(dir)) continue;
                try
                {
                    var watcher = new FileSystemWatcher(dir, "*.ini")
                    {
                        IncludeSubdirectories = false,
                        NotifyFilter = NotifyFilters.LastWrite | NotifyFilters.FileName | NotifyFilters.Size | NotifyFilters.CreationTime
                    };
                    watcher.Changed += OnWatcherEvent;
                    watcher.Created += OnWatcherEvent;
                    watcher.Deleted += OnWatcherEvent;
                    watcher.Renamed += OnWatcherRenamed;
                    watcher.Error += OnWatcherError;
                    watcher.EnableRaisingEvents = true;
                    watchers.Add(watcher);
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException)
                {
                    // Fallback to activation/explicit polling if directory cannot be watched.
                }
            }
        }
    }

    internal void Stop()
    {
        lock (gate)
        {
            ClearWatchersLocked();
            debounceTimer?.Dispose();
            debounceTimer = null;
        }
    }

    void OnWatcherEvent(object sender, FileSystemEventArgs e) => ScheduleSignal();
    void OnWatcherRenamed(object sender, RenamedEventArgs e) => ScheduleSignal();
    void OnWatcherError(object sender, ErrorEventArgs e) => ScheduleSignal();

    void ScheduleSignal()
    {
        lock (gate)
        {
            if (disposed) return;
            if (debounceTimer == null)
                debounceTimer = new Timer(_ => EmitSignal(), null, debounceMs, Timeout.Infinite);
            else
                debounceTimer.Change(debounceMs, Timeout.Infinite);
        }
    }

    void EmitSignal()
    {
        Action? handler;
        lock (gate)
        {
            if (disposed) return;
            handler = ChangeDetected;
        }
        try { handler?.Invoke(); }
        catch { /* Observer failure must never crash background timer thread. */ }
    }

    void ClearWatchersLocked()
    {
        foreach (var watcher in watchers)
        {
            try
            {
                watcher.EnableRaisingEvents = false;
                watcher.Changed -= OnWatcherEvent;
                watcher.Created -= OnWatcherEvent;
                watcher.Deleted -= OnWatcherEvent;
                watcher.Renamed -= OnWatcherRenamed;
                watcher.Error -= OnWatcherError;
                watcher.Dispose();
            }
            catch { }
        }
        watchers.Clear();
    }

    public void Dispose()
    {
        lock (gate)
        {
            if (disposed) return;
            disposed = true;
            ClearWatchersLocked();
            debounceTimer?.Dispose();
            debounceTimer = null;
        }
    }
}
