using System.IO;

static class RescueTests
{
    static void Check(bool ok, string name)
    {
        if (!ok) throw new InvalidOperationException("Rescue " + name);
    }

    static void Refused(Action action)
    {
        try { action(); }
        catch (IOException) { return; }
        throw new InvalidOperationException("Unexpected rescue write");
    }

    internal static void CheckMovedEngine(string source)
    {
        var fixture = Directory.CreateTempSubdirectory("SR-rescue-host-");
        try {
            string root = fixture.FullName;
            string config = PluginTools.ConfigFixture(root, source, true);
            foreach (string name in new[] { "240Hz.ini", "SR_Tweaks.ini", "SR_Coop.ini" })
                File.WriteAllText(Path.Combine(config, name), "Enabled=1");
            var original = PluginTools.ResolveLayout(root);
            string host = Directory.CreateDirectory(Path.Combine(root, @"OptiScaler\plugins")).FullName;
            string engine = Path.Combine(host, "SR_Engine.dll");
            File.Move(Path.Combine(root, original.Engine!), engine);
            PluginLayout Layout() => PluginTools.ResolveLayout(root);
            var moved = Layout();
            Check(moved.Data == original.Data && moved.InstallationWarning != "", "moved record");
            PluginTools.PreserveScene(root, PluginTools.InspectRescue(root).Token);
            string held = engine + ".held";
            Refused(() => PluginTools.ChangeOverride(root, false, probe: step => {
                if (step != "beforeMove") return;
                File.Move(engine, held);
                File.Copy(held, engine);
            }));
            Check(File.Exists(held) && !File.Exists(Path.Combine(root, moved.Runtime, "SR_Defaults.v2")),
                "same bytes, different engine");
            File.Delete(engine);
            File.Move(held, engine);
            var interrupted = PluginTools.InspectRescue(root);
            Check(interrupted.Stage == RescueStage.Starting, "pending start retained");
            PluginTools.ChangeOverride(root, false, token: interrupted.Token);
            var active = Layout();
            Check(active.InstallationWarning == moved.InstallationWarning && active.RescueWarning != "" &&
                active.Summary.Contains(active.RescueWarning) && PluginTools.InspectRescue(root).Stage == RescueStage.Scheduled,
                "marker published");
            PluginTools.ChangeOverride(root, true);
            Check(Layout() == moved && !PluginTools.InspectRescue(root).Locked, "marker released");
        } finally { fixture.Delete(true); }
    }

