using System.IO;
using System.Text.Json;
using System.Text.RegularExpressions;

internal static partial class PluginTools
{
    internal record Normal(DateTimeOffset Time,string Scope,string Schema,string Build,string EngineHash,
        string Environment,StartupObservation Run,Proof[] Files);
    internal record Checkup(string Report,string? Candidate);

    static Normal? LastNormal(RescueJournal j)
    {
        var dir=Path.Combine(j.Root,j.Paths.Backups);
        NoLink(dir);
        var path=Directory.EnumerateFiles(dir,"normal-*.json").Max(StringComparer.Ordinal);
        if (path==null) return null;
        var hash=Path.GetFileNameWithoutExtension(path).Split('-').Last();
        var n=ReadProof<Normal>(path,hash);
        if (n.Files==null || n.Run?.Samples==null || Path.GetFileName(path)!=$"normal-{n.Time.UtcTicks:D19}-{hash}.json")
            throw new IOException("正常基准记录不完整");
        return n;
    }

    static byte[] Original(RescueJournal j,Proof proof)
    {
        if (!Regex.IsMatch(proof.Hash,@"^[0-9A-F]{64}\z") || proof.Archive!=null)
            throw new IOException("只有摘要或归档引用");
        string path=Blob(j,proof.Hash);
        NoLink(path);
        using var f=OpenReadShared(path);
        CheckSingle(f);
        if (f.Length>4194304 || f.Length!=proof.Bytes) throw new IOException("原件大小不符");
        byte[] data=new byte[f.Length];
        f.ReadExactly(data);
        if (RescueHash(data)!=proof.Hash) throw new IOException("原件校验失败");
        return data;
    }

    static void CheckExit(RescueJournal j,string session,long start,Findings report)
    {
        foreach (var file in Directory.EnumerateFiles(Path.Combine(j.Root,j.Paths.Diagnostics),"exit-*.json")
                     .OrderDescending(StringComparer.Ordinal).Take(32)) {
            if (!Regex.IsMatch(Path.GetFileName(file),@"^exit-\d{17}-[0-9a-f]{32}\.json\z")) continue;
            var doc=ReadProof<JsonElement>(file);
            if (doc.GetProperty("operation").GetString()!="exit") continue;
            string detail=doc.GetProperty("detail").GetString() ?? "";
            var key=detail.Split('\n')[0];
            if (!Regex.IsMatch(key,@"^\d+-[0-9a-f]{16}\z")) continue;
            if (Convert.ToInt64(key.Split('-')[1],16)>start)
                report.Stop.Add("发现更晚的退出记录，启动凭据可能属于上一局。请核对游戏目录。");
            if (key!=session) continue;
            string? code=detail.Split('\n').FirstOrDefault(x=>x.StartsWith("退出码 "));
            if (code!=null) {
                var target=(code.StartsWith("退出码 0x00000000") || code.StartsWith("退出码 权限受限未读"))
                    ? report.Info : report.Try;
                target.Add("同局"+code+"。退出码不能证明体验，请按症状复测。");
                return;
            }
        }
        report.Missing.Add("未见同局退出码。请在终端监测开启时复查。");
    }

    static StartupObservation ReadRun(RescueJournal j,string session)
    {
        var s=new Scene(Guid.Empty,"","",j.Build,DateTimeOffset.Now,session,false,[]);
        string path=Path.Combine(FindSceneLogs(j,s),"plugin_conflicts.jsonl");
        NoLink(path);
        using var file=OpenReadShared(path);
        CheckSingle(file);
        if (file.Length>16*1024*1024) throw new IOException("响应记录超限");
        using var reader=new StreamReader(file);
        return Observe(reader,session,j.Build,j.Paths.Engine!,j.Identity);
    }

    static void CompareSamples(Findings report,string label,StartupObservation old,StartupObservation now)
    {
        if (!old.Complete || !now.Complete || old.Samples.Length==0 || now.Samples.Length==0) {
            report.Missing.Add(label+" · 缺完整共存采样，请保留两局记录。");
            return;
        }
        var added=now.Samples.Except(old.Samples).ToArray();
        var absent=old.Samples.Except(now.Samples).ToArray();
        report.Info.Add($"相对{label} · 新观察 {added.Length} 项 {string.Join("、",added)}\n本轮未见 {absent.Length} 项 {string.Join("、",absent)}。采样未见不代表不存在，请核对宿主。");
    }

