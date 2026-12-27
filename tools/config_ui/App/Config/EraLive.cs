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
        await ConfirmAsync("放弃尚未保存的修改？",
            "当前修改尚未保存。\n\n继续将放弃这些未保存改动；取消后可按 [903] 备份并保存当前配置。",
            EraDialogTone.Warning, "放弃修改", "返回保存", "⟦ 未保存 ⟧");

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
            LogOp("只读", value.F.Key + " · " + (value.Lock ?? "无效数值"), COrange);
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
        ExternalChangeBadge.Text = count > 0 ? "⟦ 外部变更 · 留草稿 ⟧" : "⟦ 外部变更 ⟧";
        ExternalChangeBadge.Foreground = Ink(p.Accent);
        ExternalChangeText.Foreground = Ink(p.BodyFg);
        ExternalMergeBtn.Background = Ink(sb ? "#222832" : ov ? "#341612" : tokyo ? "#142B34" : "#143038");
        ExternalMergeBtn.Foreground = Ink(p.Accent);
        ExternalDismissBtn.Foreground = Ink(sb ? "#9096A2" : ov ? "#C49090" : tokyo ? "#8FA0CC" : "#94A8B2");

        ExternalChangeText.Text = count > 0
            ? $"磁盘配置已更新（{session.ExternalChangeSummary}），已保留 {count} 项未保存草稿，仍可继续编辑或点右侧合并。"
            : $"磁盘配置已更新（{session.ExternalChangeSummary}），可点右侧重读最新配置。";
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
            LogOp("同步", $"检测到磁盘配置变更（{filesText}），已自动刷新", "#70C8C8");
            ShowCmdEcho($"[外部同步] 磁盘配置已更新（{filesText}），已自动刷新当前展示。", "#70C8C8");
            return;
        }

        if (outcome.Status == ExternalConfigSyncStatus.PendingMerge)
        {
            SyncExternalChangeBanner();
            if (outcome.IsNewNotification)
            {
                string filesText = string.Join("、", outcome.ChangedFiles);
                LogOp("外部变更", $"磁盘配置已更新（{filesText}），已保留未保存草稿，可点顶部「重读并保留草稿」合并", COrange);
                ShowCmdEcho($"[外部变更] {filesText} 已在磁盘更新，已保留草稿；可点顶部「重读并保留草稿」。", COrange);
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
            await ShowNoticeAsync("重读磁盘配置失败", outcome.Error ?? "无法读取磁盘最新配置。", EraDialogTone.Warning);
            return;
        }

        var conflicts = outcome.Conflicts ?? [];
        if (conflicts.Count > 0)
        {
            string summary = "以下改动与磁盘最新配置冲突，重读后将采用磁盘值：\n" + string.Join("\n", conflicts);
            if (!await ConfirmAsync("合并外部磁盘变更", summary, EraDialogTone.Warning,
                "重读并保留无冲突改动", "保留原草稿", "⟦ 外部变更 ⟧"))
                return;
        }

        int kept = outcome.FreshDraft.Changes.Count();
        BindDraft(outcome.FreshDraft, outcome.Rescue?.Locked == true);
        rescueState = outcome.Rescue;
        session.ApplyTrialPreview(outcome.Trial);
        Refresh();
        string msg = conflicts.Count == 0
            ? $"已重读磁盘配置，并保留全部 {kept} 项未保存草稿"
            : $"已重读磁盘配置，保留 {kept} 项无冲突草稿（跳过 {conflicts.Count} 项冲突）";
        LogOp("合并", msg, CGreen);
        ShowCmdEcho("[合并完成] " + msg, CGreen);
    }

    async Task ReloadLiveConflictAsync(string error)
    {
        var outcome = await workspace.ReopenWithExternalChangesAsync(allowInsideSave: true);
        if (stopped || !outcome.Executed || outcome.Stale) return;
        if (outcome.Error != null || outcome.FreshDraft == null)
        {
            await ShowNoticeAsync("保存冲突", error + "\n\n重读失败：" + outcome.Error, EraDialogTone.Warning);
            return;
        }
        var conflicts = outcome.Conflicts ?? [];
        string summary = conflicts.Count == 0
            ? "所有未保存草稿均与磁盘新改动无冲突，可全部保留。"
            : "以下冲突项无法保留：\n" + string.Join("\n", conflicts);
        if (!await ConfirmAsync("配置已被外部修改", error + "\n\n" + summary, EraDialogTone.Warning,
            "重读并保留无冲突改动", "保留原草稿", "⟦ 保存冲突 ⟧")) return;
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
            session.EngineNotice = outcome.Message ?? "当前引擎已撤回：仍可编辑并保存个人 INI，恢复引擎后生效。";
            SetPluginDetected(true);
            LogOp("读取", "引擎已撤回 · 个人 INI 仍可编辑保存，恢复引擎后生效", COrange, outcome.LayoutDescription);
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
                ? $"配置已载入（{session.EngineNotice}）"
                : $"游戏配置已载入 · {outcome.LockedCount} 项只读 · [903] 保存";
            LogOp("读取", note, string.IsNullOrEmpty(session.EngineNotice) ? CGreen : COrange,
                outcome.Bin + "\n" + outcome.LayoutDescription);
            return;
        }
        if (outcome.Status == LiveLoadStatus.Failed)
        {
            BindDraft(new Draft());
            SetPluginDetected(false, outcome.Message);
            LogOp("未接入", outcome.Message ?? "未能读取目录", COrange);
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
        if (ConfigLocked) { DenyEdit(null, "恢复默认配置"); return; }
        bool pushedBulk = ClearAllBulkPausedForDefaults();
        int changed = draft.RestoreDefaults();
        if (changed == 0 && pushedBulk) RollbackLastBulkPausedHistory();
        if (changed > 0) PlayScreenSweep("rewind");
        int skipped = draft.Values.Values.Count(v => !v.Available || !v.F.CanWriteRaw(v.F.Default));
        string message = changed == 0 ? "可编辑项已是默认值" : $"已恢复 {changed} 项默认值";
        if (skipped > 0) message += $" · 跳过 {skipped} 项只读设置";
        string hint = Live
            ? (OverrideLocked ? "当前处于 [666] 救援模式：按 [903] 保存后写入个人 INI，将于解除救援后生效。" : "按 [901] 可整组撤销，按 [903] 保存后才会写入当前配置。")
            : "仅预览，不写入游戏。";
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
            LogOp("只读", "请先定位游戏目录或配置副本。", COrange);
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
                        if (!await ConfirmAsync("创建 " + name + "？", location.Relative +
                            "\n将使用工具内嵌默认值。无法恢复丢失的个人值。", EraDialogTone.Warning, "创建", "跳过", "⟦ 新建配置 ⟧")) continue;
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
                    LogOp("保存", created ? "已创建所选默认配置" : "没有待保存的修改。", CGray);
                    return;
                }
                if (!await ConfirmSaveAsync(plan, changes)) return;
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
                        await ShowNoticeAsync("副本已保存，重读失败", saved + "\n" + error.Message, EraDialogTone.Warning);
                        return;
                    }
                    LogOp("保存", "副本已保存", CGreen, saved);
                    PlayScreenSweep("green");
                    ShowCmdEcho($"[副本已保存] {source.Root}（自动备份已生成）", CGreen);
                    SetInfo("副本已保存", source.Root, "配置改动已写入独立副本目录，原文件已自动备份。", "备份目录：" + saved);
                    return;
                }
                string[] restartItems = changes.Where(c => c.F.Reload == "重启").Select(c => ChildLabel(c)).Distinct().ToArray();
                string restartNote = restartItems.Length > 0
                    ? $"（其中 {string.Join("、", restartItems)} 需重启游戏生效，其余当场生效）"
                    : "";
                bool seen = seenRescueGame;
                bool running;
                string backup;
                try
                {
                    (running, backup) = await Task.Run(() =>
                    {
                        string diff = "";
                        bool isRunning = host.GetRescuePhase(seen) == GamePhase.Running;
                        string bak = host.ApplyConfig(plan, text => diff = text) + "\n" + diff;
                        return (isRunning, bak);
                    });
                }
                catch (SaveStore.Conflict conflict)
                {
                    if (!stopped && lease.IsCurrent)
                        await ReloadLiveConflictAsync(conflict.Message);
                    return;
                }
                if (!lease.IsCurrent) return;
                PersistBulkPausedForTarget(plan.Root);
                await LoadLiveAsync(plan.Root);
                if (!lease.IsCurrent) return;
                LogOp("保存", "游戏配置已保存 · 当场生效" + restartNote, CGreen, backup);
                PlayScreenSweep("green");
                string rescueSaveNote = OverrideLocked
                    ? "\n▲ 当前处于 [666] 救援模式：个人 INI 改动已写入磁盘，将在解除救援后生效。"
                    : "";
                string engineNoticeNote = !string.IsNullOrEmpty(session.EngineNotice)
                    ? "\nℹ " + session.EngineNotice
                    : "";
                string planNoticeNote = !string.IsNullOrWhiteSpace(plan.Notice)
                    ? "\n" + plan.Notice
                    : "";
                string saveHeadline = running
                    ? (restartItems.Length > 0
                        ? $"[保存完成] 已写入磁盘 · 除 {string.Join("、", restartItems)} 需重启外，其余当场热重载生效"
                        : "[保存完成] 已写入磁盘 · 游戏运行中将当场热重载生效（未开自动重载请按 Ctrl+F9）")
                    : (restartItems.Length > 0
                        ? $"[保存完成] 已写入磁盘 · {string.Join("、", restartItems)} 需重启生效，其余支持热重载"
                        : "[保存完成] 已写入磁盘 · 原文件已自动备份");
                ShowCmdEcho(saveHeadline, CGreen);
                SetInfo("保存完成", "已自动备份并写入游戏目录",
                    saveHeadline + rescueSaveNote + engineNoticeNote + planNoticeNote,
                    "原文件自动备份目录：" + backup);
            }
            catch (Exception ex)
            {
                if (!stopped)
                    await ShowNoticeAsync("保存失败，请核对磁盘状态", ex.Message, EraDialogTone.Danger, "我知道了", "⟦ 写入失败 ⟧");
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
            coordinator.FireAndForget(() => ShowNoticeAsync("未能确认覆盖状态", ex.Message, EraDialogTone.Danger, "我知道了", "⟦ 覆盖异常 ⟧"));
            return false;
        }
    }
}
