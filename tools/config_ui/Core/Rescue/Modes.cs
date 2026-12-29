using System.IO;
using System.Text;
using System.Text.Json;
using System.Security.Cryptography;

internal static partial class PluginTools
{
    static readonly string[] TrialOrder=["240Hz.ini","SR_Tweaks.ini","SR_Coop.ini"];

    static byte[] MarkerBytes(Guid id,int round,Guid attempt,long until,string policy,string proofs,string schema,uint disableMask=0)
    {
        if (id==Guid.Empty || round<1 || policy=="normal" &&
            (schema is not {Length:64} || !schema.All(char.IsAsciiHexDigitUpper))) throw new IOException(T("救援轮次或配置声明异常"));
        char mode=policy switch {
            "standard" => until==0 ? 'S' : 'E',
            "cautious" => 'C', "normal" => 'N', _=>throw new IOException(T("未知救援策略"))
        };
        if (attempt==Guid.Empty || mode!='E' && until!=0 || proofs==null ||
            (mode=='N' ? proofs.Length!=192 || !proofs.All(char.IsAsciiHexDigitUpper) : proofs!=""))
            throw new IOException(T("救援策略参数异常"));
        using var output=new MemoryStream();
        using var writer=new BinaryWriter(output);
        writer.Write(Encoding.ASCII.GetBytes($"SR666V{(disableMask == 0 ? 3 : 4)}:{mode}{attempt:N}"));
        writer.Write(until);
        writer.Write(id.ToByteArray());
        writer.Write(round);
        writer.Write(disableMask);
        writer.Write(mode=='N' ? Encoding.ASCII.GetBytes(schema) : new byte[64]);
        writer.Write(mode=='N' ? Encoding.ASCII.GetBytes(proofs) : new byte[192]);
        if (output.Length!=329) throw new IOException(T("救援标记长度异常"));
        writer.Write(SHA256.HashData(output.ToArray()));
        return output.ToArray();
    }

    static Dictionary<string,byte[]> NormalFiles(RescueJournal j,Normal n)
    {
        var catalog=Catalog.Load();
        if (n.Schema!=j.Schema || !j.TrialCompatible || n.Files.Length!=3 ||
            n.Run is not { Complete:true,Policy:"personal",Attempt:"personal",Flags:>=0,Claimed:false } || string.IsNullOrWhiteSpace(n.Scope))
            throw new IOException(T("正常基准的字段、场景或启动证据不匹配"));
        var files=new Dictionary<string,byte[]>();
        foreach (var schema in catalog.Files.Values) {
            var proof=n.Files.SingleOrDefault(x=>x.Name==schema.Name) ?? throw new IOException(T("缺少 ")+schema.Name);
            var data=Original(j,proof);
            var ini=new IniSnapshot(data,schema);
            if (data.Contains((byte)0) || ini.State!="Present" || ReadSettings(schema,ini).Values.Any(x=>x.Problem!=null))
                throw new IOException(schema.Name+T(" 快照不完整"));
            files.Add(schema.Name,data);
        }
        return files;
    }

    internal record ModeOption(string Policy,string Proofs,string Scope,string Description, uint DisableMask = 0)
    {
        public override string ToString()=>Description;
    }

    internal static readonly string[] CautiousKeys = [
        "AutoAWD", "TorqueConverter", "AutoShiftHandover", "TowSteerTrail", "AirSteer", "ScoutFloat", "SaddleAssist", "FrameDynamic",
        "FrameTorsionDamping", "Skyhook", "LevelAssist", "AllGearGovernor", "ScoutDrift", "SmartAutoShift", "SuspDynamic", "TerrainFlow"
    ];
    internal static string CautiousPreview =>
        T("保守救援会临时停用较多高阶驾驶、换挡与悬挂辅助，仅保留基础物理与常用辅助，便于快速排除复杂操控、车辆或联机异常；开启期间车辆过坎、自动换挡和车身稳定手感会更接近原版。随时可在左栏关闭并切回标准救援，当场生效。");

    static bool Confirmed(StartupObservation run,RescueCase item) =>
        run.Complete && run.Attempt==item.Attempt.ToString("N") && run.Policy==item.Policy &&
        run.Flags>=0 && (run.Flags&3)==0 && (item.Policy!="cautious" || (run.Flags&32)!=0) && (!run.Claimed || (run.Flags&8)!=0);

