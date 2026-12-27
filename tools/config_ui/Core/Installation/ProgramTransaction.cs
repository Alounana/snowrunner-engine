using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

internal static partial class PluginTools
{
    internal record Stamp(string Id, string Hash);
    internal record Change(string Target, Stamp? Before, byte[] Bytes);
    record Step(string Target, Stamp? Before, Stamp After);
    record UpdateJournal(Guid Id, string Home, Step[] Steps,Stamp? Removed,Stamp? Rescue);

    static string Sum(byte[] bytes) => Convert.ToHexString(SHA256.HashData(bytes));
    static Stamp? ProgramStamp(string path)
    {
        if (!LayoutItem(path,false)) return null;
        var file = FileIdentity(path);
        return new(file.Id,file.Hash);
    }

    static void Expect(string path, Stamp? expected)
    {
        if (ProgramStamp(path) != expected) throw new IOException("文件已变化，请保留双方并重新核对 " + path);
    }

    // Hold directory handles without delete sharing while creating the lease, staging and cache.
    sealed class UpdatePins : IDisposable
    {
        readonly List<Microsoft.Win32.SafeHandles.SafeFileHandle> handles=[];
        internal UpdatePins(string dir, string? boundaryRoot = null)
        {
            try {
                var target = new DirectoryInfo(dir);
                for (var current=target;current!=null;current=current.Parent)
                    handles.Add(OpenPinnedDirectory(current, IsManagedStrictDir(current, target, boundaryRoot)));
            } catch { Dispose(); throw; }
        }
        public void Dispose() { foreach (var h in handles) h.Dispose(); }
    }

    static FileStream UpdateLease(string root)
    {
        var backups = Path.Combine(root,"Backups");
        if (!LayoutItem(backups,true)) Directory.CreateDirectory(backups);
        using var pins=new UpdatePins(backups);
        return AcquireBusyLease(backups);
    }

    // A journal may only address these slots. Never interpret a command or an absolute path from disk.
    static void CheckSlots(string home, IEnumerable<string> targets)
    {
        var parent = Path.GetDirectoryName(home) ?? "";
        var allowed = new HashSet<string> {
            "SR_Hosted.v2", Path.Combine(home,"SRConfig.exe"), Path.Combine(home,@"Runtime\layout.json"),
            Path.Combine(home,@"Runtime\installed.json")
        };
        foreach (var dir in new[]{home,parent})
        {
            allowed.Add(Path.Combine(dir,EngineName));
            if (parent != "") allowed.Add(Path.Combine(dir,"SR_Engine.dll"));
        }
        if (parent == "") allowed.UnionWith([Proxy,"version.dll","dinput8.dll","hid.dll","iphlpapi.dll"]);
        foreach (string path in targets)
            if (!allowed.Remove(path)) throw new IOException("未知或重复的程序目标 " + path);
    }

    static void CheckTransactionEngine(string bin,string home,IEnumerable<Step> steps)
    {
        string? target=steps.Select(s=>s.Target).SingleOrDefault(p=>
            Path.GetFileName(p) is EngineName or "SR_Engine.dll");
        if (target==null) return;
        if (!Names.Equals(UpdateHome(bin),home)) throw new IOException("数据目录已变化 "+home);
        var files=ScanPlugins(bin,dedicated:true,data:home);
        CheckProgramLocation(home,files,target);
        if (files.Any(f=>f.IsLegacy)) throw new IOException("请先移出冲突的独立模块");
    }

    static void Transfer(string bin, string from, string to, Stamp stamp) =>
        Relocate(bin,new(from,to,stamp.Id,stamp.Hash),false);

    static string JournalPath(string bin,string home) => Path.Combine(bin,home,@"Runtime\update.pending");
    static string VaultPath(string bin,string home,Guid id) =>
        Path.Combine(bin,home,"Backups","update-"+id.ToString("N"));

    // Protect only the temporary undo instructions. Installed files and portable recovery archives
    // remain usable after copying the installation or changing Windows accounts.
    static byte[] Entropy(string bin,string home) => Encoding.UTF8.GetBytes(Path.Combine(bin,home).ToUpperInvariant());

    static void CheckUpdateState(string bin,string home,Stamp? rescue)
    {
        string runtime=Path.Combine(bin,home,"Runtime");
        foreach (var name in new[]{"SR_Switch.v2","SR_Engine.disabled"}) Expect(Path.Combine(runtime,name),null);
        Expect(Path.Combine(runtime,Marker),rescue);
        Expect(Path.Combine(bin,Marker),null);
        Expect(Path.Combine(bin,".sr-trial.json"),null);
        foreach (var file in Directory.EnumerateFileSystemEntries(runtime,"*.pending"))
            if (!Names.Equals(file,JournalPath(bin,home))) throw new IOException("存在其他未完成事务 "+file);
    }

