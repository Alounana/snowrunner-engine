using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Threading;

public partial class EraWindow
{
    PluginTools.Observation reading { get => session.Reading; set => session.Reading = value; }
    PluginTools.Observation? incident { get => session.Incident; set => session.Incident = value; }
    bool Monitoring => MonitorShell.Visibility == Visibility.Visible;
    double monitorReturnOffset;
    DispatcherTimer? monitorWave;
    Action? drawMonitor;
    Action? monitorCapturePulse;
    MagiMonitorVisual? activeMagi;
    void OpenMonitor() => SetMonitorPage(true);

    MagiMode CurrentMonitorMode() => StandbyLocked ? MagiMode.Standby
        : OverrideLocked ? MagiMode.Override
        : detailed ? MagiMode.Detailed : MagiMode.Simple;

    void SetMonitorPage(bool show)
    {
        CloseTerminalNav();
        if (show == Monitoring || settingsBusy || ActiveScope != null) return;
        DismissInlineEditor(commit: true, refresh: false);
        if (show && SettingsPanel.IsVisible)
        {
            coordinator.InvalidateReadDomain(ReadDomain.Settings);
            StopSettingsBusyVisual(resetBusyDecor: true);
            SettingsPanel.Visibility = SettingsFooterBar.Visibility = Visibility.Collapsed;
            ConfigPanel.Visibility = FooterBar.Visibility = Visibility.Visible;
        }
        if (show) monitorReturnOffset = ListScroll.VerticalOffset;
        ConfigPanel.Visibility = FooterBar.Visibility = show ? Visibility.Collapsed : Visibility.Visible;
        MonitorShell.Visibility = MonitorFooterBar.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
        MonitorSwitch.Content = show ? T("[配置终端]") : T("[运行监测]");
        TerminalTitle.Text = show ? T("SNOWRUNNER 运行监测") : (EditingCopy ? T("SNOWRUNNER 配置副本") : T("SNOWRUNNER 配置终端"));
        Title = TerminalTitle.Text + T(" · ERA 纯字符版") + (EditingCopy ? " · " + copy!.Root : "");
        ApplyTheme();
        TrackPlace();
        if (show)
        {
            RenderMonitor();
            MonitorPanel.ScrollToTop();
            MonitorBack.Focus();
        }
        else
        {
            StopMonitorView();
            MonitorPanel.Content = null;
            ListScroll.UpdateLayout();
            ListScroll.ScrollToVerticalOffset(monitorReturnOffset);
            CmdInput.Focus();
        }
    }

    void StopMonitorView()
    {
        monitorWave?.Stop();
        monitorWave = null;
        drawMonitor = null;
        monitorCapturePulse = null;
        activeMagi = null;
        syncMonitorHistoryMeta = null;
        if (monitorHistory.Parent is Panel host) host.Children.Remove(monitorHistory);
    }

    MagiPerf CurrentMonitorPerf() => !host.EnableTheaterByDefault || !Play(StageEffect.Signal)
        ? MagiPerf.Off
        : theater == TheaterPreset.Calm ? MagiPerf.Calm : MagiPerf.Full;

