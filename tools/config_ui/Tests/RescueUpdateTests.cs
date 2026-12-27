using System.IO;
using System.Text.Json;

internal static partial class PluginTools
{
    internal static void RescueUpdateTests()
    {
        static void Check(bool ok,string name) { if (!ok) throw new IOException("rescue update "+name); }
        var contract=Catalog.Load().Contract;
        string schema=contract.TrialSchema!;
        Check(contract.CanRescue("normal",schema) && contract.CanRescue("cautious",""),"supported");
        Check(!(contract with {Rescue=0}).CanRescue("standard","") &&
            !contract.CanRescue("normal",new string('X',64)) && !contract.CanRescue("unknown",""),"unsupported");

        var temp=Directory.CreateTempSubdirectory("sr-history-ut-");
        try {
            var paths=PluginLayout.Dedicated(@"SR_Plugin\SR_Engine.asi","own");
            var j=new RescueJournal(temp.FullName,paths,"12345678",new string('A',64),"first",true,schema);
            j.EnsureDirectory(paths.Runtime);
            j.EnsureDirectory(paths.Backups);
            var start=j.Inspect();
            var id=Guid.NewGuid();
            var attempt=Guid.NewGuid();
            var stage=j.Backup(id,$"stage-{attempt:N}");
            PublishRescue(stage,MarkerBytes(id,1,attempt,0,"standard","",""));
            var stamp=FileIdentity(stage);
            var item=j.New(id,stamp.Id,start.Token,0,attempt);
            j.Append(start,item,RescueStage.Starting);
            PublishRescue(j.OriginalPath(item),JsonSerializer.SerializeToUtf8Bytes(item));
            MoveChecked(new(stage,j.Live,stamp.Id,stamp.Hash),false);
            j.Append(j.Inspect(),item,RescueStage.Scheduled);
            var view=j.Inspect();
            Check(RescueJournal.ReadHistory(temp.FullName,paths)==view,"history during missing engine repair");
            var next=j with { Build="87654321",EngineHash=new string('B',64),Identity="second" };
            Check(view.Locked && view.Conflict=="" && view.Stage==RescueStage.Scheduled &&
                next.Inspect()==view && !Confirmed(new("","","standard",[],[],false),item),"history without receipt");
            Check((next with {SupportsRescue=false,Schema=""}).Inspect()==view,"unsupported still readable");
            Check(!Options(next with {SupportsRescue=false,Schema=""},item,out _).Any(),"unsupported offers no switch");
            Check(Options(next,item,out _).Any(x=>x.Policy=="cautious"),"cautious offered without prior launch");
            string Row(string kind,string detail,int value=0) => JsonSerializer.Serialize(new {
                session="42-0000000000000001",pid=42,build=next.Build,@event=kind,detail,value });
            string[] rows=[Row("start",""),Row("engine_path",paths.Engine!),Row("engine_identity",next.Identity),
                ..Catalog.Load().Files.Keys.Select(k=>Row("initialized",k)),Row("policy","standard"),
                Row("settings",attempt.ToString("N")),Row("ready","",Catalog.Load().Files.Count)];
            bool Effective(RescueJournal current,string session="42-0000000000000001") =>
                Confirmed(Observe(new StringReader(string.Join("\n",rows)),session,current.Build,paths.Engine!,current.Identity),item);
            Check(Effective(next) && !Effective(j) && !Effective(next with {Identity="copy"}) &&
                !Effective(next with {Build=j.Build}) && !Effective(next,"42-0000000000000002"),"launch binding");
            rows=rows.Where(line=>!line.Contains("engine_identity")).ToArray();
            Check(!Effective(next),"missing identity");
            var incompatible=next with { Schema=new string('0',64) };
            Check(incompatible.Inspect()==view && !incompatible.TrialCompatible && view.Release,"trial mismatch isolated");
        } finally { temp.Delete(true); }
    }
}
