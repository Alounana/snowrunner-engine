using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using Microsoft.Win32.SafeHandles;

/// <summary>
/// Centralized file read/pin semantics and reparse-point boundary checks for SRConfig Core.
/// Distinguishes pure read-only observation (<see cref="OpenReadShared"/>) from intentional
/// TOCTOU write-lock pinning (<see cref="OpenPinnedForCommit"/>).
/// </summary>
internal static class FileAccessBoundary
{
    static readonly StringComparer Names = StringComparer.OrdinalIgnoreCase;

    // Same volume and file index representation as InstallFile.Check in the installer.
    [StructLayout(LayoutKind.Sequential)]
    internal struct FileInfoByHandle
    {
        public uint Attributes, CreatedLo, CreatedHi, AccessLo, AccessHi, WriteLo, WriteHi,
            Volume, SizeHi, SizeLo, Links, IndexHi, IndexLo;
    }

    /// <summary>
    /// Pure read-only observation open: allows concurrent writers/deleters (game/AV/editor)
    /// and retries bounded transient sharing/lock violations.
    /// </summary>
    internal static FileStream OpenReadShared(string path)
    {
        for (int attempt = 0; ; attempt++)
        {
            try
            {
                return File.Open(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            }
            catch (IOException ex) when ((uint)ex.HResult is 0x80070020 or 0x80070021 && attempt < 4)
            {
                System.Threading.Thread.Sleep(25 * (attempt + 1));
            }
        }
    }

    internal static byte[] ReadAllBytesShared(string path)
    {
        using var stream = OpenReadShared(path);
        using var copy = new MemoryStream(stream.CanSeek && stream.Length <= int.MaxValue ? (int)stream.Length : 0);
        stream.CopyTo(copy);
        return copy.ToArray();
    }

    internal static string ReadAllTextShared(string path, Encoding? encoding = null)
    {
        using var stream = OpenReadShared(path);
        using var reader = new StreamReader(stream, encoding ?? Encoding.UTF8, detectEncodingFromByteOrderMarks: true);
        return reader.ReadToEnd();
    }

    /// <summary>
    /// Intentional TOCTOU write-lock pin: allows concurrent readers (<see cref="FileShare.Read"/>)
    /// while blocking concurrent writes and deletes until the commit or verification scope exits.
    /// </summary>
    internal static FileStream OpenPinnedForCommit(string path) =>
        File.Open(path, FileMode.Open, FileAccess.Read, FileShare.Read);

    internal static string Digest(string path)
    {
        using var input = OpenReadShared(path);
        return Convert.ToHexString(SHA256.HashData(input));
    }

    // FileStream expands long paths for managed IO. Match it for native handles.
    internal static string NativePath(string path)
    {
        if (path.Length < 248 || path.StartsWith(@"\\?\", StringComparison.Ordinal)) return path;
        string full = Path.GetFullPath(path);
        return full.StartsWith(@"\\", StringComparison.Ordinal) ? @"\\?\UNC\" + full[2..] : @"\\?\" + full;
    }

    internal static string NormalizeDir(string path) =>
        Path.TrimEndingDirectorySeparator(Path.GetFullPath(path));

    const uint IoReparseTagMountPoint = 0xA0000003u;
    const uint IoReparseTagSymlink = 0xA000000Cu;

    /// <summary>
    /// Returns true only when <paramref name="path"/> is an actual path-redirecting reparse point
    /// (symbolic link or NTFS mount point / directory junction). Non-redirecting reparse points
    /// such as OneDrive Cloud Files or NTFS Deduplication return false.
    /// </summary>
    internal static bool IsPathRedirectReparsePoint(string path)
    {
        var attr = File.GetAttributes(path);
        if (!attr.HasFlag(FileAttributes.ReparsePoint)) return false;
        string target = Path.TrimEndingDirectorySeparator(Path.GetFullPath(path));
        if (target.Length <= 3 && target.EndsWith(":", StringComparison.Ordinal)) return false;
        IntPtr find = FindFirstFileW(NativePath(target), out var data);
        if (find == IntPtr.Zero || find == new IntPtr(-1)) return true;
        try
        {
            uint tag = data.dwReserved0;
            return tag is IoReparseTagMountPoint or IoReparseTagSymlink;
        }
        finally
        {
            FindClose(find);
        }
    }

    internal static void NoLink(string path)
    {
        if (IsPathRedirectReparsePoint(path))
            throw new IOException(T("不处理链接或重定向路径 {0}", path));
    }

    /// <summary>
    /// Rejects reparse points on <paramref name="path"/> and every directory strictly below
    /// <paramref name="boundaryRoot"/>, without rejecting OS mount points or junctions on or
    /// above <paramref name="boundaryRoot"/>.
    /// </summary>
    internal static void NoLinkWithin(string path, string boundaryRoot)
    {
        string bound = NormalizeDir(boundaryRoot);
        string full = NormalizeDir(path);
        if (Names.Equals(full, bound)) return;
        for (var d = new DirectoryInfo(full); d != null; d = d.Parent)
        {
            string cur = Path.TrimEndingDirectorySeparator(d.FullName);
            if (Names.Equals(cur, bound)) break;
            try
            {
                NoLink(cur);
            }
            catch (Exception ex) when (ex is FileNotFoundException or DirectoryNotFoundException) { }
            if (!cur.StartsWith(bound + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)) break;
        }
    }

    /// <summary>
    /// Ensures <paramref name="dir"/> exists while permitting mount points / junctions on or above
    /// <paramref name="boundaryRoot"/> and strictly forbidding reparse points strictly below it.
    /// </summary>
    internal static void PrepareDirectoryWithin(string dir, string? boundaryRoot = null)
    {
        if (!Path.IsPathFullyQualified(dir)) throw new IOException(T("无法定位写入目录 ") + dir);
        if (boundaryRoot != null)
        {
            if (!Path.IsPathFullyQualified(boundaryRoot)) throw new IOException(T("无法定位边界目录 ") + boundaryRoot);
            string normDir = NormalizeDir(dir);
            string normBound = NormalizeDir(boundaryRoot);
            bool withinBoundary = Names.Equals(normDir, normBound) ||
                normDir.StartsWith(normBound + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase);
            if (withinBoundary)
            {
                NoLinkWithin(normDir, normBound);
                Directory.CreateDirectory(normDir);
                NoLinkWithin(normDir, normBound);
                return;
            }
        }
        Directory.CreateDirectory(dir);
        NoLink(dir);
    }

    internal static void CheckSingle(FileStream file)
    {
        if (!GetFileInformationByHandle(file.SafeFileHandle, out var info) ||
            (info.Attributes & 0x10) != 0 || (info.IndexHi | info.IndexLo) == 0)
            throw new IOException(T("无法确认目标文件句柄身份 ") + file.Name);
    }

    internal static bool GetFileInfo(SafeFileHandle handle, out FileInfoByHandle info) =>
        GetFileInformationByHandle(handle, out info);

    internal static bool SameFileObject(string pathA, string pathB)
    {
        try
        {
            using var fa = OpenReadShared(pathA);
            using var fb = OpenReadShared(pathB);
            return GetFileInformationByHandle(fa.SafeFileHandle, out var ia) &&
                   GetFileInformationByHandle(fb.SafeFileHandle, out var ib) &&
                   ia.Volume == ib.Volume && ia.IndexHi == ib.IndexHi && ia.IndexLo == ib.IndexLo &&
                   (ia.IndexHi | ia.IndexLo) != 0;
        }
        catch { return false; }
    }

    internal static bool SameDirectoryObject(string dirA, string dirB)
    {
        try
        {
            using var ha = CreateFileW(NativePath(dirA), 0x80u, 7u, IntPtr.Zero, 3u, 0x02000000u, IntPtr.Zero);
            using var hb = CreateFileW(NativePath(dirB), 0x80u, 7u, IntPtr.Zero, 3u, 0x02000000u, IntPtr.Zero);
            if (ha.IsInvalid || hb.IsInvalid) return false;
            return GetFileInformationByHandle(ha, out var ia) &&
                   GetFileInformationByHandle(hb, out var ib) &&
                   ia.Volume == ib.Volume && ia.IndexHi == ib.IndexHi && ia.IndexLo == ib.IndexLo &&
                   (ia.IndexHi | ia.IndexLo) != 0;
        }
        catch { return false; }
    }

    internal static bool IsPathInsideDirectory(string filePath, string dirPath)
    {
        string normDir = NormalizeDir(dirPath);
        string normFile = GameProcessLocator.ModulePath(filePath);
        if (normFile.StartsWith(normDir + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
            return true;
        try
        {
            for (var cur = Directory.GetParent(normFile); cur != null; cur = cur.Parent)
                if (SameDirectoryObject(cur.FullName, normDir)) return true;
        }
        catch { }
        return false;
    }

    internal readonly record struct IntegrityLevel(uint Rid, string Name, string Sid)
    {
        internal bool IsKnown => Rid != uint.MaxValue;
        internal static IntegrityLevel FromRid(uint rid) => rid switch
        {
            < 0x1000 => new(rid, T("未受信任 (Untrusted)"), $"S-1-16-{rid}"),
            < 0x2000 => new(rid, T("低完整性 (Low)"), $"S-1-16-{rid}"),
            < 0x3000 => new(rid, T("中完整性 (Medium)"), $"S-1-16-{rid}"),
            < 0x4000 => new(rid, T("高完整性 (High)"), $"S-1-16-{rid}"),
            _ => new(rid, T("系统完整性 (System)"), $"S-1-16-{rid}")
        };
        internal static IntegrityLevel Unknown => new(uint.MaxValue, T("未知"), "");
    }

    internal static IntegrityLevel GetCurrentProcessIntegrityLevel()
    {
        IntPtr token = IntPtr.Zero;
        try
        {
            if (!OpenProcessToken(GetCurrentProcess(), 0x0008u, out token)) return IntegrityLevel.Unknown;
            GetTokenInformation(token, 25, IntPtr.Zero, 0, out uint needed);
            if (needed == 0 || needed > 65536) return IntegrityLevel.Unknown;
            IntPtr buf = Marshal.AllocHGlobal((int)needed);
            try
            {
                if (!GetTokenInformation(token, 25, buf, needed, out _)) return IntegrityLevel.Unknown;
                IntPtr sid = Marshal.ReadIntPtr(buf);
                return ReadIntegrityRidFromSid(sid);
            }
            finally { Marshal.FreeHGlobal(buf); }
        }
        catch { return IntegrityLevel.Unknown; }
        finally { if (token != IntPtr.Zero) CloseHandle(token); }
    }

    internal static IntegrityLevel GetObjectIntegrityLevel(string path)
    {
        try
        {
            string? probe = path;
            while (!string.IsNullOrWhiteSpace(probe) && !Path.Exists(probe))
            {
                string? parent = Path.GetDirectoryName(probe);
                if (string.IsNullOrWhiteSpace(parent) || Names.Equals(parent, probe)) break;
                probe = parent;
            }
            if (string.IsNullOrWhiteSpace(probe) || !Path.Exists(probe)) return IntegrityLevel.Unknown;
            uint err = GetNamedSecurityInfoW(probe, 1, 0x00000010u, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, out IntPtr sacl, out IntPtr sd);
            if (err != 0) return IntegrityLevel.Unknown;
            try
            {
                if (sacl == IntPtr.Zero) return IntegrityLevel.FromRid(0x2000u);
                ushort aceCount = (ushort)Marshal.ReadInt16(sacl, 4);
                for (uint i = 0; i < aceCount; i++)
                {
                    if (!GetAce(sacl, i, out IntPtr ace) || ace == IntPtr.Zero) continue;
                    if (Marshal.ReadByte(ace, 0) != 0x11) continue; // SYSTEM_MANDATORY_LABEL_ACE_TYPE
                    return ReadIntegrityRidFromSid(IntPtr.Add(ace, 8));
                }
                return IntegrityLevel.FromRid(0x2000u);
            }
            finally { if (sd != IntPtr.Zero) LocalFree(sd); }
        }
        catch { return IntegrityLevel.Unknown; }
    }

    static IntegrityLevel ReadIntegrityRidFromSid(IntPtr sid)
    {
        if (sid == IntPtr.Zero) return IntegrityLevel.Unknown;
        IntPtr countPtr = GetSidSubAuthorityCount(sid);
        if (countPtr == IntPtr.Zero) return IntegrityLevel.Unknown;
        byte count = Marshal.ReadByte(countPtr);
        if (count == 0) return IntegrityLevel.Unknown;
        IntPtr ridPtr = GetSidSubAuthority(sid, (uint)(count - 1));
        if (ridPtr == IntPtr.Zero) return IntegrityLevel.Unknown;
        return IntegrityLevel.FromRid((uint)Marshal.ReadInt32(ridPtr));
    }

    internal static string[] FindFileLockHolders(string path)
    {
        if (string.IsNullOrWhiteSpace(path)) return [];
        try
        {
            string full = Path.GetFullPath(path);
            if (!File.Exists(full)) return [];
            string[] ntHolders = FindFileLockHoldersNt(full);
            if (ntHolders.Length > 0) return ntHolders;
            return FindFileLockHoldersRestartManager(full);
        }
        catch { return []; }
    }

    static string FormatLockHolderPid(int pid, string? preferredName = null)
    {
        string name = preferredName?.Trim() ?? "";
        if (string.IsNullOrEmpty(name) && pid == Environment.ProcessId && !string.IsNullOrWhiteSpace(Environment.ProcessPath))
            name = Path.GetFileName(Environment.ProcessPath);
        if (string.IsNullOrEmpty(name))
        {
            string? img = GameProcessLocator.NtQueryImagePath(pid);
            if (!string.IsNullOrWhiteSpace(img)) name = Path.GetFileName(img);
        }
        if (string.IsNullOrEmpty(name))
        {
            try
            {
                using var p = Process.GetProcessById(pid);
                if (!string.IsNullOrWhiteSpace(p.ProcessName)) name = p.ProcessName;
            }
            catch { }
        }
        if (string.IsNullOrEmpty(name)) name = T("未知进程");
        string selfTag = pid == Environment.ProcessId ? T("，当前进程") : "";
        return $"{name} (PID {pid}{selfTag})";
    }

    static string[] FindFileLockHoldersNt(string fullPath)
    {
        try
        {
            using var handle = CreateFileW(NativePath(fullPath), 0x00000080u, 7u, IntPtr.Zero, 3u, 0x02000000u, IntPtr.Zero);
            if (handle.IsInvalid) return [];
            int size = 4096;
            for (int attempt = 0; attempt < 5; attempt++)
            {
                IntPtr buf = Marshal.AllocHGlobal(size);
                try
                {
                    int status = NtQueryInformationFile(handle, out _, buf, (uint)size, 47);
                    if (status is unchecked((int)0xC0000004) or unchecked((int)0x80000005))
                    {
                        size *= 4;
                        if (size > 262144) return [];
                        continue;
                    }
                    if (status != 0) return [];
                    uint rawCount = (uint)Marshal.ReadInt32(buf, 0);
                    int maxEntries = Math.Max(0, (size - IntPtr.Size) / IntPtr.Size);
                    int count = (int)Math.Min(rawCount, (uint)maxEntries);
                    if (count == 0) return [];
                    var seen = new HashSet<int>();
                    var list = new List<string>(count);
                    for (int i = 0; i < count; i++)
                    {
                        long rawPid = Marshal.ReadIntPtr(buf, IntPtr.Size + i * IntPtr.Size).ToInt64();
                        if (rawPid <= 0 || rawPid > int.MaxValue) continue;
                        int pid = (int)rawPid;
                        if (!seen.Add(pid)) continue;
                        list.Add(FormatLockHolderPid(pid));
                    }
                    return list.ToArray();
                }
                finally { Marshal.FreeHGlobal(buf); }
            }
            return [];
        }
        catch { return []; }
    }

    static string[] FindFileLockHoldersRestartManager(string fullPath)
    {
        try
        {
            var key = new char[64];
            if (RmStartSession(out uint session, 0, key) != 0) return [];
            try
            {
                if (RmRegisterResources(session, 1, [fullPath], 0, IntPtr.Zero, 0, null) != 0) return [];
                uint count = 0;
                int rc = RmGetList(session, out uint needed, ref count, null, out _);
                if (rc == 0 || needed == 0) return [];
                if (rc != 234) return []; // ERROR_MORE_DATA
                var infos = new RM_PROCESS_INFO[Math.Min(needed + 4, 64)];
                count = (uint)infos.Length;
                rc = RmGetList(session, out needed, ref count, infos, out _);
                if (rc != 0 || count == 0) return [];
                var seen = new HashSet<int>();
                var list = new List<string>((int)count);
                for (int i = 0; i < count && i < infos.Length; i++)
                {
                    int pid = infos[i].Process.dwProcessId;
                    if (pid <= 0 || !seen.Add(pid)) continue;
                    list.Add(FormatLockHolderPid(pid, infos[i].strAppName));
                }
                return list.ToArray();
            }
            finally { RmEndSession(session); }
        }
        catch { return []; }
    }

    internal static bool IsLowerIntegrityThanTarget(string path)
    {
        var proc = GetCurrentProcessIntegrityLevel();
        var target = GetObjectIntegrityLevel(path);
        return proc.IsKnown && target.IsKnown && proc.Rid < target.Rid;
    }

    internal static int Win32ErrorFromException(Exception ex)
    {
        uint hr = (uint)ex.HResult;
        if ((hr & 0xFFFF0000u) == 0x80070000u) return (int)(hr & 0xFFFFu);
        if (ex is UnauthorizedAccessException) return 5;
        if (ex is Win32Exception w32) return w32.NativeErrorCode;
        return 0;
    }

    internal static string FormatAccessFailure(string stage, string path, Exception ex)
        => FormatAccessFailureCore(stage, path, Win32ErrorFromException(ex), ex.Message);

    internal static string FormatWin32AccessFailure(string stage, string path, int win32Error)
        => FormatAccessFailureCore(stage, path, win32Error, win32Error != 0 ? new Win32Exception(win32Error).Message : "");

    internal static string FormatAccessFailureCore(
        string stage,
        string path,
        int win32Error,
        string detail,
        IntegrityLevel? procOverride = null,
        IntegrityLevel? targetOverride = null,
        string[]? holdersOverride = null)
    {
        var parts = new List<string> { T("阶段：{0}", stage), T("路径：{0}", path) };
        string[] holders = holdersOverride ?? FindFileLockHolders(path);
        if (holders.Length > 0)
            parts.Add(T("实际占用进程：") + string.Join("、", holders));
        else if (win32Error is 5 or 32 or 33)
            parts.Add(T("实际占用进程：未检测到其他进程占用"));

        var proc = procOverride ?? GetCurrentProcessIntegrityLevel();
        var target = targetOverride ?? GetObjectIntegrityLevel(path);
        if (win32Error == 5 && proc.IsKnown && target.IsKnown && proc.Rid < target.Rid)
        {
            string exeNote = "";
            try
            {
                if (!string.IsNullOrWhiteSpace(Environment.ProcessPath))
                {
                    var exeIl = GetObjectIntegrityLevel(Environment.ProcessPath);
                    if (exeIl.IsKnown && exeIl.Rid < 0x2000u)
                        exeNote = T("（当前程序 {0} 带有低完整性标签 {1}）", Environment.ProcessPath, exeIl.Sid);
                }
            }
            catch { }
            parts.Add(T("原因：当前进程完整性级别 {0} ({1}) 低于目标目录 {2} ({3})，Windows MIC 阻止写入{4}；请将发行包解压到非低完整性普通目录并在普通终端重试", proc.Name, proc.Sid, target.Name, target.Sid, exeNote));
        }
        else if (win32Error == 5)
        {
            string attrNote = "";
            try
            {
                if (File.Exists(path))
                {
                    var attr = File.GetAttributes(path);
                    var flags = attr & (FileAttributes.ReadOnly | FileAttributes.Hidden | FileAttributes.System | FileAttributes.ReparsePoint);
                    if (flags != 0) attrNote = T("，文件属性={0}", flags);
                }
            }
            catch { }
            string ilNote = proc.IsKnown && target.IsKnown ? T("（进程={0}，目标={1}）", proc.Name, target.Name) : "";
            parts.Add(T("原因：拒绝访问（可能为权限不足、删除挂起或安全软件拦截{0}）{1}", attrNote, ilNote));
        }
        else if (win32Error is 32 or 33)
        {
            parts.Add(T("原因：文件正被占用或锁定"));
        }

        if (win32Error != 0)
            parts.Add(string.IsNullOrWhiteSpace(detail) ? T("错误：Win32={0}", win32Error) : T("错误：Win32={0} · {1}", win32Error, detail));
        else if (!string.IsNullOrWhiteSpace(detail))
            parts.Add(T("错误：{0}", detail));

        return string.Join(" · ", parts);
    }

    [StructLayout(LayoutKind.Sequential)]
    struct IO_STATUS_BLOCK
    {
        public IntPtr Status;
        public IntPtr Information;
    }

    [StructLayout(LayoutKind.Sequential)]
    struct RM_UNIQUE_PROCESS
    {
        public int dwProcessId;
        public System.Runtime.InteropServices.ComTypes.FILETIME ProcessStartTime;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct RM_PROCESS_INFO
    {
        public RM_UNIQUE_PROCESS Process;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)]
        public string strAppName;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)]
        public string strServiceShortName;
        public uint ApplicationType;
        public uint AppStatus;
        public uint TSSessionId;
        [MarshalAs(UnmanagedType.Bool)]
        public bool bRestartable;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct WIN32_FIND_DATAW
    {
        public uint dwFileAttributes;
        public System.Runtime.InteropServices.ComTypes.FILETIME ftCreationTime;
        public System.Runtime.InteropServices.ComTypes.FILETIME ftLastAccessTime;
        public System.Runtime.InteropServices.ComTypes.FILETIME ftLastWriteTime;
        public uint nFileSizeHigh;
        public uint nFileSizeLow;
        public uint dwReserved0;
        public uint dwReserved1;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)]
        public string cFileName;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 14)]
        public string cAlternateFileName;
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern IntPtr FindFirstFileW(string lpFileName, out WIN32_FIND_DATAW lpFindFileData);

    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool FindClose(IntPtr hFindFile);

    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool GetFileInformationByHandle(SafeFileHandle file, out FileInfoByHandle info);

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern SafeFileHandle CreateFileW(string name, uint access, uint share, IntPtr security,
        uint creation, uint flags, IntPtr template);

