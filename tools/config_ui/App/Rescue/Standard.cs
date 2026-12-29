using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;

public partial class EraWindow
{
    UIElement? rescueOrigin;
    bool rescueOpenedByMouse;
    bool rescueClosedByMouse;
    bool suppressRedBringIntoView;
    RescueView? rescueState { get => session.RescueState; set => session.RescueState = value; }
    bool seenRescueGame { get => session.SeenRescueGame; set => session.SeenRescueGame = value; }
    bool savingScene => coordinator.IsWriteActive(WriteOperationKind.RescueScenePreserve);
    bool needScene;
    string sceneError = "";
    int scenePage => coordinator.CurrentScopeGeneration(ReadDomain.Rescue);
    Guid sceneId { get => session.SceneId; set => session.SceneId = value; }

    void EndScene() => coordinator.FireAndForget(EndSceneAsync);

    async Task EndSceneAsync()
    {
        if (coordinator.HasActiveWrite || !Live || draft.Version == null || rescueState == null) return;
        string bin = draft.Version.DirectoryPath, token = rescueState.Token;
        var expected = sceneId;
        var activeCopy = copy;
        try
        {
            if (host.UseInMemoryFallback) host.EndPreservation(bin, token, expected, activeCopy);
            else await RescueWork(T("结束当前现场保全"), true, _ => Task.Run(() => { host.EndPreservation(bin, token, expected, activeCopy); return true; }));
            if (stopped || !RedOverlay.IsVisible || copy != activeCopy || draft.Version?.DirectoryPath != bin) return;
            RedDetail.IsChecked = false;
            sceneError = "";
            if (host.UseInMemoryFallback) RefreshRescue();
            else await LoadRescuePage(bin);
        }
        catch (Exception ex) { if (!stopped) RedModalLead.Text += T("\n结束保全失败 · ") + ex.Message; }
    }

    void ExportSceneGaps() => coordinator.FireAndForget(ExportSceneGapsAsync);

    async Task ExportSceneGapsAsync()
    {
        if (coordinator.HasActiveWrite || !Live || draft.Version == null || rescueState == null) return;
        string bin = draft.Version.DirectoryPath, token = rescueState.Token, detail = RedModalLead.Text;
        var activeCopy = copy;
        try
        {
            var file = host.UseInMemoryFallback
                ? host.ExportGaps(bin, token, detail, activeCopy)
                : await RescueWork(T("导出缺项报告"), false, _ => Task.Run(() => host.ExportGaps(bin, token, detail, activeCopy)));
            if (!stopped)
            {
                RedModalLead.Text += T("\n已保存至 Diagnostics\\") + file;
                string savedPath = "Diagnostics\\" + file;
                try { savedPath = System.IO.Path.Combine(bin, PluginTools.ResolveLayout(bin, activeCopy).Diagnostics, file); }
                catch (Exception) { }
                RecordLocalSave(T("缺项报告"), T("救援缺项报告已导出"), savedPath, CBlue);
            }
        }
        catch (Exception ex) { if (!stopped) RedModalLead.Text += T("\n保存报告失败 · ") + ex.Message; }
    }

    void SaveScene() => coordinator.FireAndForget(SaveSceneAsync);

    async Task SaveSceneAsync()
    {
        if (coordinator.HasActiveWrite || draft.Version == null || rescueState == null || requesting) return;
        string bin = draft.Version.DirectoryPath, token = rescueState.Token;
        bool wasLocked = rescueState.Locked;
        var activeCopy = copy;
        var expected = wasLocked ? Guid.Empty : sceneId;
        sceneError = "";
        try
        {
            var pending = RescueWork(T("保全现场与核对抓拍"), true,
                _ => Task.Run(() => host.PreserveScene(bin, token, expected, activeCopy, allowRunning: true)),
                WriteOperationKind.RescueScenePreserve);
            RefreshRescue();
            await pending;
        }
        catch (Exception ex) { sceneError = T("保全未完成 · ") + ex.Message; }
        if (!stopped && RedOverlay.IsVisible && copy == activeCopy && draft.Version?.DirectoryPath == bin &&
            rescueState?.Token == token)
        {
            RefreshRescue();
            if (sceneError.Length > 0)
            {
                RedReport.Text = sceneError;
                RedReport.Visibility = Visibility.Visible;
                RedBody.ScrollToTop();
                LogOp(T("救援"), sceneError, CRed);
                ShowCmdEcho(sceneError, CRed);
            }
            else
            {
                string doneText = wasLocked
                    ? T("已在救援中保存当前新现场快照，可继续导出反馈包或切换模式。")
                    : (activeCopy != null
                        ? T("副本现场已保存 · 可继续点击 [1] 确认启用救援（仅作用于当前副本）")
                        : T("现场已保存 · 可继续点击 [1] 确认启用救援"));
                if (wasLocked) RescueResult(doneText);
                LogOp(T("救援"), doneText, CGold);
                ShowCmdEcho(doneText, CGold);
                if (!wasLocked && RedConfirmBtn.IsVisible)
                {
                    RedConfirmBtn.BringIntoView();
                    RedConfirmBtn.Focus();
                }
            }
        }
    }
    string? exitToken;
    bool forceClearRescue;

