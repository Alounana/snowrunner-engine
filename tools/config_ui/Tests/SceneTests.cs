using System.IO;
using System.IO.Compression;
using System.Text.Json;

internal static partial class PluginTools
{
    // Offline records only. Never signal a process or touch the game installation.
    internal static void CheckSceneRecords(string bin,PluginLayout layout)
    {
        static void Require(bool ok,string why) { if (!ok) throw new IOException(why); }
        var j=RescueJournal.Open(bin,layout);
        string token=j.Inspect().Token, session=LaunchKey(42,2);
        var id=Guid.NewGuid();
        var s=new Scene(id,token,id.ToString("N"),j.Build,DateTimeOffset.Now,session,true,[]);
        PublishRescue(ScenePath(j,token),JsonSerializer.SerializeToUtf8Bytes(s));
        string latest=Directory.CreateDirectory(Path.Combine(bin,layout.Logs,"latest")).FullName;
        string log=Path.Combine(latest,"plugin_conflicts.jsonl");
        string Row(string kind,string detail,string key) => JsonSerializer.Serialize(new {
            session=key,build=j.Build,pid=42,@event=kind,detail,value=3 });
        void Rows(string key) => File.WriteAllLines(log,[Row("start","",key),Row("engine_path",layout.Engine!,key),
            Row("capture_request","manual",key)]);
        var request=new SceneEvidence(s,1,DateTimeOffset.Now,true,"已请求",[],[],true);
        var data=JsonSerializer.SerializeToUtf8Bytes(request);
        PublishRescue(Path.Combine(bin,layout.Diagnostics,$"proof-{s.Id:N}-00000001-{RescueHash(data)}.json"),data);
        Rows(LaunchKey(42,1));
        var first=PreserveScene(bin,token);
        Require(!first.Files.Any(x=>x.Name.StartsWith("latest/")),"pid reuse");
        Rows(session);
        string shots=Directory.CreateDirectory(Path.Combine(latest,"anomalies")).FullName;
        string name="120000_MANUAL_F12.log";
        File.WriteAllText(Path.Combine(shots,name),"shot");
        var partial=PreserveScene(bin,token);
        Require(!partial.Capture.StartsWith("发现") && partial.Gaps.Any(g=>g.Contains("未常驻")),"partial capture");
        File.AppendAllLines(log,[Row("snapshot",name,session)]);
        string archive=Path.Combine(bin,layout.Diagnostics,$"incident-{session}-{Guid.NewGuid():N}.zip");
        using (var zip=ZipFile.Open(archive,ZipArchiveMode.Create)) {
            using (var writer=new StreamWriter(zip.CreateEntry("SESSION.txt").Open())) writer.Write(session+"\nexit");
            zip.CreateEntryFromFile(log,"latest/plugin_conflicts.jsonl");
        }
        SealIncident(archive);
        var item=InspectIncident(archive);
        var saved=PreserveScene(bin,token);
        Require(saved.Capture.StartsWith("发现") && saved.Files.Any(x=>x.Archive==item.Hash &&
            x.Name=="latest/plugin_conflicts.jsonl"),"late confirmation and zip reuse");
        bool blocked=false;
        try { ManageIncident(bin,item,true); } catch (IOException) { blocked=true; }
        Require(blocked && File.Exists(archive),"incident protected");
        EndPreservation(bin,token,s.Id);
        // #36: Simulate disk move (new FileId + changed CreationTimeUtc) on sealed incident -> still visible, exportable, and deletable.
        string migratedCopy = archive + ".migrated";
        File.Copy(archive, migratedCopy, true);
        File.Delete(archive);
        File.Move(migratedCopy, archive);
        File.SetCreationTimeUtc(archive, DateTime.UtcNow.AddDays(-2));
        var (listed, skipped) = Incidents(bin);
        Require(skipped == 0 && listed.Length == 1 && listed[0].Registered && listed[0].Migrated, "migrated incident stays visible and registered");
        string exported = ManageIncident(bin, listed[0], false);
        Require(File.Exists(exported), "migrated incident exportable");
        ManageIncident(bin, listed[0], true);
        Require(!File.Exists(archive) && !File.Exists(archive + ".seal"), "migrated incident released with seal");
    }
}