    internal static Checkup Health(string folder,Dictionary<string,string?>? opening,string? confirmation=null,string? scope=null,CancellationToken cancel=default,ConfigCopy? copy=null)
    {
        cancel.ThrowIfCancellationRequested();
        string bin=TargetRoot(folder, copy);
        if (copy != null && confirmation != null) throw new IOException("独立副本不可登记真实游戏正常基准，请先切回游戏目录。");
        using var lease=confirmation==null ? null : new SaveStore(bin, copy).Enter();
        if (confirmation!=null) new SaveStore(bin, copy).RequireNoPending(true);
        var report=new Findings();
        var diagnosis=Diagnose(bin, copy);
        report.Info.Add(diagnosis.Summary+"\n"+diagnosis.Detail+"\n请核对登记入口与加载观察。");
        string? candidate=null;
        try {
            cancel.ThrowIfCancellationRequested();
            var catalog=Catalog.Load();
            var j=RescueJournal.Open(bin,Writable(bin, copy));
            var view=j.Inspect();
            if (copy != null) report.Stop.Add("独立副本仅用于本地配置与救援核对，不登记真实游戏正常基准。");
            if (view.Locked || view.Conflict!="") report.Stop.Add(view.Report+" · 请先核对或解除救援后再登记正常。");
            if (!j.TrialCompatible)
                report.Stop.Add("当前引擎未声明兼容的正常试用字段，仅比较。");
            else report.Info.Add($"当前引擎 · {j.Build}，请对照局次。");
            Normal? normal=null;
            SceneEvidence? scene=null;
            try {
                normal=LastNormal(j);
                if (normal==null) report.Missing.Add("无正常基准。体验正常后按场景登记。");
                else report.Info.Add($"正常基准 · {normal.Time.LocalDateTime:g} · 仅限{normal.Scope} · {normal.Build} · {normal.Run.Session} · {normal.Run.Policy}"+
                    (normal.Schema!=j.Schema || !j.TrialCompatible ?
                        " · 字段不兼容，仅供比较。" : " · 请在相同场景对照。"));
            } catch(Exception e) { report.Missing.Add("正常基准 · "+e.Message+"，请保留原件。"); }
            try {
                var s=PendingScene(j,view.Locked ? view.Last!.Case.Source : view.Token);
                if (s!=null) scene=LatestProof(j,s);
                if (scene==null) report.Missing.Add("无救援前原件，请先保全现场。");
            } catch(Exception e) { report.Missing.Add("现场 · "+e.Message+"，请保留清单。"); }

            StartupObservation? run=null;
            long start=0;
            try {
                string session=TargetSession(j,out bool live,copy);
                if (session=="") throw new IOException("没有启动凭据");
                report.Info.Add((live ? "当前进程 " : "最近有凭据的启动，不能代表更新的尝试 ")+session+"。请核对时间，即使正常退出也请单独报告异常。");
                start=Convert.ToInt64(session.Split('-')[1],16);
                report.Info.Add($"启动时间 · {DateTime.FromFileTimeUtc(start).ToLocalTime():yyyy-MM-dd HH:mm:ss}，请核实是否为目标局。");
                if (!live) CheckExit(j,session,start,report);
                run=ReadRun(j,session);
                report.Info.Add($"最后观察 · {run.Phase} · 策略 {run.Policy}\n{string.Join("\n",run.Modules)}\n请分别复测启动和玩法。");
                report.Info.Add(Actual(run,view.Locked ? view.Last?.Case : null));
                if (normal!=null) CompareSamples(report,"正常局",normal.Run,run);
                if (scene!=null) {
                    var log=scene.Files.LastOrDefault(x=>x.Name=="latest/plugin_conflicts.jsonl");
                    if (log==null) report.Missing.Add("救援前缺共存记录，请核对原始现场。");
                    else {
                        using var reader=new StreamReader(new MemoryStream(Original(j,log)));
                        CompareSamples(report,"救援前",Observe(reader,scene.Target.Session,scene.Target.Build,j.Paths.Engine!),run);
                    }
                }
            } catch(Exception e) { report.Missing.Add(e.Message+"，请核对启动时间、构建和路径。"); }
            if (run?.Phase.Contains("invalid_rescue_request")==true) report.Stop.Add("引擎已拒绝救援请求，请核对安装和快照原件。");
            if (run is { Complete:false }) report.Missing.Add("模块未全部初始化或记录不完整、错配。请保留同局记录。");
            if (run is { Complete:true } && run.Policy=="未确认")
                report.Missing.Add("缺少同局策略回执，请核对配套构建。");
            if (run is not { Complete:true, Policy:"personal",Attempt:"personal",Flags:>=0,Claimed:false })
                report.Stop.Add("未证实个人策略与全部模块初始化，不能登记正常。请核对同局响应。");

            var files=new Dictionary<string,IniSnapshot>();
            foreach (var schema in catalog.Files.Values) {
                cancel.ThrowIfCancellationRequested();
                string name=schema.Name;
                try {
                    string path=Path.Combine(bin,j.Paths.Config,name);
                    if (!LayoutItem(path,false)) throw new IOException("缺文件");
                    var ini=new IniSnapshot(path,schema);
                    if (ini.State!="Present" || FileIdentity(path).Hash!=ini.Fingerprint) throw new IOException(ini.Error ?? "读取时变化");
                    files.Add(name,ini);
                    if (opening?.GetValueOrDefault(name) != ini.Fingerprint)
                        report.Stop.Add(name + " · 未确认草稿与磁盘配置一致，请先保存或放弃草稿后再登记。");
                    else if (start != 0 && File.GetLastWriteTimeUtc(path).ToFileTimeUtc() >= start)
                        report.Info.Add(name + " · 本局启动后曾热重载/修改过该文件（若热重载验证正常可直接登记基准）。");
                    var refs=new List<(string,IniSnapshot)>();
                    void Add(string label,Proof[]? proofs) {
                        if (proofs==null) return;
                        try {
                            var proof=proofs.SingleOrDefault(x=>x.Name==name) ?? throw new IOException("缺原件");
                            var saved=new IniSnapshot(Original(j,proof),schema);
                            if (saved.State!="Present") throw new IOException(saved.Error);
                            refs.Add((label,saved));
                        } catch(Exception e) { report.Missing.Add(label+" "+name+" · "+e.Message+"，请核对备份。"); }
                    }
                    Add("救援前",scene?.Files);
                    Add("正常局",normal?.Files);
                    if (CompareSettings(report,schema,ini,refs)>0)
                        report.Stop.Add(name+" · 存在解析缺项或异常，修正后再登记。");
                } catch(Exception e) { report.Stop.Add(name+" · "+e.Message+"，请核对文件。"); }
            }
            if (report.Try.Count==0 && report.Stop.Count==0)
                report.Try.Add("未发现明确配置错误。如仍有异常，保全现场后尝试标准救援。");
            if (report.Stop.Count==0 && run!=null) {
                report.Info.Insert(0,$"待确认 · {DateTime.FromFileTimeUtc(start).ToLocalTime():yyyy-MM-dd HH:mm:ss} 启动 · {run.Session} · 个人策略。仅登记本局实际体验过的场景。");
                Proof[] proofs=files.Select(x=>new Proof(x.Key,x.Value.Fingerprint!,x.Value.Bytes.Length)).ToArray();
                candidate=RescueHash(JsonSerializer.SerializeToUtf8Bytes(new { j.Identity,j.Build,view.Token,run,proofs }));
                if (confirmation!=null) {
                    if (candidate!=confirmation || string.IsNullOrWhiteSpace(scope) || scope.Length>64)
                        throw new IOException("确认内容已变化，请重新检查");
                    foreach (var p in proofs) {
                        string path=Blob(j,p.Hash);
                        if (!LayoutItem(path,false)) PublishRescue(path,files[p.Name].Bytes.ToArray());
                        Original(j,p);
                        if (FileIdentity(Path.Combine(bin,j.Paths.Config,p.Name)).Hash!=p.Hash) throw new IOException("配置已变化");
                    }
                    if (TargetSession(j,out _)!=run.Session || RescueJournal.Open(bin,Writable(bin))!=j || j.Inspect()!=view)
                        throw new IOException("环境已变化");
                    var n=new Normal(DateTimeOffset.UtcNow,scope,j.Schema,j.Build,j.EngineHash,
                        SafeReport(bin,diagnosis.Summary+"\n"+diagnosis.Detail),run,proofs);
                    byte[] data=JsonSerializer.SerializeToUtf8Bytes(n);
                    string target=Path.Combine(bin,j.Paths.Backups,$"normal-{n.Time.UtcTicks:D19}-{RescueHash(data)}.json");
                    PublishRescue(target,data);
                    if (FileIdentity(target).Hash!=RescueHash(data)) throw new IOException("正常基准回读不符");
                    return new("已保存完整个人配置，仅确认 "+scope+" · "+run.Session+"。其他场景仍需分开验证。",null);
                }
            }
        } catch(OperationCanceledException) { throw; }
        catch(Exception e) { report.Stop.Add(e.Message+"，请核对目录与登记后重查。"); candidate=null; }
        return new(report.ToString(),candidate);
    }
}
