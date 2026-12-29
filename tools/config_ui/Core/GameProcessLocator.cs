using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;

internal enum ProcessAccessLevel
{
    LimitedHandle,
    KernelSnapshotOnly,
    Unreadable
}

internal sealed record GameProcessSnapshot(
    int Pid,
    int SessionId,
    string? ImagePath,
    DateTime? StartUtc,
    string? LaunchKey,
    ProcessAccessLevel AccessLevel,
    bool MatchesTarget);

/// <summary>
/// Single source of truth for discovering same-session game/helper processes,
/// normalizing Steam/junction image paths, and querying process state without
/// requiring full handle permissions.
/// </summary>
internal static class GameProcessLocator
{
    static readonly StringComparer Names = StringComparer.OrdinalIgnoreCase;
    const uint ProcessQueryLimitedInformation = 0x1000;
    const uint StillActive = 259;

    internal sealed class LiveProcessQuery : IDisposable
    {
        readonly Dictionary<int, Process> owned;
        internal GameProcessSnapshot[] Snapshots { get; }
        internal int UnreadableCount { get; }
        internal int OtherTargetCount { get; }
        internal int TotalAlive { get; }

        internal LiveProcessQuery(
            Dictionary<int, Process> owned,
            GameProcessSnapshot[] snapshots,
            int unreadable,
            int otherTarget,
            int totalAlive)
        {
            this.owned = owned;
            Snapshots = snapshots;
            UnreadableCount = unreadable;
            OtherTargetCount = otherTarget;
            TotalAlive = totalAlive;
        }

        internal Process GetProcess(int pid) => owned[pid];

        internal Process DetachProcess(int pid)
        {
            var process = owned[pid];
            owned.Remove(pid);
            return process;
        }

        public void Dispose()
        {
            foreach (var p in owned.Values) p.Dispose();
            owned.Clear();
        }
    }