    internal record LiveRescueSyncResult(bool Attempted, bool Confirmed, string Note, EngineIpcResponse? Snapshot = null);

    internal static LiveRescueSyncResult TrySyncLiveRescue(string folder, ConfigCopy? copy = null)
    {
        if (copy != null) return new(false, false, "");
        string bin = TargetRoot(folder, null);
        try
        {
            using var live = GameProcessLocator.Query("SnowRunner", bin);
            if (live.Snapshots.Length != 1) return new(false, false, "");
            var snap = live.Snapshots[0];
            var layout = ResolveLayout(bin);
            if (layout.Status != "启用" || layout.Engine == null) return new(false, false, "");
            string enginePath = Path.Combine(bin, layout.Engine);
            var contract = EngineContract.Read(enginePath, Digest(enginePath));
            if (contract is { SupportsIpc: false })
                return new(true, false, T("当前运行的是旧版引擎，不支持实时回执；请退游更新插件或重启游戏生效"));
            var call = EngineIpcClient.RescueSync(snap.Pid, 3000);
            if (call.Status == EngineIpcCallStatus.Ok && call.Response is { } resp)
            {
                if (snap.LaunchKey != null && contract?.Build != null &&
                    !EngineIpcClient.MatchesSession(resp, snap.LaunchKey, snap.Pid, contract.Build, layout.Engine))
                    return new(true, false, T("实时通道引擎身份不匹配，请稍后核对"));
                if (resp.Ok)
                    return new(true, true, T("已通过实时通道当场生效（{0} ms）", call.ElapsedMs), resp);
                string err = !string.IsNullOrEmpty(resp.FailedMod)
                    ? T("模块 {0} 重载失败（错误码 {1}）", resp.FailedMod, resp.FailedError)
                    : resp.RescueReason == "rejected" ? T("引擎校验救援标记失败") : T("引擎同步未确认");
                return new(true, false, err, resp);
            }
            if (call.Status == EngineIpcCallStatus.AccessDenied)
                return new(true, false, T("前端权限受限无法直连实时通道，引擎将由文件监视自动应用"));
            return new(true, false, T("实时通道暂未响应，引擎将由文件监视自动应用"));
        }
        catch (Exception)
        {
            return new(false, false, "");
        }
    }

    internal static string DescribeRescueSnapshot(RescueView view, EngineIpcResponse snapshot)
    {
        var r = snapshot.Rescue;
        if (view.Release && view.Last != null)
        {
            var item = view.Last.Case;
            bool match = string.Equals(r.Attempt, item.Attempt.ToString("N"), StringComparison.OrdinalIgnoreCase) &&
                         string.Equals(r.Policy, item.Policy, StringComparison.Ordinal) &&
                         r.DisableMask == item.DisableMask &&
                         r.Flags >= 0 && (r.Flags & 3) == 0 &&
                         (item.Policy != "cautious" || (r.Flags & 32) != 0) &&
                         (!r.Claimed || (r.Flags & 8) != 0);
            if (match)
                return item.Policy switch {
                    "normal" => T("正常配置试用"),
                    "cautious" => T("保守救援"),
                    _ => T("标准救援")
                } + ((r.Flags & 8) != 0 ? T(" + 增强") : "");
            return T("待核实");
        }
        if (!view.Locked && r.Policy == "personal" && r.Attempt == "personal" && r.Flags >= 0 && !r.Claimed)
            return T("个人配置");
        return T("待核实");
    }

