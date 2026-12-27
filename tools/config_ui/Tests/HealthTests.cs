using System.IO;
using System.Reflection;
using System.Text.Json;

internal static partial class PluginTools
{
    internal static (string Build, string Identity) ReadEngineBuildAndIdentityForTest(string bin)
    {
        var j = RescueJournal.Open(bin, ResolveLayout(bin));
        return (j.Build, j.Identity);
    }

    internal static void CheckHealthRecords(string root,string source)
    {
        void Require(bool ok,string why) { if (!ok) throw new IOException("Health "+why); }
        var config=ConfigFixture(root,source,true);
        var layout=ResolveLayout(root);
        var catalog=Catalog.Load();
        Dictionary<string,string?> opening=new();
        foreach (var schema in catalog.Files.Values) {
            using var stream=Assembly.GetExecutingAssembly().GetManifestResourceStream(
                Path.GetFileNameWithoutExtension(schema.Name)+".default.ini")!;
            string path=Path.Combine(config,schema.Name);
            using(var f=File.Create(path)) stream.CopyTo(f);
            File.SetLastWriteTimeUtc(path,DateTime.UtcNow.AddMinutes(-10));
            var ini=new IniSnapshot(path,schema);
            opening[schema.Name]=ini.Fingerprint;
            var report=new Findings();
            Require(CompareSettings(report,schema,ini,[("正常局",ini)])==0 && report.Info.Any(x=>x.Contains("正常局 · 0 项")),
                string.Join("\n",report.Try.Take(4)));
            var bad=ReadSettings(schema,new IniSnapshot("Enabled=7"u8.ToArray(),schema));
            Require(bad["Enabled"].Problem!.Contains("越界") && bad.Values.Any(x=>x.Problem=="缺失"),"invalid");
        }
        var empty=Health(root,opening);
        Require(empty.Candidate==null && empty.Report.Contains("无正常基准") && empty.Report.Contains("没有启动凭据"),empty.Report);
        long start=DateTime.UtcNow.AddMinutes(-1).ToFileTimeUtc();
        File.WriteAllBytes(Path.Combine(root,layout.Runtime,$"launch-{start:X16}-0000002A.attempt"),[]);
        string session=LaunchKey(42,start);
        string log=Path.Combine(Directory.CreateDirectory(Path.Combine(root,layout.Logs,"latest")).FullName,"plugin_conflicts.jsonl");
        var journal=RescueJournal.Open(root,layout);
        string Row(string kind,string detail,int value=0) => JsonSerializer.Serialize(new {
            session,build=journal.Build,pid=42,@event=kind,detail,value });
        string[] lines=[Row("start",""),Row("engine_path",layout.Engine!),Row("engine_identity",journal.Identity),Row("mapped_seen","sample.dll"),
            ..catalog.Files.Keys.Select(x=>Row("initialized",x)),Row("policy","personal"),Row("settings","personal",7),Row("ready","",catalog.Files.Count),Row("end","watchdog_stop")];
        File.WriteAllLines(log,lines);
        Require(!Observe(new StringReader(string.Join("\n",lines)),LaunchKey(42,start-1),journal.Build,layout.Engine!).Complete,"reuse");
        Require(Health(root,null).Candidate==null,"draft");
        var exit=WriteReport(root,layout.Data,"exit",LaunchKey(42,start+1)+"\n退出码 0x00000000");
        Require(Health(root,opening).Candidate==null,"newer exit");
        File.Delete(Path.Combine(root,layout.Diagnostics,exit));
        WriteReport(root,layout.Data,"exit",session+"\n退出码 权限受限未读（已按本局日志核对）");
        var limitedExit=Health(root,opening);
        Require(limitedExit.Report.Contains("同局退出码 权限受限未读") &&
            !limitedExit.Report.Split("■ 仅供参考")[0].Contains("权限受限未读"),"limited exit should stay in Info");
        WriteReport(root,layout.Data,"exit",session+"\n退出码 0x00000000");
        var check=Health(root,opening);
        Require(check.Report.Contains("退出码不能证明体验"),"normal exit");
        Require(!Observe(new StringReader(string.Join("\n",lines.Append(Row("abort","stop")))),session,
            journal.Build,layout.Engine!).Complete,"abort");
        Require(check.Candidate!=null && check.Report.Contains("单独报告异常"),check.Report);
        File.WriteAllLines(log,lines.Select(x=>x.Replace("personal","standard")));
        Require(Health(root,opening,check.Candidate,"驾驶").Candidate==null && LastNormal(RescueJournal.Open(root,layout))==null,"override");
        File.WriteAllLines(log,lines);
        var saved=Health(root,opening,check.Candidate,"驾驶");
        Require(saved.Report.Contains("已保存"),saved.Report);
        var j=RescueJournal.Open(root,layout);
        var normal=LastNormal(j)!;
        Require(normal.Scope=="驾驶" && normal.Files.All(x=>RescueHash(Original(j,x))==opening[x.Name]),"originals");
        Require(Health(root,opening).Report.Contains("正常局 · 0 项"),"same");
        var scene=PreserveScene(root,j.Inspect().Token);
        Require(scene.Ready,"ready");
        ChangeOverride(root,false);
        var first=j.Inspect();
        ModeOption[] Choices() => PreviewModes(root,j.Inspect(),out _);
        Require(Choices().Single().Policy=="cautious","cautious immediately available without prior launch receipt");
        string[] Response(int flags) => [..lines.Take(lines.Length-4),Row("policy","standard"),
            Row("settings",first.Last!.Case.Attempt.ToString("N"),flags),..lines.TakeLast(2)];
        File.WriteAllLines(log,Response(0));
        Require(Choices().Single().Policy=="cautious","cautious available regardless of receipt flags");
        File.WriteAllLines(log,Response(4));
        Require(Choices().Single().Policy=="cautious","cautious available even with winch-only receipt");
        var fields=Catalog.Load().Files["SR_Tweaks"].Fields;
        Require(CautiousKeys.Distinct().Count()==16 && CautiousKeys.All(k=>fields[k].Default>0) &&
            !CautiousKeys.Intersect(new[]{"QuickWinchSmart","CockpitSpeedShiftFix","WaterPaddle"}).Any(),"cautious defaults");
        File.WriteAllLines(log,Response(16));
        var cautious=Choices().Single();
        var bound=ReadRun(j,session);
        Require(Confirmed(bound,first.Last!.Case),"current proof");
        Require(!Confirmed(ReadRun(j with { Identity=new string('0',88) },session),first.Last.Case),"copied launch");
        var receipt=new RescueReceipt(first.Last.Case.Id,1,first.Token,session,"settings","engine","observed","");
        Require(RecordRescueReceipt(root,receipt) && j.Inspect().Stage==RescueStage.Observed,"verified receipt");
        first=j.Inspect();
        Require(cautious.Policy=="cautious","cautious option");
        try { SwitchMode(root,first.Token,cautious,step=>{ if (step=="archived") throw new IOException("archived"); }); }
        catch(IOException e) when(e.Message=="archived") {}
        Require(j.Inspect().Interrupted && !File.Exists(j.Parking) && File.Exists(j.Live),"atomic interrupted switch keeps live marker");
        SwitchMode(root,j.Inspect().Token,null);
        Require(!File.Exists(j.Parking) && File.Exists(j.Live),"atomic switch completed without SR_Switch.v2");
        var second=j.Inspect();
        Require(second.Last!.Case is { Round:2,Policy:"cautious",Tried:true } && first.Last!.Case.Id==second.Last.Case.Id,"round");
        foreach (int flags in new[]{4,36,52}) {
            File.WriteAllLines(log,[..lines.Take(lines.Length-4),Row("policy","cautious"),
                Row("settings",second.Last!.Case.Attempt.ToString("N"),flags),..lines.TakeLast(2)]);
            var run=ReadRun(j,TargetSession(j,out _));
            Require(Confirmed(run,second.Last.Case)==(flags==36) && run.Complete==(flags!=52),"cautious receipt");
        }
        var trial=Choices().Single(x=>x.Policy=="normal");
        var proof=normal.Files[0];
        var original=Original(j,proof);
        File.WriteAllBytes(Blob(j,proof.Hash),[]);
        Require(!Choices().Any(x=>x.Policy=="normal"),"missing trial proof");
        File.WriteAllBytes(Blob(j,proof.Hash),original);
        try {
            SwitchMode(root,second.Token,trial,_=>File.WriteAllBytes(Blob(j,proof.Hash),[]));
            throw new InvalidOperationException("changed trial accepted");
        } catch(IOException) {}
        Require(j.Inspect().Last!.Case==second.Last.Case && !j.Inspect().Interrupted,"rollback trial");
        File.WriteAllBytes(Blob(j,proof.Hash),original);
        SwitchMode(root,j.Inspect().Token,trial);
        var third=j.Inspect();
        Require(third.Last!.Case.Round==3 && TrialValues(root,third.Last.Case)[("SR_Tweaks","CockpitSpeedShiftFix")]==1,"trial");
        Require(Choices().Any(x=>x.Policy=="cautious") && Choices().Any(x=>x.Policy=="standard"),"cautious repeatable");
        SwitchMode(root,third.Token,Choices().Single(x=>x.Policy=="cautious"));
        var fourth=j.Inspect();
        Require(fourth.Last!.Case is { Round:4,Policy:"cautious",Tried:true },"re-enter cautious");
        SwitchMode(root,fourth.Token,Choices().Single(x=>x.Policy=="standard"));
        var fifth=j.Inspect();
        Require(fifth.Last!.Case is { Round:5,Policy:"standard",Tried:true },"return to standard");
        var exitToken=ExitPreview(root,fifth,out _);
        string live=Path.Combine(config,proof.Name);
        File.AppendAllText(live,"\n; outside");
        try { ChangeOverride(root,true,exitPreview:exitToken); throw new InvalidOperationException("stale exit"); }
        catch(IOException) {}
        ChangeOverride(root,true,exitPreview:ExitPreview(root,fifth,out _));
        Require(File.ReadAllText(live).EndsWith("; outside"),"external retained");
        var backup=ListBackups(root).Single(x=>x.Kind.StartsWith("正常"));
        Require(PreviewRestore(root,backup.Directory)!.Files.Single().Name==proof.Name,"preview normal");
        File.WriteAllBytes(Blob(j,normal.Files[0].Hash),[]);
        Require(Health(root,opening).Report.Contains("原件大小不符"),"summary");
        File.WriteAllBytes(Path.Combine(config,normal.Files[0].Name),[0xff]);
        Require(Health(root,opening).Candidate==null,"damaged");
    }
}
