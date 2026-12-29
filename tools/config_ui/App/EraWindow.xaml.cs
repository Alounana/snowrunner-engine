using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Media;

public partial class EraWindow : Window
{
    readonly WorkspaceController workspace;
    readonly ConfigChangeMonitor configWatcher = new();
    WorkspaceSession session => workspace.Session;
    OperationCoordinator coordinator => workspace.Coordinator;
    IWorkspaceHost host => workspace.Host;

    Draft draft { get => session.Draft; set => session.Draft = value; }
    string[] configPageNames => WorkspaceSession.ConfigPageNames;
    enum ConfigLockMode { None, Standby, Override }

    bool forceDefaultOverride { get => session.ForceDefaultOverride; set => session.ForceDefaultOverride = value; }
    bool pluginDetected { get => session.PluginDetected; set => session.PluginDetected = value; }
    bool previewUnlock { get => session.PreviewUnlock; set => session.PreviewUnlock = value; }
    bool previewStandby { get => session.PreviewStandby; set => session.PreviewStandby = value; }
    string pluginMissingReason { get => session.PluginMissingReason; set => session.PluginMissingReason = value; }

    bool StandbyLocked => session.StandbyLocked;
    bool OverrideLocked => session.OverrideLocked;
    bool ConfigLocked => session.ConfigLocked;
    ConfigLockMode LockMode => session.LockMode switch
    {
        WorkspaceLockMode.Standby => ConfigLockMode.Standby,
        WorkspaceLockMode.Override => ConfigLockMode.Override,
        _ => ConfigLockMode.None
    };
    bool PreviewWithoutPlugin => session.PreviewWithoutPlugin;
    bool IsAllDefaultConfig => session.IsAllDefaultConfig;
    string lastModeBadge = "";

    // 导航状态：0 = 主界面 [000], 1..10 = 配置终端 [100..109], 11 = [110] 黑匣子与日志, 12 = [111] 演出设置
    const int SpecialPage = 7;
    const int ModulePage = 8;
    const int RecorderNavIndex = 11;
    const int EffectsNavIndex = 12;
    enum SwitchStateFilter { All, EnabledOnly, DisabledOnly }
    int navIndex;
    bool onlyChanged;
    bool conflictOnly;
    SwitchStateFilter switchFilter;
    double scale = 1.0;
    bool suppressFilter;
    bool imeComposing;
    bool cmdUserTyping;
    bool lastNavWasSearching;
    System.Windows.Threading.DispatcherTimer? searchDebounceTimer;

    bool EffectiveRowOn(Row r) => ConfigLocked ? LockedValue(r.Switch.F) == 1 : r.On;

    bool MatchesSwitchFilter(Row r) => switchFilter switch
    {
        SwitchStateFilter.EnabledOnly => EffectiveRowOn(r),
        SwitchStateFilter.DisabledOnly => !EffectiveRowOn(r),
        _ => true
    };

    void ClearCommonFilters()
    {
        quickOnly = onlyChanged = conflictOnly = false;
        switchFilter = SwitchStateFilter.All;
    }


    bool LocalGateBlocked => !modCoop || !bbCoopDiag;

    public EraWindow() : this(new LiveWorkspaceHost()) { }

    internal EraWindow(bool inTest) : this(inTest ? new PreviewTestWorkspaceHost() : new LiveWorkspaceHost()) { }