    // Steam may report SnowRunner\.\Sources\Bin for the EXE and omit the dot for its DLLs.
    // Do not apply this to paths supplied by a receipt.
    internal static string ModulePath(string path)
    {
        while (path.Contains(@"\.\", StringComparison.Ordinal))
            path = path.Replace(@"\.\", @"\", StringComparison.Ordinal);
        return path;
    }

    internal static bool GamePath(string bin, string? path)
    {
        if (path == null) return false;
        string normalized = ModulePath(path);
        string expected = Path.Combine(Path.TrimEndingDirectorySeparator(bin), "SnowRunner.exe");
        return Names.Equals(normalized, expected) || FileAccessBoundary.SameFileObject(expected, normalized);
    }

    internal static SafeProcessHandle? TryOpenLimitedHandle(int pid)
    {
        if (pid <= 0) return null;
        try
        {
            var h = OpenProcess(ProcessQueryLimitedInformation, false, pid);
            if (!h.IsInvalid) return h;
            h.Dispose();
            return null;
        }
        catch { return null; }
    }

    internal static bool TryGetExitCode(SafeProcessHandle? limited, out uint exitCode)
    {
        exitCode = 0;
        return limited != null && !limited.IsInvalid && GetExitCodeProcess(limited, out exitCode);
    }

    internal static LiveProcessQuery Query(string processName, string? expectedBin = null, bool excludeSelf = false)
    {
        var raw = Process.GetProcessesByName(processName);
        var owned = new Dictionary<int, Process>(raw.Length);
        var duplicates = new List<Process>();
        var snapshots = new List<GameProcessSnapshot>();
        int unreadable = 0, otherTarget = 0, totalAlive = 0;
        Dictionary<int, (long CreateTimeFt, double CpuMs, int SessionId)>? kernelTable = null;

        bool TryLookupKernel(int pid, out long createTimeFt, out double cpuMs, out int kernelSessionId)
        {
            kernelTable ??= SnapshotAllProcessInfoNoHandle();
            if (kernelTable != null && kernelTable.TryGetValue(pid, out var entry))
            {
                createTimeFt = entry.CreateTimeFt;
                cpuMs = entry.CpuMs;
                kernelSessionId = entry.SessionId;
                return true;
            }
            createTimeFt = 0;
            cpuMs = 0;
            kernelSessionId = -1;
            return false;
        }

        try
        {
            using var self = Process.GetCurrentProcess();
            int selfSession = self.SessionId;
            int selfPid = self.Id;

            foreach (var p in raw)
            {
                int pid;
                try { pid = p.Id; }
                catch { duplicates.Add(p); continue; }
                if (!owned.TryAdd(pid, p)) { duplicates.Add(p); continue; }
                if (excludeSelf && pid == selfPid) continue;
                int sessionId;
                bool sessionKnown = TryGetSessionId(p, pid, out sessionId);
                if (!sessionKnown && TryLookupKernel(pid, out _, out _, out int kSession) && kSession >= 0)
                {
                    sessionId = kSession;
                    sessionKnown = true;
                }
                if (sessionKnown && sessionId != selfSession) continue;

                using var limited = OpenProcess(ProcessQueryLimitedInformation, false, pid);
                int openErr = limited.IsInvalid ? Marshal.GetLastWin32Error() : 0;
                bool hasLimited = !limited.IsInvalid;

                bool alive;
                if (hasLimited)
                {
                    alive = !GetExitCodeProcess(limited, out uint code) || code == StillActive;
                }
                else if (openErr == 87) // ERROR_INVALID_PARAMETER: PID no longer exists
                {
                    alive = false;
                }
                else
                {
                    alive = TryLookupKernel(pid, out _, out _, out _);
                }
                if (!alive) continue;

                totalAlive++;

                string? image = null;
                DateTime? startUtc = null;
                ProcessAccessLevel access;

                if (hasLimited)
                {
                    access = ProcessAccessLevel.LimitedHandle;
                    image = QueryImagePathFromHandle(limited);
                    if (GetProcessTimes(limited, out long created, out _, out _, out _) && created > 0)
                        startUtc = DateTime.FromFileTimeUtc(created);
                }
                else
                {
                    access = ProcessAccessLevel.KernelSnapshotOnly;
                }

                if (image == null && NtQueryImagePath(pid) is string ntPath && ntPath.Length > 0)
                    image = ModulePath(ntPath);
                if (image == null)
                    image = TryQueryMainModulePath(p);

                if (startUtc == null && TryLookupKernel(pid, out long ft, out _, out _) && ft > 0)
                    startUtc = DateTime.FromFileTimeUtc(ft);
                if (startUtc == null && TryReadProcessStartTime(p, out DateTime managedStart))
                    startUtc = managedStart;

                if (image == null && startUtc == null)
                    access = ProcessAccessLevel.Unreadable;

                string? launchKey = startUtc is DateTime dt
                    ? PluginTools.LaunchKey(pid, dt.ToFileTimeUtc())
                    : null;

                if (expectedBin == null)
                {
                    if (image == null && !IsExited(p, hasLimited ? limited : null)) unreadable++;
                    snapshots.Add(new GameProcessSnapshot(pid, sessionId, image, startUtc, launchKey, access, true));
                    continue;
                }

                if (image == null)
                {
                    if (!IsExited(p, hasLimited ? limited : null)) unreadable++;
                    continue;
                }

                if (GamePath(expectedBin, image))
                    snapshots.Add(new GameProcessSnapshot(pid, sessionId, image, startUtc, launchKey, access, true));
                else
                    otherTarget++;
            }

            foreach (var d in duplicates) d.Dispose();
            return new LiveProcessQuery(owned, snapshots.ToArray(), unreadable, otherTarget, totalAlive);
        }
        catch
        {
            foreach (var d in duplicates) d.Dispose();
            foreach (var p in owned.Values) p.Dispose();
            throw;
        }
    }

    internal static bool HasRunningGameInSession(string? targetBin = null)
    {
        using var query = Query("SnowRunner", targetBin);
        if (targetBin == null) return query.TotalAlive > 0;
        return query.Snapshots.Length > 0 || query.UnreadableCount > 0;
    }

    internal static void EnsureGameClosed(string? targetBin = null)
    {
        if (HasRunningGameInSession(targetBin))
            throw new IOException(targetBin == null
                ? T("请先完全退出 SnowRunner。")
                : T("请先完全退出目标目录中的 SnowRunner（{0}）。", targetBin));
    }

    internal static bool IsGameProcess(Process process, string bin)
    {
        string? image = QueryImagePath(process);
        return image != null && GamePath(bin, image);
    }

    // Steam-launched or elevated SnowRunner can deny Process.MainModule or even
    // OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION) when SRConfig runs under a
    // lower-privilege / restricted token. Try limited OpenProcess first, then
    // kernel NtQuerySystemInformation(SystemProcessIdInformation = 88) which needs
    // no process handle, falling back to MainModule last.
    internal static string? QueryImagePath(Process process)
    {
        try
        {
            using var handle = OpenProcess(ProcessQueryLimitedInformation, false, process.Id);
            if (!handle.IsInvalid && QueryImagePathFromHandle(handle) is string p)
                return p;
        }
        catch (Exception ex) when (ex is InvalidOperationException or
            System.ComponentModel.Win32Exception or UnauthorizedAccessException or NotSupportedException)
        { }
        if (NtQueryImagePath(process.Id) is string ntPath && ntPath.Length > 0)
            return ModulePath(ntPath);
        return TryQueryMainModulePath(process);
    }

    static string? QueryImagePathFromHandle(SafeProcessHandle handle)
    {
        int length = 32768;
        var path = new StringBuilder(length);
        return QueryFullProcessImageNameW(handle, 0, path, ref length) && length > 0
            ? ModulePath(path.ToString())
            : null;
    }

    static string? TryQueryMainModulePath(Process process)
    {
        try
        {
            if (process.MainModule?.FileName is string path && path.Length > 0)
                return ModulePath(path);
        }
        catch (Exception ex) when (ex is InvalidOperationException or
            System.ComponentModel.Win32Exception or UnauthorizedAccessException or NotSupportedException)
        { }
        return null;
    }

    static bool TryReadProcessStartTime(Process process, out DateTime startUtc)
    {
        try
        {
            startUtc = process.StartTime.ToUniversalTime();
            return true;
        }
        catch (Exception ex) when (ex is InvalidOperationException or
            System.ComponentModel.Win32Exception or UnauthorizedAccessException or NotSupportedException)
        {
            startUtc = default;
            return false;
        }
    }

    internal static string? NtQueryImagePath(int pid)
    {
        if (pid <= 0) return null;
        int capBytes = 1024;
        for (int attempt = 0; attempt < 2; attempt++)
        {
            IntPtr buffer = Marshal.AllocHGlobal(capBytes);
            try
            {
                var info = new SystemProcessIdInfo
                {
                    ProcessId = (IntPtr)pid,
                    ImageName = new UnicodeString { Length = 0, MaximumLength = (ushort)Math.Min(capBytes, 65534), Buffer = buffer }
                };
                int st = NtQuerySystemInformationPid(88, ref info, Marshal.SizeOf<SystemProcessIdInfo>(), out _);
                if (unchecked((uint)st) == 0xC0000004 && info.ImageName.MaximumLength > capBytes)
                {
                    capBytes = info.ImageName.MaximumLength;
                    continue;
                }
                if (st != 0 || info.ImageName.Length == 0) return null;
                string raw = Marshal.PtrToStringUni(info.ImageName.Buffer, info.ImageName.Length / 2);
                return NtDevicePathToDosPath(raw);
            }
            catch { return null; }
            finally { Marshal.FreeHGlobal(buffer); }
        }
        return null;
    }

    static string NtDevicePathToDosPath(string ntPath)
    {
        if (!ntPath.StartsWith(@"\Device\", StringComparison.OrdinalIgnoreCase))
            return ntPath;
        var dev = new StringBuilder(512);
        foreach (string driveRoot in Environment.GetLogicalDrives())
        {
            string drive = driveRoot.TrimEnd('\\');
            if (drive.Length != 2) continue;
            dev.Clear();
            if (QueryDosDeviceW(drive, dev, dev.Capacity) == 0) continue;
            string prefix = dev.ToString();
            if (prefix.Length == 0) continue;
            if (ntPath.StartsWith(prefix + @"\", StringComparison.OrdinalIgnoreCase))
                return drive + ntPath[prefix.Length..];
            if (ntPath.Equals(prefix, StringComparison.OrdinalIgnoreCase))
                return drive;
        }
        return ntPath;
    }

    static Dictionary<int, (long CreateTimeFt, double CpuMs, int SessionId)>? SnapshotAllProcessInfoNoHandle()
    {
        if (IntPtr.Size != 8) return null;
        int size = 512 * 1024;
        for (int attempt = 0; attempt < 4; attempt++)
        {
            IntPtr buf = Marshal.AllocHGlobal(size);
            try
            {
                int st = NtQuerySystemInformationBuf(5, buf, size, out int retLen);
                if (unchecked((uint)st) == 0xC0000004)
                {
                    size = Math.Max(size * 2, retLen + 65536);
                    continue;
                }
                if (st != 0) return null;
                var map = new Dictionary<int, (long, double, int)>();
                IntPtr cur = buf;
                while (true)
                {
                    int next = Marshal.ReadInt32(cur, 0);
                    long rawPid = Marshal.ReadIntPtr(cur, 0x50).ToInt64();
                    if (rawPid is > 0 and <= int.MaxValue)
                    {
                        long createTimeFt = Marshal.ReadInt64(cur, 0x20);
                        long userTime = Marshal.ReadInt64(cur, 0x28);
                        long kernelTime = Marshal.ReadInt64(cur, 0x30);
                        int sessionId = Marshal.ReadInt32(cur, 0x64);
                        map[(int)rawPid] = (createTimeFt, (userTime + kernelTime) / 10000.0, sessionId);
                    }
                    if (next == 0) return map;
                    cur = IntPtr.Add(cur, next);
                }
            }
            catch { return null; }
            finally { Marshal.FreeHGlobal(buf); }
        }
        return null;
    }

    internal static bool TryQueryInfoNoHandle(int pid, out long createTimeFt, out double cpuMs)
    {
        createTimeFt = 0;
        cpuMs = 0;
        if (pid <= 0 || IntPtr.Size != 8) return false;
        int size = 512 * 1024;
        for (int attempt = 0; attempt < 4; attempt++)
        {
            IntPtr buf = Marshal.AllocHGlobal(size);
            try
            {
                int st = NtQuerySystemInformationBuf(5, buf, size, out int retLen);
                if (unchecked((uint)st) == 0xC0000004)
                {
                    size = Math.Max(size * 2, retLen + 65536);
                    continue;
                }
                if (st != 0) return false;
                IntPtr cur = buf;
                while (true)
                {
                    int next = Marshal.ReadInt32(cur, 0);
                    if (Marshal.ReadIntPtr(cur, 0x50).ToInt64() == pid)
                    {
                        createTimeFt = Marshal.ReadInt64(cur, 0x20);
                        long userTime = Marshal.ReadInt64(cur, 0x28);
                        long kernelTime = Marshal.ReadInt64(cur, 0x30);
                        cpuMs = (userTime + kernelTime) / 10000.0;
                        return true;
                    }
                    if (next == 0) return false;
                    cur = IntPtr.Add(cur, next);
                }
            }
            catch { return false; }
            finally { Marshal.FreeHGlobal(buf); }
        }
        return false;
    }

    static bool TryGetSessionId(Process process, int pid, out int sessionId)
    {
        if (pid > 0 && ProcessIdToSessionId((uint)pid, out uint rawSession))
        {
            sessionId = unchecked((int)rawSession);
            return true;
        }
        try
        {
            sessionId = process.SessionId;
            return true;
        }
        catch (Exception ex) when (ex is InvalidOperationException or
            System.ComponentModel.Win32Exception or UnauthorizedAccessException or NotSupportedException)
        {
            sessionId = -1;
            return false;
        }
    }

    static bool IsSameSession(Process process, int expectedSessionId, out int sessionId)
    {
        int pid = 0;
        try { pid = process.Id; } catch { }
        if (TryGetSessionId(process, pid, out sessionId))
            return sessionId == expectedSessionId;
        if (pid > 0 && SnapshotAllProcessInfoNoHandle() is { } map && map.TryGetValue(pid, out var info))
        {
            sessionId = info.SessionId;
            return sessionId == expectedSessionId;
        }
        // On AccessDenied without definitive session info, do not drop elevated same-session candidates early.
        sessionId = -1;
        return true;
    }

    internal static bool IsSameSession(Process process, int sessionId) =>
        IsSameSession(process, sessionId, out _);

    internal static bool IsExited(Process process, SafeProcessHandle? limited = null)
    {
        if (limited != null && !limited.IsInvalid && GetExitCodeProcess(limited, out uint code))
            return code != StillActive;
        try { return process.HasExited; }
        catch (Exception ex) when (ex is InvalidOperationException or
            System.ComponentModel.Win32Exception or UnauthorizedAccessException or NotSupportedException)
        {
            try
            {
                using var h = OpenProcess(ProcessQueryLimitedInformation, false, process.Id);
                if (!h.IsInvalid)
                    return GetExitCodeProcess(h, out uint c) && c != StillActive;
                int err = Marshal.GetLastWin32Error();
                if (err == 87) return true; // ERROR_INVALID_PARAMETER: PID no longer exists
                // ERROR_ACCESS_DENIED (5) or similar: verify liveness via handle-free kernel process snapshot
                return !TryQueryInfoNoHandle(process.Id, out _, out _);
            }
            catch { return !TryQueryInfoNoHandle(process.Id, out _, out _); }
        }
    }

    internal static bool TryGetStartTimeUtc(Process process, out DateTime startUtc, SafeProcessHandle? limited = null)
    {
        if (limited != null && !limited.IsInvalid && GetProcessTimes(limited, out long created, out _, out _, out _))
        {
            startUtc = DateTime.FromFileTimeUtc(created);
            return true;
        }
        try
        {
            using var h = OpenProcess(ProcessQueryLimitedInformation, false, process.Id);
            if (!h.IsInvalid && GetProcessTimes(h, out long created2, out _, out _, out _))
            {
                startUtc = DateTime.FromFileTimeUtc(created2);
                return true;
            }
        }
        catch (Exception ex) when (ex is InvalidOperationException or
            System.ComponentModel.Win32Exception or UnauthorizedAccessException or NotSupportedException)
        { }
        if (TryQueryInfoNoHandle(process.Id, out long ft, out _) && ft > 0)
        {
            startUtc = DateTime.FromFileTimeUtc(ft);
            return true;
        }
        return TryReadProcessStartTime(process, out startUtc);
    }

    internal static bool TryGetExitInfo(Process process, SafeProcessHandle? limited,
        out uint exitCode, out DateTime exitUtc)
    {
        if (limited != null && !limited.IsInvalid &&
            GetExitCodeProcess(limited, out uint code) && code != StillActive &&
            GetProcessTimes(limited, out _, out long exited, out _, out _))
        {
            exitCode = code;
            exitUtc = exited > 0 ? DateTime.FromFileTimeUtc(exited) : DateTime.UtcNow;
            return true;
        }
        try
        {
            exitCode = unchecked((uint)process.ExitCode);
            exitUtc = process.ExitTime.ToUniversalTime();
            return true;
        }
        catch (Exception ex) when (ex is InvalidOperationException or
            System.ComponentModel.Win32Exception or UnauthorizedAccessException or NotSupportedException)
        {
            exitCode = 0;
            exitUtc = default;
            return false;
        }
    }

    internal static double TryGetCpuMs(Process process, SafeProcessHandle? limited = null)
    {
        if (limited != null && !limited.IsInvalid && GetProcessTimes(limited, out _, out _, out long kernel, out long user))
            return (kernel + user) / 10000.0;
        if (TryQueryInfoNoHandle(process.Id, out _, out double cpu))
            return cpu;
        try { return process.TotalProcessorTime.TotalMilliseconds; }
        catch { return 0; }
    }

    internal static bool TryQueryWindowState(int pid, out bool hasWindow, out bool isHung)
    {
        hasWindow = false;
        isHung = false;
        if (pid <= 0) return false;
        IntPtr primary = IntPtr.Zero;
        IntPtr fallback = IntPtr.Zero;
        bool ok = EnumWindows((hwnd, _) =>
        {
            GetWindowThreadProcessId(hwnd, out uint winPid);
            if (winPid != (uint)pid || !IsWindowVisible(hwnd)) return true;
            if (fallback == IntPtr.Zero) fallback = hwnd;
            if (GetWindow(hwnd, 4u) == IntPtr.Zero)
            {
                primary = hwnd;
                return false;
            }
            return true;
        }, IntPtr.Zero);
        IntPtr target = primary != IntPtr.Zero ? primary : fallback;
        if (target == IntPtr.Zero) return ok;
        hasWindow = true;
        try { isHung = IsHungAppWindow(target); }
        catch { isHung = false; }
        return true;
    }

    internal static void WaitForParentExit(int parentId, int timeoutMs = 30000)
    {
        var deadline = Stopwatch.StartNew();
        try
        {
            using var previous = Process.GetProcessById(parentId);
            if (!previous.WaitForExit(timeoutMs)) throw new IOException(T("原窗口尚未退出"));
            return;
        }
        catch (ArgumentException) { return; }
        catch (InvalidOperationException) { return; }
        catch (System.ComponentModel.Win32Exception) { }

        while (deadline.ElapsedMilliseconds < timeoutMs)
        {
            try
            {
                using var probe = Process.GetProcessById(parentId);
                if (IsExited(probe)) return;
            }
            catch (ArgumentException) { return; }
            catch (InvalidOperationException) { return; }
            catch (System.ComponentModel.Win32Exception) { }
            int remain = Math.Max(1, timeoutMs - (int)deadline.ElapsedMilliseconds);
            System.Threading.Thread.Sleep(Math.Min(100, remain));
        }
        throw new IOException(T("原窗口尚未退出"));
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool ProcessIdToSessionId(uint dwProcessId, out uint pSessionId);

    [DllImport("kernel32.dll", SetLastError = true)]
    static extern SafeProcessHandle OpenProcess(uint access, bool inherit, int pid);

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool QueryFullProcessImageNameW(SafeProcessHandle process, uint flags, StringBuilder path, ref int length);

    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool GetProcessTimes(SafeProcessHandle process, out long creation, out long exit,
        out long kernel, out long user);

    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool GetExitCodeProcess(SafeProcessHandle process, out uint code);

    [StructLayout(LayoutKind.Sequential)]
    struct UnicodeString { public ushort Length, MaximumLength; public IntPtr Buffer; }

    [StructLayout(LayoutKind.Sequential)]
    struct SystemProcessIdInfo { public IntPtr ProcessId; public UnicodeString ImageName; }

    [DllImport("ntdll.dll", EntryPoint = "NtQuerySystemInformation")]
    static extern int NtQuerySystemInformationPid(int cls, ref SystemProcessIdInfo info, int len, out int retLen);

    [DllImport("ntdll.dll", EntryPoint = "NtQuerySystemInformation")]
    static extern int NtQuerySystemInformationBuf(int cls, IntPtr buf, int len, out int retLen);

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern uint QueryDosDeviceW(string deviceName, StringBuilder targetPath, int maxChars);

    delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);
    [DllImport("user32.dll")]
    static extern bool EnumWindows(EnumWindowsProc lpEnumFunc, IntPtr lParam);
    [DllImport("user32.dll")]
    static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint processId);
    [DllImport("user32.dll")]
    static extern bool IsWindowVisible(IntPtr hWnd);
    [DllImport("user32.dll")]
    static extern IntPtr GetWindow(IntPtr hWnd, uint uCmd);
    [DllImport("user32.dll")]
    static extern bool IsHungAppWindow(IntPtr hWnd);
}