    void RenderMonitor()
    {
        var root = new Grid { Margin = new Thickness(20, 16, 20, 14) };
        MonitorPanel.Content = root;
        root.ColumnDefinitions.Add(new() { Width = new GridLength(1.14, GridUnitType.Star) });
        root.ColumnDefinitions.Add(new() { Width = new GridLength(0.86, GridUnitType.Star) });
        root.RowDefinitions.Add(new() { Height = GridLength.Auto });
        root.RowDefinitions.Add(new() { Height = GridLength.Auto });

        var left = new StackPanel();
        root.Children.Add(left);

        var headRow = new DockPanel { Margin = new Thickness(0, 0, 0, 10) };
        var codeTag = Txt("MAGI // OFFLINE", "#7989B0", 11.5, true);
        codeTag.FontFamily = new System.Windows.Media.FontFamily("Consolas");
        codeTag.VerticalAlignment = VerticalAlignment.Center;
        DockPanel.SetDock(codeTag, Dock.Right);
        headRow.Children.Add(codeTag);
        var secHead = new TextBlock { FontSize = 16, FontWeight = FontWeights.Bold };
        headRow.Children.Add(secHead);
        left.Children.Add(headRow);

        var magi = activeMagi = new MagiMonitorVisual { Height = 276 };
        var magiBox = new Border
        {
            BorderThickness = new Thickness(1),
            Child = magi,
            Margin = new Thickness(0, 0, 0, 10)
        };
        left.Children.Add(magiBox);

        var readoutGrid = new Grid { Margin = new Thickness(0, 0, 0, 12) };
        for (int i = 0; i < 3; i++) readoutGrid.ColumnDefinitions.Add(new());
        (Border box, TextBlock cap, Border pillBox, TextBlock pill, TextBlock val) MakeReadout(int col, string caption)
        {
            var topRow = new DockPanel();
            var pillText = Txt("", "#8E94A0", 10, true);
            pillText.FontFamily = new System.Windows.Media.FontFamily("Consolas");
            var pillBox = new Border
            {
                BorderThickness = new Thickness(1),
                Padding = new Thickness(4, 0, 4, 0),
                Child = pillText,
                Visibility = Visibility.Collapsed
            };
            DockPanel.SetDock(pillBox, Dock.Right);
            topRow.Children.Add(pillBox);
            var capText = Txt(caption, "#7989B0", 11);
            topRow.Children.Add(capText);

            var stack = new StackPanel();
            stack.Children.Add(topRow);
            var val = Txt("", CText, 13, true);
            val.Margin = new Thickness(0, 3, 0, 0);
            val.TextTrimming = TextTrimming.CharacterEllipsis;
            stack.Children.Add(val);
            var cell = new Border
            {
                BorderThickness = new Thickness(1),
                Padding = new Thickness(10, 7, 10, 7),
                Margin = new Thickness(col == 0 ? 0 : 4, 0, col == 2 ? 0 : 4, 0),
                Child = stack
            };
            Grid.SetColumn(cell, col);
            readoutGrid.Children.Add(cell);
            return (cell, capText, pillBox, pillText, val);
        }
        var rdGame = MakeReadout(0, T("01  GAME · 游戏进程"));
        var rdEng = MakeReadout(1, T("02  PLUG · 插件引擎"));
        var rdLink = MakeReadout(2, T("03  LINK · 耦合状态"));
        left.Children.Add(readoutGrid);

        var capture = new Button { Style = (Style)Resources["CaptureBtn"], Margin = new Thickness(0, 2, 0, 8) };
        capture.Click += (_, _) => RequestCapture();
        left.Children.Add(capture);
        var status = Txt("", CText, 13, wrap: true);
        left.Children.Add(status);

        var actions = new WrapPanel { Margin = new Thickness(0, 14, 0, 0) };
        left.Children.Add(actions);
        var evidence = MakeBtn(T("[日志占用与异常现场]"), CBlue, null);
        evidence.Margin = new Thickness(0, 0, 16, 6);
        evidence.Click += (_, _) => OpenEvidence(this);
        actions.Children.Add(evidence);
        var pack = MakeBtn(T("[生成本局反馈包]"), CGold, null);
        pack.Click += (_, _) => coordinator.FireAndForget(async () => {
            if (incident is not { } current) return;
            if (exportingIncident || current.Bin != gameBin) return;
            long capturedEpoch = coordinator.Epoch;
            exportingIncident = true;
            pack.IsEnabled = false;
            try
            {
                string dest = await Task.Run(() => PluginTools.ExportIncident(current));
                if (coordinator.IsCurrent(capturedEpoch) && current.Bin == gameBin && !EditingCopy)
                {
                    RecordMonitor(T("反馈包"), T("已生成 · 请检查隐私后自行发送"), CGreen, dest);
                    RecordLocalSave(T("反馈包"), T("本局异常反馈包已生成（未上传）"), dest, CGreen);
                }
            }
            catch (Exception ex)
            {
                if (coordinator.IsCurrent(capturedEpoch) && current.Bin == gameBin && !EditingCopy)
                    RecordMonitor(T("反馈包"), T("未生成反馈包"), COrange, ex.Message);
            }
            finally
            {
                exportingIncident = false;
                if (!stopped) drawMonitor?.Invoke();
            }
        });
        actions.Children.Add(pack);

        var right = new DockPanel();
        var logHdrRow = new DockPanel { Margin = new Thickness(0, 0, 0, 10) };
        var logTools = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
        var logSub = Txt(T("每 2 秒后台观测 · 离页不丢记录"), "#7989B0", 11);
        logSub.VerticalAlignment = VerticalAlignment.Center;
        logSub.Margin = new Thickness(0, 0, 8, 0);
        logTools.Children.Add(logSub);
        var copyMonBtn = MakeBtn(T("⟨复制⟩"), "#80C8E0", CopyMonitorLogs, pad: new Thickness(4, 0, 4, 0));
        copyMonBtn.FontSize = 11.5;
        copyMonBtn.ToolTip = T("复制全部运行记录到剪贴板");
        logTools.Children.Add(copyMonBtn);
        var exportMonBtn = MakeBtn(T("⟨导出⟩"), "#88D098", ExportMonitorLogs, pad: new Thickness(4, 0, 4, 0));
        exportMonBtn.FontSize = 11.5;
        exportMonBtn.ToolTip = T("将全部运行记录导出为文本文件");
        logTools.Children.Add(exportMonBtn);
        DockPanel.SetDock(logTools, Dock.Right);
        logHdrRow.Children.Add(logTools);
        var heading = new TextBlock { FontSize = 15, FontWeight = FontWeights.Bold };
        logHdrRow.Children.Add(heading);
        DockPanel.SetDock(logHdrRow, Dock.Top);
        right.Children.Add(logHdrRow);
        var logRule = new Border { Height = 1, Margin = new Thickness(0, 0, 0, 10) };
        DockPanel.SetDock(logRule, Dock.Top);
        right.Children.Add(logRule);
        right.Children.Add(monitorHistory);
        var box = new Border { BorderThickness = new Thickness(1), Padding = new Thickness(16), Child = right };
        root.Children.Add(box);

        syncMonitorHistoryMeta = () => {
            var m = CurrentMonitorMode();
            bool sbMode = m == MagiMode.Standby;
            bool ovMode = m == MagiMode.Override;
            bool tkMode = m == MagiMode.Detailed;
            int cnt = monitorEntries.Children.Count;
            if (!followMonitor)
            {
                logSub.Text = T("⏸ 回看中 · {0}/{1} · 滚到底恢复", cnt, MonitorHistoryLimit);
                logSub.Foreground = Ink(sbMode ? "#C4C8D0" : "#E8B058");
            }
            else
            {
                logSub.Text = T("● 实时跟随 · {0}/{1} · 每 2 秒观测", cnt, MonitorHistoryLimit);
                logSub.Foreground = Ink(sbMode ? "#6E7480" : ovMode ? "#B07676" : tkMode ? "#7989B0" : "#789288");
            }
        };

        void Arrange(double width)
        {
            bool narrow = width < 820;
            magi.Height = narrow ? 236 : 276;
            monitorHistory.Height = narrow ? 300 : Math.Max(340, MonitorPanel.ActualHeight - 134);
            Grid.SetColumnSpan(left, narrow ? 2 : 1);
            Grid.SetColumnSpan(box, narrow ? 2 : 1);
            Grid.SetColumn(box, narrow ? 0 : 1);
            Grid.SetRow(box, narrow ? 1 : 0);
            left.Margin = narrow ? new Thickness(0, 0, 0, 18) : new Thickness(0, 0, 20, 0);
        }
        Arrange(MonitorPanel.ActualWidth - 40);
        root.SizeChanged += (_, e) => Arrange(e.NewSize.Width);
        MonitorPanel.SizeChanged += Resize;
        void Resize(object sender, SizeChangedEventArgs e) => Arrange(root.ActualWidth);
        root.Unloaded += (_, _) => MonitorPanel.SizeChanged -= Resize;

        var wave = monitorWave = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(33) };
        long lastTick = Environment.TickCount64;
        wave.Tick += (_, _) => {
            long now = Environment.TickCount64;
            double dt = Math.Clamp((now - lastTick) / 1000.0, 0.001, 0.05);
            lastTick = now;
            magi.Tick(dt);
        };
        monitorCapturePulse = () => magi.TriggerCapture();