    internal EraWindow(IWorkspaceHost workspaceHost)
    {
        workspace = new WorkspaceController(
            coordinator: new OperationCoordinator(ex => UserDataStore.WriteCrashLog("OperationCoordinator", ex)),
            host: workspaceHost);
        InitializeComponent();
        Width = Math.Min(Width, SystemParameters.WorkArea.Width);
        Height = Math.Min(Height, SystemParameters.WorkArea.Height - 8);
        RestoreWindowPlacement();
        FontInfo.Text = T("◆ 字体: ") + DetectActiveFont();
        var doubleRail = string.Join("\n", Enumerable.Repeat("║", 90));
        var singleRail = string.Join("\n", Enumerable.Repeat("│", 90));
        var longDouble = new string('═', 360);
        var longSingle = new string('─', 360);
        TopRailM.Text = MidRailM.Text = BotMidRailM.Text = BotRailM.Text = longDouble;
        BannerTopRule.Text = BannerBotRule.Text = longDouble;
        FilterRuleText.Text = SettingsBinTopRule.Text = SettingsBinBotRule.Text = SideMidRule.Text = longSingle;
        InfoDivider.Text = new string('┄', 100);
        RailOuterL.Text = RailOuterR.Text = doubleRail;
        MonitorRailL.Text = MonitorRailR.Text = doubleRail;
        RailInnerL.Text = RailInnerR.Text = singleRail;
        DiffRailL.Text = DiffRailR.Text = doubleRail;
        RescueRailL.Text = RescueRailR.Text = string.Join("\n", Enumerable.Repeat("║", 8));
        RedRailL.Text = RedRailR.Text = doubleRail;
        EvidenceRailL.Text = EvidenceRailR.Text = doubleRail;
        EvidenceFootRailL.Text = EvidenceFootRailR.Text = "║\n║\n║\n║\n║\n║";
        InitDialogRails();
        InitEvidenceModal();
        FtrRailL.Text = FtrRailR.Text = string.Join("\n", Enumerable.Repeat("║", 12));
        BotRailM.SizeChanged += (_, _) => { if (DetailTokyoFrame) ApplyDetailCornerGradients(); };
        RailOuterR.SizeChanged += (_, _) => { if (DetailTokyoFrame) ApplyDetailCornerGradients(); };
        SettingsRailR.SizeChanged += (_, _) => { if (DetailTokyoFrame) ApplyDetailCornerGradients(); };
        InitTheater();
        InitSettings();

        ScaleReset.Click += (_, _) => { SetScale(1.0); LogOp(T("缩放"), T("界面缩放恢复为 100%"), CBlue); };
        ScaleDown.Click += (_, _) => { SetScale(scale - 0.1); LogOp(T("缩放"), T("界面缩放调整为 {0}%", (int)Math.Round(scale * 100)), CBlue); };
        ScaleUp.Click += (_, _) => { SetScale(scale + 0.1); LogOp(T("缩放"), T("界面缩放调整为 {0}%", (int)Math.Round(scale * 100)), CBlue); };
        BannerRestoreBtn.PreviewMouseDown += (_, _) => rescueOpenedByMouse = true;
        BannerRestoreBtn.Click += (_, _) => {
            if (ActiveScope != null) return;
            if (StandbyLocked) ToggleSettings();
            else OpenRedModal();
        };
        ExternalMergeBtn.Click += (_, _) => {
            if (ActiveScope != null) return;
            coordinator.FireAndForget(MergeExternalConfigChangesAsync);
        };
        ExternalDismissBtn.Click += (_, _) => {
            session.DismissExternalChangeBanner();
            SyncExternalChangeBanner();
        };
        configWatcher.ChangeDetected += () => {
            if (stopped || !host.EnableLiveDiskWorkflow) return;
            Dispatcher.BeginInvoke(() => coordinator.FireAndForget(SyncExternalConfigChangesAsync));
        };
        Activated += (_, _) => {
            if (!stopped && host.EnableLiveDiskWorkflow && Live)
                coordinator.FireAndForget(SyncExternalConfigChangesAsync);
        };
        LogClearBtn.Click += (_, _) => { OpLog.Children.Clear(); opLogRecords.Clear(); RecentResult.Text = ""; followLog = true; };
        LogCopyBtn.Click += (_, _) => CopyOpLogs();
        LogExportBtn.Click += (_, _) => ExportOpLogs();
        LogScroll.ScrollChanged += (_, e) => {
            if (e.OriginalSource != LogScroll) return;
            if (e.ExtentHeightChange == 0 && e.ViewportHeightChange == 0)
                followLog = LogScroll.ScrollableHeight - LogScroll.VerticalOffset < 1;
            else if (followLog) LogScroll.ScrollToEnd();
        };

        TextCompositionManager.AddPreviewTextInputStartHandler(CmdInput, (_, _) => {
            imeComposing = true;
            cmdUserTyping = true;
            searchDebounceTimer?.Stop();
        });
        TextCompositionManager.AddPreviewTextInputUpdateHandler(CmdInput, (_, e) => {
            imeComposing = !string.IsNullOrEmpty(e.TextComposition?.CompositionText);
            cmdUserTyping = true;
            if (imeComposing) searchDebounceTimer?.Stop();
        });
        TextCompositionManager.AddPreviewTextInputHandler(CmdInput, (_, _) => {
            imeComposing = false;
            cmdUserTyping = true;
        });
        TextCompositionManager.AddTextInputHandler(CmdInput, (_, _) => {
            imeComposing = false;
            cmdUserTyping = true;
            ScheduleLiveFilter();
        });
        CmdInput.LostKeyboardFocus += (_, _) => { imeComposing = false; cmdUserTyping = false; };
        CmdInput.TextChanged += (_, _) => {
            bool empty = CmdInput.Text.Length == 0;
            CmdHint.Visibility = empty ? Visibility.Visible : Visibility.Hidden;
            if (empty) imeComposing = false;
            ScheduleLiveFilter();
        };
        CmdRun.Click += (_, _) => RunCommand();
        CmdClear.Click += (_, _) => { if (ActiveScope != null) return; ClearCmd(); CmdInput.Focus(); };
        CmdInput.PreviewKeyDown += OnCmdKeyDown;
        DiffSave.Click += (_, _) => { CloseDiff(); SaveLive(); };
        DiffClose.Click += (_, _) => CloseDiff();
        InitRescueControls();
        RescueSwitch.Content = StandardRescue.Entry;
        RescueSwitch.PreviewMouseDown += (_, _) => rescueOpenedByMouse = true;
        RescueSwitch.Click += (_, _) => OpenRedModal();
        RedEndScene.Click += (_, _) => EndScene();
        RedGaps.Click += (_, _) => ExportSceneGaps();
        RedCheckBtn.Click += (_, _) => CheckHealth(false);
        RedVisit.Click += (_, _) => VisitRescue();
        RedFeedback.Click += (_, _) => ExportRescue();
        RedSwitch.Click += (_, _) => SwitchRescue();
        RedNormal.Click += (_, _) => CheckHealth(true);
        RedSkipSceneBtn.Click += (_, _) => ApplyRedConfirm(skipScene: true);
        RedSaveNewSceneBtn.Click += (_, _) => SaveScene();
        RedCancelBtn.PreviewMouseDown += (_, _) => rescueClosedByMouse = true;
        RedCancelBtn.Click += (_, _) => CloseRedModal();
        RedConfirmBtn.Click += (_, _) => ApplyRedConfirm();

        PreviewKeyDown += (_, e) => {
            if (HandleDialogKeyDown(e) || DialogOverlay.IsVisible) return;
            if (TerminalNavOverlay.IsVisible && e.Key == Key.Escape)
            {
                CloseTerminalNav();
                e.Handled = true;
                return;
            }
            if (RedOverlay.IsVisible)
            {
                if (Keyboard.Modifiers != ModifierKeys.None || Keyboard.FocusedElement is ComboBox { IsDropDownOpen:true }) return;
                if (e.Key != Key.Escape && Keyboard.FocusedElement is ComboBox or TextBox) return;
                if (e.Key is Key.Escape or Key.D0 or Key.NumPad0) { if (!e.IsRepeat) CloseRedModal(); e.Handled = true; }
                else if (e.Key is Key.D1 or Key.NumPad1) { if (!e.IsRepeat) ApplyRedConfirm(); e.Handled = true; }
                return;
            }
            if (EvidenceOverlay.IsVisible)
            {
                if (e.Key is Key.Escape or Key.D0 or Key.NumPad0) { CloseEvidence(); e.Handled = true; }
                return;
            }
            if (Monitoring)
            {
                if (e.Key == Key.Escape) { SetMonitorPage(false); e.Handled = true; }
                return;
            }
            if (SettingsPanel.IsVisible)
            {
                if (e.Key == Key.Escape && !settingsBusy) { ToggleSettings(); e.Handled = true; }
                return;
            }
            if (editor != null && e.Key == Key.Escape)
            {
                DismissInlineEditor(commit: false, refresh: false);
                e.Handled = true;
                return;
            }
            if (e.Key == Key.Escape)
            {
                if (DiffOverlay.IsVisible) { CloseDiff(); e.Handled = true; }
                else if (CmdInput.Text.Length > 0) { ClearCmd(); e.Handled = true; }
                else if (!ConfigLocked && selectedRowIds.Count > 0) { selectedRowIds.Clear(); lastSelectedRowId = null; lastView = null; Refresh(); e.Handled = true; }
                else if (selectedGroup != null) { ReturnToCategory(); e.Handled = true; }
                else if (quickOnly || onlyChanged || conflictOnly || switchFilter != SwitchStateFilter.All || nonDefaultOnly || detailModule != null) { ClearDetailFilters(); ClearCommonFilters(); Refresh(); e.Handled = true; }
            }
            else if (DiffOverlay.IsVisible && (e.Key == Key.D0 || e.Key == Key.NumPad0 || e.Key == Key.Enter))
            {
                CloseDiff();
                e.Handled = true;
            }
            else if (ActiveScope == null && Keyboard.Modifiers == ModifierKeys.Control)
            {
                if (e.Key == Key.F) { DismissInlineEditor(commit: true, refresh: false); CmdInput.Focus(); CmdInput.SelectAll(); e.Handled = true; }
                else if (e.Key == Key.F9) { DismissInlineEditor(commit: true, refresh: false); RequestReload(); e.Handled = true; }
                else if (e.Key == Key.Z && !CmdInput.IsKeyboardFocused && (editor == null || !editor.IsKeyboardFocusWithin)) { DismissInlineEditor(commit: false, refresh: false); DoUndo(); e.Handled = true; }
            }
        };

        PreviewMouseDown += (_, e) => {
            if (editor == null) return;
            if (e.OriginalSource is DependencyObject src &&
                (editor.IsAncestorOf(src) || ReferenceEquals(src, editor) ||
                 (editOrigin != null && (editOrigin.IsAncestorOf(src) || ReferenceEquals(src, editOrigin)))))
                return;
            bool insideStage = e.OriginalSource is DependencyObject s && StageContent.IsAncestorOf(s);
            if (insideStage)
            {
                // Avoid shifting rows under the cursor before MouseUp triggers Click.
                Dispatcher.BeginInvoke(System.Windows.Threading.DispatcherPriority.Input, () => {
                    if (editor != null && !stopped) DismissInlineEditor(commit: true, refresh: true);
                });
            }
            else
            {
                DismissInlineEditor(commit: true, refresh: false);
            }
        };

        PreviewGotKeyboardFocus += (_, e) => {
            if (ActiveScope is { } scope && e.NewFocus is DependencyObject target &&
                target != scope && !scope.IsAncestorOf(target)) { e.Handled = true; return; }
            if (editor != null && e.NewFocus is DependencyObject nextFocus &&
                !editor.IsAncestorOf(nextFocus) && !ReferenceEquals(nextFocus, editor) &&
                (editOrigin == null || (!editOrigin.IsAncestorOf(nextFocus) && !ReferenceEquals(nextFocus, editOrigin))))
            {
                Dispatcher.BeginInvoke(System.Windows.Threading.DispatcherPriority.Input, () => {
                    if (editor != null && !stopped && !editor.IsKeyboardFocusWithin)
                        DismissInlineEditor(commit: true, refresh: true);
                });
            }
        };
        SizeChanged += (_, _) => FitColumns();
        BuildCatalog();
        BindFolds();
        InitMonitorHistory();
        MonitorSwitch.Click += (_, _) => SetMonitorPage(!Monitoring);
        MonitorBack.Click += (_, _) => SetMonitorPage(false);
        InitTerminalNav();
        InitLanguageControls();
        MonitorBannerBtn.PreviewMouseDown += (_, _) => rescueOpenedByMouse = true;
        MonitorBannerBtn.Click += (_, _) => {
            if (!Monitoring || ActiveScope != null) return;
            if (StandbyLocked) { SetMonitorPage(false); ToggleSettings(); }
            else if (OverrideLocked) OpenRedModal();
        };
        SettingsBannerBtn.PreviewMouseDown += (_, _) => rescueOpenedByMouse = true;
        SettingsBannerBtn.Click += (_, _) => {
            if (!SettingsPanel.IsVisible || settingsBusy || ActiveScope != null) return;
            if (StandbyLocked)
            {
                if (pluginDetected && previewStandby) ToggleFrontendPreview();
                else RunSettings(() => SelectGameAsync());
            }
            else if (OverrideLocked)
            {
                OpenRedModal();
            }
        };
        BindBrowse();
        StageContent.IsVisibleChanged += (_, _) => {
            if (StageContent.IsVisible && StageContent.Children.OfType<DeferredLine>().Any()) ScheduleFill();
        };
        ListScroll.ScrollChanged += (_, e) => {
            if (e.OriginalSource == ListScroll) FillViewport();
        };
        if (Environment.GetCommandLineArgs().Contains("--standby"))
        {
            pluginDetected = false;
            pluginMissingReason = T("当前以 --standby 未识别预览模式启动");
        }
        LogOp(T("就绪"), T("ERA 已启动 · 识别引擎后可用 [903] 保存"), CGreen, T("输入 000 回主界面 · 100~111 配置 · 666 紧急救援"));
        Refresh();
        Closing += (_, e) => {
            if (e.Cancel) return;
            if (!handoffClosing && !coordinator.CanCloseWindow)
            {
                e.Cancel = true;
                return;
            }
            if (!host.EnableLiveDiskWorkflow || allowClose || !Live || !draft.Changes.Any()) return;
            e.Cancel = true;
            coordinator.FireAndForget(ConfirmCloseAsync);
        };
        Loaded += (_, _) => {
            StartBootTicker();
            if (host.EnableBackgroundMonitor && !Environment.GetCommandLineArgs().Contains("--standby"))
            {
                StartMonitor();
                coordinator.FireAndForget(DetectPluginOnStartupAsync);
            }
            else
            {
                startupProbeDone = true;
                lastAnnouncedMode = LockMode;
            }
        };
        Closed += (_, _) => {
            searchDebounceTimer?.Stop();
            coordinator.Stop();
            configWatcher.Dispose();
            monitorTimer.Stop();
            StopMonitorView();
            ScrambleTo(RedModalTitle, "");
            if (activeDialog != null) CloseDialog(false);
            SaveWindowPlacement();
            workspace.Dispose();
        };
    }