    [DllImport("kernel32.dll")]
    static extern IntPtr GetCurrentProcess();

    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool CloseHandle(IntPtr hObject);

    [DllImport("kernel32.dll", SetLastError = true)]
    static extern IntPtr LocalFree(IntPtr hMem);

    [DllImport("advapi32.dll", SetLastError = true)]
    static extern bool OpenProcessToken(IntPtr processHandle, uint desiredAccess, out IntPtr tokenHandle);

    [DllImport("advapi32.dll", SetLastError = true)]
    static extern bool GetTokenInformation(IntPtr tokenHandle, int tokenInformationClass, IntPtr tokenInformation,
        uint tokenInformationLength, out uint returnLength);

    [DllImport("advapi32.dll", CharSet = CharSet.Unicode)]
    static extern uint GetNamedSecurityInfoW(string pObjectName, int objectType, uint securityInfo,
        IntPtr ppsidOwner, IntPtr ppsidGroup, IntPtr ppDacl, out IntPtr ppSacl, out IntPtr ppSecurityDescriptor);

    [DllImport("advapi32.dll", SetLastError = true)]
    static extern bool GetAce(IntPtr pAcl, uint dwAceIndex, out IntPtr pAce);

    [DllImport("advapi32.dll")]
    static extern IntPtr GetSidSubAuthorityCount(IntPtr pSid);

    [DllImport("advapi32.dll")]
    static extern IntPtr GetSidSubAuthority(IntPtr pSid, uint nSubAuthority);

    [DllImport("ntdll.dll")]
    static extern int NtQueryInformationFile(SafeFileHandle fileHandle, out IO_STATUS_BLOCK ioStatusBlock,
        IntPtr fileInformation, uint length, int fileInformationClass);

    [DllImport("rstrtmgr.dll", CharSet = CharSet.Unicode)]
    static extern int RmStartSession(out uint pSessionHandle, int dwSessionFlags, char[] strSessionKey);

    [DllImport("rstrtmgr.dll", CharSet = CharSet.Unicode)]
    static extern int RmRegisterResources(uint pSessionHandle, uint nFiles, string[] rgsFileNames,
        uint nApplications, IntPtr rgApplications, uint nServices, string[]? rgsServiceNames);

    [DllImport("rstrtmgr.dll")]
    static extern int RmGetList(uint dwSessionHandle, out uint pnProcInfoNeeded, ref uint pnProcInfo,
        [In, Out] RM_PROCESS_INFO[]? rgAffectedApps, out uint lpdwRebootReasons);

    [DllImport("rstrtmgr.dll")]
    static extern int RmEndSession(uint pSessionHandle);
}