    internal static string CurrentRescue(string bin, RescueView view, string? observedSession, EngineIpcResponse? liveSnapshot = null)
    {
        try {
            var journal = RescueJournal.Open(bin, Writable(bin));
            if (journal.Inspect() != view || view.Interrupted || view.Conflict != "") return T("待核实");
            if (liveSnapshot != null)
            {
                if (!string.IsNullOrEmpty(observedSession) &&
                    !string.Equals(liveSnapshot.Session, observedSession, StringComparison.Ordinal))
                    return T("待核实");
                return DescribeRescueSnapshot(view, liveSnapshot);
            }
            string session = TargetSession(journal, out bool running);
            if (!running) return T("游戏未运行");
            if (session != observedSession) return T("待核实");
            int dash = session.IndexOf('-');
            if (dash > 0 && int.TryParse(session[..dash], out int pid))
            {
                var call = EngineIpcClient.QueryStatus(pid, 400);
                if (call.Status == EngineIpcCallStatus.Ok && call.Response is { } resp &&
                    EngineIpcClient.MatchesSession(resp, session, pid, journal.Build, journal.Paths.Engine))
                    return DescribeRescueSnapshot(view, resp);
            }
        } catch (Exception) { /* A missing or changing receipt cannot establish the active policy. */ }
        return T("待核实");
    }

    static string Actual(StartupObservation run,RescueCase? item)
    {
        if (!run.Complete || run.Flags<0 || (item!=null && (run.Attempt!=item.Attempt.ToString("N") || run.Policy!=item.Policy)))
            return T("缺本轮完整回执，实际开关待核实");
        string On(int mask)=>(run.Flags&mask)!=0 ? T("开") : T("关");
        string policyLabel = run.Policy switch { "cautious" => T("保守救援"), "normal" => T("正常配置试用"), "standard" => T("标准救援"), _ => T("个人配置") };
        return T("局次 {0} · {1} · 冰面与地形恢复 {2} · 浅车辙 {3} · 智能快速绞盘 {4} · 单次增强 {5}", run.Session, policyLabel, On(1), On(2), On(4), On(8))+
            (run.Policy=="cautious" ? ((run.Flags&32)!=0 ? T(" · 保守配置已生效") : T(" · 保守配置未核实")) : "")+
            (run.Claimed && (run.Flags&8)==0 ? T("（申请已触发，未确认挂接）") : "");
    }

    internal static bool PersonalLimit(string key) => key is "HistoryLimitMiB" or "HistorySessions" or "IncidentDays" ||
        key.StartsWith("Log",StringComparison.Ordinal) && key.EndsWith("MiB",StringComparison.Ordinal);

    static bool HasDifference(Dictionary<string,byte[]> files,string policy)
    {
        foreach (var schema in Catalog.Load().Files.Values) {
            var baseline=schema.RuntimePreview(schema.Resolve(new Dictionary<string,decimal>()));
            foreach (var (key,r) in ReadSettings(schema,new IniSnapshot(files[schema.Name],schema))) {
                if (StandardRescue.Terrain(key) || PersonalLimit(key)) continue;
                float expected=policy=="cautious" && CautiousKeys.Contains(key) ? 0 : baseline[key];
                if (r.Value!=expected && r.Eligible!=false) return true;
            }
        }
        return false;
    }

    static ModeOption[] Options(RescueJournal j,RescueCase item,out string message,ConfigCopy? copy=null)
    {
        var list=new List<ModeOption>();
        if (!j.SupportsRescue) { message=T("当前引擎不支持救援，请结束安排或换回兼容引擎"); return []; }
        message=copy!=null ? T("独立副本环境 · 仅作用于当前副本，不关联真实游戏启动回执") : T("缺本轮回执，待核实");
        if (copy==null) {
            try {
                var run=ReadRun(j,TargetSession(j,out _));
                message=Actual(run,item);
            } catch(Exception e) { message+=" · "+e.Message; }
        }
        if (item.Policy!="cautious") list.Add(new("cautious","","",T("保守救援 · 仅保留基础物理与常用辅助")));
        if (item.Policy!="standard") list.Add(new("standard","","",T("返回标准救援")));
        if (item.Policy!="normal") {
            try {
                var normal=LastNormal(j);
                if (normal==null) message+=T("\n正常配置试用暂不可选 · 尚未登记正常基准，请先在 [666] 仅检查后登记一次正常配置。");
                else {
                    var files=NormalFiles(j,normal);
                    var hashes=string.Concat(TrialOrder.Select(x=>RescueHash(files[x])));
                    if (!HasDifference(files,item.Policy)) message+=T("\n正常配置与本轮无有效差异。");
                    else list.Add(new("normal",hashes,normal.Scope,T("确认同场景 · 试用 {0:g} 的{1}正常配置", normal.Time.LocalDateTime, normal.Scope)));
                }
            } catch(Exception e) { message+=T("\n正常基准只供比较 · ")+e.Message; }
        }
        return list.ToArray();
    }