    void SwitchRescue() => coordinator.FireAndForget(SwitchRescueAsync);

    async Task SwitchRescueAsync()
    {
        if (coordinator.HasActiveWrite || !RedOverlay.IsVisible || draft.Version == null || rescueState == null || RescueHardBlock() != "") return;
        var choice = RedMode.SelectedItem as PluginTools.ModeOption;
        if (!rescueState.Interrupted && choice == null) { RedModalLead.Text = T("请先选择要切换的救援模式。"); return; }
        string bin = draft.Version.DirectoryPath;
        var activeCopy = copy;
        try
        {
            string token = rescueState.Token;
            var sync = await RescueWork(T("核对并切换救援模式"), true, _ => Task.Run(() => {
                host.SwitchMode(bin, token, choice, activeCopy, allowRunning: true);
                return host.TrySyncLiveRescue(bin, activeCopy);
            }));
            sceneError = sync is { Attempted: true, Confirmed: false, Note.Length: > 0 } ? sync.Note : "";
            if (sync is { Attempted: true, Note.Length: > 0 })
                LogOp(T("救援"), T("切换救援模式 · ") + sync.Note, sync.Confirmed ? CGreen : COrange);
        }
        catch (Exception e) { sceneError = T("切换未确认 · ") + e.Message; }
        await LoadRescuePage(bin);
    }

    string RescueStatus => session.RescueStatusSummary(workspace.AllowInMemoryFallback);

    string RescueHardBlock(RescuePageSnapshot? page = null)
    {
        if (draft.Version?.Layout.State == "Withdrawn") return T("已撤回，配置只读。请在设置页恢复引擎。");
        if (StandbyLocked) return T("未识别配套插件（{0}）。请在设置终端核对目录或运行环境诊断。", pluginMissingReason);
        if (savingLive || settingsBusy) return T("请等待当前操作结束。");
        if (host.UseInMemoryFallback) return "";
        if (!Live || draft.Version == null) return T("仅供预览。请先在设置终端选择游戏目录或独立副本。");
        var current = page?.View ?? host.InspectRescue(draft.Version.DirectoryPath, copy);
        if (current.Conflict != "") return current.Report;
        if (current != rescueState) return T("救援记录已变化，请重新读取目录后核对。") + current.Report;
        var phase = EditingCopy ? GamePhase.BeforeLaunch : page?.Phase ?? host.GetRescuePhase(seenRescueGame);
        if (!EditingCopy) seenRescueGame |= phase == GamePhase.Running;
        var action = current.Interrupted ? RescueAction.Resume :
            current.Release ? RescueAction.Release : RescueAction.Schedule;
        return current.Allows(action, phase) ? "" : T("当前救援阶段暂不支持该操作，请重新读取核对。");
    }

    List<StatusAdvisory> RescueAdvisories(RescuePageSnapshot? page = null)
    {
        var list = new List<StatusAdvisory>();
        if (EditingCopy)
            list.Add(new StatusAdvisory(
                AdvisoryKind.Copy,
                T("⟦ 仅作用于副本 ⟧"),
                T("◇ 独立副本环境 · 可继续操作"),
                T("所有救援查看、保存现场与切换写入仅作用于当前副本目录，不会改动真实游戏。")));
        else if (host.EnableLiveDiskWorkflow)
        {
            var phase = page?.Phase ?? host.GetRescuePhase(seenRescueGame);
            seenRescueGame |= phase == GamePhase.Running;
            if (phase == GamePhase.Running)
                list.Add(new StatusAdvisory(
                    AdvisoryKind.Running,
                    T("⟦ 当场热重载 ⟧"),
                    T("⚡ 检测到游戏正在运行 · 可继续操作"),
                    T("安排、切换或解除救援将当场热重载生效，无需退出游戏。")));
            else if (phase == GamePhase.Unknown)
                list.Add(new StatusAdvisory(
                    AdvisoryKind.Running,
                    T("⟦ 支持热重载 ⟧"),
                    T("⚡ 未能确认游戏进程状态 · 可继续操作"),
                    T("可直接执行救援操作；若游戏正在运行，变更支持当场热重载生效。")));
        }
        if (draft.Changes.Any())
            list.Add(new StatusAdvisory(
                AdvisoryKind.Draft,
                T("⟦ 保留草稿 ⟧"),
                T("✎ 当前有 {0} 项未保存草稿 · 可继续操作", draft.Changes.Count()),
                T("救援操作不改写个人 INI，当前内存中的未保存草稿将继续完整保留。")));
        return list;
    }

