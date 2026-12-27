using System.IO;
using System.Text;

static class SaveTests
{
    static void Check(bool ok, string name)
    {
        if (!ok) throw new InvalidOperationException(name);
    }
    static void Refused(Action act, string reason)
    {
        try { act(); }
        catch (IOException) { return; }
        throw new InvalidOperationException(reason);
    }
    public static void Run(string source)
    {
        string root = Directory.CreateTempSubdirectory("SRConfig-").FullName;
        try { Exercise(source, root); }
        finally { Directory.Delete(root, true); }
    }

    static void ReplaceFailures(string root, SavePlan plan)
    {
        var first = plan.Files[0];
        string path = Path.Combine(root, first.Target);
        var one = plan with { Files = [first] };
        var store = new SaveStore(root);
        IOException Busy() => new("sharing", unchecked((int)0x80070020));
        SaveStore Fault(Action<string, string, string> operation) => new(root) { Replace = operation };
        void Clean(string name) => Check(!store.Groups(true).Any() && plan.Files.All(f =>
            File.ReadAllBytes(Path.Combine(root, f.Target)).SequenceEqual(f.Before)), name);

        int calls = 0;
        var transient = Fault((tmp, target, backup) => {
            if (++calls == 1)
            {
                Refused(() => File.Open(target, FileMode.Open, FileAccess.Write, FileShare.ReadWrite).Dispose(),
                    "destination pinned");
                using (File.Open(tmp, FileMode.Open, FileAccess.Read, FileShare.None)) { }
                using var reader = File.OpenRead(target); // real deny-delete sharing violation
                File.Replace(tmp, target, backup);
                throw new InvalidOperationException("expected sharing violation");
            }
            File.Replace(tmp, target, backup);
        });
        string dir = transient.Commit(one)!;
        Check(calls == 2, "short sharing violation");
        store.Commit(store.Preview(dir, false));
        Clean("retried");
        calls = 0;
        Refused(() => Fault((_, _, _) => { calls++; throw Busy(); }).Commit(one), "permanent lock");
        Check(calls == 4, "bounded retry");
        Clean("locked");

        foreach (string mode in new[] { "renamed", "absent", "completed", "undo" })
        {
            var failing = Fault((tmp, target, backup) => {
                bool undo = backup.Contains(".undo-");
                if (mode == "undo" ? undo : !undo && target.EndsWith(plan.Files[1].Name))
                {
                    if (mode == "completed") File.Replace(tmp, target, backup);
                    else if (mode == "absent") File.Delete(target);
                    else File.Move(target, backup);
                    throw new IOException(mode, unchecked((int)0x80070499));
                }
                File.Replace(tmp, target, backup);
            });
            Refused(() => failing.Commit(plan, (s, i) => {
                if (mode == "undo" && s == "after" && i == 0) throw new IOException("rollback");
            }), mode);
            Clean(mode);
        }

        // Simulate a crash after Windows displaced the original, before the new name exists.
        dir = store.Commit(one)!;
        File.Move(Path.Combine(dir, "saved.json"), Path.Combine(dir, "pending.json"));
        File.Delete(path);
        var preview = store.Preview(dir, true);
        Check(preview.Files.Single().Missing && preview.Files.Single().Describe().Contains("文件缺失"), "missing preview");
        File.WriteAllText(path, "external");
        Refused(() => store.Recover(dir, preview), "recreated");
        Check(File.ReadAllText(path) == "external", "recreated protected");
        File.Delete(path);
        store.Recover(dir, preview);
        Clean("missing startup");

        calls = 0;
        var changed = Fault((tmp, target, backup) => {
            calls++;
            File.WriteAllText(tmp, "changed");
            throw Busy();
        });
        Refused(() => changed.Commit(one), "changed temp");
        Check(calls == 1 && Directory.GetFiles(root, ".sr-*.tmp").Any(p =>
            File.ReadAllText(p) == "changed"), "keep unknown temp");
        Clean("temp conflict");

        calls = 0;
        var external = Fault((tmp, target, backup) => {
            calls++;
            File.Move(target, backup);
            File.WriteAllText(target, "external");
            throw Busy();
        });
        Refused(() => external.Commit(one), "external edit");
        Check(calls == 1 && File.ReadAllText(path) == "external", "no retry on conflict");
        dir = store.Groups(true).Single();
        File.WriteAllBytes(path, first.Before);
        store.Recover(dir, store.Preview(dir, true));
        Clean("external resolved");

        dir = store.Commit(one)!;
        string scene = Path.Combine(dir, first.Name + ".scene");
        File.WriteAllText(scene, "unexpected");
        Refused(() => store.Preview(dir, false), "mismatched scene");
        File.Delete(scene);
        // #36: Normal historical backup restore only requires verified backup file; missing .scene no longer blocks.
        Check(store.Preview(dir, false).Files.Length == 1, "missing scene allowed on historical restore");
        File.WriteAllBytes(scene, first.Before);
        _ = store.Preview(dir, false);
        string manifest = Path.Combine(dir, "saved.json");
        var legacy = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(manifest))!.AsObject();
        legacy.Remove("WithScenes");
        File.WriteAllText(manifest, legacy.ToJsonString());
        Refused(() => store.Preview(dir, false), "previous format");
        Check(File.ReadAllBytes(path).SequenceEqual(first.After), "old transaction preserved");
        File.WriteAllBytes(path, first.Before);
    }

    static void Exercise(string source, string root)
    {
        PluginInventoryTests.CheckIdentities();
        string config = PluginTools.ConfigFixture(root, source);
        PluginTools.CheckHealthRecords(Directory.CreateDirectory(Path.Combine(root,"health")).FullName,source);
        var layout = PluginTools.ResolveLayout(root);
        string engine = Path.Combine(root, layout.Engine!);
        string hz = Path.Combine(config, "240Hz.ini");
        string tw = Path.Combine(config, "SR_Tweaks.ini");
        string coop = Path.Combine(config, "SR_Coop.ini");
        foreach (string path in new[] {hz,tw,coop}) File.WriteAllText(path,"Enabled=1");
        RescueTests.Run(root, layout);
        PluginTools.PreserveScene(root,PluginTools.InspectRescue(root).Token);
        PluginTools.ChangeOverride(root, false);
        Check(File.ReadAllBytes(Path.Combine(root, layout.Runtime, "SR_Defaults.v2")).AsSpan().StartsWith("SR666V3:S"u8), "wire format");
        Check(PluginTools.ReadOverride(root), "persistent rescue");
        Refused(() => PluginTools.ChangeOverride(root, false), "stale override");
        PluginTools.ChangeOverride(root, true);
        Check(!PluginTools.ReadOverride(root), "personal configuration");
        string fuel = "\uFEFF; 中文\r\n[other]\nEnabled=yes\rFuel=on\r\n fUelMultiplier \t= 1.000 ; 油耗\nUnknown=中文";
        string drive = "Drive=1\nDriveTorque=6.25";
        File.WriteAllText(tw, fuel);
        File.WriteAllText(hz, drive);
        File.WriteAllText(coop, "Enabled=1");
        foreach (bool hosted in new[] { false, true })
        {
            var bin = Directory.CreateDirectory(Path.Combine(root, hosted ? "hosted" : "live")).FullName;
            var target = PluginTools.ConfigFixture(bin, source, hosted);
            foreach (string file in Directory.GetFiles(config)) File.Copy(file, Path.Combine(target, Path.GetFileName(file)));
            EraWindow.TestLiveRoundTrip(bin);
            EraWindow.TestCopy(bin, hosted);
            string shadow = Path.Combine(bin, "240Hz.ini");
            File.WriteAllText(shadow, "DriveTorque=3");
            Check(PluginTools.ResolveConfig(bin).Target("240Hz.ini") == Path.Combine(target, "240Hz.ini"),
                "only dedicated config is selected");
            Check(File.ReadAllText(shadow) == "DriveTorque=3", "untouched shadow");
        }
        var store = new SaveStore(root);
        var d = new Draft(root);
        string[] Inventory() => Directory.GetFileSystemEntries(Path.Combine(root, layout.Backups)).Order().ToArray();
        var existing = Inventory();
        Check(store.Commit(SavePlan.Create(d)) == null && existing.SequenceEqual(Inventory()), "no-op");
        d.Set(d.Values[("SR_Tweaks", "FuelMultiplier")], .5m);
        var plan = SavePlan.Create(d);
        var modified = File.GetLastWriteTimeUtc(hz);
        var saved = store.Commit(plan)!;
        bool Same(string file, string content) => File.ReadAllBytes(file).SequenceEqual(Encoding.UTF8.GetBytes(content));
        Check(Same(tw, fuel.Replace("1.000", "0.5")) && Same(hz, drive) && Same(coop, "Enabled=1") &&
              modified == File.GetLastWriteTimeUtc(hz) && Directory.GetFiles(saved, "*.ini").Length == 1, "fuel only");
        Check(Same(Path.Combine(saved, "SR_Tweaks.ini.scene"), fuel), "instant backup");
        var restore = store.Preview(saved, false);
        Check(restore.Files.Single().Describe().Contains("1.000"), "preview");
        File.AppendAllText(tw, "!");
        Refused(() => store.Commit(restore), "restore race");
        // #36: External edit still allows previewing and restoring historical backup with explicit notice & site backup.
        var externalRestore = store.Preview(saved, false);
        Check(externalRestore.Files.Length == 1 && (externalRestore.Notice?.Contains("外部改写") == true), "external edit restore preview");
        store.Commit(externalRestore);
        Check(Same(tw, fuel), "restore original bytes after external edit");

        // #36: Save 3 times sequentially, then restore 2nd and 3rd historical auto backups.
        var d1 = new Draft(root); d1.Set(d1.Values[("SR_Tweaks", "FuelMultiplier")], 0.8m);
        string save1 = store.Commit(SavePlan.Create(d1))!;
        var d2 = new Draft(root); d2.Set(d2.Values[("SR_Tweaks", "FuelMultiplier")], 0.6m);
        string save2 = store.Commit(SavePlan.Create(d2))!;
        var d3 = new Draft(root); d3.Set(d3.Values[("SR_Tweaks", "FuelMultiplier")], 0.4m);
        string save3 = store.Commit(SavePlan.Create(d3))!;
        var backToSave2 = store.Preview(save2, false);
        Check(backToSave2.Files.Single().Name == "SR_Tweaks.ini" && backToSave2.Notice != null, "restore 2nd historical backup");
        store.Commit(backToSave2);
        Check(Same(tw, fuel.Replace("1.000", "0.8")), "restored state before save2");
        var backToSave1 = store.Preview(save1, false);
        store.Commit(backToSave1);
        Check(Same(tw, fuel), "restored state before save1");

        // #36: Deleting target INI still allows restoring from both auto backup and manual backup.
        string manualExportOut = PluginTools.ExportIni(root);
        string manualDir = manualExportOut.Split('\n')[0].Trim();
        File.Delete(tw);
        var autoMissingPlan = store.Preview(save1, false);
        Check(autoMissingPlan.Files.Single().Missing, "auto backup missing target preview");
        store.Commit(autoMissingPlan);
        Check(Same(tw, fuel), "restored missing INI from auto backup");

        File.Delete(tw);
        var manualMissingPlan = PluginTools.PreviewRestore(root, manualDir, "SR_Tweaks.ini")!;
        Check(manualMissingPlan.Files.Single().Missing, "manual backup missing target preview");
        store.Commit(manualMissingPlan);
        Check(Same(tw, fuel), "restored missing INI from manual backup");

        // #36: Cross-version manual backup (different engine hash in backup.json) restores by available fields with notice.
        string indexJsonPath = Path.Combine(manualDir, "backup.json");
        var indexNode = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(indexJsonPath))!.AsObject();
        indexNode["Engine"] = new string('B', 64);
        File.WriteAllText(indexJsonPath, indexNode.ToJsonString());
        var dMod = new Draft(root); dMod.Set(dMod.Values[("SR_Tweaks", "FuelMultiplier")], 0.5m);
        store.Commit(SavePlan.Create(dMod));
        var crossVerPlan = PluginTools.PreviewRestore(root, manualDir, "SR_Tweaks.ini")!;
        Check(crossVerPlan.Files.Length == 1 && (crossVerPlan.Notice?.Contains("其他引擎版本") == true), "cross-version manual restore notice");
        store.Commit(crossVerPlan);
        Check(new Draft(root).Values[("SR_Tweaks", "FuelMultiplier")].Opening == 1.0m, "cross-version manual restore applied");
        File.WriteAllText(tw, fuel);
        var missing = d.Values[("SR_Tweaks", "EngineBrake")];
        d.Set(missing, missing.F.Default, true);
        Check(missing.Changed, "explicit default");
        d.Undo();
        Check(!missing.Changed, "undo append");
        d.Set(missing, 1, true);
        var added = store.Commit(SavePlan.Create(d))!;
        Check(new Draft(root).Values[("SR_Tweaks", "EngineBrake")].Opening == 1 && File.ReadAllText(tw).EndsWith("\r\nEngineBrake=1\r\n"), "append");
        store.Commit(store.Preview(added, false));
        d.Undo();
        d.Set(d.Values[("240Hz", "DriveTorque")], 2);
        plan = SavePlan.Create(d);
        using (File.Open(tw, FileMode.Open, FileAccess.Read, FileShare.None))
            Refused(() => store.Commit(plan), "locked");
        File.AppendAllText(engine, "!");
        Refused(() => store.Commit(plan), "engine changed");
        File.Copy(source, engine, true);
        var previous = Inventory();
        bool replaced = false;
        Refused(() => store.Commit(plan, (step, i) => {
            if (step == "stage" && i == 0)
                File.WriteAllText(Path.Combine(Inventory().Except(previous).Single(Directory.Exists),plan.Files[0].Name), "changed");
            if (step == "replace") replaced = true;
        }), "backup changed before publish");
        Check(!replaced && Same(hz, drive) && Same(tw, fuel) && !store.Groups(true).Any(), "originals retained");
        using (store.Enter())
        {
            Refused(() => store.Commit(plan), "backup lease occupied");
            Check(new Draft(root).Values[("240Hz", "DriveTorque")].Opening == 6.25m, "read while busy");
        }
        // Stale 0-byte busy file left behind after power loss/crash self-heals cleanly.
        string staleBusy = Path.Combine(root, "SR_Plugin", "Backups", "busy");
        File.WriteAllBytes(staleBusy, []);
        store.RequireNoPending();
        Check(!File.Exists(staleBusy), "stale busy file cleaned on probe");
        File.WriteAllBytes(staleBusy, []);
        using (store.Enter())
        {
            Check(PluginTools.IsBusyLeaseHeld(Path.GetDirectoryName(staleBusy)!), "active lease reported held");
        }
        Check(!File.Exists(staleBusy), "stale busy file cleaned on lease release");
        // Non-empty unexpected file named busy is refused rather than deleted.
        File.WriteAllBytes(staleBusy, [1, 2, 3]);
        Refused(() => store.Enter(), "non-empty busy file rejected");
        File.Delete(staleBusy);
        foreach (string phase in new[] { "backup", "stage", "replace", "after" })
        {
            Refused(() => store.Commit(plan, (step, i) => {
                if (step == phase && i == 1) throw new IOException("disk full", unchecked((int)0x80070070));
            }), phase);
            Check(Same(hz, drive) && Same(tw, fuel) && !store.Groups(true).Any(), "compensated " + phase);
        }
        File.WriteAllText(tw, fuel.Replace("1.000", "2"));
        Refused(() => store.Commit(plan), "stale");
        var fresh = d.Reopen(out var conflicts);
        Check(conflicts.Count == 1 && fresh.Changes.Single().F.Key == "DriveTorque", "replay");
        File.WriteAllText(tw, fuel);
        using (var reader = File.Open(hz, FileMode.Open, FileAccess.Read, FileShare.Read))
            Refused(() => store.Commit(plan), "deny replace");
        Check(!store.Groups(true).Any() && Same(hz, drive), "locked destination");
        ReplaceFailures(root, plan);
        string group = store.Commit(plan)!;
        // Reconstruct the on-disk state of an interrupted two-file replacement.
        File.Move(Path.Combine(group, "saved.json"), Path.Combine(group, "pending.json"));
        string leftover = Path.Combine(root, $".sr-{Path.GetFileName(group)}-1.tmp");
        File.Copy(tw, leftover);
        File.WriteAllText(tw, fuel);
        var restart = new SaveStore(root);
        Refused(() => restart.Commit(SavePlan.Create(fresh)), "pending blocks new save");
        var recovery = restart.Preview(group, true);
        File.WriteAllText(hz, "external");
        Refused(() => restart.Recover(group, recovery), "stale recovery");
        Check(Same(hz, "external"), "stale recovery preserved");
        File.WriteAllBytes(hz, recovery.Files.Single().Before);
        Check(recovery.Files.Single().Name == "240Hz.ini", "recover only changed file");
        var detail = recovery.Files.Single().Describe();
        Check(detail.Contains("DriveTorque=2") && detail.Contains("DriveTorque=6.25"), "recovery preview");
        Check(store.Groups(true).Length == 1 && Same(hz, "Drive=1\nDriveTorque=2"), "cancel recovery");
        restart.Recover(group, recovery);
        Check(Same(hz, drive) && Same(tw, fuel) && !File.Exists(leftover), "startup rollback");
        Refused(() => store.Commit(plan, (step, i) => {
            if (step == "after" && i == 0) { File.WriteAllText(hz, "external"); throw new IOException(); }
        }), "interleaving");
        var pending = store.Groups(true).Single();
        Refused(() => store.Preview(pending, true), "preserve external");
        Check(Same(hz, "external") && Same(Path.Combine(pending, "240Hz.ini"), drive), "backup retained");
    }
}