    internal static ModeOption[] PreviewInitialModes(string folder, ConfigCopy? copy = null)
    {
        var list = new List<ModeOption>
        {
            new("standard", "", "", T("标准救援 · 恢复插件默认设置并暂停两项地形功能（推荐）")),
            new("cautious", "", "", T("保守救援 · 仅保留基础物理与常用辅助"))
        };
        try
        {
            string bin = TargetRoot(folder, copy);
            var j = RescueJournal.Open(bin, Writable(bin, copy));
            var normal = LastNormal(j);
            if (normal != null)
            {
                var files = NormalFiles(j, normal);
                var hashes = string.Concat(TrialOrder.Select(x => RescueHash(files[x])));
                list.Add(new("normal", hashes, normal.Scope, T("正常配置试用 · 套用 {0:g} 的{1}正常基准", normal.Time.LocalDateTime, normal.Scope)));
            }
        }
        catch (Exception) { /* Normal baseline unavailable; standard and cautious remain selectable. */ }
        return list.ToArray();
    }

    internal static ModeOption[] PreviewModes(string folder,RescueView view,out string message,ConfigCopy? copy=null)
    {
        string bin=TargetRoot(folder,copy);
        var j=RescueJournal.Open(bin,Writable(bin,copy));
        if (j.Inspect()!=view || !view.Release || view.Interrupted) throw new IOException(T("请重新核对进度"));
        return Options(j,view.Last!.Case,out message,copy);
    }

    internal static void SwitchMode(string folder,string token,ModeOption? option,Action<string>? probe=null,ConfigCopy? copy=null,bool allowRunning=false)
    {
        string bin=TargetRoot(folder,copy);
        var store=new SaveStore(bin,copy);
        using var lease=store.Enter();
        store.RequireNoPending(true);
        var j=RescueJournal.Open(bin,Writable(bin,copy));
        RescueView Check(string? expected) {
            if (copy==null && !allowRunning) GameClosed();
            var v=j.Inspect();
            if (v.Conflict!="" || expected!=null && v.Token!=expected || RescueJournal.Open(bin,Writable(bin,copy))!=j ||
                !j.SupportsRescue) throw new IOException(T("进度或安装变化，请重新检查"));
            return v;
        }
        var view=Check(token);
        var item=view.Last?.Case ?? throw new IOException(T("没有活动救援"));
        if (view.Stage!=RescueStage.Switching) {
            if (!view.Release || view.Interrupted || option==null || !Options(j,item,out _,copy).Contains(option))
                throw new IOException(T("没有有效差异或预览已变化，请核对场景、回执和快照"));
            var attempt=Guid.NewGuid();
            string stage=j.Backup(item.Id,$"stage-{attempt:N}");
            PublishRescue(stage,MarkerBytes(item.Id,item.Round+1,attempt,0,option.Policy,option.Proofs,j.Schema,item.DisableMask));
            var staged=FileIdentity(stage);
            item=j.New(item.Id,staged.Id,item.Source,0,attempt,item.Round+1,option.Policy,option.Proofs,
                option.Scope,item.MarkerId,item.MarkerHash,item.Tried || option.Policy=="cautious",item.DisableMask);
            if (item.MarkerHash!=staged.Hash) throw new IOException(T("暂存标记异常"));
            PublishRescue(j.OriginalPath(item),JsonSerializer.SerializeToUtf8Bytes(item));
            j.Append(Check(token),item,RescueStage.Switching);
            view=Check(null);
        }
        CommitSwitch(j, Check, view, item, probe);
    }

