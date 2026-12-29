using System.IO;
using System.Text.Json;
using System.Security.Cryptography;

internal enum RescueStage { Starting, Scheduled, Switching, Ending, Ended, Observed, Unverified }
internal enum GamePhase { BeforeLaunch, Running, Exited, Unknown }
internal enum RescueAction { Inspect, Capture, Schedule, Release, Resume }
internal enum MarkerState { Missing, Valid, Damaged, Unreadable, Unidentified }

internal record RescueReceipt(Guid CaseId, int Round, string Token, string Launch, string Evidence,
    string Modules, string Reason, string Gap);

internal record RescueCase(Guid Id, int Round, string Installation, string Build, string EngineHash,
    string Target, string MarkerId, string MarkerHash, string Source, long DetailUntil, Guid Attempt, string Original = "Absent", string Policy = "standard",
    string Proofs = "", string Scope = "", string PreviousId = "", string PreviousHash = "", bool Tried = false, string TrialSchema = "", uint DisableMask = 0);

internal record RescueEvent(int Sequence, string Previous, DateTimeOffset Time, RescueCase Case,
    RescueStage Stage, string? Launch = null, string? Evidence = null, string? Modules = null,
    string? Reason = null, string Gap = "尚未核实启动", string? Scene = null, string? Symptom = null,
    string? Answer = null)
{
    public string Action => Stage.ToString();
    public string Undo => Case.Original;
    public string Next => Stage switch {
        RescueStage.Starting => T("继续启用标准救援"),
        RescueStage.Switching => T("继续切换至") + (Case.Policy switch { "cautious" => T("保守救援"), "normal" => T("正常配置试用"), _ => T("标准救援") }),
        RescueStage.Scheduled => T("救援生效中，等待核实或结束救援"),
        RescueStage.Ending => T("继续解除救援"),
        RescueStage.Observed => T("历史启动已记录，本局另行核实"),
        RescueStage.Unverified => T("未证实生效，请核对启动凭据"),
        _ => T("已恢复个人配置")
    };
}

internal record RescueView(RescueEvent? Last, string Token, MarkerState Marker, string Conflict = "", string Notice = "")
{
    internal RescueStage Stage => Last?.Stage ?? RescueStage.Ended;
    internal bool Interrupted => Stage is RescueStage.Starting or RescueStage.Switching or RescueStage.Ending;
    internal bool Locked => Stage != RescueStage.Ended || Conflict != "";
    internal bool Release => Stage is RescueStage.Scheduled or RescueStage.Observed or RescueStage.Unverified or RescueStage.Ending;
    internal string Report => T("标记 · {0}", Marker switch {
        MarkerState.Valid => T("有效"), MarkerState.Missing => T("无"), MarkerState.Damaged => T("损坏"),
        MarkerState.Unreadable => T("不可读"), _ => T("身份不明") }) +
        (Last == null ? "" : T(" · 救援 {0:N} · 第 {1} 轮 · {2}", Last.Case.Id, Last.Case.Round, Last.Next)) +
        (Notice == "" ? "" : " · " + Notice) +
        (Conflict == "" ? "" : " · " + Conflict + T("。可保留现场核对，或在 [666] 提示确认后强制解除救援。"));

    internal bool Allows(RescueAction action, GamePhase phase) => action switch {
        RescueAction.Inspect => true,
        RescueAction.Capture => phase == GamePhase.Running,
        _ when Conflict != "" => false,
        RescueAction.Schedule => Stage == RescueStage.Ended,
        RescueAction.Release => Release && !Interrupted,
        RescueAction.Resume => Interrupted,
        _ => false
    };
}

