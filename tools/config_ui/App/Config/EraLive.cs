using System.IO;
using System.Windows;

public partial class EraWindow
{
    bool Live => session.Live;
    bool allowClose;
    bool handoffClosing;
    bool confirmingClose;
    bool savingLive => coordinator.IsWriteActive(WriteOperationKind.SaveConfig);

    internal void BeginHandoffClose()
    {
        allowClose = true;
        handoffClosing = true;
        try
        {
            Close();
        }
        finally
        {
            if (!stopped)
            {
                handoffClosing = false;
                allowClose = false;
            }
        }
    }

    async Task<bool> AllowDiscardAsync() => !Live || !draft.Changes.Any() ||
        await ConfirmAsync(T("放弃尚未保存的修改？"),
            T("当前修改尚未保存。\n\n继续将放弃这些未保存改动；取消后可按 [903] 备份并保存当前配置。"),
            EraDialogTone.Warning, T("放弃修改"), T("返回保存"), T("⟦ 未保存 ⟧"));

    async Task ConfirmCloseAsync()
    {
        if (confirmingClose) return;
        if (DialogOverlay.IsVisible) CloseDialog(false);
        confirmingClose = true;
        try
        {
            if (!await AllowDiscardAsync()) return;
            allowClose = true;
            Close();
        }
        finally
        {
            confirmingClose = false;
        }
    }

    bool TryChange(Value value, decimal n)
    {
        if (value.Append && value.CanAppend && value.F.CanWriteRaw(n))
        {
            if (n == 1 && (value.Current != n || !value.Append)) ClearBulkPausedForEdit([value]);
            draft.Set(value, n, true);
            return true;
        }
        if (!value.Available || !value.F.CanWriteRaw(n))
        {
            LogOp(T("只读"), value.F.Key + " · " + (value.Lock ?? T("无效数值")), COrange);
            return false;
        }
        if (n == 1 && (value.Current != n || (value.CanAppend && !value.Append))) ClearBulkPausedForEdit([value]);
        draft.Set(value, n, value.CanAppend);
        return true;
    }

    void BindDraft(Draft next, bool rescue = false)
    {
        CloseEditor();
        session.BindDraft(next, rescue);
        rows.Clear();
        activeRow = null;
        selectedGroup = null;
        selectedRowIds.Clear();
        lastSelectedRowId = null;
        lastView = null;
        displayed.Clear();
        BuildCatalog();
        LoadBulkPausedForCurrentTarget();
        if (host.EnableLiveDiskWorkflow && session.Live)
            configWatcher.Watch(next);
        else
            configWatcher.Stop();
        SyncExternalChangeBanner();
    }

    void SyncExternalChangeBanner()
    {
        if (ExternalChangeBanner == null) return;
        bool show = session.Live && session.ShouldShowExternalChangeBanner;
        ExternalChangeBanner.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
        if (!show) return;

        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool tokyo = DetailTokyoFrame;
        int count = draft.Changes.Count();
        var p = AdvisoryPalette(count > 0 ? AdvisoryKind.Draft : AdvisoryKind.Copy);

        ExternalChangeBanner.Background = Ink(p.Bg);
        ExternalChangeBanner.BorderBrush = Ink(p.Accent);
        ExternalChangePill.Background = Ink(p.PillBg);
        ExternalChangePill.BorderBrush = Ink(p.Border);
        ExternalChangeBadge.Text = count > 0 ? T("⟦ 外部变更 · 留草稿 ⟧") : T("⟦ 外部变更 ⟧");
        ExternalChangeBadge.Foreground = Ink(p.Accent);
        ExternalChangeText.Foreground = Ink(p.BodyFg);
        ExternalMergeBtn.Background = Ink(sb ? "#222832" : ov ? "#341612" : tokyo ? "#142B34" : "#143038");
        ExternalMergeBtn.Foreground = Ink(p.Accent);
        ExternalDismissBtn.Foreground = Ink(sb ? "#9096A2" : ov ? "#C49090" : tokyo ? "#8FA0CC" : "#94A8B2");

        ExternalChangeText.Text = count > 0
            ? T("磁盘配置已更新（{0}），已保留 {1} 项未保存草稿，仍可继续编辑或点右侧合并。", session.ExternalChangeSummary, count)
            : T("磁盘配置已更新（{0}），可点右侧重读最新配置。", session.ExternalChangeSummary);
    }