    internal string RescueAdvisoryText()
    {
        var parts = new List<string>();
        foreach (FrameworkElement child in RedAdvisoryHost.Children)
            if (child.Tag is StatusAdvisory a) parts.Add($"{a.Title} {a.Seal} {a.Body}");
        return string.Join("\n", parts);
    }

    void RenderRescueStatusCards(string block, string err, IReadOnlyList<StatusAdvisory> advisories)
    {
        RedBlockHost.Children.Clear();
        if (!string.IsNullOrWhiteSpace(block))
            RedBlockHost.Children.Add(BuildAdvisoryCard(AdvisoryKind.HardBlock, T("⟦ 需先处理 ⟧"), T("⚠ 当前无法直接执行救援写入"), block.Trim()));
        if (!string.IsNullOrWhiteSpace(err))
            RedBlockHost.Children.Add(BuildAdvisoryCard(AdvisoryKind.HardBlock, T("⟦ 现场异常 ⟧"), T("⚠ 核对 / 同步提示"), err.Trim()));
        RedBlockHost.Visibility = RedBlockHost.Children.Count > 0 ? Visibility.Visible : Visibility.Collapsed;

        RedAdvisoryHost.Children.Clear();
        foreach (var item in advisories)
            RedAdvisoryHost.Children.Add(BuildAdvisoryCard(item));
        RedAdvisoryHost.Visibility = RedAdvisoryHost.Children.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
    }

    void RefreshRescueCardThemes()
    {
        void Restyle(StackPanel hostPanel)
        {
            if (hostPanel.Children.Count == 0) return;
            var items = hostPanel.Children.OfType<FrameworkElement>()
                .Select(c => c.Tag as StatusAdvisory)
                .Where(a => a != null)
                .Cast<StatusAdvisory>()
                .ToArray();
            hostPanel.Children.Clear();
            foreach (var item in items) hostPanel.Children.Add(BuildAdvisoryCard(item));
        }
        Restyle(RedBlockHost);
        Restyle(RedAdvisoryHost);
    }

    void OpenRedModal()
    {
        if (ActiveScope != null || coordinator.HasActiveWrite) return;
        DismissInlineEditor(commit: true, refresh: false);
        CloseTerminalNav();
        coordinator.InvalidateReadDomain(ReadDomain.Rescue);
        sceneError = "";
        RedDetail.IsChecked = false;
        rescueOrigin = rescueOpenedByMouse ? null : Keyboard.FocusedElement as UIElement;
        rescueOpenedByMouse = false;
        rescueClosedByMouse = false;
        SetRescueTheme();
        RedOverlay.Visibility = Visibility.Visible;
        RedBody.ScrollToTop();
        if (host.EnableLiveDiskWorkflow && Live && !StandbyLocked && draft.Version != null)
            coordinator.FireAndForget(() => LoadRescuePage(draft.Version.DirectoryPath));
        else
        {
            RefreshRescue();
            FocusRedCancelAtTop();
        }
    }

    void FocusRedCancelAtTop()
    {
        suppressRedBringIntoView = true;
        try
        {
            RedCancelBtn.Focus();
            RedBody.ScrollToTop();
        }
        finally
        {
            suppressRedBringIntoView = false;
        }
    }

