using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Windows;
using System.Windows.Controls;

public partial class EraWindow
{
    void CheckLogPresets()
    {
        bool original = detailed;
        foreach (bool detail in new[] { true, false })
        {
            detailed = detail;
            CmdInput.Text = "110";
            RunCommand();
            UpdateLayout();
            foreach (string key in new[] { "HistoryLimitMiB", "LogBootMiB" })
            {
                var value = draft.Values[("240Hz", key)];
                var strip = StageContent.Children.OfType<Grid>().SelectMany(grid => grid.Children.OfType<WrapPanel>())
                    .Single(panel => panel.Children.OfType<Button>().Any(b => b.Tag == value));
                var presets = strip.Children.OfType<Button>().Where(b => b.Tag is decimal).ToArray();
                if (!presets.Select(b => (decimal)b.Tag).SequenceEqual(detail ? [] : value.F.Options.Values.AsEnumerable()))
                    throw new InvalidOperationException("日志档位 " + key);
                if (detail) continue;
                var next = presets.First(b => (decimal)b.Tag != value.Current);
                next.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                if (value.Current != (decimal)next.Tag) throw new InvalidOperationException("切换档位 " + key);
                DoUndo();
                if (value.Changed) throw new InvalidOperationException("撤销档位 " + key);
                UpdateLayout();
            }
        }
        detailed = original;
    }

    internal void RunEditorTests()
    {
        StopBootTicker();
        RuleTests.Run();
        string[] expected = ["DriveTorque", "EngineBrakeStrength", "AutoAwdEngageDelay", "FuelMultiplier",
            "DamageMultiplier", "WinchReelMaxSpeed", "WaterDamageMultiplier", "WaterPaddleThrust",
            "WinchStrengthScale", "CraneLoadSpeedMult"];
        var commands = rows.Where(r => r.Id < 200).OrderBy(r => r.Id).ToArray();
        if (!commands.Select(r => r.Id).SequenceEqual([1,2,3,4,5,6,7,8,9,13]) ||
            !commands.Select(r => r.Quick?.F.Key).SequenceEqual(expected) ||
            rows.Select(r => r.Id).Distinct().Count() != rows.Count ||
            rows.Any(r => r.Id >= 200 && (r.Quick != null || r.Id is 666 or 901 or 902 or 903)))
            throw new InvalidOperationException("shortcut or reserved command collision");
        foreach (var row in commands)
        {
            var setting = row.Quick!;
            if (setting != draft.Values[(row.Switch.Schema.Section, setting.F.Key)] ||
                setting.F.Owner != row.Switch.F.Key || setting.F.Options.Count == 0)
                throw new InvalidOperationException(row.Title);
            foreach (decimal option in setting.F.Options.Values)
            {
                draft.Set(setting, option);
                if (setting.Current != option) throw new InvalidOperationException(row.Title);
            }
        }
        draft.Reset();
        if (Environment.GetEnvironmentVariable("SR_CONFIG_READ") is string folder)
            ReadingTest(folder);
        if (Environment.GetEnvironmentVariable("SR_CONFIG_SAVE_ENGINE") is string engine)
            SaveTests.Run(engine);
    }

