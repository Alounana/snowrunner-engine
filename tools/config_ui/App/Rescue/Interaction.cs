using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;

public partial class EraWindow
{
    bool rescueWriting => coordinator.ActiveWrite is WriteOperationKind.RescueWrite or WriteOperationKind.RescueScenePreserve;
    bool cautiousSwitching => coordinator.IsWriteActive(WriteOperationKind.RescueCautiousSwitch);
    bool disableMaskSwitching => coordinator.IsWriteActive(WriteOperationKind.RescueDisableMaskSwitch);
    Button? cautiousNavBtn;
    bool RescueBusy => coordinator.IsRescueBusy;
    string? verifiedToken { get => session.VerifiedToken; set => session.VerifiedToken = value; }
    string verifiedStatus { get => session.VerifiedStatus; set => session.VerifiedStatus = value; }

    void InitRescueControls()
    {
        RedCancelBtn.RequestBringIntoView += (_, e) => { if (suppressRedBringIntoView) e.Handled = true; };
        RedMode.SelectionChanged += (_, _) => RedSwitch.IsEnabled = RedMode.SelectedItem != null;
        StopRescueRead.Click += (_, _) => coordinator.CancelRead(ReadDomain.Rescue);
        RescueGuideBtn.Click += (_, _) => coordinator.FireAndForget(ShowRescueGuideAsync);
        RebuildRescueLinks();
    }

    void RebuildRescueLinks()
    {
        RescueLinks.Children.Clear();
        void Link(string label, Action action)
        {
            var button = new Button { Content = label, Style = (Style)Resources["EraBtn"],
                Foreground = Ink("#85CEFF"), Padding = new Thickness(8,5,8,5) };
            button.Click += (_, _) => {
                if (coordinator.HasActiveWrite || requesting) return;
                CloseRedModal();
                action();
            };
            RescueLinks.Children.Add(button);
        }
        void Config()
        {
            if (SettingsPanel.IsVisible) ToggleSettings();
            if (Monitoring) SetMonitorPage(false);
        }
        void Support(Button target)
        {
            if (Monitoring) SetMonitorPage(false);
            if (!SettingsPanel.IsVisible) ToggleSettings();
            target.BringIntoView();
            target.Focus();
        }
        Link(T("刷新救援状态"), OpenRedModal);
        Link(T("[25] 重载配置"), () => { Config(); RequestReload(); });
        Link(T("[26] 抓拍"), () => { Config(); navIndex=0; ClearCmd(); RequestCapture(); });
        Link(T("[27] 运行监测"), () => { if (!Monitoring) { Config(); OpenMonitor(); } });
        Link(T("[110] 黑匣子与日志"), () => { Config(); navIndex = RecorderNavIndex; ClearCommonFilters(); ClearCmd(); ListScroll.ScrollToTop(); });
        Link(T("环境诊断"), () => Support(CheckPlugins));
        Link(T("打包日志"), () => Support(PackLogs));
    }

    void ToggleDisableMaskAsync(uint bitMask, string label, bool? forceDisable = null) =>
        coordinator.FireAndForget(() => ToggleDisableMaskCoreAsync(bitMask, label, forceDisable));

    async Task ToggleDisableMaskCoreAsync(uint bitMask, string label, bool? forceDisable = null)
    {
        if (ActiveScope != null || coordinator.HasActiveWrite || requesting || !OverrideLocked) return;
        void Block(string reason)
        {
            LogOp(T("救援"), T("{0} 未切换 · ", label) + reason, COrange);
            ShowCmdEcho(T("{0} 未切换 · ", label) + reason, COrange, shake: true);
            SetInfo(T("{0} · 暂不可切换", label), T("请先处理底层状态"), reason,
                T("需先接入可用目录，且无救援记录冲突或未续办的中断步骤。"));
        }

        var pending = workspace.ToggleDisableMaskAsync(bitMask, label, forceDisable);
        if (!pending.IsCompleted) Refresh();
        var outcome = await pending;
        if (stopped || outcome.Stale) return;
        if (outcome.BlockReason is { Length: > 0 } blockReason)
        {
            lastView = null;
            Block(blockReason);
            Refresh();
            return;
        }
        if (outcome.Error != null)
        {
            LogOp(T("救援"), T("{0} 切换失败 · ", label) + outcome.Error.Message, CRed);
            ShowCmdEcho(T("{0} 切换失败 · ", label) + outcome.Error.Message, CRed, shake: true);
            Refresh();
            return;
        }
        if (!outcome.Executed) return;
        lastView = null;
        string color = outcome.InMemory
            ? (outcome.ActiveAfter ? COrange : CGreen)
            : (outcome.ActiveAfter ? COrange : "#5CE8DC");
        LogOp(T("救援"), outcome.Message, color);
        Refresh();
        ShowCmdEcho(outcome.Message, color);
    }