    void SetRescueTheme()
    {
        bool sb = StandbyLocked;
        bool release = !sb && (rescueState?.Release ?? OverrideLocked);
        ApplyRedModalPalette(release);
        ScrambleTo(RedModalTitle, sb ? T("○ [666] 紧急救援 · 未识别插件 ○")
            : release ? T("✦ [666] 紧急救援 · 恢复个人设置 ✦") : T("⚠ [666] 紧急救援 ⚠"), 520);
        string mode = sb ? "Standby" : release ? "Release" : "Normal";
        string theme = !sb && detailed ? "Tokyo" : "Classic";
        RedMarqueeFrame.SetMode(RedConfirmBtn, mode);
        RedMarqueeFrame.SetThemeStyle(RedConfirmBtn, theme);
        RedModalFrame.Mode = mode;
        RedModalFrame.ThemeStyle = theme;
    }

    int healthPage;
    string? normalCandidate;
    void CheckHealth(bool save) => coordinator.FireAndForget(() => CheckHealthAsync(save));

    async Task CheckHealthAsync(bool save)
    {
        if (coordinator.HasActiveWrite || requesting || !host.EnableLiveDiskWorkflow) return;
        var activeCopy = copy;
        string? folder = EditingCopy ? activeCopy!.Root : gameBin ?? draft.Version?.DirectoryPath;
        string? token = save ? normalCandidate : null;
        string scope = RedScenario.Text;
        if (activeCopy != null && save)
        {
            RedModalLead.Text = T("独立副本仅用于本地配置与救援核对，不登记真实游戏正常基准。");
            return;
        }
        if (save && (token == null || RedScenario.SelectedIndex < 0))
        {
            RedModalLead.Text = T("请先选择这次确认正常的场景。");
            return;
        }
        var opening = Live && !draft.Changes.Any() && draft.Version?.DirectoryPath == folder
            ? draft.Files.ToDictionary(x => x.Key, x => x.Value.Fingerprint) : null;
        int page = ++healthPage;
        long capturedEpoch = coordinator.Epoch;
        RedScope.Visibility = Visibility.Collapsed;
        RedReport.Visibility = Visibility.Visible;
        RedReport.Text = T("正在核对，请稍候…");
        RedBody.ScrollToTop();
        if (folder == null) { RedReport.Text = T("请先在设置终端选择游戏目录或独立副本。"); return; }
        try
        {
            var result = await RescueWork(save ? T("复核并登记正常配置") : T("检查登记、启动回执和三份配置"), save,
                ct => Task.Run(() => PluginTools.Health(folder, opening, token, scope, ct, activeCopy), ct));
            if (page != healthPage || !coordinator.IsCurrent(capturedEpoch) || copy != activeCopy || !RedOverlay.IsVisible) return;
            normalCandidate = result.Candidate;
            RedScenario.SelectedIndex = -1;
            RedScope.Visibility = normalCandidate == null ? Visibility.Collapsed : Visibility.Visible;
            RedReport.Text = (normalCandidate == null ? "" : T("请核对下方启动时间和个人配置，确认后选择场景登记。\n")) + result.Report;
            RedReport.ScrollToHome();
            RedReport.Focus();
        }
        catch (OperationCanceledException) { if (page == healthPage && !stopped) RescueResult(T("已取消检查。")); }
        catch (Exception e) { if (page == healthPage && !stopped) RedReport.Text = T("体检未完成 · ") + e.Message; }
    }

