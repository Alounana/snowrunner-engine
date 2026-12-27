using System.IO;
using System.Text;

internal static partial class PluginTools
{
    static void GuardManagement(string bin,string home,bool recovering,string? expected=null)
    {
        if (UpdateHome(bin) is string current && !Names.Equals(home,current)) throw new IOException("数据目录已变化 "+current);
        CheckProgramLocation(home,ScanPlugins(bin,dedicated:true,data:home),expected);
        string At(string name)=>Path.Combine(bin,name);
        string runtime=At(Path.Combine(home,"Runtime"));
        if (LayoutItem(At(Marker),false) || LayoutItem(At(".sr-trial.json"),false) ||
            Directory.EnumerateFileSystemEntries(bin,".sr-new-*").Any() ||
            LayoutItem(At("_backups"),true) && LayoutItem(At(LastDeploy),false) ||
            LayoutItem(At(".SRConfig"),true) && LayoutItem(At(@".SRConfig\busy"),false))
            throw new IOException("请先核对试加载、开发部署或未完成操作 "+bin);
        if (LayoutItem(runtime,true)) {
            if (Directory.EnumerateFileSystemEntries(runtime,"*.pending").Any(p=>
                !recovering || Path.GetFileName(p)!="removal.pending"))
                throw new IOException("存在未完成事务 "+runtime);
            foreach (string name in new[]{Marker,"SR_Switch.v2"})
                if (LayoutItem(Path.Combine(runtime,name),false)) throw new IOException("请先核对并结束救援 "+runtime);
        }
        string diagnostics=At(Path.Combine(home,"Diagnostics"));
        if (!recovering && LayoutItem(diagnostics,true) && Directory.EnumerateFileSystemEntries(diagnostics,"Rescue-*.json").Any() &&
            !LayoutItem(Path.Combine(runtime,"SR_Engine.disabled"),false) &&
            InspectRescue(bin).Locked) throw new IOException("请先核对救援历史 "+diagnostics);
        string backups=At(Path.Combine(home,"Backups"));
        if (LayoutItem(backups,true))
            foreach (var group in Directory.EnumerateDirectories(backups)) {
                NoLink(group);
                foreach (var name in new[]{"pending.json","ACTIVE_DEFAULT_PROFILE.json","ACTIVE_POWER_TEST.json"})
                    if (LayoutItem(Path.Combine(group,name),false)) throw new IOException("请先恢复配置 "+group);
            }
    }

    static string GameNotice(string bin) => GameEvidence!="" && Digest(Path.Combine(bin,"SnowRunner.exe"))==GameEvidence
        ? "游戏版本匹配，实际加载待验证" : "游戏适配未经确认，恢复后可能无法加载";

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
            throw new IOException("加载候选冲突 "+relative);
    }

    internal static string ManagementStatus(string folder)
    {
        string bin=Bin(folder);
        if (Directory.EnumerateFileSystemEntries(bin,".sr-new-*").Any()) return "首装暂存，请核对 RecoverInstall";
        string home=UpdateHome(bin)??HomeForEngine(bin);
        string runtime=Path.Combine(bin,home,"Runtime");
        if (LayoutItem(runtime,true)) {
            if (LayoutItem(Path.Combine(runtime,"install.pending"),false)) return "首装中断，请核对 RecoverInstall";
            if (LayoutItem(JournalPath(bin,home),false)) return "程序更新中断，请核对 RecoverUpdate";
            if (LayoutItem(Path.Combine(runtime,"removal.pending"),false)) return "卸载中断，请核对 RecoverUninstall";
        }
        if (!LayoutItem(Path.Combine(bin,home),true) && !ScanPlugins(bin,dedicated:true,inspectOnly:true).Any(f=>f.IsEngine))
            return "未发现本套标准安装";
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
        if (LayoutItem(Path.Combine(runtime,"removed.json"),false)) throw new IOException("请恢复卸载");
        string park=Path.Combine(runtime,"SR_Engine.disabled");
        var parked=ProgramStamp(park);
        if (restore!=(parked!=null)) throw new IOException("请重新核对停用状态");
        string parent=Path.GetDirectoryName(home)??"";
        var slots=new[]{home,parent}.SelectMany(d=>parent==""?new[]{Path.Combine(d,EngineName)}:
            new[]{Path.Combine(d,EngineName),Path.Combine(d,"SR_Engine.dll")}).ToArray();
        var live=slots.Where(s=>LayoutItem(Path.Combine(bin,s),false)).ToArray();
        if (live.Length!=(restore?0:1)) throw new IOException("引擎缺失、重复或恢复位置占用 "+home);
        string source=restore?park:Path.Combine(bin,live.Single());
        var stamp=ProgramStamp(source)!;
        if (!EngineImage(source,stamp.Hash)) throw new IOException("无法识别本套引擎，保留 "+source);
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
                proof!=null && proof!=hash) throw new IOException("请核对安装记录 "+runtime);
            proof=hash;
            registered=Field("engine_path");
            CheckRoute(home,registered,Field("mode"),Field("loader_origin"),Field("proxy_entry"),Field("loader_version"));
            if (restore && (Field("mode")=="hosted")!=LayoutItem(Path.Combine(bin,"SR_Hosted.v2"),false))
                throw new IOException("托管标记异常，请核对 SR_Hosted.v2");
        }
        evidence.Append(proof);
        string target=restore?(recorded?FileAccessBoundary.ReadAllTextShared(route):registered??""):live.Single();
        if (registered!=null && registered!=target) throw new IOException("登记与引擎位置不符 "+target);
        if (!slots.Contains(target) || recorded && FileAccessBoundary.ReadAllTextShared(route)!=target)
            throw new IOException("停用位置记录缺失或不符，请保留 "+route);
        if (restore) CheckLaunchPath(root);
        string destination=restore?Path.Combine(bin,target):park;
        string report=$"{(restore?"恢复 · "+GameNotice(bin):"停用")} · 仅移动已识别的本套引擎，保留入口及数据\n{source} → {destination}\n{stamp}";
        string token=Sum(Encoding.UTF8.GetBytes(report+evidence));
        if (expected==null) return report+"\n[SNAPSHOT] "+token;
        if (token!=expected) throw new IOException("预演已变化");
        Idle(bin);
        using var parents=new UpdatePins(Path.GetDirectoryName(root)!);
        if (!hasHome && !CreateDirectoryW(NativePath(root),IntPtr.Zero)) throw new IOException(root);
        using var pins=new UpdatePins(root);
        if (!hasRuntime && !CreateDirectoryW(NativePath(runtime),IntPtr.Zero)) throw new IOException(runtime);
        using var guard=new UpdatePins(runtime);
        using var lease=UpdateLease(root);
        if (!ToggleEngine(bin,restore,null).EndsWith(token,StringComparison.Ordinal)) throw new IOException("预演已变化");
        if (!recorded) {
            string temp=route+"."+Guid.NewGuid().ToString("N");
            Persist(temp,Encoding.UTF8.GetBytes(target));
            Transfer(bin,temp,route,ProgramStamp(temp)!);
        }
        using var pin=FileAccessBoundary.OpenPinnedForCommit(route);
        if (FileAccessBoundary.ReadAllTextShared(route)!=target) throw new IOException(route);
        Relocate(bin,new(source,destination,stamp.Id,stamp.Hash),false);
        return "[OK] "+(restore?"已恢复 ":"已停用 ")+destination;
    }
}