    void ScheduleLiveFilter()
    {
        bool fromUser = cmdUserTyping;
        cmdUserTyping = false;
        if (ActiveScope != null || suppressFilter || imeComposing) return;
        if (IsCommandText(CmdInput.Text)) return;
        if (navIndex <= 0 && CmdInput.Text.Trim().Length == 0) return;
        if (fromUser && CmdInput.Text.Length > 0)
        {
            searchDebounceTimer ??= CreateSearchDebounceTimer();
            searchDebounceTimer.Stop();
            searchDebounceTimer.Start();
            return;
        }
        ApplyLiveFilterNow();
    }

    System.Windows.Threading.DispatcherTimer CreateSearchDebounceTimer()
    {
        var timer = new System.Windows.Threading.DispatcherTimer { Interval = TimeSpan.FromMilliseconds(90) };
        timer.Tick += (_, _) => {
            timer.Stop();
            if (ActiveScope == null && !suppressFilter && !imeComposing && !IsCommandText(CmdInput.Text) &&
                (navIndex > 0 || CmdInput.Text.Trim().Length > 0))
                ApplyLiveFilterNow();
        };
        return timer;
    }

    void ApplyLiveFilterNow()
    {
        searchDebounceTimer?.Stop();
        ListScroll.ScrollToTop();
        var raw = CmdInput.Text.Trim();
        bool searching = raw.Length > 0 && !IsCommandText(raw);
        if (navIndex == 0 && searching)
            navIndex = 1;
        if (searching && lastNavWasSearching && navIndex is >= 1 and < RecorderNavIndex &&
            !Monitoring && !SettingsPanel.IsVisible)
        {
            CloseEditor();
            TrackPlace();
            RenderConfigStage(raw, true);
            return;
        }
        Refresh();
    }

    void Refresh()
    {
        inlineEditorDeferredRefresh = false;
        searchDebounceTimer?.Stop();
        UpdateRescueLine();
        var focus = RememberFocus();
        CloseEditor();
        var raw = CmdInput.Text.Trim();
        bool searching = raw.Length > 0 && !IsCommandText(raw);
        lastNavWasSearching = searching;
        if (selectedGroup != null && selectedGroup.Page + 2 != navIndex)
            selectedGroup = null;
        TrackPlace();
        UpdateHeaderAndNav(searching);
        if (navIndex == EffectsNavIndex && !searching)
        {
            lastView = null;
            RenderEffects();
            return;
        }
        if (navIndex == RecorderNavIndex && !searching)
        {
            lastView = null;
            StageContent.Children.Clear();
            RenderRecorderSettings();
            return;
        }

        if (navIndex == 0)
        {
            lastView = null;
            StageContent.Children.Clear();
            RenderHomeStage();
            return;
        }
        RenderConfigStage(raw, searching);
        focus?.Invoke();
    }
}