    void UpdateRescueLine()
    {
        var view = rescueState;
        bool active = OverrideLocked || view?.Locked == true;
        bool conflict = view is { Conflict.Length: > 0 };
        bool interrupted = view?.Interrupted == true;
        if (!active && !conflict && !interrupted)
        {
            RescueLine.Inlines.Clear();
            RescueLine.ToolTip = null;
            RescueLine.Visibility = Visibility.Collapsed;
            RescueBarHost.Visibility = Visibility.Collapsed;
            RescueGuideBtn.Visibility = Visibility.Collapsed;
            SyncHeaderLayout();
            return;
        }
        RescueBarHost.Visibility = Visibility.Visible;
        RescueLine.Visibility = Visibility.Visible;
        RescueGuideBtn.Visibility = Visibility.Visible;
        bool tokyo = DetailTokyoFrame;
        string sepCol = "#5A3030";
        string labelCol = "#C89898";
        string actualCol = conflict || interrupted ? "#FF8888" : "#FFE0A0";
        string effectCol = conflict || interrupted ? "#FFB860" : (tokyo ? "#7DCFFF" : "#8CC8C4");
        string nextCol = "#FFD700";

        string modeName = CautiousActive ? T("保守救援")
            : view?.Last?.Case.Policy == "normal" ? T("正常配置试用")
            : T("标准救援");
        string maskDesc = DescribeActiveDisableMask();
        string actual = conflict ? T("救援记录冲突")
            : interrupted ? T("救援切换中断")
            : (!string.IsNullOrEmpty(verifiedToken) && verifiedToken == view?.Token && !string.IsNullOrEmpty(verifiedStatus))
                ? verifiedStatus
                : (maskDesc.Length > 0 ? T("{0}（临时关闭：{1}）", modeName, maskDesc) : modeName);
        string effect = conflict || interrupted ? T("待核对")
            : EditingCopy ? T("仅作用于副本")
            : T("当场生效");
        string next = conflict ? T("点 [666] 核对冲突")
            : interrupted ? T("点 [666] 续办中断步骤")
            : EditingCopy ? T("副本演练中，点 [666] 结束救援")
            : (!CautiousActive && ActiveDisableMask == 0)
                ? T("进游戏观察异常；可在左栏切换保守救援或关闭分类，正常后点 [666] 解除救援")
                : T("进游戏观察异常；确认正常后点 [666] 解除救援并恢复个人配置");

        RescueLine.Inlines.Clear();
        void AddSep() => RescueLine.Inlines.Add(new Run("  │  ") { Foreground = Ink(sepCol) });
        RescueLine.Inlines.Add(new Run(T("当前生效 ")) { Foreground = Ink(labelCol) });
        RescueLine.Inlines.Add(new Run(actual) { Foreground = Ink(actualCol), FontWeight = FontWeights.SemiBold });
        AddSep();
        RescueLine.Inlines.Add(new Run(T("生效方式 ")) { Foreground = Ink(labelCol) });
        RescueLine.Inlines.Add(new Run(effect) { Foreground = Ink(effectCol) });
        AddSep();
        RescueLine.Inlines.Add(new Run(T("下一步 ")) { Foreground = Ink(labelCol) });
        RescueLine.Inlines.Add(new Run(next) { Foreground = Ink(nextCol), FontWeight = FontWeights.SemiBold });
        RescueLine.Foreground = Ink(actualCol);
        RescueLine.ToolTip =
            T("• 当前生效：{0}（救援模式下的运行策略与临时关闭项）\n", actual) +
            T("• 生效方式：{0}（救援模式与临时开关在游戏运行中当场生效，不改动个人配置）\n", effect) +
            T("• 下一步：{0}\n", next) +
            T("• 提示：点击右侧圆框「?」可查看完整救援操作指南。");
        SyncHeaderLayout();
    }

