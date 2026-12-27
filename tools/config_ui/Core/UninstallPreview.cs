using System.IO;
using System.Text;
using System.Text.Json;

internal static partial class PluginTools
{
    record RemovedItem(string Target,Stamp Original);
    record RemovalState(Guid Id,string Proof,bool Active,bool Entry,RemovedItem[] Items,bool Partial);
    record Removal(string Report,string Token,string Bin,string Marker,string Vault,RemovalState State,
        List<Relocation> Moves,string Home,string Engine,string Entry);

    static RemovalState ReadRemoval(string marker)
    {
        using var doc=ReadLayoutRecord(marker);
        var state=doc.RootElement.Deserialize<RemovalState>();
        if (state==null || state.Id==Guid.Empty || state.Items is not {Length: >=1 and <=4} ||
            state.Items.Select(i=>i.Target).Distinct(Names).Count()!=state.Items.Length)
            throw new IOException("卸载记录异常 "+marker);
        return state;
    }

    static bool OwnsProgram(bool owned,string hash,Stamp current,bool role) =>
        owned && role && Names.Equals(hash,current.Hash);

    static Removal RemovalPlan(string folder,bool removeEntry,bool recover)
    {
        string bin=Path.TrimEndingDirectorySeparator(Bin(folder));
        if (UpdateHome(bin) is not string home) {
            CheckProgramLocation(HomeForEngine(bin),ScanPlugins(bin,dedicated:true));
            throw new IOException("无登记安装。可选择停用已识别的引擎。");
        }
        string At(string path)=>Path.Combine(bin,path);
        string Local(string name)=>Path.Combine(home,name);
        string runtime=At(Local("Runtime"));
        GuardManagement(bin,home,recover);
        string pending=Path.Combine(runtime,"removal.pending"), done=Path.Combine(runtime,"removed.json");
        bool interrupted=LayoutItem(pending,false), complete=LayoutItem(done,false);
        if (interrupted && complete || recover!=(interrupted || complete))
            throw new IOException("请核对卸载状态，已卸载或中断时用 RecoverUninstall "+runtime);
        string marker=complete?done:pending;
        var records=new[]{"layout.json","installed.json"}.Select(n=>Path.Combine(runtime,n))
            .Where(p=>LayoutItem(p,false)).ToArray();
        var prior=recover?ReadRemoval(marker):null;
        Guid id=prior?.Id??Guid.NewGuid();
        string vault=Path.Combine(Directory.GetParent(bin)!.FullName,".SR-Recovery-"+id.ToString("N"));
        if (recover && (!LayoutItem(vault,true) ||
            FileIdentity(Path.Combine(vault,"manifest.json")).Hash!=FileIdentity(marker).Hash))
            throw new IOException("隔离清单异常 "+vault);
        if (records.Length==0 && recover) records=[Path.Combine(vault,"layout.json")];
        if (records.Length==0) throw new IOException("无管理记录，不能移除程序。可明确选择停用已识别的引擎。");
        string proof=FileIdentity(records[0]).Hash;
        if (records.Any(p=>FileIdentity(p).Hash!=proof)) throw new IOException("管理记录冲突 "+runtime);
        using var doc=ReadInstallation(records[0],out var raw,true);
        if (Sum(raw)!=proof) throw new IOException("安装记录已变化 "+runtime);
        var r=doc.RootElement;
        string Field(string key)=>r.GetProperty(key).GetString() ?? throw new IOException(key);
        if (Field("state")!="complete" || r.GetProperty("layout_version").GetInt32()!=2)
            throw new IOException("安装未完成 "+runtime);
        string engine=Field("engine_path"),entry=Field("proxy_entry"),origin=Field("loader_origin");
        CheckRoute(home,engine,Field("mode"),origin,entry,Field("loader_version"));
        var rows=r.GetProperty("files").EnumerateArray().ToDictionary(
            row=>row.GetProperty("rel_dest").GetString()!,Names);
        string park=Local(@"Runtime\SR_Engine.disabled");
        bool active=LayoutItem(At(engine),false), parked=LayoutItem(At(park),false);
        if (active && parked) throw new IOException("停用和活动引擎并存");
        var state=prior??new RemovalState(id,proof,active,removeEntry,[],false);
        if (recover && (state.Proof!=proof ||
            state.Active && parked || !state.Active && active))
            throw new IOException("隔离区、引擎或登记已变化 "+vault);
        var lines=new List<string>{
            $"[PREVIEW] {bin} · {origin} · {(active?"active":parked?"withdrawn":"缺失")} · {proof}",
            $"[KEEP] {home} · 保留个人配置、日志、备份、诊断、反馈和未登记文件"
        };
        if (recover) {
            lines.Add($"恢复{(interrupted?"中断前":"卸载前")}状态 · {FileIdentity(marker)}");
            if (state.Active) {
                CheckLaunchPath(At(home));
                if (LayoutItem(At("SR_Hosted.v2"),false)!=(Field("mode")=="hosted"))
                    throw new IOException("托管标记变化，请核对 SR_Hosted.v2");
                lines.Add(GameNotice(bin));
            }
        }
        bool shared=false,partial=false,blocked=false;
        foreach (var candidate in UninstallCandidates(bin,home).OrderBy(p=>p,Names)) {
            if (Names.Equals(candidate,engine) || Names.Equals(candidate,entry)) continue;
            var identity=FileIdentity(At(candidate));
            RejectDuplicate(At(candidate),candidate,identity.Hash);
            shared=true;
            lines.Add($"[KEEP] {candidate} · 共享关系不明 · {identity}");
        }
        if (removeEntry && (shared || origin=="existing")) throw new IOException("禁止移出共享或外部入口");
        var moves=new List<Relocation>();
        var items=new List<RemovedItem>();
        void Item(string relative,string target,string role,bool keep=false)
        {
            var saved=state.Items.SingleOrDefault(i=>i.Target==target);
            if (recover && saved==null) return;
            string live=At(target),stored=Path.Combine(vault,moves.Count+".disabled");
            var now=ProgramStamp(live);
            var isolated=recover?ProgramStamp(stored):null;
            if (recover && (moves.Count>=state.Items.Length || state.Items[moves.Count]!=saved || (now==null)==(isolated==null) ||
                (now??isolated)!=saved!.Original)) throw new IOException("恢复目标占用、缺失或原件变化 "+live);
            var stamp=now??isolated;
            if (stamp==null) { lines.Add("[SKIP] 已缺失 "+target); return; }
            string path=isolated!=null?stored:live;
            bool known=rows.TryGetValue(relative,out var row) &&
                !row.EnumerateObject().GroupBy(p=>p.Name,Names).Any(g=>g.Count()>1) &&
                OwnsProgram(row.GetProperty("owned").GetBoolean(),row.GetProperty("sha256").GetString()!,stamp,role switch {
                    EngineName=>stamp.Hash==Field("engine_sha256") && EngineImage(path,stamp.Hash),
                    "README.txt"=>true,
                    "bundled"=>stamp.Hash=="BADC560E509EB3DC416B9C0AA9D17541AB297FB38D2FDFAE52D9699D8C8AED1B",
                    _=>ProgramRole(path,role,stamp.Hash)
                });
            if ((role=="bundled" || IsProxyPayload(role)) && row.ValueKind==JsonValueKind.Object &&
                (!row.TryGetProperty("file_id",out var idField) || idField.GetString()!=stamp.Id)) known=false;
            if (keep || !known) {
                if (recover) throw new IOException("无法确认隔离原件 "+target);
                partial|=!known;
                blocked|=target==engine;
                lines.Add($"[KEEP] {target} · {(known?"默认保留入口":"已改写或来源不明")} · {stamp}");
                return;
            }
            items.Add(new(target,stamp));
            moves.Add(new(live,stored,stamp.Id,stamp.Hash));
            lines.Add($"[{(recover?isolated==null?"原位":"恢复":"WOULD-MOVE")}] {target} · {stamp}");
        }
        Item(engine,state.Active?engine:park,EngineName);
        Item(Local("SRConfig.exe"),Local("SRConfig.exe"),"SRConfig.exe");
        Item(Local("README.txt"),Local("README.txt"),"README.txt");
        if (origin!="existing") Item(entry,entry,origin=="own"?ProxyPayload(entry):"bundled",!state.Entry);
        if (recover && (items.Count!=state.Items.Length || state.Entry!=items.Any(i=>i.Target==entry))) throw new IOException("未知恢复项 "+marker);
        if (blocked) {
            lines.RemoveAll(line=>line.StartsWith("[WOULD-MOVE]"));
            lines.Add("保留改写或未识别的活动引擎，请先停用并核对 "+engine);
            moves.Clear();
        }
        if (!recover) state=state with {Items=items.ToArray(),Partial=partial,Entry=items.Any(i=>i.Target==entry)};
        lines.Add(origin=="existing"?"[EXISTING] 外部宿主保留":shared?"[SHARED] 共享入口保留":"[CONFIRM] 专用入口需另行确认");
        if (moves.Count==0) lines.Add("无可操作文件");
        string report=string.Join("\n",lines);
        string token=Sum(Encoding.UTF8.GetBytes(report+"\n"+removeEntry));
        return new(report+"\n[SNAPSHOT] "+token,token,bin,marker,vault,state,moves,home,engine,entry);
    }
}
