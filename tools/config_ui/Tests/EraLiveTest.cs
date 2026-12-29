using System.IO;

public partial class EraWindow
{
    internal static void TestLiveRoundTrip(string root)
    {
        static void WaitRescue(EraWindow owner)
        {
            var frame = new System.Windows.Threading.DispatcherFrame();
            var timer = new System.Windows.Threading.DispatcherTimer { Interval = TimeSpan.FromMilliseconds(5) };
            timer.Tick += (_,_) => { if (!owner.RescueBusy) frame.Continue = false; };
            timer.Start();
            System.Windows.Threading.Dispatcher.PushFrame(frame);
            timer.Stop();
        }
        static void OpenAndWait(EraWindow owner)
        {
            var elapsed = System.Diagnostics.Stopwatch.StartNew();
            owner.OpenRedModal();
            double returned = elapsed.Elapsed.TotalMilliseconds;
            if (owner.RedOverlay.Visibility != System.Windows.Visibility.Visible || !owner.RescueBusy ||
                owner.RedConfirmBtn.Visibility == System.Windows.Visibility.Visible)
                throw new InvalidOperationException("rescue opening must yield before confirmation");
            WaitRescue(owner);
            Console.WriteLine($"Rescue open returned {returned:F1} ms, ready {elapsed.Elapsed.TotalMilliseconds:F1} ms");
        }
        static void ConfirmAndWait(EraWindow owner)
        {
            owner.ApplyRedConfirm();
            WaitRescue(owner);
            if (owner.RedOverlay.Visibility == System.Windows.Visibility.Visible ||
                owner.rescueState == null || owner.rescueState.Locked != owner.OverrideLocked)
                throw new InvalidOperationException("rescue confirm must atomically synchronize rescueState before closing");
        }
        var window = new EraWindow();
        window.LoadLive(root);
        if (!window.Live || window.draft.Values[("240Hz", "DriveTorque")].Current != 6.25m)
            throw new InvalidOperationException("ERA game INI");
        window.ToggleModule(11);
        if (!window.ModuleState("SR_Tweaks").StartsWith("未保存") || !window.ModuleState("SR_Coop").StartsWith("已保存"))
            throw new InvalidOperationException("module save status");
        window.DoUndo();
        if (!window.ModuleState("SR_Tweaks").StartsWith("已保存")) throw new InvalidOperationException("module undo");
        // 平常模式左栏大类开关关闭 -> 保存 INI -> 重新打开窗口 -> 再打开大类开关，应准确恢复原配置且不误开原本关闭项
        string bulkStore = Path.Combine(Path.GetTempPath(), $"sr-bulk-{Guid.NewGuid():N}.json");
        string tweaksPath = window.draft.Version!.Layout.Target("SR_Tweaks.ini");
        byte[] origTweaks = File.ReadAllBytes(tweaksPath);
        try
        {
            File.WriteAllText(tweaksPath,
                "Enabled=1\r\nEngineBrake=1\r\nFuel=0\r\nAutoAWD=0\r\nSmartAutoShift=1\r\nLowGearTorque=1\r\n");
            var w1 = new EraWindow { bulkPauseFileOverride = bulkStore };
            w1.LoadLive(root);
            var editable1 = w1.rows.Where(r => r.Page == 0 && r.Switch.Schema.Section == "SR_Tweaks" && r.Switch.Rows.Length > 0)
                .Where(r => r.Switch.Available && r.Switch.F.CanWrite(0) && r.Switch.F.CanWrite(1))
                .ToArray();
            var expectedOn = editable1.Where(r => r.On).Select(r => r.Switch.F.Key).ToHashSet();
            var expectedOff = editable1.Where(r => !r.On).Select(r => r.Switch.F.Key).ToHashSet();
            if (!expectedOn.SetEquals(["EngineBrake", "SmartAutoShift", "LowGearTorque"]) ||
                !expectedOff.SetEquals(["Fuel", "AutoAWD"]))
                throw new InvalidOperationException("bulk restore baseline");
            w1.ToggleCategorySwitch(0);
            if (editable1.Any(r => r.On))
                throw new InvalidOperationException("bulk close [101] failed");
            if (editable1.Where(r => expectedOff.Contains(r.Switch.F.Key)).Any(r => r.Switch.Changed))
                throw new InvalidOperationException("bulk close touched originally-off items");
            PluginTools.ApplyConfig(SavePlan.Create(w1.draft));
            w1.PersistBulkPausedForTarget(root);
            w1.Close();

            // Inject legacy [109] control keys into bulk_paused.json and verify reload ignores them
            {
                var map = System.Text.Json.JsonSerializer.Deserialize<Dictionary<string, string[]>>(File.ReadAllText(bulkStore))!;
                string normKey = map.Keys.Single();
                map[normKey] = [.. map[normKey], "240Hz/HotReload", "SR_Tweaks/Hotkeys", "SR_Coop/Log"];
                File.WriteAllText(bulkStore, System.Text.Json.JsonSerializer.Serialize(map));
            }

            var w2 = new EraWindow { bulkPauseFileOverride = bulkStore };
            w2.LoadLive(root);
            if (w2.bulkPaused.Any(k => k.Key is "HotReload" or "Hotkeys" or "Log" or "Enabled"))
                throw new InvalidOperationException("legacy [109] control keys leaked into bulkPaused");
            var editable2 = w2.rows.Where(r => r.Page == 0 && r.Switch.Schema.Section == "SR_Tweaks" &&
                (expectedOn.Contains(r.Switch.F.Key) || expectedOff.Contains(r.Switch.F.Key)))
                .Where(r => r.Switch.Available && r.Switch.F.CanWrite(0) && r.Switch.F.CanWrite(1))
                .ToArray();
            if (editable2.Any(r => r.On))
                throw new InvalidOperationException("reopened [101] should start all off");
            w2.ToggleCategorySwitch(0);
            var restoredOn = editable2.Where(r => r.On).Select(r => r.Switch.F.Key).ToHashSet();
            var restoredOff = editable2.Where(r => !r.On).Select(r => r.Switch.F.Key).ToHashSet();
            if (!restoredOn.SetEquals(expectedOn) || !restoredOff.SetEquals(expectedOff) ||
                editable2.Where(r => expectedOff.Contains(r.Switch.F.Key)).Any(r => r.Switch.Changed))
                throw new InvalidOperationException("reopened category toggle did not restore exact pre-close config");
            PluginTools.ApplyConfig(SavePlan.Create(w2.draft));
            w2.PersistBulkPausedForTarget(root);
            w2.Close();
        }
        finally
        {
            File.WriteAllBytes(tweaksPath, origTweaks);
            if (File.Exists(bulkStore)) File.Delete(bulkStore);
            window.LoadLive(root);
        }
        var before = File.ReadAllBytes(window.draft.Version!.Layout.Target("240Hz.ini"));
        window.TryChange(window.draft.Values[("240Hz", "DriveTorque")], 5);
        window.CmdInput.Text = "904";
        window.RunCommand();
        if (window.draft.Values.Values.Any(v => v.Available && v.Current != v.F.Default) ||
            !before.SequenceEqual(File.ReadAllBytes(window.draft.Version!.Layout.Target("240Hz.ini"))))
            throw new InvalidOperationException("default preview");
        window.DoUndo();
        if (window.draft.Values[("240Hz", "DriveTorque")].Current != 5 || window.draft.Changes.Count() != 1)
            throw new InvalidOperationException("undo defaults as one step");
        var plan = SavePlan.Create(window.draft);
        // Dirty draft shows non-blocking advisory card instead of blocking [666] view/confirm
        OpenAndWait(window);
        if (window.RedAdvisoryHost.Visibility != System.Windows.Visibility.Visible || !window.RescueAdvisoryText().Contains("未保存草稿") || window.RedConfirmBtn.Visibility != System.Windows.Visibility.Visible)
            throw new InvalidOperationException("dirty draft should advise without blocking rescue");
        window.CloseRedModal();
        if (PluginTools.ReadOverride(root)) throw new InvalidOperationException("cancel");
        PluginTools.PreserveScene(root,PluginTools.InspectRescue(root).Token);
        OpenAndWait(window);
        ConfirmAndWait(window);
        if (window.draft.Changes.Count() != 1)
            throw new InvalidOperationException("rescue confirm should preserve unsaved draft");
        window.draft.Reset();
        window.Close();
        var reopened = new EraWindow();
        reopened.LoadLive(root);
        if (!reopened.OverrideLocked)
            throw new InvalidOperationException("override persistence");
        // #37: Saving personal INI during [666] rescue is now allowed without breaking rescue state.
        string rescueSavedBackup = PluginTools.ApplyConfig(plan);
        if (!PluginTools.ReadOverride(root))
            throw new InvalidOperationException("saving personal INI during rescue broke rescue state");
        PluginTools.ApplyConfig(new SaveStore(root).Preview(rescueSavedBackup, false));
        reopened.LoadLive(root);
        if (!reopened.OverrideLocked)
            throw new InvalidOperationException("rescue state lost after personal INI roundtrip");
        var original = reopened.rescueState!;
        var last = original.Last!;
        reopened.onlyChanged = true;
        reopened.navIndex = 1;
        foreach (var policy in new[] { "cautious", "normal", "standard" }) {
            reopened.rescueState = original with { Last = last with { Case = last.Case with { Policy = policy } } };
            var expected = new HashSet<string> { "SoilRutLimit", "IceTerrainRestore" };
            if (policy == "cautious") expected.UnionWith(PluginTools.CautiousKeys);
            foreach (bool detail in new[] { false, true }) {
                reopened.detailed = detail;
                reopened.lastView = null;
                reopened.Refresh();
                reopened.FillLines(int.MaxValue);
                var tags = reopened.StageContent.Children.OfType<System.Windows.FrameworkElement>().Select(e => e.Tag);
                var keys = tags.OfType<Value>().Concat(tags.OfType<Row>().Select(r => r.Switch))
                    .Where(reopened.DirectoryChanged).Select(v => v.F.Key).ToArray();
                if (keys.Length != expected.Count || !expected.SetEquals(keys) || reopened.CountTotalChanges()!=1 || reopened.draft.Changes.Any())
                    throw new InvalidOperationException($"override filter {policy} {detail}: {string.Join(",",keys)}");
            }
        }
        reopened.rescueState = original;
        OpenAndWait(reopened);
        ConfirmAndWait(reopened);
        if (reopened.draft.Values.Values.Any(reopened.DirectoryChanged) || PluginTools.ReadOverride(root) || !before.SequenceEqual(File.ReadAllBytes(window.draft.Version!.Layout.Target("240Hz.ini"))))
            throw new InvalidOperationException("override touched INI");
        string backup = PluginTools.ApplyConfig(plan);
        reopened.LoadLive(root);
        if (reopened.draft.Values[("240Hz", "DriveTorque")].Current != 5 || reopened.draft.Changes.Any())
            throw new InvalidOperationException("reload after save");
        PluginTools.ApplyConfig(new SaveStore(root).Preview(backup, false));
        reopened.Close();
        var store = new SaveStore(root);
        var manual = Directory.CreateDirectory(Path.Combine(root, PluginTools.ResolveLayout(root).Backups, "manual")).FullName;
        string protectedGroup = store.Groups(false).Last();
        string foreign = Path.Combine(protectedGroup, "notes.txt");
        File.WriteAllText(foreign, "keep");
        var recent = new List<string>();
        for (int i = 0; i < 7; i++)
        {
            var next = new Draft(root);
            next.Set(next.Values[("240Hz", "DriveTorque")], i % 2 == 0 ? 5 : 6);
            recent.Add(PluginTools.ApplyConfig(SavePlan.Create(next)));
        }
        if (!store.Groups(false).Where(d => d != protectedGroup).SequenceEqual(recent.AsEnumerable().Reverse().Take(5)) ||
            recent.Take(2).Any(Directory.Exists) || !Directory.Exists(manual))
            throw new InvalidOperationException("five automatic backups");
        PluginTools.ApplyConfig(store.Preview(recent[^1], false));
        if (store.Groups(false).Length != 6 || File.ReadAllText(foreign) != "keep") throw new InvalidOperationException("restore rotation");
    }
}
