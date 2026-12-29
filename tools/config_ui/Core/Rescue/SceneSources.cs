using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Text.RegularExpressions;

internal static partial class PluginTools
{
    static string FindSceneLogs(RescueJournal j, Scene s)
    {
        string root=Path.Combine(j.Root,j.Paths.Logs);
        IEnumerable<string> Candidates() {
            yield return Path.Combine(root,"latest");
            yield return Path.Combine(root,"prev");
            string history=Path.Combine(root,"history");
            if (LayoutItem(history,true))
                foreach (var path in Directory.EnumerateDirectories(history).Take(64)) yield return path;
        }
        foreach (string dir in Candidates()) {
            if (!LayoutItem(dir,true)) continue;
            string path=Path.Combine(dir,"plugin_conflicts.jsonl");
            if (!File.Exists(path)) continue;
            NoLink(path);
            using var f=File.Open(path,FileMode.Open,FileAccess.Read,FileShare.ReadWrite);
            CheckSingle(f);
            using var reader=new StreamReader(f);
            if (f.Length>16*1024*1024) continue;
            try {
                for (int i=0;i<128 && reader.ReadLine() is string line;i++) {
                    using var doc=JsonDocument.Parse(line);
                    var r=doc.RootElement;
                    string? kind=r.GetProperty("event").GetString();
                    if (i==0 && kind!="start" || r.GetProperty("session").GetString()!=s.Session ||
                        !Names.Equals(r.GetProperty("build").GetString(),s.Build)) break;
                    if (kind=="engine_path" && Names.Equals(r.GetProperty("detail").GetString()?.Replace('/','\\'),j.Paths.Engine))
                        return dir;
                }
            } catch (Exception e) when (e is JsonException or InvalidOperationException or KeyNotFoundException) { }
        }
        throw new IOException(T("未找到局次、构建与路径匹配的日志"));
    }

    static void ReuseIncident(RescueJournal j, Scene s, List<Proof> files, Dictionary<string,Proof> reuse)
    {
        foreach (var path in Directory.EnumerateFiles(Path.Combine(j.Root,j.Paths.Diagnostics),$"incident-{s.Session}-*.zip")) {
            var item=InspectIncident(path);
            if (!item.Registered) continue;
            using var stream=FileAccessBoundary.OpenReadShared(path);
            if (FileIdentity(stream)!=(item.Id,item.Hash)) throw new IOException(T("自动现场已变化"));
            stream.Position=0;
            using var zip=new ZipArchive(stream,ZipArchiveMode.Read);
            long left=256L*1024*1024;
            foreach (var entry in zip.Entries) {
                if (entry.Length>16*1024*1024 || (left-=entry.Length)<0) throw new IOException(T("自动现场超限"));
                using var input=entry.Open();
                byte[] data=new byte[entry.Length];
                input.ReadExactly(data);
                if (input.ReadByte()!=-1) throw new IOException(T("现场长度不符"));
                reuse[entry.FullName]=new(entry.FullName,RescueHash(data),data.Length,item.Hash);
            }
            string name=Path.GetFileName(path);
            if (!files.Any(x=>x.Name==name)) files.Add(new(name,item.Hash,0,item.Hash));
            return;
        }
    }

    static void RequireFreeIncident(string bin, Incident item)
    {
        var j=RescueJournal.Open(bin,Writable(bin));
        var view=j.Inspect();
        if (view.Conflict!="") throw new IOException(T("救援记录待核对，请保留现场"));
        string session=IncidentName.Match(Path.GetFileName(item.Path)).Groups[1].Value;
        if (PendingScene(j,view.Token)?.Session==session || view.Locked &&
            PendingScene(j,view.Last!.Case.Source)?.Session==session)
            throw new IOException(T("本局现场受活动救援保护，请先导出或结束救援。"));
    }

    internal static void EndPreservation(string folder, string token, Guid expectedId, ConfigCopy? copy = null)
    {
        string bin=TargetRoot(folder, copy);
        using var lease=new SaveStore(bin, copy).Enter();
        var j=RescueJournal.Open(bin,Writable(bin, copy));
        var view=j.Inspect();
        if (view.Locked || view.Token!=token) throw new IOException(T("救援进度已变化"));
        string path=ScenePath(j,token);
        var identity=FileIdentity(path);
        var s=PendingScene(j,token) ?? throw new IOException(T("未找到待确认现场"));
        if (s.Id!=expectedId) throw new IOException(T("现场已变化"));
        string dest=Path.Combine(bin,j.Paths.Diagnostics,$"closed-{s.Id:N}.json");
        MoveChecked(new(path,dest,identity.Id,identity.Hash),false);
    }

    internal static string ExportGaps(string folder, string token, string detail, ConfigCopy? copy = null)
    {
        string bin=TargetRoot(folder, copy);
        var j=RescueJournal.Open(bin,Writable(bin, copy));
        if (j.Inspect().Token!=token) throw new IOException(T("救援进度已变化"));
        var s=PendingScene(j,token);
        return WriteReport(bin,j.Paths.Data,"gaps",$"{s?.Id:N} · {s?.Session}\n"+detail);
    }

    static void CompleteScene(string bin, string session)
    {
        var j=RescueJournal.Open(bin,Writable(bin));
        var v=j.Inspect();
        if (!v.Locked && PendingScene(j,v.Token) is { Running:true } s && s.Session==session &&
            LatestProof(j,s)?.Waiting!=false)
            PreserveScene(bin,v.Token,exitSession:session,expectedId:s.Id);
    }

    internal static string SceneSummary(string folder, RescueView view, out bool ready, out Guid id, ConfigCopy? copy = null)
    {
        string bin=TargetRoot(folder, copy);
        var j=RescueJournal.Open(bin,Writable(bin, copy));
        var s=PendingScene(j,view.Locked ? view.Last!.Case.Source : view.Token);
        var proof=s==null ? null : LatestProof(j,s);
        id=s?.Id ?? Guid.Empty;
        ready=proof?.Ready==true;
        if (s==null) return "";
        string summary=proof?.Summary ?? T("保全中断，请重试");
        if (view.Locked && view.Last!.Case.DetailUntil>0) {
            var end=DateTime.FromFileTimeUtc(view.Last.Case.DetailUntil);
            string used=Path.Combine(bin,j.Paths.Runtime,$"detail-{view.Last.Case.Attempt:N}.used");
            summary+=T("\n增强记录 · ")+(LayoutItem(used,false) ? T("已消费，实际生效待核实") :
                DateTime.UtcNow>=end ? T("已到期") : T("已申请，到 {0:MM-dd HH:mm} 失效", end.ToLocalTime()));
        }
        return summary;
    }
}