    async Task SyncExternalConfigChangesAsync()
    {
        if (stopped || !host.EnableLiveDiskWorkflow || DialogOverlay.IsVisible || coordinator.HasActiveWrite) return;
        var outcome = await workspace.CheckExternalConfigChangesAsync();
        if (stopped || outcome.Status is ExternalConfigSyncStatus.Skipped or ExternalConfigSyncStatus.Stale or ExternalConfigSyncStatus.Failed)
            return;

        if (outcome.Status == ExternalConfigSyncStatus.Unchanged)
        {
            SyncExternalChangeBanner();
            return;
        }

        if (outcome.Status == ExternalConfigSyncStatus.AutoReloaded)
        {
            string filesText = string.Join("、", outcome.ChangedFiles);
            if (outcome.ReloadOutcome != null)
            {
                ApplyLiveLoadUi(outcome.ReloadOutcome);
            }
            else if (outcome.ReloadedCopyDraft != null)
            {
                BindDraft(outcome.ReloadedCopyDraft, outcome.ReloadedCopyRescue?.Locked == true);
                rescueState = outcome.ReloadedCopyRescue;
                session.ApplyTrialPreview(outcome.ReloadedCopyTrial);
                SetPluginDetected(true);
            }
            Refresh();
            LogOp(T("同步"), T("检测到磁盘配置变更（{0}），已自动刷新", filesText), "#70C8C8");
            ShowCmdEcho(T("[外部同步] 磁盘配置已更新（{0}），已自动刷新当前展示。", filesText), "#70C8C8");
            return;
        }

        if (outcome.Status == ExternalConfigSyncStatus.PendingMerge)
        {
            SyncExternalChangeBanner();
            if (outcome.IsNewNotification)
            {
                string filesText = string.Join("、", outcome.ChangedFiles);
                LogOp(T("外部变更"), T("磁盘配置已更新（{0}），已保留未保存草稿，可点顶部「重读并保留草稿」合并", filesText), COrange);
                ShowCmdEcho(T("[外部变更] {0} 已在磁盘更新，已保留草稿；可点顶部「重读并保留草稿」。", filesText), COrange);
            }
        }
    }

    async Task MergeExternalConfigChangesAsync()
    {
        if (stopped || DialogOverlay.IsVisible || coordinator.HasActiveWrite || !Live || draft.Version == null) return;
        var outcome = await workspace.ReopenWithExternalChangesAsync();
        if (stopped || !outcome.Executed || outcome.Stale) return;
        if (outcome.Error != null || outcome.FreshDraft == null)
        {
            await ShowNoticeAsync(T("重读磁盘配置失败"), outcome.Error ?? T("无法读取磁盘最新配置。"), EraDialogTone.Warning);
            return;
        }

        var conflicts = outcome.Conflicts ?? [];
        if (conflicts.Count > 0)
        {
            string summary = T("以下改动与磁盘最新配置冲突，重读后将采用磁盘值：\n") + string.Join("\n", conflicts);
            if (!await ConfirmAsync(T("合并外部磁盘变更"), summary, EraDialogTone.Warning,
                T("重读并保留无冲突改动"), T("保留原草稿"), T("⟦ 外部变更 ⟧")))
                return;
        }

        int kept = outcome.FreshDraft.Changes.Count();
        BindDraft(outcome.FreshDraft, outcome.Rescue?.Locked == true);
        rescueState = outcome.Rescue;
        session.ApplyTrialPreview(outcome.Trial);
        Refresh();
        string msg = conflicts.Count == 0
            ? T("已重读磁盘配置，并保留全部 {0} 项未保存草稿", kept)
            : T("已重读磁盘配置，保留 {0} 项无冲突草稿（跳过 {1} 项冲突）", kept, conflicts.Count);
        LogOp(T("合并"), msg, CGreen);
        ShowCmdEcho(T("[合并完成] ") + msg, CGreen);
    }

