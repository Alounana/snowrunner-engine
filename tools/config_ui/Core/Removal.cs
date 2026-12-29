using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Microsoft.Win32.SafeHandles;

internal static partial class PluginTools
{
    record Relocation(string Live,string Stored,string Id,string Hash);

    static (string Id,string Hash) FileIdentity(string path)
    {
        NoLink(path);
        for (int attempt = 0; ; attempt++)
        {
            try
            {
                using var file = File.Open(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
                return FileIdentity(file);
            }
            catch (IOException ex) when ((uint)ex.HResult is 0x80070020 or 0x80070021 && attempt < 5)
            {
                System.Threading.Thread.Sleep(25 * (attempt + 1));
            }
        }
    }
    static (string Id,string Hash) FileIdentity(FileStream file)
    {
        CheckSingle(file);
        if (!GetFileInformationByHandle(file.SafeFileHandle,out var i)) throw new IOException(file.Name);
        return (FormattableString.Invariant($"{i.Volume}-{i.IndexHi}-{i.IndexLo}"),Convert.ToHexString(SHA256.HashData(file)));
    }

    [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)]
    static extern SafeFileHandle CreateFileW(string name,uint access,uint share,IntPtr security,
        uint creation,uint flags,IntPtr template);
    [DllImport("kernel32.dll",SetLastError=true)]
    static extern bool SetFileInformationByHandle(SafeFileHandle file,int kind,byte[] data,int length);
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)]
    static extern bool CreateDirectoryW(string name,IntPtr security);

    static void Idle(string bin)
    {
        GameProcessLocator.EnsureGameClosed(bin);
        using var others = GameProcessLocator.Query("SRConfig", excludeSelf: true);
        foreach (var entry in others.Snapshots)
        {
            if (entry.ImagePath == null)
            {
                if (GameProcessLocator.IsExited(others.GetProcess(entry.Pid))) continue;
                throw new IOException(T("无法核对终端进程 ") + entry.Pid);
            }
            if (FileAccessBoundary.IsPathInsideDirectory(entry.ImagePath, bin))
                throw new IOException(T("请关闭游戏目录内终端"));
        }
    }

    static void Relocate(string bin, Relocation op, bool reverse)
    {
        Idle(bin);
        MoveChecked(op, reverse, bin);
    }

    static bool IsManagedStrictDir(DirectoryInfo dir, DirectoryInfo immediateParent, string? boundaryRoot)
    {
        string full = Path.TrimEndingDirectorySeparator(dir.FullName);
        if (boundaryRoot != null)
        {
            string bound = NormalizeDir(boundaryRoot);
            return full.StartsWith(bound + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase);
        }
        return false;
    }

    static SafeFileHandle OpenPinnedDirectory(DirectoryInfo dir, bool strictNoReparse)
    {
        if (strictNoReparse && FileAccessBoundary.IsPathRedirectReparsePoint(dir.FullName))
            throw new IOException(T("目录包含内部重定向链接 ") + dir.FullName);
        var h = CreateFileW(NativePath(dir.FullName), 0x80, 3, IntPtr.Zero, 3, 0x02000000u, IntPtr.Zero);
        if (h.IsInvalid || !GetFileInformationByHandle(h, out var i) || (i.Attributes & 0x10) != 0x10)
        {
            h.Dispose();
            throw new IOException(T("目录无法锁定或已消失 ") + dir.FullName);
        }
        return h;
    }

    static bool TransientLockError(int win32Error) => win32Error is 32 or 33; // ERROR_SHARING_VIOLATION, ERROR_LOCK_VIOLATION

    static void MoveChecked(Relocation op, bool reverse, string? boundaryRoot = null) =>
        RenameChecked(op, reverse, boundaryRoot, replaceExisting: false);

    static void ReplaceChecked(Relocation op, string? boundaryRoot = null) =>
        RenameChecked(op, reverse: false, boundaryRoot: boundaryRoot, replaceExisting: true);

    static void RenameChecked(Relocation op, bool reverse, string? boundaryRoot, bool replaceExisting)
    {
        var (src,dst) = reverse ? (op.Stored,op.Live) : (op.Live,op.Stored);
        var pins = new List<SafeFileHandle>();
        try {
            foreach (string path in new[]{src,dst})
            {
                var immediate = Directory.GetParent(path);
                for (var d = immediate; d != null; d = d.Parent)
                    pins.Add(OpenPinnedDirectory(d, IsManagedStrictDir(d, immediate!, boundaryRoot)));
            }
            if (!replaceExisting && LayoutItem(dst,false)) throw new IOException(T("目标已占用 ") + dst);
            if (replaceExisting && LayoutItem(dst,false)) NoLink(dst);
            byte[] name = Encoding.Unicode.GetBytes(NativePath(dst));
            int offset = 2*IntPtr.Size;
            byte[] data = new byte[offset+6+name.Length];
            if (replaceExisting) data[0] = 1; // FILE_RENAME_INFO.ReplaceIfExists = TRUE
            BitConverter.GetBytes(name.Length).CopyTo(data,offset);
            name.CopyTo(data,offset+4);
            // Retry briefly on transient sharing/AV/engine-watcher locks before failing.
            int[] waits = [25, 50, 100, 150, 200, 250];
            for (int attempt = 0; ; attempt++)
            {
                using var handle = CreateFileW(NativePath(src),0x80010000,0,IntPtr.Zero,3,0x00200000,IntPtr.Zero);
                if (handle.IsInvalid)
                {
                    int err = Marshal.GetLastWin32Error();
                    if ((TransientLockError(err) || (err == 5 && attempt < 2 && !FileAccessBoundary.IsLowerIntegrityThanTarget(src))) &&
                        attempt < waits.Length)
                    {
                        System.Threading.Thread.Sleep(waits[attempt]);
                        continue;
                    }
                    throw new IOException(T("无法独占 · ") + FileAccessBoundary.FormatWin32AccessFailure(T("独占目标文件"), src, err));
                }
                using var stream = new FileStream(handle,FileAccess.Read);
                if (FileIdentity(stream)!=(op.Id,op.Hash)) throw new IOException(T("原件变化 ") + src);
                if (SetFileInformationByHandle(handle,3,data,data.Length)) break;
                int moveErr = Marshal.GetLastWin32Error();
                if ((TransientLockError(moveErr) || (moveErr == 5 && attempt < 2 && !FileAccessBoundary.IsLowerIntegrityThanTarget(dst))) &&
                    attempt < waits.Length)
                {
                    System.Threading.Thread.Sleep(waits[attempt]);
                    continue;
                }
                throw new IOException(T("移出失败 · ") + FileAccessBoundary.FormatWin32AccessFailure(T("重命名移动文件"), src, moveErr));
            }
        } finally { foreach (var h in pins) h.Dispose(); }
        if (FileIdentity(dst)!=(op.Id,op.Hash)) throw new IOException(T("移动后校验失败 ") + dst);
    }

    static void Persist(string path, byte[] bytes)
    {
        try
        {
            using var file = new FileStream(path,FileMode.CreateNew,FileAccess.Write,FileShare.None);
            file.Write(bytes);
            file.Flush(true);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            throw new IOException(FileAccessBoundary.FormatAccessFailure(T("写入文件"), path, ex), ex);
        }
    }

    internal static string Manage(string bin,bool entry,bool restore,string? expected)
    {
        var plan = RemovalPlan(bin,entry,restore);
        if (expected == null) return plan.Report;
        if (plan.Token != expected) throw new IOException(T("预演已变化"));
        if (plan.Moves.Count==0) return T("无可操作文件");
        Idle(plan.Bin);
        string root=Path.Combine(plan.Bin,plan.Home);
        using var pins=new UpdatePins(Path.Combine(root,"Runtime"));
        using var lease=UpdateLease(root);
        plan = RemovalPlan(bin,entry,restore);
        if (plan.Token != expected) throw new IOException(T("请重新预演"));
        if (!restore) return ExecuteManagement(plan,false);
        string phase = T("重新核对登记及隔离区");
        string Record(string result)
        {
            string text = T("卸载恢复 · 操作前为卸载或中断 · 步骤 {0} · {1} · 配置、日志和备份保留", phase, result);
            try { return "Diagnostics\\" + WriteReport(plan.Bin,plan.Home,"recovery",text); }
            catch (Exception) { return T("无法保存报告，请复制 ") + text; }
        }
        try
        {
            string result = ExecuteManagement(plan,true,step=>phase=step);
            return result + "\n" + Record(plan.State.Active ? T("恢复启用") : T("恢复撤回"));
        }
        catch (Exception e) {
            throw new IOException(e.Message+"\n"+Record(T("恢复未完成，保留现场，重新预演 RecoverUninstall · ")+SafeReport(plan.Bin,e.Message)),e);
        }
    }

    static string ExecuteManagement(Removal plan,bool restore,Action<string>? progress=null)
    {
        string runtime=Path.Combine(plan.Bin,plan.Home,"Runtime");
        string receipt=Path.Combine(runtime,"layout.json");
        if (!LayoutItem(receipt,false)) receipt=Path.Combine(runtime,"installed.json");
        if (restore && !LayoutItem(receipt,false)) receipt=Path.Combine(plan.Vault,"layout.json");
        using var guard=FileAccessBoundary.OpenPinnedForCommit(receipt);
        if (FileIdentity(guard).Hash!=plan.State.Proof) throw new IOException(T("登记已变化"));
        string manifest = Path.Combine(plan.Vault,"manifest.json");
        if (!restore) {
            if (new DriveInfo(Path.GetPathRoot(plan.Vault)!).AvailableFreeSpace < 1048576)
                throw new IOException(T("无法建立同卷隔离区（空间不足） ") + plan.Vault);
            if (!CreateDirectoryW(NativePath(plan.Vault),IntPtr.Zero)) {
                int err = Marshal.GetLastWin32Error();
                throw new IOException(T("无法建立同卷隔离区 · ") + FileAccessBoundary.FormatWin32AccessFailure(T("建立同卷隔离区"), plan.Vault, err));
            }
            using var pins=new UpdatePins(plan.Vault);
            string copy=Path.Combine(plan.Vault,"layout.json");
            Persist(copy,FileAccessBoundary.ReadAllBytesShared(receipt));
            if (FileIdentity(copy).Hash!=plan.State.Proof) throw new IOException(copy);
            byte[] bytes = JsonSerializer.SerializeToUtf8Bytes(plan.State);
            Persist(manifest,bytes);
            string start = Path.Combine(plan.Vault,"begin");
            Persist(start,bytes);
            var proof = FileIdentity(start);
            Relocate(plan.Bin,new(start,plan.Marker,proof.Id,proof.Hash),false);
        }
        using var vaultPins=new UpdatePins(plan.Vault);
        using var manifestGuard=FileAccessBoundary.OpenPinnedForCommit(manifest);
        var mark = FileIdentity(plan.Marker);
        if (mark.Hash!=Sum(JsonSerializer.SerializeToUtf8Bytes(plan.State)) || FileIdentity(manifestGuard).Hash!=mark.Hash)
            throw new IOException(T("隔离清单变化 ")+plan.Vault);
        string marker=plan.Marker;
        if (restore && Path.GetFileName(marker)=="removed.json") {
            string pending=Path.Combine(runtime,"removal.pending");
            Relocate(plan.Bin,new(marker,pending,mark.Id,mark.Hash),false);
            marker=pending;
        }
        void CheckRemoval()
        {
            GuardManagement(plan.Bin,plan.Home,true,plan.Engine);
            if (FileIdentity(marker)!=mark) throw new IOException(T("卸载记录已变化 ")+marker);
            string other=plan.State.Active ? Path.Combine(plan.Home,@"Runtime\SR_Engine.disabled") : plan.Engine;
            Expect(Path.Combine(plan.Bin,other),null);
        }
        void Restore()
        {
            foreach (var op in plan.Moves.AsEnumerable().Reverse()) {
                progress?.Invoke(T("恢复 ") + Path.GetFileName(op.Live));
                CheckRemoval();
                if (LayoutItem(op.Stored,false)) Relocate(plan.Bin,op,true);
                if (FileIdentity(op.Live)!=(op.Id,op.Hash)) throw new IOException(T("无法恢复 ") + op.Live);
            }
            progress?.Invoke(T("核对清单并结束恢复"));
            CheckRemoval();
            foreach (var op in plan.Moves) {
                Expect(op.Live,new(op.Id,op.Hash));
                Expect(op.Stored,null);
            }
            if (FileIdentity(manifest).Hash != mark.Hash) throw new IOException(T("清单变化"));
            Relocate(plan.Bin,new(marker,Path.Combine(plan.Vault,"restored.json"),mark.Id,mark.Hash),false);
        }
        if (restore) Restore();
        else try {
            foreach (var op in plan.Moves) {
                CheckRemoval();
                if (FileIdentity(manifest).Hash!=mark.Hash)
                    throw new IOException(T("卸载记录已变化"));
                if (plan.State.Entry && Names.Equals(op.Live,Path.Combine(plan.Bin,plan.Entry)) && UninstallCandidates(plan.Bin,plan.Home)
                        .Any(p => !Names.Equals(p,plan.Entry) && !Names.Equals(p,plan.Engine))) throw new IOException(T("出现共享候选"));
                Relocate(plan.Bin,op,false);
            }
            CheckRemoval();
            foreach (var op in plan.Moves) {
                Expect(op.Live,null);
                Expect(op.Stored,new(op.Id,op.Hash));
            }
            Relocate(plan.Bin,new(marker,Path.Combine(runtime,"removed.json"),mark.Id,mark.Hash),false);
        } catch (Exception e) {
            try { Restore(); }
            catch (Exception rollback) { throw new IOException(T("卸载中断，请用 RecoverUninstall，保留现场 {0} · {1} · {2}", plan.Vault, e.Message, rollback.Message)); }
            throw new IOException(T("已回滚 · ") + e.Message);
        }
        return "[OK] " + (restore ? T("已恢复原状态 ") : plan.State.Partial ? T("已停用，仍有文件保留 ") : T("已卸载，保留数据 ")) + plan.Vault;
    }
}