    internal static RescueView SwitchDisableMask(string folder, string token, uint mask, Action<string>? probe = null, ConfigCopy? copy = null)
    {
        string bin = TargetRoot(folder, copy);
        var store = new SaveStore(bin, copy);
        using var lease = store.Enter();
        store.RequireNoPending(true);
        var j = RescueJournal.Open(bin, Writable(bin, copy));
        RescueView Check(string? expected) {
            var v = j.Inspect();
            if (v.Conflict != "" || expected != null && v.Token != expected || RescueJournal.Open(bin, Writable(bin, copy)) != j ||
                !j.SupportsRescue) throw new IOException(T("进度或安装变化，请重新检查"));
            return v;
        }
        var view = Check(token);
        var item = view.Last?.Case ?? throw new IOException(T("没有活动救援"));
        if (!view.Release || view.Interrupted)
            throw new IOException(T("当前救援状态不可更新临时停用，请先核对或续办"));
        if (mask != 0 && !j.SupportsDisableMask)
            throw new IOException(T("当前引擎版本不支持救援模式下的临时模块/分类停用开关"));
        if (item.DisableMask == mask) return view;
        var attempt = Guid.NewGuid();
        string stage = j.Backup(item.Id, $"stage-{attempt:N}");
        PublishRescue(stage, MarkerBytes(item.Id, item.Round + 1, attempt, 0, item.Policy, item.Proofs, j.Schema, mask));
        var staged = FileIdentity(stage);
        item = j.New(item.Id, staged.Id, item.Source, 0, attempt, item.Round + 1, item.Policy, item.Proofs,
            item.Scope, item.MarkerId, item.MarkerHash, item.Tried, mask);
        if (item.MarkerHash != staged.Hash) throw new IOException(T("暂存标记异常"));
        PublishRescue(j.OriginalPath(item), JsonSerializer.SerializeToUtf8Bytes(item));
        j.Append(Check(token), item, RescueStage.Switching);
        view = Check(null);
        CommitSwitch(j, Check, view, item, probe);
        return Check(null);
    }

    static void CommitSwitch(RescueJournal j, Func<string?, RescueView> check, RescueView view, RescueCase item, Action<string>? probe = null)
    {
        if (view.Stage!=RescueStage.Switching || view.Last?.Case!=item) throw new IOException(T("切换意图不符"));
        string prior = j.Parking;
        string stage = j.Backup(item.Id, $"stage-{item.Attempt:N}");
        string archived = j.PriorPath(item);

        // Legacy recovery path: if an upgrade happened mid-switch leaving SR_Switch.v2 behind, finish safely.
        if (LayoutItem(prior, false))
        {
            var currentLegacy = check(view.Token);
            if (currentLegacy.Marker == MarkerState.Missing)
            {
                try {
                    if (item.Policy == "normal") ValidateTrial(j, item);
                    check(view.Token);
                    var stageId = FileIdentity(stage);
                    if (!Names.Equals(stageId.Hash, item.MarkerHash)) throw new IOException(T("暂存标记内容不符"));
                    MoveChecked(new(stage, j.Live, stageId.Id, stageId.Hash), false);
                } catch {
                    if (check(view.Token).Marker == MarkerState.Missing) {
                        var priorId = FileIdentity(prior);
                        if (Names.Equals(priorId.Hash, item.PreviousHash))
                            MoveChecked(new(prior, j.Live, priorId.Id, priorId.Hash), false);
                        j.RollbackSwitch(check(view.Token));
                    }
                    throw;
                }
            }
            var afterLegacy = check(view.Token);
            if (afterLegacy.Marker != MarkerState.Valid) throw new IOException(T("切换未完成"));
            var legacyPriorId = FileIdentity(prior);
            if (!Names.Equals(legacyPriorId.Hash, item.PreviousHash)) throw new IOException(T("切换前标记内容不符"));
            MoveChecked(new(prior, archived, legacyPriorId.Id, legacyPriorId.Hash), false);
            j.Append(check(view.Token), item, RescueStage.Scheduled);
            if (check(null).Stage != RescueStage.Scheduled) throw new IOException(T("切换回读失败"));
            return;
        }

        // Atomic zero-gap switch: validate trial -> archive copy to PriorPath -> single-step ReplaceIfExists.
        if (item.Policy == "normal")
        {
            try { ValidateTrial(j, item); }
            catch {
                j.RollbackSwitch(check(view.Token));
                throw;
            }
        }
        if (!LayoutItem(archived, false))
        {
            check(view.Token);
            byte[] prevBytes = FileAccessBoundary.ReadAllBytesShared(j.Live);
            if (!Names.Equals(RescueHash(prevBytes), item.PreviousHash) || !Names.Equals(FileIdentity(j.Live).Hash, item.PreviousHash))
                throw new IOException(T("切换前救援标记身份不符"));
            PublishRescue(archived, prevBytes);
            probe?.Invoke("archived");
        }
        var current = check(view.Token);
        if (current.Marker == MarkerState.Valid && Names.Equals(FileIdentity(j.Live).Hash, item.PreviousHash))
        {
            try {
                if (item.Policy == "normal") ValidateTrial(j, item);
                check(view.Token);
                var stageId = FileIdentity(stage);
                if (!Names.Equals(stageId.Hash, item.MarkerHash)) throw new IOException(T("暂存标记内容不符"));
                ReplaceChecked(new(stage, j.Live, stageId.Id, stageId.Hash));
            } catch {
                if (Names.Equals(FileIdentity(j.Live).Hash, item.PreviousHash))
                    j.RollbackSwitch(check(view.Token));
                throw;
            }
        }
        var after = check(view.Token);
        if (after.Marker != MarkerState.Valid || !Names.Equals(FileIdentity(j.Live).Hash, item.MarkerHash))
            throw new IOException(T("切换未完成"));
        j.Append(check(view.Token), item, RescueStage.Scheduled);
        if (check(null).Stage != RescueStage.Scheduled) throw new IOException(T("切换回读失败"));
    }