        drawMonitor = () => {
            var mode = CurrentMonitorMode();
            bool tokyo = mode == MagiMode.Detailed;
            bool sb = mode == MagiMode.Standby;
            bool ov = mode == MagiMode.Override;
            var perf = CurrentMonitorPerf();
            var st = ClassifyMonitorState(reading);
            var (linkLabel, gCol, eCol, lCol) = DescribeMonitorState(st, mode);

            // 主区与右栏标题（四态语义区分）
            secHead.Inlines.Clear();
            heading.Inlines.Clear();
            if (tokyo)
            {
                secHead.Inlines.Add(new Run("┏━ ") { Foreground = Ink("#FAB387") });
                secHead.Inlines.Add(new Run(T("运行监测")) { Foreground = Ink("#7AA2F7") });
                secHead.Inlines.Add(new Run(" · MAGI TELEMETRY") { Foreground = Ink("#CBA6F7"), FontSize = 13 });
                heading.Inlines.Add(new Run(">>— ") { Foreground = Ink("#FAB387") });
                heading.Inlines.Add(new Run(T("运行记录")) { Foreground = Ink("#7AA2F7") });
                heading.Inlines.Add(new Run(" · LOG") { Foreground = Ink("#CBA6F7"), FontSize = 12 });
            }
            else if (sb)
            {
                secHead.Inlines.Add(new Run("○ ") { Foreground = Ink("#8C929C") });
                secHead.Inlines.Add(new Run(T("运行监测 · 未识别 / SNOWRUNNER")) { Foreground = Ink("#A8AEB8") });
                heading.Inlines.Add(new Run(T("○  运行记录")) { Foreground = Ink("#8A92A0") });
            }
            else if (ov)
            {
                secHead.Inlines.Add(new Run("▲ ") { Foreground = Ink("#FF6B6B") });
                secHead.Inlines.Add(new Run(T("运行监测 · 救援模式中 / SNOWRUNNER")) { Foreground = Ink("#F0D2D2") });
                heading.Inlines.Add(new Run(T("▲  运行记录 · 救援模式中")) { Foreground = Ink(CGold) });
            }
            else
            {
                secHead.Inlines.Add(new Run("◉ ") { Foreground = Ink(CGold) });
                secHead.Inlines.Add(new Run(T("运行监测 / SNOWRUNNER")) { Foreground = Ink("#D6DCD8") });
                heading.Inlines.Add(new Run(T("◇  运行记录")) { Foreground = Ink(CGold) });
            }

            // 容器配色（四态严格隔离）
            magiBox.Background = Ink(sb ? "#0A0C0F" : ov ? "#0F0304" : tokyo ? "#090E18" : "#040607");
            magiBox.BorderBrush = Ink(sb ? "#4A4E56" : ov ? "#8E2C2C" : tokyo ? "#3B4C73" : "#444444");
            box.Background = Ink(sb ? "#131519" : ov ? "#1A0707" : tokyo ? "#131929" : "#080A0C");
            box.BorderBrush = Ink(sb ? "#31353D" : ov ? "#5C1C1C" : tokyo ? "#253354" : "#2B3034");
            box.BorderThickness = ov ? new Thickness(1, 2, 1, 1) : tokyo ? new Thickness(1, 2, 1, 1) : new Thickness(1);
            logRule.Background = Ink(sb ? "#2C3038" : ov ? "#521A1A" : tokyo ? "#253354" : "#24292C");
            string dimCol = sb ? "#6E7480" : ov ? "#B07676" : tokyo ? "#7989B0" : "#808B89";
            RefreshMonitorHistoryTheme();

            string cellBg = sb ? "#14171C" : ov ? "#1F0909" : tokyo ? "#131929" : "#0A0D0F";
            string cellBd = sb ? "#31353D" : ov ? "#5C1C1C" : tokyo ? "#253354" : "#262C30";
            Thickness cellThick = (tokyo || sb || ov) ? new Thickness(2, 1, 1, 1) : new Thickness(1);
            var readouts = new[] { rdGame, rdEng, rdLink };
            var ovTargets = MagiOverrideEngine.DesiredShieldTargets(st);
            for (int i = 0; i < 3; i++)
            {
                var r = readouts[i];
                r.box.Background = Ink(cellBg);
                r.box.BorderBrush = Ink(sb ? "#525864" : ov ? "#C84040" : tokyo ? "#3B4C73" : cellBd);
                r.box.BorderThickness = cellThick;
                r.cap.Foreground = Ink(dimCol);
                if (sb)
                {
                    r.pillBox.Visibility = Visibility.Visible;
                    r.pill.Text = "OFFLINE";
                    r.pill.Foreground = Ink("#8E94A0");
                    r.pillBox.BorderBrush = Ink("#464B54");
                }
                else if (ov)
                {
                    r.pillBox.Visibility = Visibility.Visible;
                    (string txt, string fg, string bd) = st == MagiState.Crash ? ("ABORT", "#FF6070", "#A02632")
                        : ovTargets[i] >= 0.9 ? ("SHIELD", "#FFD878", "#9A6E24")
                        : ovTargets[i] >= 0.4 ? (st == MagiState.Offline ? ("STANDBY", "#FFA860", "#8C4E22") : ("HOLD", "#FFA860", "#8C4E22"))
                        : ("LOST", "#FF5050", "#B82828");
                    r.pill.Text = txt;
                    r.pill.Foreground = Ink(fg);
                    r.pillBox.BorderBrush = Ink(bd);
                }
                else
                {
                    r.pillBox.Visibility = Visibility.Collapsed;
                }
            }

            bool hasLiveTelemetry = reading.Running || reading.Alert || gameBin != null ||
                !(Is(reading.Game, "等待检测") || Is(reading.Game, "未定位") || Is(reading.Game, "独立副本"));
            codeTag.Text = EditingCopy && !hasLiveTelemetry ? "MAGI // COPY · ISOLATED"
                : sb ? "MAGI // STANDBY · NO PLUGIN"
                : ov ? st switch
                {
                    MagiState.Offline => "OVERRIDE // STANDBY",
                    MagiState.Handshake => "OVERRIDE // ENGAGING",
                    MagiState.Normal => "OVERRIDE // SHIELD ON",
                    MagiState.Loading => "OVERRIDE // LOADING",
                    MagiState.Stalled => "OVERRIDE // GAME LOST",
                    MagiState.BothStalled => "OVERRIDE // DUAL STALL",
                    MagiState.EngineLost => "OVERRIDE // PLUG LOST",
                    _ => "OVERRIDE // ABORTED"
                }
                : (EditingCopy ? "MAGI // COPY + LIVE · " : "MAGI // ") + st.ToString().ToUpperInvariant();
            codeTag.Foreground = Ink(EditingCopy && !hasLiveTelemetry ? CBlue : lCol);

            rdGame.val.Text = (EditingCopy && !hasLiveTelemetry) ? T("等待游戏（副本编辑中）") : (sb && !hasLiveTelemetry) ? T("未识别") : reading.Game; rdGame.val.Foreground = Ink(EditingCopy && !hasLiveTelemetry ? CBlue : gCol);
            rdEng.val.Text = (EditingCopy && !hasLiveTelemetry) ? T("编辑目标：当前副本") : (sb && !hasLiveTelemetry) ? T("未安装或未定位") : reading.Engine; rdEng.val.Foreground = Ink(EditingCopy && !hasLiveTelemetry ? CBlue : eCol);
            rdLink.val.Text = (EditingCopy && !hasLiveTelemetry) ? T("独立后台监测中") : linkLabel; rdLink.val.Foreground = Ink(EditingCopy && !hasLiveTelemetry ? CBlue : lCol);

            MonitorFooterTip.Text = EditingCopy ? T("当前编辑配置副本 · 后台游戏监测、抓拍与日志查看仍独立可用 · Esc 返回")
                : sb ? (hasLiveTelemetry ? T("实时遥测保持展示 · 如需管理插件配置，请前往设置终端定位或安装 · Esc 返回") : T("未检测到配套插件 · 请前往设置终端安装或指定游戏目录 · Esc 返回"))
                : ov ? T("救援模式进行中 · 个人 INI 仍可随时编辑保存（解除救援后生效） · Esc 返回")
                : T("每 2 秒检查一次 · 离开页面后仍在后台监测 · Esc 返回");

            magi.Apply(reading, mode, perf);
            if (host.EnableTheaterByDefault)
            {
                if (perf == MagiPerf.Off) wave.Stop();
                else if (!wave.IsEnabled) { lastTick = Environment.TickCount64; wave.Start(); }
            }

            capture.Tag = sb ? "Standby" : ov ? "Override" : tokyo ? "Tokyo" : "Normal";
            capture.Content = requesting ? T("░▒▓  [26] 等待游戏导出…  ▓▒░")
                : sb ? T("▪ □  [26] 封锁中 · 未识别插件，暂不可抓拍  □ ▪")
                : ov ? T("▲ ▓  [26] 立即抓拍 · 保存默认基准快照  ▓ ▲")
                : tokyo ? T("◈ ✦  [26] 立即抓拍 · 保存黑匣子快照  ✦ ◈")
                : T("░▒▓  [26] 立即抓拍 · 保存黑匣子快照  ▓▒░");
            capture.IsEnabled = !requesting;
            status.Text = requesting || !captureStatus.StartsWith(T("启动游戏")) ? captureStatus :
                sb ? T("未识别插件，暂不可抓拍；请前往设置终端安装或定位。") :
                !reading.Running ? T("启动游戏后可在这里抓拍黑匣子快照。") :
                EditingCopy ? T("当前编辑配置副本；抓拍将直接向运行中的游戏发送请求。") : T("抓拍会将当前黑匣子快照保存到本机。");
            status.Foreground = Ink(sb ? "#828894" : ov ? "#C49090" : tokyo ? "#8FA0CC" : CText);
            pack.IsEnabled = !exportingIncident;
            pack.Visibility = incident?.Archive != null ? Visibility.Visible : Visibility.Collapsed;
            pack.Content = reading == incident ? T("[生成本局反馈包]") : T("[取回上次异常现场]");
        };

        drawMonitor();
        if (followMonitor) monitorHistory.ScrollToEnd();
    }
}