    void RefreshRescue(RescuePageSnapshot? page = null)
    {
        healthPage++;
        normalCandidate = null;
        RedReport.Visibility = RedScope.Visibility = Visibility.Collapsed;
        string block = RescueHardBlock(page);
        var advisories = RescueAdvisories(page);
        RedVisit.Visibility = Live && !StandbyLocked &&
            rescueState is { Interrupted: false, Conflict: "", Last: not null } ? Visibility.Visible : Visibility.Collapsed;
        RedSwitch.IsEnabled = false;
        bool eligible = host.EnableLiveDiskWorkflow && Live && !StandbyLocked && draft.Version != null &&
            !savingLive && !settingsBusy && rescueState is { Conflict: "" };
        bool ready = false;
        string info = "";
        if (eligible && page != null)
        {
            (info, ready, sceneId) = (page.Info, page.Ready, page.Scene);
            eligible = page.SceneValid;
        }
        else if (eligible)
        {
            try
            {
                info = host.SceneSummary(draft.Version!.DirectoryPath, rescueState!, out ready, out var s, copy);
                sceneId = s;
            }
            catch (Exception ex) { info = T("现场核对失败 · ") + ex.Message; eligible = false; }
        }
        UpdateRescueLine();
        needScene = eligible && !rescueState!.Locked && !ready;
        forceClearRescue = host.EnableLiveDiskWorkflow && Live && !StandbyLocked && draft.Version != null &&
            !savingLive && !settingsBusy && !savingScene && rescueState is { Conflict.Length: > 0 };
        RedDetail.Visibility = eligible && !rescueState!.Locked && block == "" ? Visibility.Visible : Visibility.Collapsed;
        RedEndScene.Visibility = eligible && !savingScene && !rescueState!.Locked && info != "" ? Visibility.Visible : Visibility.Collapsed;
        RedGaps.Visibility = eligible && !savingScene && (info != "" || sceneError != "") ? Visibility.Visible : Visibility.Collapsed;
        RedSaveNewSceneBtn.Visibility = eligible && !savingScene && rescueState!.Locked && !rescueState.Interrupted ? Visibility.Visible : Visibility.Collapsed;
        bool canStartRescue = eligible && !rescueState!.Locked && block == "" && !forceClearRescue;
        if (canStartRescue)
        {
            var initialModes = PluginTools.PreviewInitialModes(draft.Version!.DirectoryPath, copy);
            var prevPolicy = (RedStartMode.SelectedItem as PluginTools.ModeOption)?.Policy;
            RedStartMode.ItemsSource = initialModes;
            int idx = prevPolicy != null ? Array.FindIndex(initialModes, m => m.Policy == prevPolicy) : 0;
            RedStartMode.SelectedIndex = idx >= 0 ? idx : 0;
            RedStartModes.Visibility = Visibility.Visible;
        }
        else
        {
            RedStartModes.Visibility = Visibility.Collapsed;
        }
        RedConfirmBtn.Visibility = !savingScene && (forceClearRescue || (needScene ? !requesting : block.Length == 0 && (eligible || host.UseInMemoryFallback))) ? Visibility.Visible : Visibility.Collapsed;
        RedSkipSceneBtn.Visibility = !savingScene && needScene && !forceClearRescue && block.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        bool release = forceClearRescue || (rescueState?.Release ?? OverrideLocked);
        string selectedStartLabel = (RedStartMode.SelectedItem as PluginTools.ModeOption)?.Policy switch
        {
            "cautious" => T("保守救援"),
            "normal" => T("正常配置试用"),
            _ => T("标准救援")
        };
        string rawConfirm = forceClearRescue ? T("[1] 强制解除救援并清理异常残件")
            : needScene ? (info=="" ? T("[1] 保存现场并开始救援") : T("[1] 补齐现场"))
            : rescueState is { Interrupted:true } ? "[1] " + rescueState.Last!.Next
            : release ? T("[1] 结束救援 · 恢复个人设置") : T("[1] 确认启用{0}", selectedStartLabel);
        bool tokyoRed = !StandbyLocked && detailed;
        RedConfirmBtn.Content = tokyoRed
            ? (release ? $"✦ ★  {rawConfirm}  ★ ✦" : $"◈ ◆  {rawConfirm}  ◆ ◈")
            : $"░▒▓  {rawConfirm}  ▓▒░";
        RedKaomoji.Text = StandbyLocked
            ? T("(´・ω・`) 还没检测到配套插件呢——先去右上角「设置终端」指一下游戏目录吧~")
            : block.Length > 0
                ? T("(・_・;) 等等，先处理一下下面的核对提示再继续会更稳妥哦！")
                : needScene
                    ? (EditingCopy
                        ? T("(｀・ω・´)ゞ 先在当前副本留存一份现场快照，即可继续演练救援流程（不影响真实游戏）~")
                        : T("(｀・ω・´)ゞ 先留存一份现场快照，即可继续启用救援（绝不改写你的个人 INI）~"))
                    : release
                        ? T("ヾ(≧▽≦*)o 排查告一段落啦！确认结束后将当场恢复你的个人设置~")
                        : advisories.Count > 0
                            ? T("(｀・ω・´)ゞ 已标注当前环境提示，仍可直接继续——这里只做临时隔离，绝不改动你的个人配置！")
                            : T("(｀・ω・´)ゞ 别慌，先稳住现场——这里只做临时默认隔离，绝不改动你的个人配置！");
        RenderRescueStatusCards(block, sceneError, advisories);
        var leadLines = new List<string>();
        if (savingScene) leadLines.Add(T("正在保全现场，请稍候…"));
        if (!string.IsNullOrWhiteSpace(info)) leadLines.Add(info);
        if (rescueState != null && !string.IsNullOrWhiteSpace(rescueState.Report) && block != rescueState.Report)
            leadLines.Add(rescueState.Report);
        if (OverrideLocked) leadLines.Add(RescueStatus);
        leadLines.Add(
            needScene ? (EditingCopy ? T("先在当前副本保存三份配置与现场摘要，确认后仅写入副本目录。") : T("先保存个人配置原件、启动凭据、监测摘要与可读日志；保存后即可继续确认启用救援。")) :
            block.Length > 0 ? T("可仅检查或生成本地反馈。") :
            EditingCopy ? T("已识别副本引擎，本次确认仅写入当前副本目录，不影响真实游戏。") :
            T("已识别配套引擎，确认后游戏运行中当场热重载生效。"));
        RedModalLead.Text = string.Join("\n", leadLines);
        RedPolicyNote.Text = needScene
            ? T("保存现场不会修改当前配置。若缺项，可保存本地报告。\n\n") + StandardRescue.ModeGuide
            : block.Length > 0
                ? T("本次检查没有更改设置。请保留标记和救援记录，核对后再继续。\n\n") + StandardRescue.ModeGuide
                : release
                    ? T("返回将保留救援状态。确认结束后解除编辑锁定并当场恢复个人配置。已有地形变化不会撤销。")
                    : T("确认后按标准救援（恢复插件默认设置并暂停两项地形相关功能）运行，当场生效且不改动个人配置。进入救援后可随时在左栏「保守功能配置」直接开关保守救援。\n\n") + StandardRescue.ModeGuide;
        RedSection2Title.Text = release ? T("■ 结束后恢复个人开关") : "■ " + StandardRescue.Policy;
        string Personal(string section, string key) =>
            draft.Values.TryGetValue((section, key), out var v) && v.Available ? v.F.Label(v.Opening) : T("待核对");
        RedModes.Visibility=Visibility.Collapsed;
        string activeMaskDesc = DescribeActiveDisableMask();
        if (eligible && release && block == "" && activeMaskDesc.Length > 0)
            RedModalLead.Text += T("\n当前临时关闭：") + activeMaskDesc + T("（可在 [000] 主界面与左栏「配置终端」直接开关）。");
        RedMode.ItemsSource=null;
        RedMode.IsEnabled=false;
        RedModesNote.Text=StandardRescue.ModeGuide;
        exitToken=null;
        if (release && !StandbyLocked)
        {
            RedModes.Visibility = Visibility.Visible;
            if (!eligible || block != "" || rescueState?.Interrupted == true)
            {
                string why = block != "" ? block
                    : rescueState?.Interrupted == true ? T("上次切换被中断，请先点击下方按钮续办后再切换模式。")
                    : T("当前为预览或未就绪状态，暂不可写入模式切换。");
                RedModesNote.Text = T("⚠ 当前暂不可切换模式：") + why + "\n\n" + StandardRescue.ModeGuide;
            }
        }
        if (eligible && release && block=="") {
            try {
                string bin=draft.Version!.DirectoryPath;
                if (page?.Error != null) throw new InvalidOperationException(page.Error);
                string exit;
                if (page == null) exitToken=PluginTools.ExitPreview(bin,rescueState!,out exit,copy);
                else (exitToken,exit) = (page.ExitToken,page.Exit);
                RedSection2Note.Text=exit+"\n"+StandardRescue.Risk;
                if (!rescueState!.Interrupted) {
                    string observation;
                    PluginTools.ModeOption[] options;
                    if (page == null) options=PluginTools.PreviewModes(bin,rescueState,out observation,copy);
                    else (options,observation) = (page.Options,page.Observation);
                    RedModalLead.Text+="\n"+observation;
                    if (options.Any(x=>x.Policy=="cautious") || rescueState.Last?.Case.Policy=="cautious")
                        RedModalLead.Text+="\n"+PluginTools.CautiousPreview;
                    RedMode.ItemsSource=options;
                    RedMode.SelectedIndex=-1;
                    RedMode.IsEnabled=options.Length>0;
                    RedModes.Visibility=Visibility.Visible;
                    string modeScope = EditingCopy ? T(" · 仅作用于当前副本，不影响真实游戏") : T(" · 随时可在此或左栏「保守功能配置」切换（当场生效）");
                    RedModesNote.Text = (options.Length == 0
                        ? T("⚠ 当前没有可切换的救援模式（请检查引擎版本是否支持救援切换）。\n\n")
                        : T("当前模式：") + (CautiousActive ? T("保守救援") : rescueState.Last?.Case.Policy == "normal" ? T("正常配置试用") : T("标准救援")) +
                          modeScope + "\n\n") + StandardRescue.ModeGuide;
                }
                return;
            } catch(Exception e) {
                RedModalLead.Text+=T("\n退出核对失败 · ")+e.Message+T("\n可点击下方按钮在备份残件后强制解除救援锁定。");
                forceClearRescue = true;
                string forceRaw = T("[1] 强制解除救援并清理异常残件");
                RedConfirmBtn.Content = tokyoRed ? $"✦ ★  {forceRaw}  ★ ✦" : $"░▒▓  {forceRaw}  ▓▒░";
                RedConfirmBtn.Visibility=Visibility.Visible;
            }
        }
        RedSection2Note.Text = (release
            ? T("上次读取的个人配置 · 冰面与地形恢复 {0}，浅车辙 {1}（结束后当场恢复，已有地形变化不会撤销）。\n", Personal("240Hz", "IceTerrainRestore"), Personal("SR_Tweaks", "SoilRutLimit"))
            : T("救援期间单机也不执行这两项，已有地形变化不会撤销。\n")) + StandardRescue.Risk;
    }

