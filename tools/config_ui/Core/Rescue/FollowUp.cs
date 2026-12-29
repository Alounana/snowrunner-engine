using System.IO;
using System.Text.Json;

internal static partial class PluginTools
{
    internal static string[] Symptoms => [T("启动异常"),T("操控"),T("画面"),T("联机"),T("性能"),T("存档"),T("其他")];
    internal static string[] Answers => [T("正常了"),T("有改善"),T("没变化"),T("出现新问题"),T("暂时无法判断")];
    internal static string[] Roles => [T("单人"),T("房主"),T("客机"),T("未知")];
    internal record Visit(Guid Id,int Number,Guid Attempt,int Revision,Round Result,int Flags,string Next);
    internal record Interview(string Token,RescueCase Item,string Session,string Policy,int Flags,string Modules,
        string Observation,Visit[] History)
    {
        internal string Table => CompareRounds(History.GroupBy(x=>(x.Attempt,x.Result.Session,x.Result.Action))
            .Select(g=>g.Last().Result));
    }

    internal static string Advice(string answer,bool confirmed,string policy)
    {
        if (Is(answer, "正常了")) return T("仅此症状正常。恢复个人配置后再核对，其他症状单独复测。");
        if (Is(answer, "有改善")) return T("补充剩余症状，在同场景、角色与记录档位下再测。");
        if (Is(answer, "出现新问题")) return T("先保存新现场并打包求助，暂停切换。");
        if (Is(answer, "没变化"))
        {
            if (!confirmed) return T("先核对本轮是否生效，检查启动回执和模块。");
            if (policy == "standard") return T("核对差异后可试保守模式，保持场景不变。");
            return T("核对正常快照、构建与场景，条件不符时直接求助。");
        }
        return T("暂停复测，保留当前安排。稍后回来继续或直接求助。");
    }

    static Interview InterviewAt(RescueJournal j,CancellationToken cancel=default,ConfigCopy? copy=null)
    {
        var view=j.Inspect();
        if (view.Interrupted || view.Conflict!="" || view.Last==null)
            throw new IOException(T("尚无可用的救援记录，可直接生成反馈。"));
        var item=view.Last.Case;
        var dir=Path.Combine(j.Root,j.Paths.Diagnostics);
        var history=new List<Visit>();
        foreach (string path in Directory.EnumerateFiles(dir,$"visit-{item.Id:N}-*.json").Order(StringComparer.Ordinal)) {
            cancel.ThrowIfCancellationRequested();
            string hash=Path.GetFileNameWithoutExtension(path).Split('-').Last();
            var v=ReadProof<Visit>(path,hash);
            if (v.Id!=item.Id || v.Revision!=history.Count+1 || v.Result==null ||
                Path.GetFileName(path)!=$"visit-{item.Id:N}-{v.Revision:D8}-{hash}.json")
                throw new IOException(T("回访记录不连续，请保留原件。"));
            history.Add(v);
        }
        StartupObservation? run=null;
        if (copy==null) {
            try { run=ReadRun(j,TargetSession(j,out _)); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidOperationException or System.ComponentModel.Win32Exception) {}
        }
        bool bound=run!=null && run.Attempt==item.Attempt.ToString("N");
        bool ok=bound && Confirmed(run!,item);
        return new(view.Token,item,bound?run!.Session:"",ok?run!.Policy:T("未证实"),bound?run!.Flags:-1,
            bound?string.Join("、",run!.Modules):"",bound?Actual(run!,item):copy!=null ? T("独立副本环境 · 仅记录副本内未绑定回访") : T("缺本轮回执，仅记录未绑定的体验"),history.ToArray());
    }

    internal static Guid[] FeedbackCases(string folder,CancellationToken cancel=default,ConfigCopy? copy=null)
    {
        string bin=TargetRoot(folder, copy);
        string dir=Path.Combine(bin,ResolveLayout(bin, copy).Diagnostics);
        NoLink(dir);
        var ids=new HashSet<Guid>();
        foreach (var path in Directory.EnumerateFiles(dir,"proof-*.json")) {
            cancel.ThrowIfCancellationRequested();
            var name=Path.GetFileNameWithoutExtension(path).Split('-');
            if (name.Length==4 && Guid.TryParseExact(name[1],"N",out var id)) ids.Add(id);
        }
        return ids.Order().ToArray();
    }

    internal static Interview InterviewFor(string folder,CancellationToken cancel=default,ConfigCopy? copy=null)
    {
        string bin=TargetRoot(folder, copy);
        return InterviewAt(RescueJournal.Open(bin,Writable(bin, copy)),cancel,copy);
    }

    internal static string SaveVisit(string folder,Interview shown,string symptom,string answer,string scene,
        string role,int tries,int hits,string note,bool bind,Visit? correction=null,ConfigCopy? copy=null)
    {
        if (string.IsNullOrWhiteSpace(symptom)) symptom = T("其他");
        if (string.IsNullOrWhiteSpace(answer)) answer = T("暂时无法判断");
        if (string.IsNullOrWhiteSpace(role)) role = T("未知");
        if (!Symptoms.Contains(symptom) || !Answers.Contains(answer) || !Roles.Contains(role) ||
            scene.Length>500 || note.Length>4000 || tries<0 || hits<0 || hits>tries || bind && shown.Session=="")
            throw new IOException(T("请核对局次与选项，复现次数应在 0 和尝试次数之间。"));
        string bin=TargetRoot(folder, copy);
        var store=new SaveStore(bin, copy);
        using var lease=store.Enter();
        store.RequireNoPending(true);
        var j=RescueJournal.Open(bin,Writable(bin, copy));
        var now=InterviewAt(j,copy:copy);
        if (now with {History=shown.History}!=shown || !now.History.SequenceEqual(shown.History))
            throw new IOException(T("回访、轮次或启动记录已变化，请重新确认。"));
        var item=now.Item;
        var result=new Round(DateTimeOffset.Now.ToString("O"),symptom,item.Policy,note,scene,
            bind?now.Policy:T("未绑定"),bind?now.Modules:"",role,tries,hits,false,bind?now.Session:"",answer);
        string next=Advice(answer,bind && now.Policy==item.Policy,item.Policy);
        var v=new Visit(item.Id,item.Round,item.Attempt,now.History.Length+1,result,bind?now.Flags:-1,next);
        if (correction!=null) {
            var old=correction.Result;
            if (!now.History.Contains(correction))
                throw new IOException(T("待更正的历史回访不存在，请刷新后重试。"));
            string updatedConfig = bind ? now.Policy : old.Config;
            string updatedModules = bind ? now.Modules : old.Combination;
            string updatedSession = bind ? now.Session : old.Session;
            next=Advice(answer,updatedConfig==old.Expected,old.Expected);
            v=correction with {Revision=v.Revision,Next=next,Flags=bind?now.Flags:correction.Flags,Result=old with {
                Time=result.Time,Action=symptom,Actual=note,Scene=scene,Role=role,Attempts=tries,Reproduced=hits,Conclusion=answer,
                Config=updatedConfig,Combination=updatedModules,Session=updatedSession
            }};
        }
        var data=JsonSerializer.SerializeToUtf8Bytes(v);
        PublishRescue(Path.Combine(bin,j.Paths.Diagnostics,$"visit-{item.Id:N}-{v.Revision:D8}-{RescueHash(data)}.json"),data);
        return next+"\n"+(now with {History=[..now.History,v]}).Table;
    }
}