    async Task ReloadLiveConflictAsync(string error)
    {
        var outcome = await workspace.ReopenWithExternalChangesAsync(allowInsideSave: true);
        if (stopped || !outcome.Executed || outcome.Stale) return;
        if (outcome.Error != null || outcome.FreshDraft == null)
        {
            await ShowNoticeAsync(T("保存冲突"), error + T("\n\n重读失败：") + outcome.Error, EraDialogTone.Warning);
            return;
        }
        var conflicts = outcome.Conflicts ?? [];
        string summary = conflicts.Count == 0
            ? T("所有未保存草稿均与磁盘新改动无冲突，可全部保留。")
            : T("以下冲突项无法保留：\n") + string.Join("\n", conflicts);
        if (!await ConfirmAsync(T("配置已被外部修改"), error + "\n\n" + summary, EraDialogTone.Warning,
            T("重读并保留无冲突改动"), T("保留原草稿"), T("⟦ 保存冲突 ⟧"))) return;
        BindDraft(outcome.FreshDraft, outcome.Rescue?.Locked == true);
        rescueState = outcome.Rescue;
        session.ApplyTrialPreview(outcome.Trial);
        Refresh();
    }

    void ApplyLiveLoadUi(LiveLoadOutcome outcome)
    {
        if (outcome.Status == LiveLoadStatus.Withdrawn && outcome.Draft != null)
        {
            BindDraft(outcome.Draft);
            session.EngineNotice = outcome.Message ?? T("当前引擎已撤回：仍可编辑并保存个人 INI，恢复引擎后生效。");
            SetPluginDetected(true);
            LogOp(T("读取"), T("引擎已撤回 · 个人 INI 仍可编辑保存，恢复引擎后生效"), COrange, outcome.LayoutDescription);
            return;
        }
        if (outcome.Status == LiveLoadStatus.Loaded && outcome.Draft != null)
        {
            BindDraft(outcome.Draft, outcome.Rescue?.Locked == true);
            rescueState = outcome.Rescue;
            session.ApplyTrialPreview(outcome.Trial);
            session.EngineNotice = outcome.Draft.Version?.VersionNotice;
            SetPluginDetected(true);
            string note = !string.IsNullOrEmpty(session.EngineNotice)
                ? T("配置已载入（{0}）", session.EngineNotice)
                : T("游戏配置已载入 · {0} 项只读 · [903] 保存", outcome.LockedCount);
            LogOp(T("读取"), note, string.IsNullOrEmpty(session.EngineNotice) ? CGreen : COrange,
                outcome.Bin + "\n" + outcome.LayoutDescription);
            return;
        }
        if (outcome.Status == LiveLoadStatus.Failed)
        {
            BindDraft(new Draft());
            SetPluginDetected(false, outcome.Message);
            LogOp(T("未接入"), outcome.Message ?? T("未能读取目录"), COrange);
        }
    }

    void LoadLive(string? bin)
    {
        var outcome = workspace.LoadLiveSync(bin);
        if (outcome.Status is LiveLoadStatus.Skipped or LiveLoadStatus.Stale) return;
        ApplyLiveLoadUi(outcome);
    }

    async Task LoadLiveAsync(string? bin)
    {
        var outcome = await workspace.LoadLiveAsync(bin);
        if (stopped || outcome.Status is LiveLoadStatus.Skipped or LiveLoadStatus.Stale) return;
        ApplyLiveLoadUi(outcome);
    }

    string ModuleState(string key) => session.ModuleState(key);