    void CloseRedModal()
    {
        if (rescueWriting || DialogOverlay.IsVisible) return;
        coordinator.InvalidateReadDomain(ReadDomain.Rescue);
        healthPage++;
        RedBody.IsEnabled = true;
        RescueProgress.Visibility = Visibility.Collapsed;
        ScrambleTo(RedModalTitle, "");
        RedReport.Clear();
        RedReport.Visibility = Visibility.Collapsed;
        RedBlockHost.Children.Clear();
        RedBlockHost.Visibility = Visibility.Collapsed;
        RedAdvisoryHost.Children.Clear();
        RedAdvisoryHost.Visibility = Visibility.Collapsed;
        RedMode.ItemsSource = null;
        RedModalLead.Text = RedSection2Note.Text = "";
        normalCandidate = exitToken = null;
        RedOverlay.Visibility = Visibility.Collapsed;
        bool mouseExit = rescueClosedByMouse;
        rescueClosedByMouse = false;
        if (!mouseExit && rescueOrigin is { IsVisible: true } origin)
            origin.Focus();
        else
        {
            FocusManager.SetFocusedElement(this, null);
            Keyboard.ClearFocus();
        }
        rescueOrigin = null;
    }

    void ApplyRedConfirm(bool skipScene = false)
    {
        if (RedOverlay.Visibility != Visibility.Visible ||
            (!skipScene && RedConfirmBtn.Visibility != Visibility.Visible) ||
            (skipScene && RedSkipSceneBtn.Visibility != Visibility.Visible) ||
            DialogOverlay.IsVisible) return;
        if (coordinator.HasActiveWrite || requesting) return;
        if (needScene && !skipScene) { SaveScene(); return; }
        if (forceClearRescue) { coordinator.FireAndForget(ForceClearRescueAsync); return; }
        if (host.UseInMemoryFallback)
        {
            if (RescueHardBlock().Length != 0) { RefreshRescue(); return; }
            if (rescueState?.Stage == RescueStage.Switching) { SwitchRescue(); return; }
            bool ending = rescueState?.Release == true;
            if (!PersistRed()) return;
            FinishRedConfirm(rescueState?.Locked ?? !forceDefaultOverride, ending);
            return;
        }
        coordinator.FireAndForget(() => ApplyRedConfirmAsync(skipScene));
    }