    Task ShowRescueGuideAsync()
    {
        if (ActiveScope != null || settingsBusy || coordinator.HasActiveWrite) return Task.CompletedTask;
        var view = rescueState;
        bool conflict = view is { Conflict.Length: > 0 };
        bool interrupted = view?.Interrupted == true;
        string modeName = CautiousActive ? T("保守救援")
            : view?.Last?.Case.Policy == "normal" ? T("正常配置试用")
            : T("标准救援");
        string maskDesc = DescribeActiveDisableMask();
        string actual = conflict ? T("救援记录冲突")
            : interrupted ? T("救援切换中断")
            : (maskDesc.Length > 0 ? T("{0}（临时关闭：{1}）", modeName, maskDesc) : modeName);
        string effect = conflict || interrupted ? T("待核对（请先打开 [666] 处理）")
            : EditingCopy ? T("仅作用于独立副本（不影响真实游戏）")
            : T("当场热重载生效（不改动你的个人配置文件）");

        string guide =
            T("一、左上角三项状态说明\n") +
            T("• 当前生效：{0} —— 显示当前套用的救援方案，以及你临时关闭的模块或功能分类。\n", actual) +
            T("• 生效方式：{0} —— 说明本次救援和临时开关的作用方式，你的个人 INI 保持原样。\n", effect) +
            T("• 下一步：提示你现在应该做什么（例如回游戏复现排查、缩小范围，或解除救援）。\n\n") +
            T("二、救援模式操作指南（首次使用按顺序操作即可）\n") +
            T("1. 先回游戏观察：现在已按插件默认配置运行并暂停两项地形辅助，直接复现刚才遇到的问题，看异常是否消失。\n") +
            T("2. 切换保守救援：若问题仍在，点击左栏顶部的「保守功能配置」开关，可当场切换为保守救援（进一步停用高阶驾驶与悬挂辅助，仅保留基础物理与常用辅助）。\n") +
            T("3. 按功能分类排查：点击左栏 [101]～[107] 右侧的开关，可当场临时关闭或重新开启某一整类功能；点击 [100] 全部配置右侧的 [复] 可一键恢复全部临时关闭。\n") +
            T("4. 按模块排查：在 [000] 主界面点击「三个模块总开关（仅控制功能）」，救援模式下仅控制打开和关闭对应模块的所有功能，不会停用模块本身。\n") +
            T("5. 留存证据与反馈：问题复现时，可在 [000] 主界面点 [26] 立即抓拍保存黑匣子快照，或在 [666] 紧急救援页记录结果并生成本地反馈包。\n") +
            T("6. 结束救援：排查完成后，点击顶部或左栏 [666]，确认「结束救援 · 恢复个人设置」，即可当场恢复你原来的个人配置。");

        return ShowNoticeAsync(T("救援模式操作指南"), guide, EraDialogTone.Confirm, okLabel: T("我知道了"), seal: T("⟦ 操作指南 ⟧"));
    }

    void ToggleCautiousFromSidebar() => coordinator.FireAndForget(ToggleCautiousFromSidebarAsync);

    async Task ToggleCautiousFromSidebarAsync()
    {
        if (ActiveScope != null || coordinator.HasActiveWrite || requesting || !OverrideLocked) return;
        void Block(string reason)
        {
            LogOp(T("救援"), T("保守功能配置未切换 · ") + reason, COrange);
            ShowCmdEcho(T("保守功能配置未切换 · ") + reason, COrange, shake: true);
            SetInfo(T("保守功能配置 · 暂不可切换"), T("请先处理底层状态"), reason,
                T("需先接入可用目录，且无救援记录冲突或未续办的中断步骤。"));
        }

        var pending = workspace.ToggleCautiousAsync();
        if (!pending.IsCompleted) Refresh();
        var outcome = await pending;
        if (stopped || outcome.Stale) return;
        if (outcome.BlockReason is { Length: > 0 } blockReason)
        {
            lastView = null;
            Block(blockReason);
            Refresh();
            return;
        }
        if (outcome.Error != null)
        {
            LogOp(T("救援"), T("切换保守功能配置失败 · ") + outcome.Error.Message, CRed);
            ShowCmdEcho(T("切换保守功能配置失败 · ") + outcome.Error.Message, CRed, shake: true);
            Refresh();
            return;
        }
        if (!outcome.Executed) return;
        lastView = null;
        string color = outcome.ActiveAfter ? "#5CE8DC" : CGreen;
        LogOp(T("救援"), outcome.Message, color);
        Refresh();
        ShowCmdEcho(outcome.Message, color);
    }

