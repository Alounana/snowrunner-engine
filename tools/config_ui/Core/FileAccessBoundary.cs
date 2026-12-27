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

    internal static void NoLink(string path)
    {
        if (File.GetAttributes(path).HasFlag(FileAttributes.ReparsePoint))
            throw new IOException($"不处理链接或重定向路径 {path}");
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
        if (!Path.IsPathFullyQualified(dir)) throw new IOException("无法定位写入目录 " + dir);
        if (boundaryRoot != null)
        {
            if (!Path.IsPathFullyQualified(boundaryRoot)) throw new IOException("无法定位边界目录 " + boundaryRoot);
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
        if (!GetFileInformationByHandle(file.SafeFileHandle, out var info) || info.Links != 1 ||
            (info.Attributes & 0x410) != 0 || (info.IndexHi | info.IndexLo) == 0)
            throw new IOException("布局文件身份不明或存在硬链接 " + file.Name);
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

    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool GetFileInformationByHandle(SafeFileHandle file, out FileInfoByHandle info);

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern SafeFileHandle CreateFileW(string name, uint access, uint share, IntPtr security,
        uint creation, uint flags, IntPtr template);
}