    async Task ApplyRedConfirmAsync(bool skipScene = false)
    {
        if (!Live || draft.Version == null || rescueState == null) return;
        if (rescueState.Stage == RescueStage.Switching) { await SwitchRescueAsync(); return; }
        bool ending = rescueState.Release;
        Guid expectedScene = sceneId;
        string? expectedExit = exitToken;
        bool detail = RedDetail.IsVisible && RedDetail.IsChecked == true;
        var startChoice = !ending && RedStartModes.IsVisible ? RedStartMode.SelectedItem as PluginTools.ModeOption : null;
        string initialPolicy = startChoice?.Policy ?? "standard";
        string initialProofs = startChoice?.Proofs ?? "";
        string initialScope = startChoice?.Scope ?? "";
        RescueConfirmOutcome outcome;
        try
        {
            outcome = await workspace.ApplyRescueConfirmAsync(ending, expectedScene, expectedExit, detail, _ => {
                RescueStep.Text = (ending ? T("核对并解除救援") : T("核对并启用救援")) + T(" · 正在写入，请等待完成，不能取消");
                StopRescueRead.Visibility = Visibility.Collapsed;
                RescueProgress.Visibility = Visibility.Visible;
                SetRescueWriteControlsEnabled(false);
            }, skipScene: skipScene, initialPolicy: initialPolicy, initialProofs: initialProofs, initialScope: initialScope);
        }
        finally
        {
            RescueProgress.Visibility = Visibility.Collapsed;
            SetRescueWriteControlsEnabled(true);
            if (RedOverlay.IsVisible && !stopped) RedCancelBtn.Focus();
        }
        if (!outcome.Executed || outcome.Stale || stopped) return;
        if (outcome.Error != null)
        {
            Refresh();
            RefreshRescue();
            await ShowNoticeAsync(T("未能确认覆盖状态"), outcome.Error.Message, EraDialogTone.Danger, T("我知道了"), T("⟦ 覆盖异常 ⟧"));
            return;
        }
        lastView = null;
        FinishRedConfirm(outcome.LockedAfter, outcome.Ending, outcome.Sync);
    }

