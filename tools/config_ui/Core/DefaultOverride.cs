using System.IO;
using System.Text.Json;
using System.Diagnostics;

internal static partial class PluginTools
{
    const string Marker = "SR_Defaults.v2";
    sealed class UnreadableMarker(string path, Exception cause)
        : IOException(T("无法读取救援标记 {0}，请检查占用和权限。", path), cause);

    static bool HasRescueMarker(string path)
    {
        try { return LayoutItem(path, false); }
        catch (Exception e) when (e is UnauthorizedAccessException || (uint)e.HResult is 0x80070020 or 0x80070021)
        {
            throw new UnreadableMarker(path, e);
        }
    }

    internal static RescueView InspectRescue(string folder, ConfigCopy? copy = null)
    {
        try
        {
            var bin = TargetRoot(folder, copy);
            var paths = Writable(bin, copy);
            return RescueJournal.Open(bin, paths).Inspect();
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException
            or InvalidOperationException or ArgumentException)
        {
            return new(null, "", e is UnreadableMarker ? MarkerState.Unreadable : MarkerState.Unidentified, e.Message);
        }
    }

    internal static bool ReadOverride(string bin, ConfigCopy? copy = null)
    {
        var view = InspectRescue(bin, copy);
        if (view.Conflict != "") throw new IOException(view.Report);
        return view.Locked;
    }

    internal static RescueView SetDisableMask(string folder, string token, uint mask, ConfigCopy? copy = null, Action<string>? probe = null) =>
        SwitchDisableMask(folder, token, mask, probe, copy);

    internal static GamePhase RescuePhase(bool seenRunning)
    {
        try
        {
            return GameProcessLocator.HasRunningGameInSession() ? GamePhase.Running : seenRunning ? GamePhase.Exited : GamePhase.BeforeLaunch;
        }
        catch (Exception e) when (e is InvalidOperationException or System.ComponentModel.Win32Exception
            or UnauthorizedAccessException or NotSupportedException) { return GamePhase.Unknown; }
    }

    internal static void ChangeOverride(string folder, bool expected, ConfigLayout? preview = null,
        string? token = null, Action<string>? probe = null, Func<GamePhase>? observe = null, bool detail = false, Guid? sceneId = null, string? exitPreview = null,
        ConfigCopy? copy = null, bool allowRunning = false, bool skipScene = false,
        string initialPolicy = "standard", string initialProofs = "", string initialScope = "")
    {
        string bin = TargetRoot(folder, copy);
        var store = new SaveStore(bin, copy);
        using var lease = store.Enter();
        store.RequireNoPending(true);
        var journal = RescueJournal.Open(bin, Writable(bin, copy));
        var layout = copy?.Layout() ?? ResolveConfig(bin);
        if (!expected && !journal.SupportsRescue || layout.State != "Current" ||
            Digest(layout.RequireEngine(preview?.Hash ?? layout.Hash!, preview?.EnginePath)) != layout.Hash)
            throw new IOException(T("请核对引擎位置及救援协议支持。"));

        bool Closed() => copy != null || allowRunning ||
            (RescuePhase(false) == GamePhase.BeforeLaunch &&
            (observe == null || observe() is GamePhase.BeforeLaunch or GamePhase.Exited));

        RescueView Check(string? expectedToken = null)
        {
            if (!Closed())
                throw new IOException(T("游戏可能正在启动或进程状态不明。请退游后重新检查，核对实际生效局次。"));
            if (RescueJournal.Open(bin, Writable(bin, copy)) != journal) throw new IOException(T("安装身份变化"));
            var current = journal.Inspect();
            if (current.Conflict != "") throw new IOException(current.Report);
            if (expectedToken != null && current.Token != expectedToken) throw new IOException(T("进度变化，请重新检查。"));
            return current;
        }

        var view = Check(token);
        void VerifyExit(RescueView current) {
            if (expected && exitPreview!=null && ExitPreview(bin,current,out _,copy)!=exitPreview)
                throw new IOException(T("个人配置已变化，请重新核对解除后的开关。"));
        }
        VerifyExit(view);
        if (view.Stage == RescueStage.Switching) throw new IOException(T("请先继续模式切换。"));
        var action = view.Interrupted ? RescueAction.Resume : expected ? RescueAction.Release : RescueAction.Schedule;
        if (view.Release != expected || !view.Allows(action, GamePhase.BeforeLaunch))
            throw new IOException(T("救援状态变化，请重新检查。"));

        RescueCase item;
        if (!view.Locked)
        {
            var pending = PendingScene(journal, view.Token);
            Guid id;
            if (skipScene)
            {
                id = pending?.Id ?? Guid.NewGuid();
            }
            else
            {
                id = pending?.Id ?? throw new IOException(T("请先保存现场"));
                if (sceneId.HasValue && sceneId != id) throw new IOException(T("现场已变化，请重新核对。"));
                RequireOriginals(journal, id, view.Token);
            }
            string policy = string.IsNullOrWhiteSpace(initialPolicy) ? "standard" : initialPolicy;
            string proofs = initialProofs ?? "";
            string scope = initialScope ?? "";
            if (policy == "normal" && string.IsNullOrEmpty(proofs))
            {
                var normal = LastNormal(journal) ?? throw new IOException(T("尚未登记正常基准配置，请先在 [666] 仅检查后登记。"));
                var normalFiles = NormalFiles(journal, normal);
                proofs = string.Concat(TrialOrder.Select(x => RescueHash(normalFiles[x])));
                scope = normal.Scope;
            }
            journal.EnsureDirectory(journal.Paths.Runtime);
            long until = detail && policy == "standard" ? DateTime.UtcNow.AddHours(1).ToFileTimeUtc() : 0;
            var attempt = Guid.NewGuid();
            string stage = journal.Backup(id, $"stage-{attempt:N}");
            byte[] wire = MarkerBytes(id, 1, attempt, until, policy, proofs, journal.Schema);
            PublishRescue(stage, wire);
            var staged = FileIdentity(stage);
            item = journal.New(id, staged.Id, view.Token, until, attempt,
                round: 1, policy: policy, proofs: proofs, scope: scope, tried: policy == "cautious");
            if (staged.Hash != item.MarkerHash) throw new IOException(T("救援标记暂存失败"));
            probe?.Invoke("stage");
        }
        else item = view.Last!.Case;

        if (!view.Interrupted)
        {
            Check(view.Token);
            journal.Append(view, item, expected ? RescueStage.Ending : RescueStage.Starting);
            probe?.Invoke("intent");
            view = Check();
        }
        if (!view.Interrupted || view.Last?.Case != item || view.Release != expected)
            throw new IOException(T("救援操作意图不匹配"));
        string baseline = journal.OriginalPath(item);
        if (!expected && !LayoutItem(baseline, false))
        {
            Check(view.Token);
            PublishRescue(baseline, JsonSerializer.SerializeToUtf8Bytes(item));
            probe?.Invoke("baseline");
        }
        if ((view.Marker == MarkerState.Valid) == expected)
        {
            var source = expected ? journal.Live : journal.Backup(item.Id, $"stage-{item.Attempt:N}");
            var target = expected ? journal.Backup(item.Id, "released") : journal.Live;
            probe?.Invoke("beforeMove");
            var before = Check(view.Token);
            if (before.Marker != view.Marker || !LayoutItem(baseline, false)) throw new IOException(T("救援原件或标记变化"));
            VerifyExit(before);
            if (!expected && !skipScene && PendingScene(journal, item.Source)?.Id == item.Id)
                RequireOriginals(journal, item.Id, item.Source);
            if (!Closed())
                throw new IOException(T("启动竞争，请核对实际生效局次。"));
            var srcId = FileIdentity(source);
            if (!Names.Equals(srcId.Hash, item.MarkerHash))
                throw new IOException(T("救援标记内容与记录不符"));
            MoveChecked(new(source, target, srcId.Id, srcId.Hash), false);
            probe?.Invoke("moved");
        }
        var after = Check(view.Token);
        if ((after.Marker == MarkerState.Valid) == expected) throw new IOException(T("标记回读不一致"));
        journal.Append(after, item, expected ? RescueStage.Ended : RescueStage.Scheduled);
        probe?.Invoke("done");
        var final = Check();
        if (final.Last?.Case != item || final.Interrupted || final.Locked == expected)
            throw new IOException(T("救援完成记录不一致，请重新检查。"));
    }