    void ReadingTest(string input)
    {
        string root = Directory.CreateTempSubdirectory("SRRead-").FullName;
        try
        {
            string source = Path.Combine(input, "SR_Engine.asi");
            foreach (string name in new[] { "", "默认", "异常" })
            {
                string bin = name == "" ? root : Directory.CreateDirectory(Path.Combine(root, name)).FullName;
                string config = PluginTools.ConfigFixture(bin, source);
                foreach (string file in Directory.GetFiles(Path.Combine(input, name), "*.ini"))
                    File.Copy(file, Path.Combine(config, Path.GetFileName(file)));
            }
            var before = Directory.GetFiles(root, "*", SearchOption.AllDirectories)
                .ToDictionary(p => p, p => (File.GetLastWriteTimeUtc(p), Replacement.Hash(File.ReadAllBytes(p))));
            CheckReading(root, input);
            if (Directory.GetFiles(root, "*", SearchOption.AllDirectories).Length != before.Count ||
                before.Any(p => p.Value != (File.GetLastWriteTimeUtc(p.Key), Replacement.Hash(File.ReadAllBytes(p.Key)))))
                throw new InvalidOperationException("read changed fixture");
            File.Copy(Path.Combine(input, "异常", "SR_Engine.asi"), Path.Combine(root, "SR_Plugin", "SR_Engine.asi"), true);
            var unknown = new Draft(root);
            if (unknown.Version?.EngineState != "Unknown" || string.IsNullOrEmpty(unknown.Version.VersionNotice) ||
                unknown.Values.Count == 0 || unknown.Changes.Any())
                throw new InvalidOperationException("unknown engine status mismatch");
            var field = unknown.Values.Values.First(v => v.Available);
            unknown.Set(field, field.Current == 1 ? 0 : 1, field.CanAppend);
            var unknownPlan = SavePlan.Create(unknown);
            if (unknownPlan.Files.Length == 0 || string.IsNullOrEmpty(unknownPlan.Notice))
                throw new IOException("unknown engine should stay editable with notice");
            unknown.Reset();
            string output = PluginTools.ExportIni(root, Path.Combine(root, "export")).Split('\n')[0];
            foreach (string name in unknown.Files.Keys)
                if (!File.ReadAllBytes(unknown.Version.Layout.Target(name)).SequenceEqual(File.ReadAllBytes(Path.Combine(output, name))))
                    throw new IOException("raw export mismatch");
        }
        finally { Directory.Delete(root, true); }
    }