    void DoDefaults()
    {
        if (ConfigLocked) { DenyEdit(null, T("恢复默认配置")); return; }
        bool pushedBulk = ClearAllBulkPausedForDefaults();
        int changed = draft.RestoreDefaults();
        if (changed == 0 && pushedBulk) RollbackLastBulkPausedHistory();
        if (changed > 0) PlayScreenSweep("rewind");
        int skipped = draft.Values.Values.Count(v => !v.Available || !v.F.CanWriteRaw(v.F.Default));
        string message = changed == 0 ? T("可编辑项已是默认值") : T("已恢复 {0} 项默认值", changed);
        if (skipped > 0) message += T(" · 跳过 {0} 项只读设置", skipped);
        string hint = Live
            ? (OverrideLocked ? T("当前处于 [666] 救援模式：按 [903] 保存后写入个人 INI，将于解除救援后生效。") : T("按 [901] 可整组撤销，按 [903] 保存后才会写入当前配置。"))
            : T("仅预览，不写入游戏。");
        LogOp("默认", message, CGold, hint);
        Refresh();
        ShowCmdEcho(message + " · " + hint, CGold);
    }

    void SaveLive() => coordinator.FireAndForget(SaveLiveAsync);

    async Task SaveLiveAsync()
    {
        if (DialogOverlay.IsVisible || coordinator.HasActiveWrite) return;
        if (ConfigLocked || !Live || draft.Version == null)
        {
            LogOp(T("只读"), T("请先定位游戏目录或配置副本。"), COrange);
            return;
        }
        if (!coordinator.TryBeginWrite(WriteOperationKind.SaveConfig, out var lease) || lease == null) return;
        using (lease)
        {
            try
            {
                var plan = SavePlan.Create(draft);
                var changes = draft.Changes.ToArray();
                if (plan.Files.Length == 0)
                {
                    var preview = draft.Version.Layout;
                    bool created = false;
                    foreach (var (name, location) in preview.Ini)
                    {
                        if (location.Copies.Length != 0 || PluginTools.LayoutItem(Path.Combine(plan.Root, location.Relative), false)) continue;
                        if (!await ConfirmAsync(T("创建 ") + name + "？", location.Relative +
                            T("\n将使用工具内嵌默认值。无法恢复丢失的个人值。"), EraDialogTone.Warning, T("创建"), T("跳过"), T("⟦ 新建配置 ⟧"))) continue;
                        var activeCopy = copy;
                        await Task.Run(() => (activeCopy?.Store() ?? new SaveStore(plan.Root)).CreateDefault(preview, name));
                        created = true;
                    }
                    if (created)
                    {
                        if (copy != null)
                        {
                            var activeCopy = copy;
                            var reloaded = await Task.Run(() => activeCopy.Read());
                            if (lease.IsCurrent && copy == activeCopy) { BindDraft(reloaded); Refresh(); }
                        }
                        else
                        {
                            await LoadLiveAsync(plan.Root);
                            if (lease.IsCurrent) Refresh();
                        }
                    }
                    LogOp(T("保存"), created ? T("已创建所选默认配置") : T("没有待保存的修改。"), CGray);
                    return;
                }
                SaveEffectReport? preConfirmEffect = null;
                if (copy == null)
                {
                    bool seenBefore = seenRescueGame;
                    var (preRunning, preLiveStatus) = await Task.Run(() =>
                    {
                        bool isRunning = host.GetRescuePhase(seenBefore) == GamePhase.Running;
                        var status = isRunning && !OverrideLocked && string.IsNullOrEmpty(session.EngineNotice)
                            ? host.QueryLiveStatus(plan.Root)
                            : null;
                        return (isRunning, status);
                    });
                    if (!lease.IsCurrent) return;
                    preConfirmEffect = LiveReloadFeedback.EvaluateDraftSave(
                        draft, changes, preRunning, OverrideLocked, session.EngineNotice, preLiveStatus, ChildLabel);
                }
                if (!await ConfirmSaveAsync(plan, changes, preConfirmEffect)) return;
                if (copy is { } source)
                {
                    string saved;
                    try { saved = await Task.Run(() => source.Save(plan)); }
                    catch (SaveStore.Conflict conflict)
                    {
                        await ReloadConflictAsync(source, conflict.Message);
                        return;
                    }
                    PersistBulkPausedForTarget(source.Root);
                    try
                    {
                        var reloaded = await Task.Run(() => source.Read());
                        if (!lease.IsCurrent || copy != source) return;
                        BindDraft(reloaded);
                        Refresh();
                    }
                    catch (Exception error)
                    {
                        await ShowNoticeAsync(T("副本已保存，重读失败"), saved + "\n" + error.Message, EraDialogTone.Warning);
                        return;
                    }
                    LogOp(T("保存"), T("副本已保存"), CGreen, saved);
                    PlayScreenSweep("green");
                    ShowCmdEcho(T("[副本已保存] {0}（自动备份已生成）", source.Root), CGreen);
                    SetInfo(T("副本已保存"), source.Root, T("配置改动已写入独立副本目录，原文件已自动备份。"), T("备份目录：") + saved);
                    return;
                }
                bool seen = seenRescueGame;
                bool running;
                EngineIpcResponse? liveStatus;
                string backup;
                try
                {
                    (running, liveStatus, backup) = await Task.Run(() =>
                    {
                        string diff = "";
                        bool isRunning = host.GetRescuePhase(seen) == GamePhase.Running;
                        var status = isRunning && !OverrideLocked && string.IsNullOrEmpty(session.EngineNotice)
                            ? host.QueryLiveStatus(plan.Root)
                            : null;
                        string bak = host.ApplyConfig(plan, text => diff = text) + "\n" + diff;
                        return (isRunning, status, bak);
                    });
                }
                catch (SaveStore.Conflict conflict)
                {
                    if (!stopped && lease.IsCurrent)
                        await ReloadLiveConflictAsync(conflict.Message);
                    return;
                }
                if (!lease.IsCurrent) return;
                var saveEffect = LiveReloadFeedback.EvaluateDraftSave(
                    draft, changes, running, OverrideLocked, session.EngineNotice, liveStatus, ChildLabel);
                PersistBulkPausedForTarget(plan.Root);
                await LoadLiveAsync(plan.Root);
                if (!lease.IsCurrent) return;
                bool needsManualAttention = saveEffect.Tone is SaveEffectTone.ManualRequired or SaveEffectTone.PartialManual;
                string feedbackColor = needsManualAttention ? COrange : CGreen;
                LogOp(T("保存"), saveEffect.OpLogSummary, feedbackColor,
                    string.IsNullOrWhiteSpace(saveEffect.ExtraHint) ? backup : saveEffect.ExtraHint + "\n" + backup);
                PlayScreenSweep(needsManualAttention ? "amber" : "green");
                string planNoticeNote = !string.IsNullOrWhiteSpace(plan.Notice)
                    ? "\n" + plan.Notice
                    : "";
                string extraHintNote = !string.IsNullOrWhiteSpace(saveEffect.ExtraHint)
                    ? "\n▲ " + saveEffect.ExtraHint
                    : "";
                ShowCmdEcho(saveEffect.SaveHeadline, feedbackColor);
                SetInfo(T("保存完成"), T("已自动备份并写入游戏目录"),
                    saveEffect.SaveHeadline + extraHintNote + planNoticeNote,
                    T("原文件自动备份目录：") + backup);
            }
            catch (Exception ex)
            {
                if (!stopped)
                    await ShowNoticeAsync(T("保存失败，请核对磁盘状态"), ex.Message, EraDialogTone.Danger, T("我知道了"), T("⟦ 写入失败 ⟧"));
            }
        }
    }

    bool PersistRed()
    {
        if (host.UseInMemoryFallback) return true;
        if (!Live || draft.Version == null) return false;
        try
        {
            if (rescueState == null) return false;
            bool ending = rescueState.Release;
            host.ChangeOverride(draft.Version.DirectoryPath, ending, draft.Version.Layout, rescueState.Token,
                sceneId, exitToken, RedDetail.IsVisible && RedDetail.IsChecked == true,
                copy, allowRunning: true);
            return true;
        }
        catch (Exception ex)
        {
            rescueState = host.InspectRescue(draft.Version.DirectoryPath, copy);
            forceDefaultOverride = rescueState.Locked;
            Refresh();
            RefreshRescue();
            coordinator.FireAndForget(() => ShowNoticeAsync(T("未能确认覆盖状态"), ex.Message, EraDialogTone.Danger, T("我知道了"), T("⟦ 覆盖异常 ⟧")));
            return false;
        }
    }
}