    internal static string ForceClearRescue(string folder, ConfigCopy? copy = null)
    {
        string bin = TargetRoot(folder, copy);
        var paths = Writable(bin, copy);
        var store = new SaveStore(bin, copy);
        using var lease = store.Enter();
        string runtime = Path.Combine(bin, paths.Runtime);
        string diagnostics = Path.Combine(bin, paths.Diagnostics);
        string backupDir = Path.Combine(bin, paths.Backups, $"Rescue-ForceClear-{DateTime.UtcNow:yyyyMMdd-HHmmss}-{Guid.NewGuid():N}");
        var cleared = new List<string>();
        bool backupCreated = false;
        void EnsureBackup()
        {
            if (backupCreated) return;
            Directory.CreateDirectory(backupDir);
            backupCreated = true;
        }
        void MoveAway(string file, string label)
        {
            if (!LayoutItem(file, false)) return;
            NoLink(file);
            EnsureBackup();
            string dest = Path.Combine(backupDir, Path.GetFileName(file));
            if (File.Exists(dest)) dest = Path.Combine(backupDir, Guid.NewGuid().ToString("N") + "-" + Path.GetFileName(file));
            var id = FileIdentity(file);
            MoveChecked(new(file, dest, id.Id, id.Hash), false, bin);
            cleared.Add(label);
        }

        MoveAway(Path.Combine(runtime, Marker), T("救援标记 SR_Defaults.v2"));
        MoveAway(Path.Combine(runtime, "SR_Switch.v2"), T("切换暂存标记 SR_Switch.v2"));

        // If the rescue history chain is still locked or conflicted, archive Rescue-*.json and
        // pending scene-*.json out of Diagnostics so the directory cleanly returns to unlocked
        // personal-config mode and subsequent new rescues will never collide with old scene IDs.
        var afterMarker = InspectRescue(bin, copy);
        if ((afterMarker.Locked || afterMarker.Conflict != "") && LayoutItem(diagnostics, true))
        {
            foreach (string file in Directory.EnumerateFiles(diagnostics, "Rescue-*.json").Order(StringComparer.Ordinal))
            {
                MoveAway(file, Path.GetFileName(file));
            }
            foreach (string file in Directory.EnumerateFiles(diagnostics, "scene-*.json").Order(StringComparer.Ordinal))
            {
                MoveAway(file, Path.GetFileName(file));
            }
        }
        return cleared.Count == 0
            ? T("未发现需要强制清理的救援残件。")
            : T("已强制解除救援锁定并归档 {0} 项残件至 {1}（{2}{3}）。", cleared.Count, backupDir, string.Join("、", cleared.Take(6)), (cleared.Count > 6 ? "…" : ""));
    }
}
