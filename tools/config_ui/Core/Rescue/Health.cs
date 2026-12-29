using System.IO;
using System.Text.Json;

internal static partial class PluginTools
{
    internal sealed class Findings
    {
        internal List<string> Stop = [], Try = [], Info = [], Missing = [];
        public override string ToString() => string.Join("\n", new[] {
            (T("阻止继续"),Stop), (T("建议尝试"),Try), (T("仅供参考"),Info), (T("缺少证据"),Missing)
        }.Select(x=>"■ "+x.Item1+"\n"+(x.Item2.Count==0 ? "无" : string.Join("\n",x.Item2))));
    }

    static bool? Eligibility(Schema schema,string key,Dictionary<string,float> v) =>
        schema.Fields[key].Kind=="bool" && v[key]==0 ? null : schema.Evaluate(key,v,new()).Eligible;

    internal record Reading(string Input, float Value, bool? Eligible, string? Problem);
    internal static Dictionary<string,Reading> ReadSettings(Schema schema, IniSnapshot ini)
    {
        var supplied=new Dictionary<string,decimal>();
        var issues=new Dictionary<string,string>();
        var inputs=new Dictionary<string,string>();
        foreach (var (key,f) in schema.Fields) {
            var rows=ini.Entries.GetValueOrDefault(key);
            inputs[key]=rows==null ? T("缺失") : string.Join("/",rows.Select(x=>x.Token));
            if (rows==null) issues[key]=T("缺失");
            else if (rows.Count!=1) issues[key]=T("重复");
            else if (rows[0].Parse(f,false) is decimal n && rows[0].Parse(f,true)==n)
                supplied[key]=n;
            else issues[key]=IniEntry.Number(rows[0].Token,out var v) && f.Normalize((float)v)==null
                ? T("越界或非允许值") : T("无法解析或冷热读取不一致");
        }
        var values=schema.RuntimePreview(schema.Resolve(supplied));
        return schema.Fields.Keys.ToDictionary(k=>k,k=>new Reading(inputs[k],values[k],
            Eligibility(schema,k,values),issues.GetValueOrDefault(k)));
    }

    internal static int CompareSettings(Findings report, Schema schema, IniSnapshot now,
        IEnumerable<(string Label,IniSnapshot File)> references)
    {
        var current=ReadSettings(schema,now);
        int errors=0;
        foreach (var (key,r) in current) {
            string name=schema.Section+"."+key;
            if (r.Problem!=null) {
                errors++;
                report.Try.Add(T("{0} · {1}，请在编辑器核对原件。", name, r.Problem));
            } else if (r.Eligible==false && r.Value!=(float)schema.Fields[key].Default)
                report.Info.Add(T("{0} · 依赖抑制，请检查前置开关。", name));
        }
        void Diff(string label,Dictionary<string,Reading> prior,bool defaults) {
            var lines=new List<string>();
            foreach (var (key,r) in current) {
                var old=prior[key];
                if (defaults ? r.Problem==null && r.Value==old.Value && r.Eligible==old.Eligible &&
                    IniEntry.Number(r.Input,out var raw) && raw==schema.Fields[key].Default : r==old) continue;
                string Show(Reading x) => x.Problem ?? T("{0}（预估 {1}，", x.Input[..Math.Min(32,x.Input.Length)], x.Value)+
                    (x.Eligible switch { false=>T("依赖抑制"), null=>T("条件待核"), true=>T("允许") })+"）";
                lines.Add($"{key} · {Show(old)} → {Show(r)}");
            }
            report.Info.Add(T("{0} 相对{1} · {2} 项变化，请按症状对照。\n", schema.Section, label, lines.Count)+string.Join("\n",lines));
        }
        var baseline=schema.RuntimePreview(schema.Resolve(new Dictionary<string,decimal>()));
        Diff(T("本版默认"),schema.Fields.ToDictionary(x=>x.Key,x=>new Reading(
            x.Value.Default.ToString(System.Globalization.CultureInfo.InvariantCulture),baseline[x.Key],
            Eligibility(schema,x.Key,baseline),null)),true);
        foreach (var (label,file) in references) Diff(label,ReadSettings(schema,file),false);
        return errors;
    }