    async Task ForceClearRescueAsync()
    {
        if (!Live || draft.Version == null) return;
        if (!await ConfirmAsync(T("强制解除救援并清理异常残件"),
            T("检测到救援状态冲突或退出核对失败。\n\n继续将先完整备份残留的救援标记与异常历史记录至 Backups 目录，然后强制解除救援锁定并恢复个人配置编辑。个人 INI 不会被修改。\n\n确认执行强制解除？"),
            EraDialogTone.Danger, T("确认强制解除"), T("取消保留"), T("⟦ 强制解除 ⟧"))) return;
        if (stopped || !Live || draft.Version == null) return;
        RescueConfirmOutcome outcome;
        string clearReport;
        try
        {
            (outcome, clearReport) = await workspace.ForceClearRescueAsync(_ => {
                RescueStep.Text = T("正在备份并强制清理异常救援残件 · 请等待完成");
                StopRescueRead.Visibility = Visibility.Collapsed;
                RescueProgress.Visibility = Visibility.Visible;
                SetRescueWriteControlsEnabled(false);
            });
        }
        finally
        {
            RescueProgress.Visibility = Visibility.Collapsed;
            SetRescueWriteControlsEnabled(true);
            if (RedOverlay.IsVisible && !stopped) RedCancelBtn.Focus();
        }
        if (!outcome.Executed || outcome.Stale || stopped) return;
        if (outcome.Error != null)
        {
            Refresh();
            RefreshRescue();
            await ShowNoticeAsync(T("强制解除失败"), outcome.Error.Message, EraDialogTone.Danger, T("我知道了"), T("⟦ 覆盖异常 ⟧"));
            return;
        }
        if (!string.IsNullOrWhiteSpace(clearReport))
            LogOp(T("救援"), clearReport, CGold);
        lastView = null;
        FinishRedConfirm(outcome.LockedAfter, ending: true, outcome.Sync);
    }

    void FinishRedConfirm(bool lockedNow, bool ending, PluginTools.LiveRescueSyncResult? sync = null)
    {
        forceDefaultOverride = lockedNow;
        pendingLockWave = forceDefaultOverride ? "lock" : "unlock";
        string scopeNote = EditingCopy
            ? T("（仅作用于当前副本，不影响真实游戏）")
            : sync is { Attempted: true, Note.Length: > 0 }
                ? $"（{sync.Note}）"
                : "";
        string result = (forceDefaultOverride ? RescueStatus : T("救援已解除 · 已当场恢复个人配置")) + scopeNote;
        LogOp(T("救援"), result, forceDefaultOverride ? CRed : CGreen);
        Refresh();
        if (Monitoring) drawMonitor?.Invoke();
        if (SettingsPanel.IsVisible)
        {
            if (!settingsDecorLocked || currentSettingsDecor == SettingsDecorKind.OverrideBlocked)
            {
                ShowSettingsDecor(SettingsDecorKind.Welcome, lockBanner: false);
                var (text, color) = DefaultSettingsFlavor();
                SetSettingsFlavor(text, color);
            }
        }
        NotifyLockModeTransition();
        pendingLockWave = "";
        if (!forceDefaultOverride)
            session.ResetRescueAfterUnlock();
        else
        {
            selectedRowIds.Clear();
            lastSelectedRowId = null;
        }
        UpdateRescueLine();
        CloseRedModal();
        ShowCmdEcho(result, forceDefaultOverride ? CRed : CGreen);
    }
}