    internal static void Run(string root, PluginLayout layout)
    {
        RescueView Read() => PluginTools.InspectRescue(root);
        string marker = Path.Combine(root, layout.Runtime, "SR_Defaults.v2");
        string archive = Path.Combine(root, layout.Backups);
        void Begin() {
            PluginTools.PreserveScene(root,Read().Token);
            PluginTools.ChangeOverride(root,false);
        }
        var start = Read();
        Check(start == Read() && !start.Locked && start.Marker == MarkerState.Missing, "cancel");
        foreach (var phase in Enum.GetValues<GamePhase>())
        {
            Check(start.Allows(RescueAction.Inspect, phase), "inspect");
            Check(start.Allows(RescueAction.Capture, phase) == (phase == GamePhase.Running), "capture");
            Check(start.Allows(RescueAction.Schedule, phase), "schedule allowed in all phases");
            Check(!start.Allows(RescueAction.Release, phase), "no release");
            var conflicted = start with { Conflict = "标记格式异常" };
            Check(!conflicted.Allows(RescueAction.Schedule, phase) &&
                !conflicted.Allows(RescueAction.Release, phase) &&
                !conflicted.Allows(RescueAction.Resume, phase), "conflict always blocks");
        }
        using (new SaveStore(root).Enter()) Refused(() => PluginTools.ChangeOverride(root, false));
        Check(Read() == start, "second instance");
        Refused(()=>PluginTools.ChangeOverride(root,false));
        var partial=PluginTools.PreserveScene(root,start.Token,_=>throw new IOException("disk full"));
        Check(!partial.Ready && partial.Gaps.Any(g=>g.Contains("disk full")), "disk full");
        Refused(()=>PluginTools.ChangeOverride(root,false));
        var saved=PluginTools.PreserveScene(root,start.Token);
        Check(saved.Ready && saved.Target.Id==partial.Target.Id && saved.Gaps.Any(g=>g.Contains("启动凭据")), "retry");
        Check(PluginTools.LaunchKey(12,100)!=PluginTools.LaunchKey(12,101), "pid reuse");
        Check(!PluginTools.PreserveScene(root,start.Token).Files.Except(saved.Files).Any(), "dedup");
        string hz=Path.Combine(root,layout.Config,"240Hz.ini");
        byte[] originalIni=File.ReadAllBytes(hz);
        File.AppendAllText(hz,"; changed");
        Refused(()=>PluginTools.ChangeOverride(root,false));
        File.WriteAllBytes(hz,originalIni);
        PluginTools.EndPreservation(root,start.Token,saved.Target.Id);
        Refused(()=>PluginTools.ChangeOverride(root,false));
        var next=PluginTools.PreserveScene(root,start.Token);
        Check(next.Target.Id!=saved.Target.Id,"new preservation");
        Refused(()=>PluginTools.ChangeOverride(root,false,sceneId:saved.Target.Id));
        PluginTools.ChangeOverride(root,false,detail:true);
        Check(Read().Last!.Case.DetailUntil>DateTime.UtcNow.ToFileTimeUtc() && File.ReadAllBytes(marker).Length==361,"detail");
        PluginTools.ChangeOverride(root,true);
        PluginTools.CheckSceneRecords(root,layout);
        foreach (bool ending in new[] { false, true })
        foreach (string fault in new[] { "stage", "intent", "baseline", "beforeMove", "moved", "done" })
        {
            if (ending && fault is "stage" or "baseline") continue;
            if (ending) Begin();
            else PluginTools.PreserveScene(root,Read().Token);
            var before = Read();
            bool hit = false;
            Refused(() => PluginTools.ChangeOverride(root, ending, token: before.Token, probe: step => {
                if (step != fault) return;
                hit = true;
                Refused(() => PluginTools.ChangeOverride(root, ending));
                throw new IOException("injected " + step);
            }));
            var interrupted = Read();
            Check(hit && interrupted.Conflict == "", fault + interrupted.Report);
            if (fault == "stage") { Check(interrupted == before, "stage only"); continue; }
            var item = interrupted.Last!.Case;
            string original = Path.Combine(archive, $"Rescue-{item.Id:N}.original");
            var time = File.GetLastWriteTimeUtc(original);
            Check(interrupted.Interrupted == (fault != "done"), "progress " + fault);
            Refused(() => PluginTools.ChangeOverride(root, ending, token: before.Token));
            if (interrupted.Interrupted)
            {
                Check(interrupted.Locked && interrupted.Allows(RescueAction.Resume, GamePhase.Exited), "resume");
                PluginTools.ChangeOverride(root, ending, token: interrupted.Token);
            }
            Check(Read().Last!.Case == item && Read().Locked != ending, "same case");
            Check(File.Exists(original) && (!ending && fault == "intent" ||
                time == File.GetLastWriteTimeUtc(original)), "immutable original");
            if (!ending) PluginTools.ChangeOverride(root, true);
        }
        Begin();
        bool racing = false;
        Refused(() => PluginTools.ChangeOverride(root, true, probe: step => racing = step == "beforeMove",
            observe: () => racing ? GamePhase.Running : GamePhase.BeforeLaunch));
        Check(Read().Stage == RescueStage.Ending && File.Exists(marker), "game started during confirmation");
        PluginTools.ChangeOverride(root, true);
        // allowRunning=true permits scheduling, switching, and releasing while game is running (takes effect next launch)
        PluginTools.PreserveScene(root, Read().Token, allowRunning: true);
        PluginTools.ChangeOverride(root, false, observe: () => GamePhase.Running, allowRunning: true);
        var runningView = Read();
        Check(runningView.Locked && runningView.Last!.Case.Policy == "standard", "allowRunning enter");
        var runningOpts = PluginTools.PreviewModes(root, runningView, out _);
        PluginTools.SwitchMode(root, runningView.Token, runningOpts.Single(o => o.Policy == "cautious"), allowRunning: true);
        Check(Read().Last!.Case.Policy == "cautious", "allowRunning switch cautious");
        PluginTools.ChangeOverride(root, true, observe: () => GamePhase.Running, allowRunning: true);
        Check(!Read().Locked, "allowRunning release");
        // SetDisableMask uses atomic Switching -> Scheduled transitions, preserves mask across mode switch, resumes on fault, and releases cleanly
        Begin();
        var maskStart = Read();
        var masked1 = PluginTools.SetDisableMask(root, maskStart.Token, 1u);
        Check(masked1.Conflict == "" && masked1.Stage == RescueStage.Scheduled &&
            masked1.Last!.Case.DisableMask == 1u && masked1.Last.Case.Round == 2 &&
            File.ReadAllBytes(marker).AsSpan().StartsWith("SR666V4:S"u8), "disable mask set bit 0");
        var masked2 = PluginTools.SetDisableMask(root, masked1.Token, 1u | (1u << 8));
        Check(masked2.Conflict == "" && masked2.Last!.Case.DisableMask == 0x101u && masked2.Last.Case.Round == 3,
            "disable mask update second bit");
        var maskOpts = PluginTools.PreviewModes(root, masked2, out _);
        PluginTools.SwitchMode(root, masked2.Token, maskOpts.Single(o => o.Policy == "cautious"), allowRunning: true);
        var maskedCautious = Read();
        Check(maskedCautious.Conflict == "" && maskedCautious.Last!.Case is { Policy: "cautious", DisableMask: 0x101u, Round: 4 } &&
            File.ReadAllBytes(marker).AsSpan().StartsWith("SR666V4:C"u8), "mode switch preserves disable mask");
        Refused(() => PluginTools.SetDisableMask(root, maskedCautious.Token, 0u, probe: _ => throw new IOException("parked")));
        var maskInterrupted = Read();
        Check(maskInterrupted.Conflict == "" && maskInterrupted.Interrupted && maskInterrupted.Stage == RescueStage.Switching,
            "disable mask fault leaves resumable switch");
        PluginTools.SwitchMode(root, maskInterrupted.Token, null, allowRunning: true);
        var maskCleared = Read();
        Check(maskCleared.Conflict == "" && !maskCleared.Interrupted && maskCleared.Last!.Case.DisableMask == 0u &&
            File.ReadAllBytes(marker).AsSpan().StartsWith("SR666V3:C"u8), "resume disable mask clear returns to V3");
        var maskedExit = PluginTools.SetDisableMask(root, maskCleared.Token, 2u);
        Check(maskedExit.Conflict == "" && maskedExit.Last!.Case.DisableMask == 2u, "disable mask before release");
        PluginTools.ChangeOverride(root, true, allowRunning: true);
        Check(!Read().Locked && Read().Conflict == "" && !File.Exists(marker), "release rescue with non-zero disable mask");
        Begin();
        var active = Read();
        var q=PluginTools.InterviewFor(root);
        string Visit(PluginTools.Interview shown,string symptom,string answer,int hits=1) =>
            PluginTools.SaveVisit(root,shown,symptom,answer,"privateScene","单人",2,hits,"privateNote",false);
        Refused(()=>Visit(q,"画面","正常了",3));
        Check(Visit(q,"画面","没变化").Contains("先核对"),"unbound");
        Refused(()=>Visit(q,"画面","正常了"));
        Visit(PluginTools.InterviewFor(root),"画面","正常了",0);
        Visit(PluginTools.InterviewFor(root),"操控","有改善");
        var corrected=PluginTools.InterviewFor(root);
        Check(corrected.History.Length==3 && corrected.Table.Contains("正常了") && !corrected.Table.Contains("没变化"),"correction");
        Check(PluginTools.FeedbackCases(root).Contains(q.Item.Id),"feedback case");
        for (int i=0;i<18;i++) Visit(PluginTools.InterviewFor(root),"操控",PluginTools.Answers[i%5]);
        string output=Path.Combine(root,layout.Feedback);
        string Pack(bool notes,string? stamp=null) =>
            PluginTools.RescuePackage(root,output,q.Item.Id,notes,false,stamp).GetAwaiter().GetResult();
        var preview=Pack(false);
        Check(preview.Contains("21 条回访") && preview.Contains("回访 1 ·") && !preview.Contains("private"),"redaction "+preview);
        Check(preview.StartsWith("现象 · 第 1 轮 画面 正常了 0/2，第 1 轮 操控 没变化 1/2") &&
            preview.Contains("未解决或待复核 · 操控 ") && preview.Contains("建议 · 先核对本轮是否生效"),"ordered summary "+preview);
        var stamp=preview.Split('\n').Last().Trim();
        Check(Pack(true).Contains("privateNote"),"note preview");
        Refused(()=>Pack(true,stamp));
        Check(!Directory.GetFiles(output,"SR_Rescue_*.zip").Any(),"preview only");
        Pack(false,stamp);
        using (var zip=System.IO.Compression.ZipFile.OpenRead(Directory.GetFiles(output,"SR_Rescue_*.zip").Single())) {
            using var reader=new StreamReader(zip.GetEntry("rescue.json")!.Open());
            var json=reader.ReadToEnd();
            Check(zip.Entries.Count==2 && !json.Contains("private") &&
                System.Text.Json.JsonDocument.Parse(json).RootElement.GetProperty("visits").GetArrayLength()==21,"package");
        }
        PluginTools.CheckRescueAttachments(root,layout);
        var receipt = new RescueReceipt(active.Last!.Case.Id, 1, active.Token, "session-A", "evidence",
            "engine", "observed", "");
        Check(!PluginTools.RecordRescueReceipt(root, receipt with { Round = 2 }), "wrong round");
        Check(!PluginTools.RecordRescueReceipt(root, receipt), "unsubstantiated receipt");
        receipt=receipt with { Gap="missing proof" };
        Check(PluginTools.RecordRescueReceipt(root,receipt),"gap");
        var observed = Read();
        Check(observed.Stage == RescueStage.Unverified &&
            !PluginTools.RecordRescueReceipt(root, receipt with { Token = observed.Token }) &&
            !PluginTools.RecordRescueReceipt(root, receipt with { Launch = "session-B" }) &&
            Read() == observed, "duplicate and stale");
        Check(PluginTools.RecordRescueReceipt(root, receipt with { Token = observed.Token,
            Launch = "session-B", Gap = "no response" }) && Read().Stage == RescueStage.Unverified, "second launch");

        using (File.Open(marker, FileMode.Open, FileAccess.Read, FileShare.None))
        {
            Check(Read() is { Marker: MarkerState.Unreadable, Locked: true }, "unreadable");
            Refused(() => PluginTools.ChangeOverride(root, true));
        }
        File.Move(marker, marker + ".held");
        Check(Read().Conflict != "", "external deletion");
        File.WriteAllText(marker, "broken");
        Check(Read().Marker == MarkerState.Damaged, "damaged");
        File.WriteAllText(marker, "SR666V2:S");
        Check(Read().Conflict != "", "external replacement");
        Refused(() => PluginTools.ChangeOverride(root, true));
        Check(File.ReadAllText(marker) == "SR666V2:S", "preserved");
        File.Move(marker + ".held", marker, true);
        PluginTools.ChangeOverride(root, true);
        Check(!PluginTools.RecordRescueReceipt(root, receipt), "late");
        Begin();
        Refused(() => PluginTools.ChangeOverride(root, true, probe: step => {
            if (step != "beforeMove") return;
            File.Move(marker, marker + ".held");
            File.WriteAllText(marker, "SR666V2:S");
        }));
        Check(Read().Conflict != "" && File.Exists(marker), "replacement during release");
        File.Move(marker + ".held", marker, true);
        PluginTools.ChangeOverride(root, true);

        // #36: Damaged historical Rescue-*.json skips with warning instead of bricking directory loading.
        var index = Directory.GetFiles(Path.Combine(root, layout.Diagnostics), "Rescue-*.json").Order().First();
        var bytes = File.ReadAllBytes(index);
        File.WriteAllText(index, "{}");
        var damagedHistory = Read();
        Check(!damagedHistory.Locked && damagedHistory.Notice.Contains("损坏"), "damaged history skipped with warning");
        File.WriteAllBytes(index, bytes);
        Check(!Read().Locked && Read().Notice == "", "restored");

        // #36: Migrating / changing NTFS FileId of SR_Defaults.v2 still allows inspecting & exiting rescue by SHA-256.
        Begin();
        string markerCopy = marker + ".migrated";
        File.Copy(marker, markerCopy, true);
        File.Delete(marker);
        File.Move(markerCopy, marker);
        var migratedView = Read();
        Check(migratedView.Conflict == "" && migratedView.Release && migratedView.Notice.Contains("迁移"), "migrated marker verified by hash");
        PluginTools.ChangeOverride(root, true);
        Check(!Read().Locked && !File.Exists(marker), "migrated marker released cleanly");

        // #36: ForceClearRescue escape hatch unlocks conflicted/damaged rescue state while archiving remnants.
        Begin();
        File.WriteAllText(marker, "corrupted-rescue-marker");
        var conflictedView = Read();
        Check(conflictedView.Conflict != "" && conflictedView.Locked, "damaged marker enters conflict");
        string clearReport = PluginTools.ForceClearRescue(root);
        Check(clearReport.Contains("已强制解除") && !Read().Locked && Read().Conflict == "" && !File.Exists(marker),
            "force clear unlocks conflicted rescue");
    }
}