    // Check the whole undo set before moving even the last item. A parked original
    // and a published replacement are distinct from a later deletion or edit.
    static (UpdateJournal Journal,string Token) ReviewUndo(string bin,string home,Stamp intent)
    {
        string path=JournalPath(bin,home);
        var data=FileAccessBoundary.ReadAllBytesShared(path);
        Expect(path,intent);
        if (Sum(data)!=intent.Hash) throw new IOException(path);
        var bytes=ProtectedData.Unprotect(data,Entropy(bin,home),DataProtectionScope.CurrentUser);
        var journal=JsonSerializer.Deserialize<UpdateJournal>(bytes) ?? throw new IOException(path);
        if (journal.Home!=home) throw new IOException(path);
        CheckSlots(home,journal.Steps.Select(s=>s.Target));
        CheckTransactionEngine(bin,home,journal.Steps);
        CheckUpdateState(bin,home,journal.Rescue);
        string vault=VaultPath(bin,home,journal.Id);
        using var pins=new UpdatePins(vault);
        var state=new List<Stamp?> { intent };
        Stamp? Observe(string file) {
            var actual=ProgramStamp(file);
            state.Add(actual);
            return actual;
        }
        for (int i=0;i<journal.Steps.Length;i++) {
            var step=journal.Steps[i];
            string live=Path.Combine(bin,step.Target);
            var current=Observe(live);
            var old=Observe(Path.Combine(vault,i+".old"));
            var staged=Observe(Path.Combine(vault,i+".new"));
            if (current==step.Before) continue;
            if (old!=step.Before || (current==null ? staged!=step.After : current!=step.After || staged!=null))
                throw new IOException($"恢复原件、暂存或目标变化，请保留双方并核对 {live} 和 {vault} 下的 {i}.old、{i}.new");
        }
        string marker=Path.Combine(bin,home,"Runtime","removed.json");
        if (Observe(marker)!=journal.Removed) {
            Expect(marker,null);
            Expect(Path.Combine(vault,"removed.json"),journal.Removed);
        }
        return (journal,Sum(JsonSerializer.SerializeToUtf8Bytes(state)));
    }

    static void UndoProgram(string bin,string home,Stamp intent,string? expected=null,Action<string>? boundary=null)
    {
        var (journal,token)=ReviewUndo(bin,home,intent);
        if (expected!=null && expected!=token) throw new IOException("恢复现场已变化，请重新预演");
        string path=JournalPath(bin,home),vault=VaultPath(bin,home,journal.Id);
        using var pins=new UpdatePins(vault);
        void Guard() {
            Expect(path,intent);
            CheckUpdateState(bin,home,journal.Rescue);
        }
        for (int i=journal.Steps.Length-1;i>=0;i--)
        {
            var step = journal.Steps[i];
            string live = Path.Combine(bin,step.Target), old = Path.Combine(vault,i+".old");
            var current = ProgramStamp(live);
            if (current == step.Before) continue;
            if (step.Before != null) Expect(old,step.Before);
            if (current != null)
            {
                Expect(live,step.After);
                Guard();
                Transfer(bin,live,Path.Combine(vault,i+".new"),step.After);
                boundary?.Invoke("unpublish"+i);
            }
            if (step.Before != null) {
                Guard();
                Expect(Path.Combine(vault,i+".new"),step.After);
                if (Path.GetFileName(step.Target) is EngineName or "SR_Engine.dll")
                    CheckTransactionEngine(bin,home,journal.Steps);
                Transfer(bin,old,live,step.Before);
                boundary?.Invoke("restore"+i);
            }
        }
        Guard();
        if (journal.Removed is {} prior) {
            string marker=Path.Combine(bin,home,"Runtime","removed.json");
            if (ProgramStamp(marker)==null) Transfer(bin,Path.Combine(vault,"removed.json"),marker,prior);
            Expect(marker,prior);
        }
        boundary?.Invoke("reverting");
        Guard();
        Expect(Path.Combine(bin,home,"Runtime","removed.json"),journal.Removed);
        foreach (var step in journal.Steps) Expect(Path.Combine(bin,step.Target),step.Before);
        Transfer(bin,path,Path.Combine(vault,"reverted"),intent);
        for (int i=0;i<journal.Steps.Length;i++)
            DiscardStage(Path.Combine(vault,i+".new"),journal.Steps[i].After);
    }

    static void DiscardStage(string path,Stamp stamp)
    {
        try {
            using var h = CreateFileW(NativePath(path),0x80010000,0,IntPtr.Zero,3,0x00200000,IntPtr.Zero);
            if (h.IsInvalid) return;
            using var stream = new FileStream(h,FileAccess.Read);
            if (FileIdentity(stream)==(stamp.Id,stamp.Hash))
                SetFileInformationByHandle(h,4,BitConverter.GetBytes(1),4);
        } catch (IOException) { } catch (UnauthorizedAccessException) { }
    }

