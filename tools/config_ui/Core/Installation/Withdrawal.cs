using System.IO;
using System.Runtime.InteropServices;
using System.Text;

internal static partial class PluginTools
{
    static void GuardManagement(string bin,string home,bool recovering,string? expected=null)
    {
        if (UpdateHome(bin) is string current && !Names.Equals(home,current)) throw new IOException(T("数据目录已变化 ")+current);
        CheckProgramLocation(home,ScanPlugins(bin,dedicated:true,data:home),expected);
        string At(string name)=>Path.Combine(bin,name);
        string runtime=At(Path.Combine(home,"Runtime"));
        if (LayoutItem(At(".sr-trial.json"),false) ||
            Directory.EnumerateFileSystemEntries(bin,".sr-new-*").Any() ||
            LayoutItem(At(".SRConfig"),true) && IsBusyLeaseHeld(At(".SRConfig")))
            throw new IOException(T("请先核对试加载或未完成操作 ")+bin);
        if (LayoutItem(runtime,true)) {
            if (Directory.EnumerateFileSystemEntries(runtime,"*.pending").Any(p=>
                !recovering || Path.GetFileName(p)!="removal.pending"))
                throw new IOException(T("存在未完成事务 ")+runtime);
        }
    }

    static string GameNotice(string bin) => GameEvidence!="" && Digest(Path.Combine(bin,"SnowRunner.exe"))==GameEvidence
        ? T("游戏版本匹配，实际加载待验证") : T("游戏适配未经确认，恢复后可能无法加载");

    // Identify the engine independently of the configuration interface and its version.
    static bool EngineImage(string path,string hash)
    {
        if (Catalog.Load().Current.Sha256==hash) return true;
        using var file=FileAccessBoundary.OpenReadShared(path);
        if (file.Length>128*1024*1024) return false;
        try {
            using var pe=new System.Reflection.PortableExecutable.PEReader(file);
            if (!pe.PEHeaders.IsDll) return false;
            var data=pe.GetEntireImage().GetContent().AsSpan();
            return data.IndexOf("SR_Engine v"u8)>=0 && data.IndexOf(" starting (modules="u8)>=0;
        } catch (BadImageFormatException) { return false; }
    }

    static void RejectDuplicate(string path,string relative,string hash)
    {
        if (Path.GetExtension(relative).ToLowerInvariant() is not (".asi" or ".dll")) return;
        var item=Identify(Catalog.Load(),relative,hash);
        if (item.IsEngine || item.IsLegacy || Path.GetFileName(relative).StartsWith("SR_Probe_",StringComparison.OrdinalIgnoreCase) ||
            EngineContract.Candidate(path) || EngineImage(path,hash))
            throw new IOException(T("加载候选冲突 ")+relative);
    }

    internal static string ManagementStatus(string folder)
    {
        string bin=Bin(folder);
        if (Directory.EnumerateFileSystemEntries(bin,".sr-new-*").Any()) return T("首装暂存，请核对 RecoverInstall");
        string home=UpdateHome(bin)??HomeForEngine(bin);
        string runtime=Path.Combine(bin,home,"Runtime");
        if (LayoutItem(runtime,true)) {
            if (LayoutItem(Path.Combine(runtime,"install.pending"),false)) return T("首装中断，请核对 RecoverInstall");
            if (LayoutItem(JournalPath(bin,home),false)) return T("程序更新中断，请核对 RecoverUpdate");
            if (LayoutItem(Path.Combine(runtime,"removal.pending"),false)) return T("卸载中断，请核对 RecoverUninstall");
        }
        if (!LayoutItem(Path.Combine(bin,home),true) && !ScanPlugins(bin,dedicated:true,inspectOnly:true).Any(f=>f.IsEngine))
            return T("未发现本套标准安装");
        return ResolveLayout(bin).Summary;
    }

    internal static string PrimaryMaintenance(string folder)
    {
        string bin=Bin(folder);
        string Fallback()=>ScanPlugins(bin,dedicated:true,inspectOnly:true).Any(f=>f.IsEngine) ? "Update" : "Install";
        if (UpdateHome(bin) is not string home) return Fallback();
        string runtime=Path.Combine(bin,home,"Runtime");
        if (!LayoutItem(runtime,true)) return Fallback();
        bool Has(string name)=>LayoutItem(Path.Combine(runtime,name),false);
        if (Has("update.pending")) return "RecoverUpdate";
        if (Has("removal.pending")) return "RecoverUninstall";
        if (Has("removed.json")) return "Reinstall";
        if (Has("SR_Engine.disabled")) return "Restore";
        return Has("layout.json") || Has("installed.json") ? "RepairPrograms" : Fallback();
    }

    internal static string ManagementAction(string folder,bool toggle)
    {
        string bin=Bin(folder);
        string runtime=Path.Combine(bin,UpdateHome(bin)??HomeForEngine(bin),"Runtime");
        if (LayoutItem(runtime,true)) {
            if (LayoutItem(Path.Combine(runtime,"removed.json"),false) || LayoutItem(Path.Combine(runtime,"removal.pending"),false))
                return "RecoverUninstall";
            if (toggle && LayoutItem(Path.Combine(runtime,"SR_Engine.disabled"),false)) return "Restore";
        }
        return toggle?"Withdraw":"Uninstall";
    }

