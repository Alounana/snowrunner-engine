using System.IO;
using System.Windows.Threading;

public partial class EraWindow
{
    internal static void TestCopy(string original, bool hosted)
    {
        static void Check(bool ok, string what)
        {
            if (!ok) throw new InvalidOperationException("copy: " + what);
        }
        static void Blocked(Action action)
        {
            try { action(); }
            catch (IOException) { return; }
            throw new InvalidOperationException("copy: unsafe target accepted");
        }
        var layout = PluginTools.ResolveLayout(original);
        Blocked(() => new ConfigCopy(original));
        string root = Directory.CreateTempSubdirectory("SR-Copy-").FullName;
        try
        {
            foreach (string dir in Directory.GetDirectories(original, "*", SearchOption.AllDirectories))
                Directory.CreateDirectory(Path.Combine(root, Path.GetRelativePath(original, dir)));
            foreach (string file in Directory.GetFiles(original, "*", SearchOption.AllDirectories))
                if (Path.GetFileName(file) != "SnowRunner.exe")
                    File.Copy(file, Path.Combine(root, Path.GetRelativePath(original, file)));
            Blocked(() => new Draft(PluginTools.Bin(root))); // live editor requires the game, layout inspection does not
            var window = new EraWindow(true);
            window.gameBin = original;
            window.OpenCopyAsync(root).GetAwaiter().GetResult();
            var source = window.copy!;
            Check(window.Live && source.Root == root && window.gameBin == original && window.MonitorSwitch.IsEnabled &&
                window.SettingsFrontendPreviewBtn.IsEnabled && window.PluginActions.IsEnabled && window.GameActions.IsEnabled &&
                window.DetailedViewBtn.IsEnabled, "copy controls and background gameBin remain enabled");
            window.RequestCapture();
            var capDrain = window.coordinator.DrainChannelAsync(RuntimeChannel.LiveCapture);
            if (!capDrain.IsCompleted)
            {
                var drainFrame = new DispatcherFrame();
                capDrain.GetAwaiter().OnCompleted(() => drainFrame.Continue = false);
                Dispatcher.PushFrame(drainFrame);
            }
            capDrain.GetAwaiter().GetResult();
            Check(!window.requesting, "capture channel completes cleanly in copy mode");
            window.OpenMonitor();
            Check(window.Monitoring, "monitor view accessible in copy");
            window.SetMonitorPage(false);
            Check(!window.Monitoring, "monitor returns to copy config");
            var diag = PluginTools.InspectAndRecord(root, source);
            Check(diag.Detail.Contains("独立副本诊断"), "copy diagnosis");
            PluginTools.ExportIni(root, null, null, source);
            Check(PluginTools.ListBackups(root, source).Length >= 1, "copy manual backup");
            window.OpenRedModal();
            Check(window.RedAdvisoryHost.Visibility == System.Windows.Visibility.Visible && window.RescueAdvisoryText().Contains("独立副本") && window.RedConfirmBtn.Visibility == System.Windows.Visibility.Visible, "copy rescue advisory card and visible confirm");
            window.CloseRedModal();
            // Full isolated rescue cycle in copy (must not touch original game directory)
            var origBefore = File.ReadAllBytes(Path.Combine(original, layout.Config, "240Hz.ini"));
            var origRescueBefore = PluginTools.InspectRescue(original);
            var copyStart = PluginTools.InspectRescue(root, source);
            var copyScene = PluginTools.PreserveScene(root, copyStart.Token, copy: source);
            Check(copyScene.Ready, "copy scene ready");
            PluginTools.ChangeOverride(root, false, copy: source);
            var copyLocked = PluginTools.InspectRescue(root, source);
            Check(copyLocked.Locked && copyLocked.Last!.Case.Policy == "standard", "copy enter rescue");
            var copyOpts = PluginTools.PreviewModes(root, copyLocked, out _, source);
            PluginTools.SwitchMode(root, copyLocked.Token, copyOpts.Single(o => o.Policy == "cautious"), copy: source);
            Check(PluginTools.InspectRescue(root, source).Last!.Case.Policy == "cautious", "copy switch cautious");
            var copyHealth = PluginTools.Health(root, null, copy: source);
            Check(copyHealth.Candidate == null && copyHealth.Report.Contains("独立副本"), "copy health read-only");
            PluginTools.ChangeOverride(root, true, copy: source);
            Check(!PluginTools.InspectRescue(root, source).Locked, "copy release rescue");
            Check(File.ReadAllBytes(Path.Combine(original, layout.Config, "240Hz.ini")).SequenceEqual(origBefore) &&
                PluginTools.InspectRescue(original) == origRescueBefore, "original untouched by copy rescue");
            Check(!window.requesting && !window.Monitoring && window.ActiveScope == null, "command isolation");
            var draft = window.draft;
            var setting = draft.Values[("240Hz", "DriveTorque")];
            string fileName = setting.Schema.Name;
            var originalPath = Path.Combine(original, layout.Config, fileName);
            var bytes = File.ReadAllBytes(originalPath);
            decimal next = setting.Opening == 5 ? 6 : 5;
            draft.Set(setting, next);
            window.ListCopyBackups().GetAwaiter().GetResult(); // viewing copy backups does not block on dirty draft
            var plan = SavePlan.Create(draft);
            var store = source.Store();
            var group = store.Commit(plan)!;
            Check(source.Read().Values[("240Hz", "DriveTorque")].Opening == next && File.ReadAllBytes(originalPath).SequenceEqual(bytes),
                "save and reopen");
            File.Move(Path.Combine(group, "saved.json"), Path.Combine(group, "pending.json"));
            foreach (bool accept in new[] { false, true })
            {
                var task = source.OpenAsync(window.ConfirmRecovery);
                Check(window.activeDialog != null && window.dialogSecondaryBtn != null, "recovery dialog");
                window.CloseDialog(accept);
                var frame = new DispatcherFrame();
                task.GetAwaiter().OnCompleted(() => frame.Continue = false);
                Dispatcher.PushFrame(frame);
                var result = task.GetAwaiter().GetResult();
                Check(accept ? result!.Values[("240Hz", "DriveTorque")].Opening == setting.Opening :
                    result == null && store.Groups(true).Single() == group, "recovery decision");
            }
            string saved = store.Commit(plan)!;
            window.BindDraft(source.Read());
            foreach (bool accept in new[] { false, true })
            {
                var restore = window.RestoreCopyAsync(source, saved);
                Check(window.activeDialog != null, "backup preview");
                window.CloseDialog(accept);
                var frame = new DispatcherFrame();
                restore.GetAwaiter().OnCompleted(() => frame.Continue = false);
                Dispatcher.PushFrame(frame);
                restore.GetAwaiter().GetResult();
                Check(window.draft.Values[("240Hz", "DriveTorque")].Opening == (accept ? setting.Opening : next) &&
                    source.Read().Values[("240Hz", "DriveTorque")].Opening == (accept ? setting.Opening : next), "backup decision");
            }
            if (hosted) File.WriteAllText(Path.Combine(root, "SnowRunner.exe"), "");
            else
            {
                var engine = Path.Combine(root, layout.Engine!);
                File.Move(engine, engine + ".old");
                File.Copy(engine + ".old", engine);
            }
            Blocked(() => source.Save(plan));
            Check(File.ReadAllBytes(Path.Combine(root, layout.Config, fileName)).SequenceEqual(bytes), "target changed");
            window.Close();
        }
        finally { Directory.Delete(root, true); }
    }
}