    // Ordered moves have three observable states per item (original, parked, published).
    // No counter write is needed between renames, including during recovery itself.
    internal static string CommitPrograms(string bin,string home,List<Change> changes,
        Func<Dictionary<string,Stamp>,IEnumerable<Change>> records, Action<string>? boundary=null,
        Action<string,string,string>? verifyStage=null,bool rebuild=false,Stamp? removed=null,Stamp? rescue=null)
    {
        if (changes.Count==0 && !rebuild) return "";
        CheckSlots(home,changes.Select(c=>c.Target));
        var id = Guid.NewGuid();
        string vault = VaultPath(bin,home,id), path = JournalPath(bin,home);
        using var parents=new UpdatePins(Path.Combine(bin,home,"Backups"));
        var steps = new List<Step>();
        var staged = new Dictionary<string,Stamp>();
        Idle(bin);
        if (new DriveInfo(Path.GetPathRoot(bin)!).AvailableFreeSpace < changes.Sum(c=>c.Bytes.LongLength)+1024*1024)
            throw new IOException("暂存空间不足 " + vault);
        foreach (var change in changes)
        {
            var live = Path.Combine(bin,change.Target);
            Expect(live,change.Before);
            if (change.Before != null) {
                using var probe = File.Open(live,FileMode.Open,FileAccess.Read,FileShare.None);
                CheckSingle(probe);
            }
        }
        if (!CreateDirectoryW(NativePath(vault),IntPtr.Zero)) throw new IOException("无法新建暂存目录 " + vault);
        using var pins=new UpdatePins(vault);
        Stamp? intent = null;
        bool committed = false, published = false;
        try {
            foreach (var change in changes.Concat(DeferredRecords()))
            {
                string temp = Path.Combine(vault,steps.Count+".new");
                Persist(temp,change.Bytes);
                var after = ProgramStamp(temp)!;
                if (after.Hash!=Sum(change.Bytes)) throw new IOException(temp);
                staged.Add(change.Target,after);
                steps.Add(new(change.Target,change.Before,after));
                verifyStage?.Invoke(change.Target,temp,after.Hash);
            }
            IEnumerable<Change> DeferredRecords() {
                foreach (var row in records(staged)) yield return row;
            }
            CheckSlots(home,steps.Select(s=>s.Target));
            string ready = Path.Combine(vault,"ready");
            var data = JsonSerializer.SerializeToUtf8Bytes(new UpdateJournal(id,home,steps.ToArray(),removed,rescue));
            var protectedData = ProtectedData.Protect(data,Entropy(bin,home),DataProtectionScope.CurrentUser);
            Persist(ready,protectedData);
            intent = ProgramStamp(ready)!;
            if (intent.Hash!=Sum(protectedData)) throw new IOException(ready);
            boundary?.Invoke("ready");
            CheckUpdateState(bin,home,rescue);
            foreach (var step in steps) Expect(Path.Combine(bin,step.Target),step.Before);
            Transfer(bin,ready,path,intent);
            published=true;
            boundary?.Invoke("pending");
            for (int i=0;i<steps.Count;i++)
            {
                var step = steps[i];
                string live = Path.Combine(bin,step.Target);
                Expect(path,intent);
                CheckUpdateState(bin,home,rescue);
                if (step.Before != null) {
                    Transfer(bin,live,Path.Combine(vault,i+".old"),step.Before);
                    boundary?.Invoke("park"+i);
                    Expect(path,intent);
                    CheckUpdateState(bin,home,rescue);
                }
                if (Path.GetFileName(step.Target) is EngineName or "SR_Engine.dll")
                    CheckTransactionEngine(bin,home,steps);
                Transfer(bin,Path.Combine(vault,i+".new"),live,step.After);
                boundary?.Invoke("publish"+i);
            }
            boundary?.Invoke("verified");
            foreach (var step in steps) Expect(Path.Combine(bin,step.Target),step.After);
            string marker=Path.Combine(bin,home,"Runtime","removed.json");
            Expect(marker,removed);
            if (removed!=null) {
                Expect(path,intent);
                CheckUpdateState(bin,home,rescue);
                Transfer(bin,marker,Path.Combine(vault,"removed.json"),removed);
            }
            boundary?.Invoke("retired");
            CheckUpdateState(bin,home,rescue);
            Expect(marker,null);
            if (removed!=null) Expect(Path.Combine(vault,"removed.json"),removed);
            for (int i=0;i<steps.Count;i++) {
                Expect(Path.Combine(bin,steps[i].Target),steps[i].After);
                Expect(Path.Combine(vault,i+".old"),steps[i].Before);
            }
            CheckTransactionEngine(bin,home,steps);
            Transfer(bin,path,Path.Combine(vault,"committed"),intent);
            committed = true;
            boundary?.Invoke("committed");
            return vault;
        } catch (Exception failure) {
            try {
                if (!committed && intent != null && ProgramStamp(path)==intent) UndoProgram(bin,home,intent);
                else if (!published && !committed && !LayoutItem(Path.Combine(vault,"committed"),false))
                    for (int i=0;i<steps.Count;i++) DiscardStage(Path.Combine(vault,i+".new"),steps[i].After);
            } catch (Exception undo) {
                throw new IOException($"更新中断，请退出游戏后使用 RecoverUpdate，保留 {vault} · {undo.Message}",failure);
            }
            throw new IOException($"{failure.Message} · 请核对 {vault}",failure);
        }
    }
}