    internal record StartupObservation(string Session,string Phase,string Policy,string[] Modules,string[] Samples,bool Complete,string Attempt="",int Flags=-1,bool Claimed=false);
    internal static StartupObservation Observe(TextReader reader,string session,string build,string engine,string? identity=null)
    {
        bool bound=false,ready=false,identified=false;
        string attempt="";
        int flags=-1;
        bool claimed=false;
        string? livePolicy=null;
        bool liveClaimed=false;
        string phase=T("启动凭据"), policy="未确认";
        var modules=new Dictionary<string,string>();
        var samples=new HashSet<string>();
        StartupObservation Result(bool complete) => new(session,phase,policy,modules.Select(x=>x.Key+" · "+x.Value).ToArray(),
            samples.Order().Take(256).ToArray(),complete,attempt,flags,claimed);
        try {
            for(int i=0;i<65536;i++) {
                string? line=reader.ReadLine();
                if (line==null || (line.Length==0 && reader.Peek()==-1))
                    return Result(bound && (identity==null || identified) && ready &&
                        modules.Keys.ToHashSet().SetEquals(Catalog.Load().Files.Keys) &&
                        modules.Values.All(x => Is(x, "已初始化") || Is(x, "已停用（Enabled=0）")));
                JsonDocument doc;
                try { doc=JsonDocument.Parse(line); }
                catch (JsonException) when (i>0 && reader.Peek()==-1) {
                    return Result(bound && (identity==null || identified) && ready &&
                        modules.Keys.ToHashSet().SetEquals(Catalog.Load().Files.Keys) &&
                        modules.Values.All(x => Is(x, "已初始化") || Is(x, "已停用（Enabled=0）")));
                }
                using (doc) {
                    var r=doc.RootElement;
                    var kind=r.GetProperty("event").GetString();
                    var detail=r.GetProperty("detail").GetString()!;
                    uint value=r.GetProperty("value").GetUInt32();
                    if (detail==null || r.GetProperty("session").GetString()!=session ||
                        !session.StartsWith(r.GetProperty("pid").GetInt32()+"-") ||
                        !Names.Equals(r.GetProperty("build").GetString(),build) || (i==0)!=(kind=="start"))
                        return Result(false);
                    if (kind=="engine_path") {
                        if (bound || !Names.Equals(detail.Replace('/','\\'),engine)) return Result(false);
                        bound=true;
                        phase=T("引擎启动");
                    }
                    if (!bound) continue;
                    switch(kind) {
                        case "engine_identity":
                            if (identified || ready || identity!=null && detail!=identity) return Result(false);
                            identified=true;
                            break;
                        case "policy":
                            if (detail is not ("personal" or "standard" or "normal" or "cautious") || value>1) return Result(false);
                            if (!ready) {
                                if (policy!="未确认") return Result(false);
                                policy=detail;
                                claimed=value==1;
                            } else {
                                livePolicy=detail;
                                liveClaimed=value==1;
                            }
                            break;
                        case "settings":
                            if (!ready) {
                                if (identity!=null && !identified || policy=="未确认" || flags!=-1 || value>63 ||
                                    ((value&16)!=0 && policy!="standard") || ((value&32)!=0 && policy!="cautious"))
                                    return Result(false);
                                attempt=detail;
                                flags=(int)value;
                            } else {
                                if (identity!=null && !identified || livePolicy==null || value>63 ||
                                    ((value&16)!=0 && livePolicy!="standard") || ((value&32)!=0 && livePolicy!="cautious"))
                                    return Result(false);
                                policy=livePolicy;
                                claimed=liveClaimed;
                                attempt=detail;
                                flags=(int)value;
                                livePolicy=null;
                            }
                            break;
                        case "initialized": case "skipped":
                            if (ready || !modules.TryAdd(detail,
                                kind=="initialized" ? T("已初始化") : value==2 ? T("已停用（Enabled=0）") : T("未提交，状态 {0}", value)))
                                return Result(false);
                            phase=T("模块响应");
                            break;
                        case "ready":
                            if (ready || modules.Count!=value) return Result(false);
                            ready=true;
                            phase=T("初始化结束");
                            break;
                        case "abort": return Result(false) with { Phase=T("初始化中止 · ")+detail };
                        case "end": phase=T("运行监视结束，退出原因待核"); break;
                        case "reload_failed": return Result(false) with { Phase=T("重读失败 · ")+detail };
                        case "mapped_seen": samples.Add(T("映射 ")+detail); break;
                        case "disk_seen": samples.Add(T("磁盘 ")+detail); break;
                    }
                }
            }
        } catch(Exception e) when(e is JsonException or InvalidOperationException or KeyNotFoundException or FormatException) { }
        return Result(false);
    }
}