    void SyncHeaderLayout()
    {
        bool rescueBar = RescueLine.Visibility == Visibility.Visible;
        double logicalWidth = (ActualWidth > 0 ? ActualWidth : Width) / scale;
        bool narrow = logicalWidth < 900;
        bool expandedTitle = !rescueBar && !narrow;

        Grid.SetRowSpan(TerminalTitleBtn, expandedTitle ? 2 : 1);
        Grid.SetRowSpan(HeaderSepHost, expandedTitle ? 2 : 1);
        TerminalTitle.FontSize = expandedTitle ? 21 : 16;
        TerminalTitleCaret.FontSize = expandedTitle ? 15 : 13;

        Grid.SetColumn(SubHeaderDock, expandedTitle ? 2 : 0);
        Grid.SetColumnSpan(SubHeaderDock, expandedTitle ? 1 : 3);
        MonitorSlotSub.Visibility = expandedTitle ? Visibility.Visible : Visibility.Collapsed;
        MonitorSlotInline.Visibility = expandedTitle ? Visibility.Collapsed : Visibility.Visible;

        Panel targetHost = expandedTitle ? MonitorSlotSub : MonitorSlotInline;
        if (!ReferenceEquals(MonitorSwitch.Parent, targetHost))
        {
            if (MonitorSwitch.Parent is Panel oldHost) oldHost.Children.Remove(MonitorSwitch);
            targetHost.Children.Add(MonitorSwitch);
        }
        MonitorSwitch.Margin = expandedTitle ? new Thickness(-4, 0, 8, 0) : new Thickness(8, 0, 4, 0);
        TerminalNavCard.Margin = new Thickness(14, expandedTitle ? 58 : 38, 0, 0);
    }

    void SetRescueWriteControlsEnabled(bool enabled)
    {
        RedConfirmBtn.IsEnabled = enabled;
        if (RedSkipSceneBtn != null) RedSkipSceneBtn.IsEnabled = enabled;
        if (RedSaveNewSceneBtn != null) RedSaveNewSceneBtn.IsEnabled = enabled;
        RedSwitch.IsEnabled = enabled && RedMode.SelectedItem != null;
        RedEndScene.IsEnabled = enabled;
        RedNormal.IsEnabled = enabled;
        RedVisit.IsEnabled = enabled;
    }

    async Task<T> RescueWork<T>(string step, bool write, Func<CancellationToken, Task<T>> work,
        WriteOperationKind writeKind = WriteOperationKind.RescueWrite)
    {
        if (coordinator.HasActiveWrite) throw new InvalidOperationException(L10n.T("请等待当前写入操作结束。"));
        IDisposable? lease;
        CancellationToken token;
        OperationCoordinator.ReadLease? readLease = null;
        int page;
        if (write)
        {
            if (!coordinator.TryBeginWrite(writeKind, out var writeLease) || writeLease == null)
                throw new InvalidOperationException(L10n.T("请等待当前写入操作结束。"));
            page = scenePage;
            lease = writeLease;
            token = coordinator.ShutdownToken;
        }
        else
        {
            if (!coordinator.TryBeginRead(ReadDomain.Rescue, out readLease, rejectIfWriteActive: true, cancelPrevious: true) || readLease == null)
                throw new InvalidOperationException(L10n.T("请等待当前操作结束。"));
            page = readLease.ScopeGeneration;
            lease = readLease;
            token = readLease.Token;
        }

        RescueStep.Text = step + (write ? L10n.T(" · 正在写入，请等待完成，不能取消") : L10n.T(" · 可取消、滚动或继续操作"));
        StopRescueRead.Visibility = write ? Visibility.Collapsed : Visibility.Visible;
        RescueProgress.Visibility = Visibility.Visible;
        if (write) SetRescueWriteControlsEnabled(false);
        using (lease)
        {
            try
            {
                var result = await work(token);
                token.ThrowIfCancellationRequested();
                if (page != scenePage || stopped) throw new OperationCanceledException();
                return result;
            }
            finally
            {
                if (write || (readLease != null && readLease.IsScopeCurrent))
                {
                    RescueProgress.Visibility = Visibility.Collapsed;
                    if (write) SetRescueWriteControlsEnabled(true);
                }
            }
        }
    }
}