    void CheckReading(string folder, string input)
    {
        static void Check(bool ok, string context)
        {
            if (!ok) throw new InvalidOperationException(context);
        }
        void Toggle(int id)
        {
            var v = rows.Single(r => r.Id == id).Switch;
            draft.Set(v, v.Current == 1 ? 0 : 1);
        }
        Value Get(string section, string key) => draft.Values[(section, key)];
        BindDraft(new Draft(folder));
        SetPluginDetected(true);
        var hz = draft.Files["240Hz.ini"];
        var tw = draft.Files["SR_Tweaks.ini"];
        var co = draft.Files["SR_Coop.ini"];
        foreach (var (name, snapshot) in draft.Files)
        {
            byte[] bytes = File.ReadAllBytes(draft.Version!.Layout.Target(name));
            Check(bytes.AsSpan().SequenceEqual(snapshot.Bytes.Span), name);
            Check(Convert.ToHexString(SHA256.HashData(bytes)) == snapshot.Fingerprint, name);
            foreach (var row in snapshot.Entries.Values.SelectMany(x => x))
                Check(Encoding.UTF8.GetString(bytes, row.Offset, row.Length) == row.Token, "byte span");
        }
        foreach (var schema in draft.Values.Values.Select(v => v.Schema).Distinct())
        {
            var cold = draft.Preview(schema);
            var sample = draft.Files[schema.Name];
            var hot = sample.HotAccepted ? draft.Preview(schema, true) : null;
            var reference = File.ReadAllLines(Path.Combine(input, "..", schema.Section + ".values"));
            Check(reference.Length == schema.Fields.Count, schema.Name);
            foreach (var line in reference)
            {
                var parts = line.Split(' ');
                float Expected(int i) => float.Parse(parts[i], System.Globalization.CultureInfo.InvariantCulture);
                Check(cold[parts[0]] == Expected(1), "C startup " + line);
                Check(sample.HotAccepted == (parts[2] == "1"), "C acceptance " + line);
                if (sample.HotAccepted) Check(hot![parts[0]] == Expected(3), "C reload " + line);
            }
        }
        Check(hz.HotAccepted && tw.HotAccepted && !co.HotAccepted, "file acceptance");
        var torque = Get("240Hz", "DriveTorque");
        var delay = Get("SR_Tweaks", "AutoAwdEngageDelay");
        Check(torque == rows.Single(r => r.Id == 1).Quick && delay == rows.Single(r => r.Id == 3).Quick, "shared identity");
        Check(torque.Rows.Single() is { Line: 5, Token: "6.2500", ColdToken: "6.2500" }, "BOM and comments");
        Check(delay.Rows.Single().ColdToken == "2.75 # 等待" && delay.Hot == 2.75m, "Tweak comments");
        Check(torque.Opening == 6.25m && delay.Opening == 2.75m && !draft.Changes.Any(), "opening");
        Check(Get("240Hz", "DriveOverspeed") is { Cold: 2, Hot: null, Available: true, NeedsRepair: true }, "cold prefix editable with repair warning");
        Check(Get("SR_Tweaks", "Fuel") is { Cold: 1, Hot: null, Available: true, NeedsRepair: true }, "boolean shorthand editable with repair warning");
        Check(Get("SR_Coop", "Enabled") is { Cold: 0, Hot: 1, Available: true, HasDuplicates: true }, "duplicate editable with cleanup warning");
        Check(Get("SR_Coop", "Enabled").Rows.Select(r => r.Line).SequenceEqual([1, 3]), "line numbers");
        Check(Get("SR_Coop", "CoopSendRateHz").Opening == 10 && Get("SR_Coop", "CoopSendRateHz").Available &&
              Get("SR_Coop", "CoopSendRateHz").OutOfRange &&
              draft.Preview(Get("SR_Coop", "Enabled").Schema)["CoopSendRateHz"] == 20, "normalized preview and editable out-of-range");
        foreach (var repairable in new[] { Get("SR_Coop", "Enabled"), Get("240Hz", "WaterBuoyancy"),
                                           Get("SR_Tweaks", "Fuel"), Get("SR_Tweaks", "FuelMultiplier") })
        {
            Check(repairable.Available && repairable.Warning != null, repairable.F.Key + " should be editable with warning");
            draft.Set(repairable, repairable.F.Default, repairable.CanAppend);
        }
        var repairPlan = SavePlan.Create(draft);
        Check(repairPlan.Files.Length == 3, "repairable entries produce clean save plan");
        draft.Reset();
        Check(draft.Preview(torque.Schema)["WaterBuoyancy"] == 2, "follow");
        draft.Set(Get("240Hz", "WaterDrag"), 3);
        Check(draft.Preview(torque.Schema)["WaterBuoyancy"] == 3 && draft.Changes.Count() == 1, "derived");
        draft.Undo();
        var hotKey = Get("240Hz", "ReloadHotkey");
        draft.Set(hotKey, 1);
        Check(draft.Preview(torque.Schema, true)["ReloadHotkey"] == 1 &&
              draft.Preview(torque.Schema)["ReloadHotkey"] == 1, "hot reload hotkey");
        draft.Undo();
        var restart = Get("240Hz", "HistorySessions");
        draft.Set(restart, 12);
        Check(draft.Preview(torque.Schema, true)["HistorySessions"] == 3 &&
              draft.Preview(torque.Schema)["HistorySessions"] == 12, "restart only");
        draft.Undo();
        Toggle(1);
        Toggle(3);
        Toggle(1);
        Toggle(3);
        Check(torque.Current == 6.25m && delay.Current == 2.75m && !draft.Changes.Any(), "toggle round trip");
        draft.Set(torque, 5.625m);
        draft.Set(delay, 2.125m);
        ToggleSettings();
        DetailedViewBtn.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        Check(detailed && SettingsPanel.IsVisible && draft.Changes.Count() == 2, "shared details");
        ToggleSettings();
        var plan = SavePlan.Create(draft);
        Check(plan.Files.Length == 2 && plan.Files.Any(f => f.Describe().Contains("6.2500")), "delta");
        var preview = ConfirmSaveAsync(plan, draft.Changes.ToArray());
        Check(DialogOverlay.IsVisible, "preview");
        CloseDialog(false);
        Check(!preview.Result, "cancel save");
        DoUndo();
        ToggleSettings();
        SimpleViewBtn.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        Check(!detailed && SettingsPanel.IsVisible, "simple view");
        ToggleSettings();
        Check(delay.Current == delay.Opening && torque.Current == 5.625m, "cross-view undo");
        draft.Reset();
        Check(!draft.Changes.Any() && !draft.CanUndo && torque.Current == 6.25m, "restore");
        draft.Set(torque, torque.F.Default);
        draft.Set(torque, torque.Opening);
        Check(!draft.Changes.Any(), "manual restore");
        var broken = new Draft(Path.Combine(folder, "异常"));
        Check(broken.Values.Values.All(v => !v.Available), "invalid inputs");
        Check(broken.Files["240Hz.ini"].Error!.Contains("第 3 行") &&
              broken.Version!.Layout.Ini["SR_Tweaks.ini"].Copies.Length == 0 &&
              broken.Files["SR_Coop.ini"].Error!.Contains("第 2 行"), "encoding diagnostics");
        var clean = new Draft(Path.Combine(folder, "默认"));
        Check(clean.Values.Values.All(v => v.Available && v.Cold == v.F.Default && v.Hot == v.Cold), "defaults");
    }
}