internal static partial class PluginTools
{
    // Session identity comes from evidence, never PID or observation time alone.
    internal static bool RecordRescueReceipt(string folder, RescueReceipt receipt)
    {
        string bin = Bin(folder);
        var store = new SaveStore(bin);
        using var lease = store.Enter();
        store.RequireNoPending(true);
        var journal = RescueJournal.Open(bin, Writable(bin));
        var launches = new HashSet<string>(StringComparer.Ordinal);
        var view = journal.Inspect(launches);
        if (view.Conflict != "" || !view.Release || view.Interrupted || view.Last?.Case is not { } item ||
            item.Id != receipt.CaseId || item.Round != receipt.Round ||
            receipt.Token != view.Token || launches.Contains(receipt.Launch)) return false;
        if (receipt.Gap.Length==0) {
            try {
                if (receipt.Launch!=TargetSession(journal,out _) || !Confirmed(ReadRun(journal,receipt.Launch),item))
                    return false;
            } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return false; }
        }
        journal.Append(view, item, receipt.Gap.Length==0 ? RescueStage.Observed : RescueStage.Unverified, receipt);
        return true;
    }

    static string RescueHash(byte[] bytes) => Convert.ToHexString(SHA256.HashData(bytes));

    static void PublishRescue(string file, byte[] data)
    {
        string temp = file + "." + Guid.NewGuid().ToString("N") + ".tmp";
        using (var stream = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None))
        {
            stream.Write(data);
            stream.Flush(true);
        }
        var identity = FileIdentity(temp);
        if (identity.Hash != RescueHash(data)) throw new IOException(T("写入校验失败 ") + temp);
        MoveChecked(new(temp, file, identity.Id, identity.Hash), false);
    }

    sealed record RescueJournal(string Root, PluginLayout Paths, string Build, string EngineHash,
        string Identity, bool SupportsRescue, string Schema, bool SupportsDisableMask = false)
    {
        const string Start = "SR-rescue-v3";
        // Update previews must still validate the local chain if the engine itself is missing.
        internal static RescueView ReadHistory(string bin,PluginLayout paths) =>
            new RescueJournal(bin,paths,"","","",false,"",false).Inspect();
        internal bool TrialCompatible => Schema.Length==64 && Schema==Catalog.Load().Contract.TrialSchema;
        internal void EnsureDirectory(string relative)
        {
            string path=Path.Combine(Root,relative);
            if (!LayoutItem(path,true)) Directory.CreateDirectory(path);
            NoLink(path);
        }

        internal string Target => Path.Combine(Paths.Runtime, Marker);
        internal string Live => Path.Combine(Root, Target);
        string Index => Path.Combine(Root, Paths.Diagnostics);
        internal string Backup(Guid id, string suffix) =>
            Path.Combine(Root, Paths.Backups, $"Rescue-{id:N}.{suffix}");

        internal static RescueJournal Open(string bin, PluginLayout paths)
        {
            var engine = FileIdentity(Path.Combine(bin, paths.Engine!));
            var declaration = EngineContract.Read(Path.Combine(bin, paths.Engine!), engine.Hash);
            string build = Catalog.Load().Contract.Accepts(declaration) ? declaration!.Build! : "";
            var identity=engine.Hash+string.Concat(engine.Id.Split('-').Select(s=>uint.Parse(s).ToString("X8")));
            bool supports=declaration?.CanRescue("standard","")==true;
            // Publishing, parking and releasing markers change the UI notice. Inspect verifies
            // those files against the transaction separately from installation identity.
            return new(bin, paths with { RescueWarning = "" }, build, engine.Hash,identity,supports,
                supports ? declaration!.TrialSchema ?? "" : "", declaration?.Rescue >= 4);
        }

        internal RescueCase New(Guid id, string markerId, string source, long until, Guid attempt,
            int round=1,string policy="standard",string proofs="",string scope="",string previousId="",string previousHash="",bool tried=false,uint disableMask=0) =>
            new(id, round, id.ToString("N"), Build, EngineHash, Target, markerId,
                RescueHash(MarkerBytes(id,round,attempt,until,policy,proofs,Schema,disableMask)),source,until,attempt,
                "Absent",policy,proofs,scope,previousId,previousHash,tried,policy=="normal" ? Schema : "",disableMask);

        internal string OriginalPath(RescueCase item) => Backup(item.Id,item.Round==1 ? "original" : $"original-{item.Round}-{item.Attempt:N}");
        internal string Parking => Path.Combine(Root,Paths.Runtime,"SR_Switch.v2");
        internal string PriorPath(RescueCase item) => Backup(item.Id,$"prior-{item.Round}");

        static bool Follows(RescueEvent? prior, RescueEvent next) =>
            next.Sequence == (prior?.Sequence ?? 0) + 1 &&
            ((prior?.Stage ?? RescueStage.Ended) switch {
                RescueStage.Ended => next.Stage == RescueStage.Starting && next.Case.Id != prior?.Case.Id && next.Case.Round==1 &&
                    next.Case.Policy is "standard" or "cautious" or "normal" && next.Case.Tried == (next.Case.Policy == "cautious"),
                RescueStage.Starting => next.Stage == RescueStage.Scheduled && next.Case == prior!.Case,
                RescueStage.Switching => next.Stage==RescueStage.Scheduled && (next.Case==prior!.Case ||
                    next.Case.Id==prior.Case.Id && next.Case.Round+1==prior.Case.Round &&
                    next.Case.MarkerId==prior.Case.PreviousId && next.Case.MarkerHash==prior.Case.PreviousHash),
                RescueStage.Scheduled or RescueStage.Observed or RescueStage.Unverified =>
                    next.Stage==RescueStage.Switching ?
                        next.Case.Id==prior!.Case.Id && next.Case.Round==prior.Case.Round+1 &&
                        next.Case.Source==prior.Case.Source && next.Case.PreviousId==prior.Case.MarkerId &&
                        next.Case.PreviousHash==prior.Case.MarkerHash &&
                        (next.Case.Policy!=prior.Case.Policy || next.Case.DisableMask!=prior.Case.DisableMask) &&
                        next.Case.DetailUntil==0 && next.Case.Tried==(prior.Case.Tried || next.Case.Policy=="cautious") :
                    next.Case == prior!.Case && (next.Stage == RescueStage.Ending ||
                        next.Stage is RescueStage.Observed or RescueStage.Unverified &&
                        !string.IsNullOrWhiteSpace(next.Launch) && !string.IsNullOrWhiteSpace(next.Evidence)),
                RescueStage.Ending => next.Stage == RescueStage.Ended && next.Case == prior!.Case,
                _ => false
            });

        string EventPath(int sequence, string hash) => Path.Combine(Index, $"Rescue-{sequence:D10}-{hash}.json");

        internal void RollbackSwitch(RescueView view)
        {
            var intent=view.Last!;
            var previous=ReadProof<RescueEvent>(EventPath(intent.Sequence-1,intent.Previous),intent.Previous);
            if (!Names.Equals(FileIdentity(Live).Hash, previous.Case.MarkerHash))
                throw new IOException(T("上一轮标记无法核对"));
            Append(view,previous.Case,RescueStage.Scheduled);
        }

        internal void Append(RescueView view, RescueCase item, RescueStage stage, RescueReceipt? receipt = null)
        {
            var next = new RescueEvent((view.Last?.Sequence ?? 0) + 1, view.Token, DateTimeOffset.Now, item, stage,
                receipt?.Launch, receipt?.Evidence, receipt?.Modules, receipt?.Reason,
                receipt?.Gap ?? T("尚未核实启动"));
            if (!Follows(view.Last, next)) throw new IOException(T("救援步骤已变化，请重新检查。"));
            byte[] data = JsonSerializer.SerializeToUtf8Bytes(next);
            if (data.Length > 4 * 1024 * 1024) throw new IOException(T("救援事件过大，无法登记。"));
            if (!LayoutItem(Index,true)) Directory.CreateDirectory(Index);
            NoLink(Index);
            PublishRescue(EventPath(next.Sequence, RescueHash(data)), data);
        }

        (RescueEvent? Last, string Token, List<string> Corrupted) History(HashSet<string>? launches)
        {
            RescueEvent? last = null;
            string token = Start;
            var corrupted = new List<string>();
            if (!LayoutItem(Index,true)) return (last,token,corrupted);
            foreach (string file in Directory.EnumerateFileSystemEntries(Index, "Rescue-*.json").Order(StringComparer.Ordinal))
            {
                try
                {
                    NoLink(file);
                    using var pin = FileAccessBoundary.OpenPinnedForCommit(file);
                    CheckSingle(pin);
                    if (pin.Length > 4 * 1024 * 1024) throw new IOException(T("救援记录过大 ") + file);
                    var hash = FileIdentity(pin).Hash;
                    pin.Position = 0;
                    var entry = JsonSerializer.Deserialize<RescueEvent>(pin);
                    if (entry?.Case is not { } item || item.Id == Guid.Empty || string.IsNullOrEmpty(item.MarkerId) ||
                        file != EventPath(entry.Sequence, hash) ||
                        string.IsNullOrEmpty(item.Source) ||
                        string.IsNullOrEmpty(item.Build) || item.EngineHash is not {Length:64} ||
                        item != (this with { Build=item.Build, EngineHash=item.EngineHash, Schema=item.TrialSchema }).New(item.Id, item.MarkerId,item.Source,item.DetailUntil,item.Attempt,item.Round,item.Policy,item.Proofs,item.Scope,item.PreviousId,item.PreviousHash,item.Tried,item.DisableMask))
                    {
                        corrupted.Add(Path.GetFileName(file));
                        continue;
                    }
                    bool chainOk = entry.Previous == token && Follows(last, entry) &&
                        (entry.Stage != RescueStage.Starting || item.Source == token);
                    if (!chainOk)
                    {
                        if (corrupted.Count == 0)
                        {
                            corrupted.Add(Path.GetFileName(file));
                            continue;
                        }
                        // An earlier historical file was damaged and skipped; resync on valid later entries
                        // so damaged history never bricks directory loading.
                        launches?.Clear();
                    }
                    if (entry.Stage is RescueStage.Starting or RescueStage.Switching) launches?.Clear();
                    if (entry.Launch != null) launches?.Add(entry.Launch);
                    last = entry;
                    token = hash;
                }
                catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException)
                {
                    corrupted.Add(Path.GetFileName(file));
                }
            }
            return (last, token, corrupted);
        }

        internal RescueView Inspect(HashSet<string>? launches = null)
        {
            var (last, token, corrupted) = History(launches);
            var notices = new List<string>();
            if (corrupted.Count > 0)
                notices.Add(T("已跳过 {0} 份损坏的历史救援记录（{1}{2}）", corrupted.Count, string.Join("、", corrupted.Take(3)), (corrupted.Count > 3 ? "…" : "")));
            MarkerState state;
            (string Id,string Hash)? live = null;
            try
            {
                NoLink(Live);
                using var file = OpenReadShared(Live);
                if (file.Length != 361 || (live = FileIdentity(file)).Value.Hash != last?.Case.MarkerHash &&
                    !(last?.Stage==RescueStage.Switching && live.Value.Hash==last.Case.PreviousHash))
                    return new(last, token, MarkerState.Damaged, T("标记格式异常"), string.Join("；", notices));
                state = MarkerState.Valid;
            }
            catch (DirectoryNotFoundException) { state = MarkerState.Missing; }
            catch (FileNotFoundException) { state = MarkerState.Missing; }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException)
            {
                return new(last, token, MarkerState.Unreadable, e.Message, string.Join("；", notices));
            }
            var view = new RescueView(last, token, state, Notice: string.Join("；", notices));
            bool parking=LayoutItem(Parking,false);
            if (parking && last?.Stage!=RescueStage.Switching) return view with {Conflict=T("存在未核对的切换原件")};
            bool ok = live == null;
            if (last != null && last.Stage != RescueStage.Ended)
            {
                var item = last.Case;
                static bool MatchHash((string Id, string Hash)? actual, string expectedHash) =>
                    actual != null && Names.Equals(actual.Value.Hash, expectedHash);
                string baseline = OriginalPath(item);
                bool saved = LayoutItem(baseline, false);
                bool baselineMatches = !saved;
                if (saved)
                {
                    baselineMatches = FileIdentity(baseline).Hash == RescueHash(JsonSerializer.SerializeToUtf8Bytes(item));
                    if (!baselineMatches && item.DisableMask == 0)
                    {
                        // RescueCase gained DisableMask in SR666V4. Existing V3
                        // snapshots omit that property, so validate their parsed
                        // content instead of requiring the new JSON byte layout.
                        try
                        {
                            using var legacy = FileAccessBoundary.OpenReadShared(baseline);
                            var parsed = JsonSerializer.Deserialize<RescueCase>(legacy);
                            baselineMatches = parsed == item;
                        }
                        catch (JsonException) { baselineMatches = false; }
                    }
                }
                if (saved && !baselineMatches)
                    return view with { Conflict = T("救援原件变化") };
                string other = Backup(item.Id, last.Stage == RescueStage.Ending ? "released" : $"stage-{item.Attempt:N}");
                bool moved = LayoutItem(other, false);
                (string Id, string Hash)? otherId = moved ? FileIdentity(other) : null;
                if (last.Stage==RescueStage.Switching) {
                    string prior=PriorPath(item);
                    bool archived=LayoutItem(prior,false);
                    bool priorValid = archived && Names.Equals(FileIdentity(prior).Hash, item.PreviousHash);
                    (string Id, string Hash)? parkId = parking ? FileIdentity(Parking) : null;
                    ok=saved && (archived ? !parking && priorValid && ((MatchHash(live, item.MarkerHash) && !moved) || (MatchHash(live, item.PreviousHash) && moved)) :
                        !parking ? MatchHash(live, item.PreviousHash) && moved : MatchHash(parkId, item.PreviousHash) &&
                        (live==null && moved || MatchHash(live, item.MarkerHash) && !moved)) && (!moved || MatchHash(otherId, item.MarkerHash));
                    if (ok && live != null &&
                        ((MatchHash(live, item.MarkerHash) && live.Value.Id != item.MarkerId) ||
                         (MatchHash(live, item.PreviousHash) && live.Value.Id != item.PreviousId)))
                        notices.Add(T("标记文件身份已随目录迁移变化，已按内容哈希核对"));
                    return ok ? view with { Notice = string.Join("；", notices) } : view with { Conflict=T("切换原件或目标已变化") };
                }
                ok = MatchHash(live, item.MarkerHash) && saved && !moved ||
                    live == null && view.Interrupted && (saved || last.Stage == RescueStage.Starting) &&
                    moved && MatchHash(otherId, item.MarkerHash);
                if (ok && live != null && live.Value.Id != item.MarkerId)
                    notices.Add(T("标记文件身份已随目录迁移变化，已按内容哈希核对"));
            }
            return ok ? view with { Notice = string.Join("；", notices) } : view with { Conflict = T("标记与本次救援不符或缺少原件") };
        }
    }
}
