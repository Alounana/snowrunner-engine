using System.IO;
using System.Text.Json;
using System.Diagnostics;

internal static partial class PluginTools
{
    const string Marker = "SR_Defaults.v2";
    sealed class UnreadableMarker(string path, Exception cause)
        : IOException($"无法读取救援标记 {path}，请检查占用和权限。", cause);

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
        ConfigCopy? copy = null, bool allowRunning = false)
    {
        string bin = TargetRoot(folder, copy);
        var store = new SaveStore(bin, copy);
        using var lease = store.Enter();
        store.RequireNoPending(true);
        var journal = RescueJournal.Open(bin, Writable(bin, copy));
        var layout = copy?.Layout() ?? ResolveConfig(bin);
        if (!expected && !journal.SupportsRescue || layout.State != "Current" ||
            Digest(layout.RequireEngine(preview?.Hash ?? layout.Hash!, preview?.EnginePath)) != layout.Hash)
            throw new IOException("请核对引擎位置及救援协议支持。");

        bool Closed() => copy != null || allowRunning ||
            (RescuePhase(false) == GamePhase.BeforeLaunch &&
            (observe == null || observe() is GamePhase.BeforeLaunch or GamePhase.Exited));

        RescueView Check(string? expectedToken = null)
        {
            if (!Closed())
                throw new IOException("游戏可能正在启动或进程状态不明。请退游后重新检查，核对实际生效局次。");
            if (RescueJournal.Open(bin, Writable(bin, copy)) != journal) throw new IOException("安装身份变化");
            var current = journal.Inspect();
            if (current.Conflict != "") throw new IOException(current.Report);
            if (expectedToken != null && current.Token != expectedToken) throw new IOException("进度变化，请重新检查。");
            return current;
        }

        var view = Check(token);
        void VerifyExit(RescueView current) {
            if (expected && exitPreview!=null && ExitPreview(bin,current,out _,copy)!=exitPreview)
                throw new IOException("个人配置已变化，请重新核对解除后的开关。");
        }
        VerifyExit(view);
        if (view.Stage == RescueStage.Switching) throw new IOException("请先继续模式切换。");
        var action = view.Interrupted ? RescueAction.Resume : expected ? RescueAction.Release : RescueAction.Schedule;
        if (view.Release != expected || !view.Allows(action, GamePhase.BeforeLaunch))
            throw new IOException("救援状态变化，请重新检查。");

        RescueCase item;
        if (!view.Locked)
        {
            Guid id = PendingScene(journal,view.Token)?.Id ?? throw new IOException("请先保存现场");
            if (sceneId.HasValue && sceneId!=id) throw new IOException("现场已变化，请重新核对。");
            RequireOriginals(journal,id,view.Token);
            journal.EnsureDirectory(journal.Paths.Runtime);
            long until = detail ? DateTime.UtcNow.AddHours(1).ToFileTimeUtc() : 0;
            var attempt = Guid.NewGuid();
            string stage = journal.Backup(id,$"stage-{attempt:N}");
            byte[] wire = MarkerBytes(id,1,attempt,until,"standard","","");
            PublishRescue(stage, wire);
            var staged = FileIdentity(stage);
            item = journal.New(id, staged.Id,view.Token,until,attempt);
            if (staged.Hash != item.MarkerHash) throw new IOException("救援标记暂存失败");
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
            throw new IOException("救援操作意图不匹配");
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
            if (before.Marker != view.Marker || !LayoutItem(baseline, false)) throw new IOException("救援原件或标记变化");
            VerifyExit(before);
            if (!expected) RequireOriginals(journal,item.Id,item.Source);
            if (!Closed())
                throw new IOException("启动竞争，请核对实际生效局次。");
            MoveChecked(new(source, target, item.MarkerId, item.MarkerHash), false);
            probe?.Invoke("moved");
        }
        var after = Check(view.Token);
        if ((after.Marker == MarkerState.Valid) == expected) throw new IOException("标记回读不一致");
        journal.Append(after, item, expected ? RescueStage.Ended : RescueStage.Scheduled);
        probe?.Invoke("done");
        var final = Check();
        if (final.Last?.Case != item || final.Interrupted || final.Locked == expected)
            throw new IOException("救援完成记录不一致，请重新检查。");
    }
}