internal static partial class PluginTools
{
    internal static void CheckRescueAttachments(string root,PluginLayout layout)
    {
        var j=RescueJournal.Open(root,layout);
        Guid id=Guid.NewGuid();
        byte[] bytes="test evidence"u8.ToArray();
        string hash=RescueHash(bytes);
        PublishRescue(Blob(j,hash),bytes);
        var scene=new Scene(id,"test",id.ToString("N"),j.Build,DateTimeOffset.Now,"",false,[]);
        var proof=new SceneEvidence(scene,1,DateTimeOffset.Now,true,"",[
            new("latest/boot.log",hash,bytes.Length),new("latest/trace.log",hash,bytes.Length),
            new("latest/../private",hash,bytes.Length),new("latest/crash.log",hash,17*1024*1024),
            new("latest/coop.log",new string('A',64),5)],["日志 · private"],false);
        var json=System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(proof);
        PublishRescue(Path.Combine(root,layout.Diagnostics,$"proof-{id:N}-00000001-{RescueHash(json)}.json"),json);
        string output=Path.Combine(root,layout.Feedback);
        string Pack(string? stamp=null)=>RescuePackage(root,output,id,false,true,stamp).GetAwaiter().GetResult();
        var preview=Pack();
        if (preview.Contains("private") || !preview.Contains("单项超限") || !preview.Contains("待退游补齐") ||
            !preview.Contains("无法安全读取") || !preview.Contains("原始现场附件 1 项")) throw new IOException(preview);
        Pack(preview.Split('\n').Last().Trim());
        using var zip=System.IO.Compression.ZipFile.OpenRead(Directory.GetFiles(output,$"SR_Rescue_{id:N}-*.zip").Single());
        if (zip.Entries.Count!=3 || zip.GetEntry(hash)?.Length!=bytes.Length) throw new IOException("attachment dedup");
    }
}