    internal static string ToggleEngine(string folder,bool restore,string? expected)
    {
        string bin=Path.TrimEndingDirectorySeparator(Bin(folder));
        string home=UpdateHome(bin)??HomeForEngine(bin);
        string root=Path.Combine(bin,home),runtime=Path.Combine(root,"Runtime");
        bool hasHome=LayoutItem(root,true),hasRuntime=hasHome && LayoutItem(runtime,true);
        GuardManagement(bin,home,false);
        if (LayoutItem(Path.Combine(runtime,"removed.json"),false)) throw new IOException(T("请恢复卸载"));
        string park=Path.Combine(runtime,"SR_Engine.disabled");
        var parked=ProgramStamp(park);
        if (restore!=(parked!=null)) throw new IOException(T("请重新核对停用状态"));
        string parent=Path.GetDirectoryName(home)??"";
        var slots=new[]{home,parent}.SelectMany(d=>parent==""?new[]{Path.Combine(d,EngineName)}:
            new[]{Path.Combine(d,EngineName),Path.Combine(d,"SR_Engine.dll")}).ToArray();
        var live=slots.Where(s=>LayoutItem(Path.Combine(bin,s),false)).ToArray();
        if (live.Length!=(restore?0:1)) throw new IOException(T("引擎缺失、重复或恢复位置占用 ")+home);
        string source=restore?park:Path.Combine(bin,live.Single());
        var stamp=ProgramStamp(source)!;
        if (!EngineImage(source,stamp.Hash)) throw new IOException(T("无法识别本套引擎，保留 ")+source);
        var evidence=new StringBuilder();
        foreach (string rel in UninstallCandidates(bin,home).OrderBy(p=>p,Names)) {
            if (!restore && Names.Equals(rel,live.Single())) continue;
            string path=Path.Combine(bin,rel);
            var identity=FileIdentity(path);
            RejectDuplicate(path,rel,identity.Hash);
            evidence.AppendLine(rel+identity);
        }
        string route=Path.Combine(runtime,"withdraw-"+stamp.Hash+".txt");
        bool recorded=LayoutItem(route,false);
        string? registered=null,proof=null;
        foreach (string name in new[]{"layout.json","installed.json"}) {
            string path=Path.Combine(runtime,name);
            if (!LayoutItem(path,false)) continue;
            using var doc=ReadInstallation(path,out var raw);
            var r=doc.RootElement;
            string Field(string key)=>r.GetProperty(key).GetString()??throw new IOException(key);
            string hash=Sum(raw);
            if (Field("state")!="complete" || r.GetProperty("layout_version").GetInt32()!=2 ||
                proof!=null && proof!=hash) throw new IOException(T("请核对安装记录 ")+runtime);
            proof=hash;
            registered=Field("engine_path");
            CheckRoute(home,registered,Field("mode"),Field("loader_origin"),Field("proxy_entry"),Field("loader_version"));
            if (restore && (Field("mode")=="hosted")!=LayoutItem(Path.Combine(bin,"SR_Hosted.v2"),false))
                throw new IOException(T("托管标记异常，请核对 SR_Hosted.v2"));
        }
        evidence.Append(proof);
        string target=restore?(recorded?FileAccessBoundary.ReadAllTextShared(route):registered??""):live.Single();
        if (registered!=null && registered!=target) throw new IOException(T("登记与引擎位置不符 ")+target);
        if (!slots.Contains(target) || recorded && FileAccessBoundary.ReadAllTextShared(route)!=target)
            throw new IOException(T("停用位置记录缺失或不符，请保留 ")+route);
        if (restore) CheckLaunchPath(root);
        string destination=restore?Path.Combine(bin,target):park;
        string report=T("{0} · 仅移动已识别的本套引擎，保留入口及数据\n{1} → {2}\n{3}", (restore ? T("恢复 · ") + GameNotice(bin) : T("停用")), source, destination, stamp);
        string token=Sum(Encoding.UTF8.GetBytes(report+evidence));
        if (expected==null) return report+"\n[SNAPSHOT] "+token;
        if (token!=expected) throw new IOException(T("预演已变化"));
        Idle(bin);
        using var parents=new UpdatePins(Path.GetDirectoryName(root)!, bin);
        if (!hasHome && !CreateDirectoryW(NativePath(root),IntPtr.Zero)) {
            int err = Marshal.GetLastWin32Error();
            throw new IOException(FileAccessBoundary.FormatWin32AccessFailure(T("创建插件目录"), root, err));
        }
        using var pins=new UpdatePins(root, bin);
        if (!hasRuntime && !CreateDirectoryW(NativePath(runtime),IntPtr.Zero)) {
            int err = Marshal.GetLastWin32Error();
            throw new IOException(FileAccessBoundary.FormatWin32AccessFailure(T("创建 Runtime 目录"), runtime, err));
        }
        using var guard=new UpdatePins(runtime, bin);
        using var lease=UpdateLease(root, bin);
        if (!ToggleEngine(bin,restore,null).EndsWith(token,StringComparison.Ordinal)) throw new IOException(T("预演已变化"));
        if (!recorded) {
            string temp=route+"."+Guid.NewGuid().ToString("N");
            Persist(temp,Encoding.UTF8.GetBytes(target));
            Transfer(bin,temp,route,ProgramStamp(temp)!);
        }
        using var pin=FileAccessBoundary.OpenPinnedForCommit(route);
        if (FileAccessBoundary.ReadAllTextShared(route)!=target) throw new IOException(route);
        Relocate(bin,new(source,destination,stamp.Id,stamp.Hash),false);
        return "[OK] "+(restore?T("已恢复 "):T("已停用 "))+destination;
    }
}