    static Dictionary<(string,string),decimal> ValidateTrial(RescueJournal j,RescueCase item)
    {
        if (!j.TrialCompatible || item.TrialSchema!=j.Schema) throw new IOException(T("正常快照与当前字段不兼容，仅供比较"));
        var result=new Dictionary<(string,string),decimal>();
        foreach (var schema in Catalog.Load().Files.Values) {
            var hash=item.Proofs.Substring(Array.IndexOf(TrialOrder,schema.Name)*64,64);
            var data=Original(j,new Proof(schema.Name,hash,new FileInfo(Blob(j,hash)).Length));
            foreach(var (key,r) in ReadSettings(schema,new IniSnapshot(data,schema))) {
                if (r.Problem!=null) throw new IOException(T("正常配置已损坏"));
                result[(schema.Section,key)]=(decimal)r.Value;
            }
        }
        return result;
    }

    internal static string ExitPreview(string bin,RescueView view,out string message,ConfigCopy? copy=null)
    {
        string root=TargetRoot(bin,copy);
        var j=RescueJournal.Open(root,Writable(root,copy));
        if (j.Inspect()!=view) throw new IOException(T("进度变化"));
        var item=view.Last!.Case;
        var lines=new List<string>();
        var hashes=new List<string>();
        try { RequireOriginals(j,item.Id,item.Source); }
        catch(Exception) { lines.Add(T("个人配置或保全原件已变化。解除只移走救援标记，保留外部修改。")); }
        foreach(var schema in Catalog.Load().Files.Values) {
            string path=Path.Combine(root,j.Paths.Config,schema.Name);
            var key=schema.Fields.Keys.FirstOrDefault(StandardRescue.Terrain);
            try {
                NoLink(path);
                var ini=new IniSnapshot(path,schema);
                if (ini.State!="Present" || ini.Fingerprint!=FileIdentity(path).Hash) throw new IOException();
                hashes.Add(ini.Fingerprint);
                if (key!=null) {
                    var r=ReadSettings(schema,ini)[key];
                    lines.Add(key+" "+(r.Problem!=null ? T("待核对") : r.Value==0 ? T("关") : T("开")));
                }
            } catch(Exception) {
                hashes.Add("?");
                lines.Add((key??schema.Name)+T(" 不可读，待核对"));
            }
        }
        message=(copy!=null ? T("解除后副本恢复读取副本配置 · ") : T("解除后立即恢复你的个人配置 · "))+string.Join(" · ",lines);
        return string.Join("/",hashes)+message;
    }

    internal static Dictionary<(string,string),decimal> TrialValues(string bin,RescueCase item,ConfigCopy? copy=null)
    {
        string root=TargetRoot(bin,copy);
        return ValidateTrial(RescueJournal.Open(root,Writable(root,copy)),item);
    }
}
