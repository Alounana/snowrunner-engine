#if DEBUG
using System.IO;
using System.IO.Compression;
using System.Text;
using System.Text.Json;

static class FeedbackTests
{
    static void Require(bool ok,string label)
    {
        if (!ok) throw new InvalidOperationException(label);
    }

    public static void Differences(string bin,PluginLayout paths)
    {
        var cfg = PluginTools.ResolveConfig(bin);
        var store = new SaveStore(bin);
        string Save(string name, Func<string,string> edit)
        {
            var raw = File.ReadAllBytes(cfg.Target(name));
            byte[] next = Encoding.UTF8.GetBytes(edit(Encoding.UTF8.GetString(raw)));
            string backup = store.Commit(new SavePlan(bin,cfg.Hash!,
                [new(name,raw,next,Relative:cfg.Ini[name].Relative)],cfg.EnginePath))!;
            string result = Path.Combine(bin,paths.Backups,"仅改动-"+Path.GetFileName(backup));
            Require(Directory.Exists(result),store.DifferenceResult);
            return result;
        }
        const string a="240Hz.ini", b="SR_Coop.ini";
        string[] Read(string dir)=>Directory.GetFiles(dir,"*.ini");
        // Only the exact master key changes, never another key ending in Enabled.
        string Set(string text,int n)=>System.Text.RegularExpressions.Regex.Replace(text,@"(?m)^Enabled=[01]", "Enabled="+n);
        string one = Save(a,t=>Set(t,0));
        Require(Read(one).Length==1 && File.ReadAllText(Path.Combine(one,a)).Trim()=="[240Hz]\r\nEnabled=0",store.DifferenceResult);
        string two = Save(b,t=>Set(t,0));
        Require(Read(two).Length==2,store.DifferenceResult);
        string status = PluginTools.ExportIni(bin,null,b);
        string export = status.Split('\n')[0];
        Require(Directory.Exists(Path.Combine(export,"仅改动")),status);
        Require(Read(Path.Combine(export,"仅改动")).Single().EndsWith(b),"single export");
        string three = Save(a,t=>Set(t,1));
        Require(Read(three).Single().EndsWith(b),"revert one");
        string zero = Save(b,t=>Set(t,1));
        Require(Read(zero).Length==0 && store.DifferenceResult.Contains("0 项改动"),store.DifferenceResult);
        string invalid = Save(a,t=>t+"\r\nUnknown=4\r\nEnabled=0\r\n[Other]\r\nEnabled=0\r\n");
        Require(store.DifferenceResult.Contains("部分完成") && Read(invalid).Length==0,"invalid comparison");
        Save(a,t=>t[..t.IndexOf("\r\nUnknown=",StringComparison.Ordinal)]);
        Require(Read(two).Length==2,"independent history");
    }

    public static void Session(string bin,PluginLayout layout)
    {
        string attempt = Path.Combine(bin,layout.Runtime,"launch-0000000000000001-0000002A.attempt");
        File.WriteAllBytes(attempt,[]);
        string session = PluginTools.LastAttempt(bin,layout);
        Require(session=="42-0000000000000001","process creation time");
        string build = Catalog.Load().Current.Build;
        string latest=Directory.CreateDirectory(Path.Combine(bin,layout.Logs,"latest")).FullName;
        string path=Path.Combine(latest,"plugin_conflicts.jsonl");
        string Row(string kind,string detail,uint value=0)=>JsonSerializer.Serialize(new {
            ts="2026-12-21 10:00:00.000",session,build,pid=42,@event=kind,detail,value
        });
        File.WriteAllLines(path,[Row("start","proxy",uint.MaxValue),Row("engine_path",layout.Engine!.Replace('\\','/')),
            Row("initialized","module",1),Row("ready","ok",1),Row("capture_request","automatic",2),
            Row("capture_failed","write_or_flush",2)]);
        Require(PluginTools.Response(bin,layout,session,build).Contains("已响应"),"response");
        Require(PluginTools.Response(bin,layout,PluginTools.LaunchKey(42,2),build).Contains("待确认"),"pid reuse");
        Require(PluginTools.Response(bin,layout,session,"other").Contains("待确认"),"build mismatch");
        Require(PluginTools.Response(bin,layout with {Engine="other"},session,build).Contains("待确认"),"path mismatch");
        string filename = "100000_MANUAL_F12.log";
        string tmp = Directory.CreateDirectory(Path.Combine(latest,"anomalies")).FullName;
        File.WriteAllText(Path.Combine(tmp,filename),"fixture");
        File.AppendAllLines(path,[Row("capture_request","manual",3)]);
        var before = new HashSet<string>();
        Require(PluginTools.ConfirmManual(bin,layout,session,before)==null,"partial file");
        File.AppendAllLines(path,[Row("snapshot",filename,3)]);
        Require(PluginTools.ConfirmManual(bin,layout,session,before)?.Contains("#3")==true,"manual confirmation");
        before.Add(Path.Combine(tmp,filename));
        Require(PluginTools.ConfirmManual(bin,layout,session,before)==null,"old file");
        var round = new PluginTools.Round("10:00","drive","go","stop","A","B","fixture","solo",3,2,false,session,"manual");
        PluginTools.RecordRound(bin,round);
        string report = PluginTools.RecordRound(bin,round with { HostLost=true, Config="other" });
        Require(report.Contains("对照无效") && report.Contains("有变化"),report);
        Require(PluginTools.InspectAndRecord(bin).Detail.Contains("已保存到"),"environment");
    }

    public static void CheckArchive(string bin,PluginLayout layout,bool matched)
    {
        var archive = Directory.EnumerateFiles(Path.Combine(bin,layout.Feedback),"*.zip").MaxBy(File.GetLastWriteTimeUtc)!;
        using var zip = ZipFile.OpenRead(archive);
        using var input = zip.GetEntry("meta.json")!.Open();
        using var json = JsonDocument.Parse(input);
        var data = json.RootElement;
        Require(data.GetProperty("rounds").GetArrayLength()==2,"rounds");
        Require(data.GetProperty("reports").GetArrayLength()==3,"reports");
        Require(data.GetProperty("captures")[0].GetString()!.Contains("write_or_flush"),"failed snapshot");
        Require(data.GetProperty("matched_session").GetBoolean()==matched,"matched_session");
        Require(data.GetProperty("evidence").GetString()!.Contains("已响应")==matched,"attempt");
    }
}
#endif
