using System.IO;
using System.Diagnostics;
using System.Threading;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;

public partial class EraWindow
{
    static T? FindVisual<T>(DependencyObject root) where T : DependencyObject
    {
        for (int i = 0; i < VisualTreeHelper.GetChildrenCount(root); i++)
        {
            var child = VisualTreeHelper.GetChild(root, i);
            if (child is T match) return match;
            if (FindVisual<T>(child) is T nested) return nested;
        }
        return null;
    }

    static void CaptureElement(FrameworkElement root, string path)
    {
        root.UpdateLayout();
        var image = new RenderTargetBitmap((int)Math.Ceiling(root.ActualWidth), (int)Math.Ceiling(root.ActualHeight), 96, 96, PixelFormats.Pbgra32);
        image.Render(root);
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(image));
        using var stream = File.Open(path, FileMode.Create, FileAccess.Write);
        encoder.Save(stream);
    }

    internal void TestEntryOptions(string stem)
    {
        var root = (FrameworkElement)Content;
        string entry = "";
        var entryDialog = OpenDialogAsync("选择加载入口", EraDialogTone.Confirm,
            () => BuildEntryOptions(value => entry = value), true, "下一步", "取消返回", "⟦ 安装方式 ⟧");
        UpdateLayout();
        CaptureElement(root, stem + "_entry.png");
        var primary = DialogBody.Children.OfType<RadioButton>().ToArray();
        var advanced = DialogBody.Children.OfType<Expander>().Single();
        var extra = ((StackPanel)advanced.Content).Children.OfType<RadioButton>().ToArray();
        if (advanced.IsExpanded || entry != "Auto" || primary.Length != 3 || extra.Length != 2)
            throw new InvalidOperationException("install entry defaults");
        advanced.IsExpanded = true;
        var options = primary.Concat(extra).ToArray();
        string[] expected = ["Auto", "hid", "iphlpapi", "version", "dinput8"];
        foreach (int i in new[] { 1, 2, 3, 4, 0 })
        {
            options[i].IsChecked = true;
            if (i == 4) {
                UpdateLayout();
                CaptureElement(root, stem + "_advanced.png");
                advanced.IsExpanded = false;
            }
            if (entry != expected[i] || options.Count(o => o.IsChecked == true) != 1 ||
                advanced.Header.ToString()!.Contains("已选") != (i >= 3))
                throw new InvalidOperationException("install entry " + expected[i]);
        }

        CloseDialog(false);
        if (entryDialog.Result) throw new InvalidOperationException("install entry cancelled");
    }

    internal async Task CheckManualPreview(string bin, string package, string snapshot)
    {
        if (!PluginTools.NeedsHostChoice(bin)) throw new InvalidOperationException("missing third-party host");
        var pending = ReviewInstallAsync(bin, package);
        var options = DialogBody.Children.OfType<RadioButton>().ToArray();
        options[2].IsChecked = true;
        CloseDialog(true);
        var plan = await pending.WaitAsync(TimeSpan.FromSeconds(30));
        if (plan?.Choice.Entry != "iphlpapi" || plan.Snapshot != snapshot ||
            !plan.Preview.Contains("[PLAN] 唯一新增入口 iphlpapi.dll"))
            throw new InvalidOperationException("manual preview differs from release script");
    }

    internal async Task CheckPowerCoexistDialog(string bin, string package, string stem)
    {
        var inv = PluginTools.InstallInventory(bin, PluginLayout.Home);
        if (!PluginTools.PowerOnly(inv)) throw new InvalidOperationException("fixture must be powrprof-only");
        var pending = ReviewInstallAsync(bin, package);
        // Step 1: accept default Auto in "选择加载入口"
        if (!DialogOverlay.IsVisible || dialogCaption != "选择加载入口")
            throw new InvalidOperationException("expected entry selection dialog, got: " + dialogCaption);
        CloseDialog(true);
        // Step 2: wait for async PowerOnly coexistence dialog
        var deadline = DateTime.UtcNow.AddSeconds(15);
        while (!DialogOverlay.IsVisible || dialogCaption == "选择加载入口")
        {
            if (pending.IsCompleted) await pending;
            if (DateTime.UtcNow > deadline) throw new TimeoutException("timed out waiting for powrprof coexistence dialog");
            await Task.Delay(30);
        }
        if (!dialogCaption.Contains("powrprof.dll") || dialogCustomSeal != "⟦ 独立共存 ⟧" ||
            dialogPrimaryBtn == null || !dialogPrimaryBtn.Content.ToString()!.Contains("使用 version.dll 共存"))
            throw new InvalidOperationException($"unexpected coexist dialog: caption={dialogCaption}, seal={dialogCustomSeal}, btn={dialogPrimaryBtn?.Content}");
        UpdateLayout();
        CaptureElement((FrameworkElement)Content, stem + "_power_coexist.png");
        CloseDialog(true);
        var plan = await pending.WaitAsync(TimeSpan.FromSeconds(30));
        if (plan?.Choice.Entry != "version" || !plan.Preview.Contains("[PLAN] 唯一新增入口 version.dll"))
            throw new InvalidOperationException("powrprof coexist fallback preview mismatch: " + plan?.Preview);
    }

    internal void TestAndCapture(string pngPath)
    {
        StopBootTicker();
        TestBrowse();
        var root = (FrameworkElement)Content;
        string stem = Path.Combine(Path.GetDirectoryName(pngPath) ?? ".", Path.GetFileNameWithoutExtension(pngPath));

        TestDetailedView(stem);
        CheckLogPresets();
        var capacity = draft.Values[("240Hz", "HistoryLimitMiB")];
        if (!capacity.F.Restart || capacity.F.Default != 256 || capacity.F.Min != 16 || capacity.F.Max != 4096)
            throw new Exception("历史容量字段");
        CmdInput.Text = "28 513";
        RunCommand();
        if (navIndex != RecorderNavIndex || capacity.Current != 513) throw new Exception("自定义历史容量");
        // #37: Out-of-range numeric value (4097 > Max 4096) is allowed with range warning; negative/non-int still rejected.
        CmdInput.Text = "28 4097";
        RunCommand();
        if (capacity.Current != 4097 || !capacity.OutOfRange) throw new Exception("历史容量超范围应允许写入并提示");
        DoUndo();
        if (capacity.Current != 513) throw new Exception("撤销超范围历史容量");
        DoUndo();
        if (capacity.Changed) throw new Exception("撤销历史容量");
        UpdateLayout();
        string evidence=PluginTools.CrashEvidence("FATAL EXCEPTION (VEH)\r\nBuildID=UT\r\nExceptionCode=C0000005  Address=0\r\n"+
            "AccessOp=READ  FaultAddr=0\r\nModule=C:\\private\\sample.dll  RVA=0x123\r\n  #01  game.exe+0x1234\r\n"+
            "--- Recent Blackbox Samples ---\r\n    70ms  g=2 thr=1 brk=0 spd=35.20 v=(0,1,0) |w|=2 dt=4.1\r\n","UT");
        string mismatchEvidence = PluginTools.CrashEvidence("FATAL EXCEPTION (VEH)\nBuildID=OTHER\nExceptionCode=C0000005","UT");
        if(!evidence.Contains("sample.dll") || evidence.Contains("private") || !evidence.Contains("game.exe") ||
           !evidence.Contains("35.20 km/h") || !evidence.Contains("读取内存") ||
           !mismatchEvidence.Contains("0xC0000005") || !mismatchEvidence.Contains("OTHER"))
            throw new Exception("崩溃摘要");
        if(PluginTools.WindowHealth(29,false,false,false).Stalled ||
           PluginTools.WindowHealth(60,true,true,false).Stalled ||
           !PluginTools.WindowHealth(120,true,true,true).Stalled ||
           !PluginTools.WindowHealth(30,false,true,false).Stalled) throw new Exception("窗口观测");
        var now=DateTime.UtcNow;
        var old=new PluginTools.Incident("","","",now.AddDays(-10),"",true);
        if(PluginTools.Expired(old,0,now) || PluginTools.Expired(old with {Registered=false},1,now) ||
           !PluginTools.Expired(old,10,now)) throw new Exception("保全期限");
        foreach(var (command,section,key,want) in new[] {
            ("31 1500","SR_Coop","CoopDiagSummaryMs",1500),("32 256","SR_Coop","CoopDiagMask",256),
            ("33 0","240Hz","PhysicsAutoCapture",0),("34 4","240Hz","AutoCaptureCount",4),
            ("35 6","240Hz","ManualCaptureCount",6),("36 12","240Hz","CaptureCooldownSec",12),
            ("37 12","240Hz","HistorySessions",12),("38 90","240Hz","IncidentDays",90)
        }) {
            CmdInput.Text=command;
            RunCommand();
            if(draft.Changes.Single()!=draft.Values[(section,key)] || draft.Changes.Single().Current!=want)
                throw new Exception("记录设置 "+command);
            DoUndo();
        }
        UpdateLayout();
        var mask = draft.Values[("SR_Coop","CoopDiagMask")];
        draft.Set(mask,257);
        Refresh();
        void Range(bool on) => RowButtons(StageContent).Single(b => Equals(b.Tag,on)).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        Range(false);
        if(mask.Current!=256) throw new Exception("联机范围保留高位");
        Range(true);
        if(mask.Current!=511) throw new Exception("联机范围开启");
        draft.Reset();
        Refresh();
        var fileLimits = RowButtons(StageContent).Where(b => b.Tag is Value v &&
            v.F.Key.StartsWith("Log") && v.F.Key.EndsWith("MiB")).ToArray();
        if (fileLimits.Length != 10 || fileLimits.Sum(b => ((Value)b.Tag).F.Default) != 16)
            throw new Exception("各文件容量");
        var traceLimit = draft.Values[("240Hz", "LogTraceMiB")];
        var traceButton = fileLimits.Single(b => ReferenceEquals(b.Tag,traceLimit));
        traceButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (numberInput == null) throw new Exception("跟踪容量输入");
        numberInput.Text = "8";
        traceButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (draft.Changes.Single()!=traceLimit || traceLimit.Current!=8 || capacity.Changed)
            throw new Exception("独立调整跟踪容量");
        DoUndo();
        CaptureElement(root, stem + "-history-limit.png");
        navIndex = 0;
        Refresh();
        if (PluginTools.SnapshotClue("121314_NAN_INF_2.log")=="" ||
            PluginTools.SnapshotClue("121314_MANUAL_F12.log")!="" ||
            !PluginTools.ExitClue(0,"").Contains("正常退出") ||
            PluginTools.ExitClue(0,"UEF").Contains("正常退出") ||
            !PluginTools.ExitClue(0xc0000005,"").Contains("内存") ||
            !PluginTools.ExitClue(1,"").Contains("原因未明")) throw new Exception("退出线索分类");
        OpenMonitor();
        UpdateLayout();
        if (!Monitoring || ConfigPanel.IsVisible || FooterBar.IsVisible || !MonitorFooterBar.IsVisible || drawMonitor == null || OwnedWindows.Count != 0)
            throw new Exception("监测必须在主窗口内");
        CaptureElement(root,stem+"-monitor.png");
        TestMonitorHistory(root, stem);
        MonitorBack.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (Monitoring || !ConfigPanel.IsVisible || navIndex != 0 || drawMonitor != null || monitorWave != null) throw new Exception("退出监测页");

        // 0) 初始全部默认时顶栏应为绿色「标准 · 默认配置单」，且主界面黑匣子区无冗余快捷入口、横线补全
        Refresh();
        UpdateLayout();
        if (HeaderModeBadge.Text != "⟦ 标准 · 默认配置单 ⟧" || !ReferenceEquals(HeaderModeBadge.Foreground, Ink("#70C070")))
            throw new InvalidOperationException("header mode badge default state");
        if (TopRailM.Text.Length < 300 || MidRailM.Text.Length < 300 || BotMidRailM.Text.Length < 300 || BotRailM.Text.Length < 300)
            throw new InvalidOperationException("outer horizontal rails too short");
        if (RowButtons(StageContent).Any(b => b.Content?.ToString() is "⟨27⟩ 运行监测" or "⟨110⟩ 黑匣子与日志设置"))
            throw new InvalidOperationException("redundant capture shortcut links should be removed");
        var homeRedBtn = RowButtons(StageContent).Single(b => ReferenceEquals(b.Style, Resources["RedBtn"]));
        if (homeRedBtn.Parent is StackPanel homeRedStack && homeRedStack.Children.OfType<TextBlock>().Any())
            throw new InvalidOperationException("home 666 button should not have hint text above it");
        if (!homeRedBtn.Content.ToString()!.Contains("░▒▓") || !homeRedBtn.Content.ToString()!.Contains("▓▒░"))
            throw new InvalidOperationException("home 666 button flank decorations missing");
        CaptureElement(root, stem + "_home_idle.png");

        // 1) 主界面截图（演示三模块 + 黑匣子 + 大红按钮滚动着重框 + 右侧操作记录）
        draft.Set(draft.Values[("240Hz", "DriveTorque")], 1.3m);
        draft.Set(draft.Values[("SR_Tweaks", "FuelMultiplier")], 0.5m);
        ToggleModule(12); // 展示关闭 SR_Coop 的联动警告
        ToggleModule(12); // 恢复开启
        LogOp("提示", "点 [666] 可打开紧急救援页", CGold);
        navIndex = 0;
        Refresh();
        RedFrameAnimated = true;
        UpdateLayout();
        var homeMarquee = FindVisual<RedMarqueeFrame>(StageContent);
        if (homeMarquee == null || homeMarquee.Mode != "Normal" || homeMarquee.AllowScroll || homeMarquee.IsActivelyScrolling)
            throw new InvalidOperationException("home red marquee must stay static");
        CaptureElement(root, pngPath);
        RedFrameAnimated = false;
        UpdateLayout();
        CaptureElement(root, stem + "_red_static.png");

        TestEntryOptions(stem);

        // 1b) 通用纯字符弹窗回归：[903] 结构化保存确认、短窗 140% 缩放、完成通知与高危确认
        var sampleChanges = draft.Changes.ToArray();
        var saveTask = OpenDialogAsync("备份并保存游戏配置", EraDialogTone.Confirm,
            () => BuildSaveDialogBody(@"E:\steam\steamapps\common\SnowRunner\Sources\Bin",
                ["240Hz.ini", "SR_Tweaks.ini"], sampleChanges),
            true, "备份并保存", "取消返回", "⟦ 903 保存 ⟧");
        UpdateLayout();
        if (!DialogOverlay.IsVisible || ActiveScope != DialogOverlay || dialogPrimaryBtn == null || dialogSecondaryBtn == null)
            throw new InvalidOperationException("save dialog open failed");
        CaptureElement(root, stem + "_dialog_save.png");
        double saveNormalH = Height;
        Height = MinHeight;
        SetScale(1.4);
        UpdateLayout();
        if (DialogFooter.TranslatePoint(new Point(0, DialogFooter.ActualHeight), DialogOverlay).Y > DialogOverlay.ActualHeight + 2)
            throw new InvalidOperationException("save dialog footer clipped at 140%");
        CaptureElement(root, stem + "_dialog_save_short.png");
        SetScale(1.0);
        Height = saveNormalH;
        UpdateLayout();
        CloseDialog(false);
        if (DialogOverlay.IsVisible || saveTask.Result)
            throw new InvalidOperationException("save dialog cancel failed");

        var okTask = ShowNoticeAsync("保存完成",
            "游戏配置已写入磁盘，将在下次启动游戏时生效。\n\n原文件自动备份目录：\nE:\\steam\\steamapps\\common\\SnowRunner\\Sources\\Bin\\.SRConfig\\20261220_175500",
            EraDialogTone.Success, "确定", "⟦ 已保存 ⟧");
        UpdateLayout();
        CaptureElement(root, stem + "_dialog_success.png");
        CloseDialog(true);
        if (!okTask.IsCompletedSuccessfully) throw new InvalidOperationException("notice dialog close failed");

        var dangerTask = ConfirmAsync("删除插件",
            "E:\\steam\\steamapps\\common\\SnowRunner\\Sources\\Bin\n\nSR_Engine.asi\ndinput8.dll\n\n仅移走以上文件，在 _backups 中保留可恢复副本。其他插件、INI、存档、日志与旧备份不变。\n\n确认从游戏中移除？",
            EraDialogTone.Danger, "确认移除", "保留插件", "⟦ 高危操作 ⟧");
        UpdateLayout();
        CaptureElement(root, stem + "_dialog_danger.png");
        CloseDialog(true);
        if (!dangerTask.Result) throw new InvalidOperationException("danger dialog confirm failed");

        // Use only our own test PID. Never contact a running game from the UI test.
        {
            int selfPid = Environment.ProcessId;
            if (EngineIpcClient.Reload(selfPid, 100).Status != EngineIpcCallStatus.Unavailable)
                throw new InvalidOperationException("absent ipc pipe reload");
            if (EngineIpcClient.Capture(selfPid, 100).Status != EngineIpcCallStatus.Unavailable)
                throw new InvalidOperationException("absent ipc pipe capture");
            string pipeName = EngineIpcClient.PipeShortName(selfPid);
            using var cts = new CancellationTokenSource(5000);
            var serverTask = Task.Run(async () =>
            {
                for (int round = 0; round < 2; round++)
                {
                    using var srv = new System.IO.Pipes.NamedPipeServerStream(pipeName,
                        System.IO.Pipes.PipeDirection.InOut, 1,
                        System.IO.Pipes.PipeTransmissionMode.Byte,
                        System.IO.Pipes.PipeOptions.Asynchronous);
                    await srv.WaitForConnectionAsync(cts.Token);
                    using var reader = new StreamReader(srv, System.Text.Encoding.UTF8, false, 256, leaveOpen: true);
                    string? req = await reader.ReadLineAsync(cts.Token);
                    string resp = req?.Contains("\"capture\"") == true
                        ? $"{{\"v\":1,\"ok\":true,\"cmd\":\"capture\",\"seq\":2,\"pid\":{selfPid},\"capture_id\":7,\"reason\":\"ok\",\"file\":\"120000_MANUAL_F12.log\"}}\n"
                        : $"{{\"v\":1,\"ok\":true,\"cmd\":\"reload\",\"seq\":1,\"pid\":{selfPid},\"reloaded\":3,\"failed_mod\":\"\",\"error\":0}}\n";
                    byte[] bytes = System.Text.Encoding.UTF8.GetBytes(resp);
                    await srv.WriteAsync(bytes, cts.Token);
                    await srv.FlushAsync(cts.Token);
                }
            }, cts.Token);
            Thread.Sleep(40);
            var reloadCall = EngineIpcClient.Reload(selfPid, 1500);
            if (reloadCall.Status != EngineIpcCallStatus.Ok || reloadCall.Response is not { Ok: true, Reloaded: 3 })
                throw new InvalidOperationException("ipc reload signal");
            Thread.Sleep(40);
            var capCall = EngineIpcClient.Capture(selfPid, 1500);
            if (capCall.Status != EngineIpcCallStatus.Ok || capCall.Response is not { Ok: true, CaptureId: 7, CaptureFile: "120000_MANUAL_F12.log" })
                throw new InvalidOperationException("ipc capture signal");
            serverTask.GetAwaiter().GetResult();
        }
        CmdInput.Text = "111";
        RunCommand();
        Button EffectButton(StageEffect id) => RowButtons(StageContent).Single(b => Equals(b.Tag, id));
        if (navIndex != EffectsNavIndex || RowButtons(StageContent).Count(b => b.Tag is StageEffect) != effects.Length)
            throw new InvalidOperationException("effect switches");
        EffectButton(StageEffect.Typing).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (theater != TheaterPreset.Custom || EnabledFor(StageEffect.Typing) || !EnabledFor(StageEffect.Cipher) || !EnabledFor(StageEffect.RedFrame))
            throw new InvalidOperationException("custom effect");
        EffectButton(StageEffect.RedFrame).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (EnabledFor(StageEffect.RedFrame))
            throw new InvalidOperationException("red frame effect toggle");
        EffectButton(StageEffect.RedFrame).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (!EnabledFor(StageEffect.RedFrame))
            throw new InvalidOperationException("red frame effect restore");
        EffectButton(StageEffect.Transition).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (EnabledFor(StageEffect.Transition))
            throw new InvalidOperationException("transition banner effect toggle");
        EffectButton(StageEffect.Transition).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (!EnabledFor(StageEffect.Transition))
            throw new InvalidOperationException("transition banner effect restore");
        CaptureElement(root, stem + "_effects.png");
        for (int i = 0; i < 4; i++) TheaterBtn.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (theater != TheaterPreset.Custom || EnabledFor(StageEffect.Typing))
            throw new InvalidOperationException("restore effect");
        SetEffects(TheaterPreset.Full);
        CmdInput.Text = "110";
        RunCommand();
        if (navIndex != RecorderNavIndex || StageContent.Children.OfType<Grid>().Count() < 6)
            throw new InvalidOperationException("recorder settings");
        CaptureElement(root, stem + "_recorder.png");

        CheckRecorderRows(false);
        SettingsSwitch.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        string initialReport = SettingsReport.Text;
        bool Selected(Button b) => System.Windows.Automation.AutomationProperties.GetItemStatus(b) == "已选";
        InstallPluginManual.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (!Selected(InstallPluginManual) || Selected(InstallPluginAuto) || !Selected(PackLogsAuto))
            throw new InvalidOperationException("independent installation mode");
        PackLogsManual.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        InstallPluginAuto.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (!Selected(PackLogsManual) || Selected(PackLogsAuto) || !Selected(InstallPluginAuto) ||
            !Selected(ImportConfigFiles) || SettingsReport.Text != initialReport || settingsBusy)
            throw new InvalidOperationException("mode selection must not execute");
        ExportConfigOne.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        var tweaks = ExportConfigChoices.Children.OfType<Button>().Single(b => Equals(b.Tag, "SR_Tweaks.ini"));
        tweaks.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (!Selected(tweaks) || !Selected(BackupConfigAll) || BackupConfigChoices.IsVisible || !RestoreConfig.IsVisible)
            throw new InvalidOperationException("independent INI selection");
        BackupConfigOne.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        if (!BackupConfigChoices.IsVisible || !Selected(tweaks) || SettingsReport.Text != initialReport)
            throw new InvalidOperationException("backup scope");
        CaptureElement(root, stem + "_settings.png");
        if (!SettingsDecorHost.IsVisible || SettingsDecorContent.Children.Count == 0 ||
            !SettingActions.IsAncestorOf(SimpleViewBtn) || !SettingActions.IsAncestorOf(DetailedViewBtn))
            throw new InvalidOperationException("settings view switcher placement");
        SettingsHelpBtn.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        if (SettingsReport.Text != initialReport || !SettingsFooterBar.IsVisible)
            throw new InvalidOperationException("settings help restore");
        var actions = new[] { InstallPlugin, RemovePlugin, ImportConfig, ExportConfig, BackupConfig, RestoreConfig, PackLogs, SendLogs };
        // 卸载位于修复右侧，只有各行首按钮应左对齐。
        var offsets = actions.Where(b => b != RemovePlugin).Append(RepairPlugin).Select(b => b.TranslatePoint(new Point(b.Padding.Left, 0), SettingActions).X);
        if (!RepairPlugin.IsVisible || offsets.Max() - offsets.Min() > 1 ||
            RemovePlugin.TranslatePoint(new Point(), SettingActions).X <
            RepairPlugin.TranslatePoint(new Point(RepairPlugin.ActualWidth, 0), SettingActions).X &&
            RemovePlugin.TranslatePoint(new Point(), SettingActions).Y <
            RepairPlugin.TranslatePoint(new Point(0, RepairPlugin.ActualHeight), SettingActions).Y) throw new InvalidOperationException("settings alignment");
        if (!SettingsPanel.IsVisible || ConfigPanel.IsVisible ||
            actions.Concat([DownloadPlugin, CheckPlugins, BackupConfig, InstallPluginAuto, InstallPluginManual,
                PackLogsAuto, PackLogsManual, ImportConfigFiles, ImportConfigFolder]).Any(b => !b.IsVisible))
            throw new InvalidOperationException("settings panel");
        var sample = new PluginTools.Diagnosis("文件 · 已安装\n引擎 · 路径已映射\n进程监视 · 发现事件", "引擎 · mods\\SR_Engine.dll\n入口文件 · version.dll\n配置 · mods\\240Hz.ini");
        ShowDiagnosis(sample);
        CaptureElement(root, stem + "_diagnosis.png");
        if (!Diagnosis.IsVisible || SettingsReport.ActualWidth < 180 || !ExportDiagnosis.IsVisible ||
            FindVisual<CheckBox>(Diagnosis) != null || Evidence.Text != sample.Summary || SettingsReport.Text != sample.Detail)
            throw new InvalidOperationException("diagnosis columns");
        var folder = Directory.CreateTempSubdirectory("SRConfig-诊断-");
        try
        {
            var time = new DateTime(2026, 12, 23, 9, 8, 7, 123);
            string path = SaveDiagnosis(folder.FullName, sample, time);
            string report = File.ReadAllText(path);
            if (Path.GetFileName(path) != "SRConfig_环境诊断_20261223_090807_123.txt" ||
                !report.Contains(sample.Summary) || !report.Contains(sample.Detail) || report.Contains("自报"))
                throw new InvalidOperationException("diagnosis export");
            try
            {
                SaveDiagnosis(folder.FullName, new("other", "other"), time);
                throw new InvalidOperationException("overwrote diagnosis");
            }
            catch (IOException) { }
            if (File.ReadAllText(path) != report) throw new InvalidOperationException("changed diagnosis");
        }
        finally { folder.Delete(true); }
        RenderBackups("test", [
            new("test", DateTime.UtcNow, "手动", ["240Hz.ini", "SR_Coop.ini", "SR_Tweaks.ini"]),
            new("test", DateTime.UtcNow.AddHours(-1), "自动", ["SR_Tweaks.ini"])
        ]);
        CaptureElement(root, stem + "_backups.png");
        if (Diagnosis.IsVisible || !BackupScroll.IsVisible || SettingsReport.IsVisible || RowButtons(BackupRows).Count() != 6)
            throw new InvalidOperationException("backup list");
        Report("操作说明", initialReport);
        SettingsSwitch.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        if (navIndex != RecorderNavIndex || !ConfigPanel.IsVisible || !FooterBar.IsVisible)
            throw new InvalidOperationException("settings return");
        var log = draft.Values[("SR_Tweaks", "Log")];
        var before = log.Current;
        var level = bbDiagLevel;
        void Pick(int rowIndex, int buttonIndex)
        {
            var row = StageContent.Children.OfType<Grid>().ElementAt(rowIndex);
            ((Button)row.Children.OfType<WrapPanel>().Single().Children[buttonIndex])
                .RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }
        Pick(3, 1);
        Pick(5, 1);
        if (bbDiagLevel != 1 || log.Current == before || draft.Changes.Count(v => v.F.Key == "Log") != 1)
            throw new InvalidOperationException("recorder controls");
        DoUndo();
        DoUndo();
        if (bbDiagLevel != level || log.Current != before) throw new InvalidOperationException("recorder undo");

        // 2) 配置终端截图（顺带核验自定义玩家配置单蓝色与 [904] 恢复默认切回绿色）
        navIndex = 1;
        draft.Set(draft.Values[("SR_Tweaks", "AutoAWD")], 0m);
        Refresh();
        if (HeaderModeBadge.Text != "⟦ 自定义 · 玩家配置单 ⟧" || !ReferenceEquals(HeaderModeBadge.Foreground, Ink("#68B8F0")))
            throw new InvalidOperationException("header mode badge custom state");
        CaptureElement(root, stem + "_cfg.png");
        DoDefaults();
        if (HeaderModeBadge.Text != "⟦ 标准 · 默认配置单 ⟧" || !ReferenceEquals(HeaderModeBadge.Foreground, Ink("#70C070")))
            throw new InvalidOperationException("header mode badge restore default state");
        DoUndo();
        if (HeaderModeBadge.Text != "⟦ 自定义 · 玩家配置单 ⟧" || !ReferenceEquals(HeaderModeBadge.Foreground, Ink("#68B8F0")))
            throw new InvalidOperationException("header mode badge undo back to custom");

        // 3) 大红按钮弹窗截图
        navIndex = 0;
        draft.Reset();
        Refresh();
        foreach (int pair in Enumerable.Range(0, 4))
        {
            var ice = draft.Values[("240Hz", "IceTerrainRestore")];
            var rut = draft.Values[("SR_Tweaks", "SoilRutLimit")];
            draft.Set(ice, pair & 1);
            draft.Set(rut, pair >> 1);
            if (StandardRescue.Target(ice.F) != 0 || StandardRescue.Target(rut.F) != 0 ||
                ice.Current != (pair & 1) || rut.Current != (pair >> 1))
                throw new InvalidOperationException("terrain targets changed personal draft");
            if (draft.Changes.Any())
            {
                OpenRedModal();
                if (!RedConfirmBtn.IsVisible || !RedAdvisoryHost.IsVisible || !RescueAdvisoryText().Contains("未保存草稿"))
                    throw new InvalidOperationException("dirty draft should show advisory card and allow rescue");
                if (pair == 1)
                {
                    UpdateLayout();
                    CaptureElement(root, stem + "_red_advisory.png");
                }
                ApplyRedConfirm();
                if (!forceDefaultOverride || !draft.Changes.Any())
                    throw new InvalidOperationException("rescue confirm should succeed and preserve draft");
                OpenRedModal();
                ApplyRedConfirm();
                if (forceDefaultOverride || !draft.Changes.Any())
                    throw new InvalidOperationException("rescue release should preserve draft");
            }
            draft.Reset();
        }
        TestRescueInteraction();
        int beforeRed = CountTotalChanges();
        OpenRedModal();
        UpdateLayout();
        RedCheckBtn.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (CountTotalChanges() != beforeRed || forceDefaultOverride || !RedSection2Title.Text.Contains(StandardRescue.Policy))
            throw new InvalidOperationException("read-only rescue");
        CloseRedModal();
        OpenRedModal();
        RedFrameAnimated = true;
        UpdateLayout();
        var modalMarquee = FindVisual<RedMarqueeFrame>(RedConfirmBtn);
        if (modalMarquee == null || modalMarquee.Mode != "Normal" || !modalMarquee.AllowScroll || modalMarquee.Direction != 1)
            throw new InvalidOperationException("modal red marquee missing or wrong direction");
        if (RedModalFrame.Mode != "Normal" || !RedModalFrame.AllowScroll || RedModalFrame.Direction != -1 || RedModalFrame.Variant != "Calm")
            throw new InvalidOperationException("modal outer calm frame misconfigured");
        // 验证进入覆盖态：未悬停平静（Bold=3 / Calm=5），悬停提速（Bold=1 / Calm=2）
        if (modalMarquee.CurrentDivider != 3 || RedModalFrame.CurrentDivider != 5)
            throw new InvalidOperationException("normal idle divider mismatch");
        int mp0 = modalMarquee.Phase;
        int op0 = RedModalFrame.Phase;
        modalMarquee.AdvanceStep();
        modalMarquee.AdvanceStep();
        RedModalFrame.AdvanceStep();
        RedModalFrame.AdvanceStep();
        if (modalMarquee.Phase != mp0 + 2 || RedModalFrame.Phase != op0 + 2)
            throw new InvalidOperationException("modal dual ring step failed");
        CaptureElement(root, stem + "_red.png");
        RedFrameAnimated = false;

        var body = (StackPanel)RedBody.Content;
        if (RedBody.ScrollableHeight == 0 && Math.Abs(RedBody.ActualHeight - body.DesiredSize.Height) > 2)
            throw new InvalidOperationException("red dialog empty space");
        var normalHeight = Height;
        Height = MinHeight;
        SetScale(1.4);
        UpdateLayout();
        if (RedBody.ScrollableHeight <= 0 || RedBody.ActualHeight >= RedOverlay.ActualHeight)
            throw new InvalidOperationException("red dialog overflow");
        RedBody.ScrollToEnd();
        CaptureElement(root, stem + "_red_short.png");
        if (RedBody.ScrollableHeight - RedBody.VerticalOffset > 1)
            throw new InvalidOperationException("red dialog actions inaccessible");
        RedBody.ScrollToTop();
        SetScale(1);
        Height = normalHeight;
        UpdateLayout();

        // 4) 交互断言：含 [666] 全面覆盖锁定、左上角三条指导信息与左栏「保守功能配置」独立开关验证
        ApplyRedConfirm();
        if (!forceDefaultOverride || CountTotalChanges() != beforeRed + 1 ||
            !OverrideBannerText.Text.Contains("救援") ||
            RescueLine.Visibility != Visibility.Visible)
            throw new InvalidOperationException("red confirm failed");
        UpdateLayout();
        if (cautiousNavBtn == null || !ReferenceEquals(NavList.Children[0], cautiousNavBtn) ||
            (string)cautiousNavBtn.Content != "保守功能配置" || (string?)cautiousNavBtn.Tag != "[关]")
            throw new InvalidOperationException("cautious sidebar switch missing in override mode");
        var allCfgBtn = RowButtons(NavList).First(b => ((string)b.Content).StartsWith("[100]"));
        var cautiousCap = (TextBlock)cautiousNavBtn.Template.FindName("Caption", cautiousNavBtn);
        var allCfgCap = (TextBlock)allCfgBtn.Template.FindName("Caption", allCfgBtn);
        if (Math.Abs(cautiousCap.TranslatePoint(new Point(), NavList).X - allCfgCap.TranslatePoint(new Point(), NavList).X) > 1)
            throw new InvalidOperationException("cautious sidebar switch misaligned with [100]");
        var cautiousFg = ((SolidColorBrush)cautiousNavBtn.Foreground).Color;
        if (cautiousFg.G <= cautiousFg.R || cautiousFg.B <= cautiousFg.R)
            throw new InvalidOperationException("cautious sidebar switch should use contrasting color against red override bg");
        cautiousNavBtn.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        var cat100Changed = NavList.Children.OfType<StackPanel>()
            .SelectMany(sp => sp.Children.OfType<TextBlock>())
            .FirstOrDefault(tb => Equals(tb.Tag, "cat-changed:-1"));
        if (!CautiousActive || cautiousNavBtn == null || (string?)cautiousNavBtn.Tag != "[开]" ||
            !OverrideBannerText.Text.Contains("保守救援") ||
            cat100Changed == null || !cat100Changed.Text.Contains("改动 18"))
            throw new InvalidOperationException("cautious sidebar switch toggle on failed");
        cautiousNavBtn.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        if (CautiousActive || cautiousNavBtn == null || (string?)cautiousNavBtn.Tag != "[关]")
            throw new InvalidOperationException("cautious sidebar switch toggle off failed");
        CaptureElement(root, stem + "_override.png");
        _ = ShowRescueGuideAsync();
        UpdateLayout();
        CaptureElement(root, stem + "_rescue_guide.png");
        CloseDialog(true);
        decimal lockedFirst = draft.Values[("240Hz", "DriveTorque")].Current;
        bool lockedHz = modHz240;
        int lockedDiag = bbDiagLevel;
        // #37: During [666] rescue, editing personal INI and blackbox/diag settings is allowed with notice.
        CmdInput.Text = "01 4";
        RunCommand();
        if (draft.Values[("240Hz", "DriveTorque")].Current == lockedFirst)
            throw new InvalidOperationException("personal INI edit should be allowed during rescue");
        CmdInput.Text = "10";
        RunCommand();
        if (!IsModuleDisabledInRescue("240Hz"))
            throw new InvalidOperationException("rescue module 10 mask toggle on failed");
        CmdInput.Text = "10";
        RunCommand();
        if (IsModuleDisabledInRescue("240Hz"))
            throw new InvalidOperationException("rescue module 10 mask toggle off failed");
        CmdInput.Text = "23 3";
        RunCommand();
        if (bbDiagLevel != 3)
            throw new InvalidOperationException("diag level edit should be allowed during rescue");
        DoUndo();
        if (bbDiagLevel != lockedDiag)
            throw new InvalidOperationException("undo during rescue failed");
        DoReset();
        if (draft.Values[("240Hz", "DriveTorque")].Current != lockedFirst || modHz240 != lockedHz || bbDiagLevel != lockedDiag || !forceDefaultOverride)
            throw new InvalidOperationException("reset during rescue should restore personal draft while keeping rescue");
        // 验证设置终端紧急覆盖态：暗红底色、顶部横幅、铭牌、欢迎框、安装拦截与横幅打开救援页
        SettingsSwitch.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        if (!SettingsPanel.IsVisible || !SettingsModeBanner.IsVisible ||
            !SettingsBannerLead.Text.Contains("紧急救援") ||
            !SettingsBannerBtn.Content.ToString()!.Contains("666 救援") ||
            !SettingsModeSeal.Text.Contains("666 覆盖锁定") ||
            !SettingsStatePill.Text.Contains("覆盖锁") ||
            ((SolidColorBrush)Background).Color != Color.FromRgb(0x12, 0x03, 0x03) ||
            DetailTokyoFrame)
            throw new InvalidOperationException("settings override state");
        CaptureElement(root, stem + "_settings_override.png");
        // 安装与更新共用按钮。指定空白首装现场，避免弹出选目录窗口。
        var installRoot = Directory.CreateTempSubdirectory("SR-override-");
        string? previousBin = gameBin;
        try
        {
            gameBin = installRoot.FullName;
            File.WriteAllText(Path.Combine(gameBin, "SnowRunner.exe"), "");
            if (PluginTools.ProgramAction(gameBin, false) != "Install")
                throw new InvalidOperationException("expected fresh install");
            foreach (var action in new[] { InstallPlugin })
            {
                Report("等待操作", "");
                action.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                UpdateLayout();
                if (settingsBusy || !OverrideLocked || !SettingsStatePill.Text.Contains("已拦截") ||
                    !SettingsReport.Text.Contains("[666]") || SettingsStatus.Text.Contains("自动运行失败"))
                    throw new InvalidOperationException("settings override block: " + action.Name + " " + SettingsReport.Text);
            }
            if (installRoot.GetFileSystemInfos().Single().Name != "SnowRunner.exe")
                throw new InvalidOperationException("blocked action changed install directory");
        }
        finally
        {
            gameBin = previousBin;
            installRoot.Delete(true);
        }
        SettingsHelpBtn.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        SettingsBannerBtn.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        if (!SettingsPanel.IsVisible || !RedOverlay.IsVisible)
            throw new InvalidOperationException("settings override banner unlock");
        CloseRedModal();
        ToggleSettings();
        CmdInput.Text = "666";
        RunCommand();
        RedFrameAnimated = true;
        UpdateLayout();
        var relMarquee = FindVisual<RedMarqueeFrame>(RedConfirmBtn);
        if (!RedPolicyNote.Text.Contains("恢复个人配置") || relMarquee == null || relMarquee.Mode != "Release" || RedModalFrame.Mode != "Release")
            throw new InvalidOperationException("release modal mode mismatch");
        // 验证解除覆盖态镜像流速：未悬停即为快速（Bold=1 / Calm=2，与进入态悬停完全同速）
        if (relMarquee.CurrentDivider != 1 || RedModalFrame.CurrentDivider != 2)
            throw new InvalidOperationException("release idle speed must match enter-hover speed");
        relMarquee.AdvanceStep();
        RedModalFrame.AdvanceStep();
        CaptureElement(root, stem + "_release_modal.png");
        RedFrameAnimated = false;
        ApplyRedConfirm();
        if (forceDefaultOverride || CountTotalChanges() != beforeRed) throw new InvalidOperationException("red deactivate failed");

        // 4a) 模式切换全宽横幅三色视觉验证（绿/红/灰）
        ShowBannerStaticForTest(TransitionKind.StandbyToNormal);
        UpdateLayout();
        CaptureElement(root, stem + "_banner_normal.png");
        ShowBannerStaticForTest(TransitionKind.NormalToOverride);
        UpdateLayout();
        CaptureElement(root, stem + "_banner_override.png");
        ShowBannerStaticForTest(TransitionKind.NormalToStandby);
        UpdateLayout();
        CaptureElement(root, stem + "_banner_standby.png");
        ShowBannerStaticForTest(TransitionKind.OverrideToNormal);
        UpdateLayout();
        CaptureElement(root, stem + "_banner_release.png");
        StopTransitionBanner();

        // 4b) 未识别到插件：灰色待启动锁定态、滚动横幅、设置终端高亮、拦截提示与预览前端验证
        SetPluginDetected(false, "游戏目录中未检测到 SR_Engine.asi");
        navIndex = 0;
        Refresh();
        UpdateLayout();
        if (!StandbyLocked || !OverrideBanner.IsVisible || !SettingsSwitch.Content.ToString()!.Contains("设置终端"))
            throw new InvalidOperationException("standby lock visual");
        var standbyActions = RowButtons(ActionList).Select(b => b.Content.ToString()!).ToArray();
        if (!standbyActions.Contains("[900] 查看改动 ○") || !standbyActions.Contains("[904] 恢复默认配置 ○"))
            throw new InvalidOperationException("standby action circle markers");
        var standbyMarquee = FindVisual<RedMarqueeFrame>(StageContent);
        if (standbyMarquee == null || standbyMarquee.Mode != "Standby")
            throw new InvalidOperationException("standby marquee must be static standby");
        CaptureElement(root, stem + "_standby.png");
        navIndex = 2;
        Refresh();
        UpdateLayout();
        decimal standbyFirst = draft.Values[("240Hz", "DriveTorque")].Current;
        CmdInput.Text = "01 4";
        RunCommand();
        if (draft.Values[("240Hz", "DriveTorque")].Current != standbyFirst || !CmdEchoHost.IsVisible ||
            !CmdEchoBar.Text.Contains("未识别") || !CmdEchoBar.Text.Contains("设置终端"))
            throw new InvalidOperationException("standby edit intercept");
        CaptureElement(root, stem + "_standby_cfg.png");
        CmdInput.Text = "666";
        RunCommand();
        ApplyRedConfirm();
        if (!RedOverlay.IsVisible || RedConfirmBtn.IsVisible || forceDefaultOverride) throw new InvalidOperationException("standby 666 bypass");
        CloseRedModal();
        CmdInput.Text = "diff";
        RunCommand();
        if (DiffOverlay.IsVisible || !CmdEchoBar.Text.Contains("未识别"))
            throw new InvalidOperationException("standby 900 intercept");
        SettingsSwitch.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        if (!SettingsPanel.IsVisible || !SettingsFrontendPreviewBtn.Content.ToString()!.Contains("预览前端") ||
            !SettingsModeBanner.IsVisible || !SettingsBannerLead.Text.Contains("未识别插件") ||
            !SettingsBannerBtn.Content.ToString()!.Contains("选择目录") ||
            !SettingsModeSeal.Text.Contains("未识别插件") || !SettingsStatePill.Text.Contains("未识别") ||
            ((SolidColorBrush)Background).Color != Color.FromRgb(0x0D, 0x0E, 0x10) || DetailTokyoFrame)
            throw new InvalidOperationException("standby preview button");
        CaptureElement(root, stem + "_settings_standby.png");
        SettingsFrontendPreviewBtn.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        if (!SettingsPanel.IsVisible || StandbyLocked || !PreviewWithoutPlugin ||
            SettingsModeBanner.IsVisible || !SettingsModeSeal.Text.Contains("前端预览") ||
            !SettingsStatePill.Text.Contains("待命"))
            throw new InvalidOperationException("standby frontend preview unlock");
        SettingsFrontendPreviewBtn.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        if (!SettingsPanel.IsVisible || !StandbyLocked || PreviewWithoutPlugin ||
            !SettingsModeBanner.IsVisible || !SettingsModeSeal.Text.Contains("未识别插件") ||
            !SettingsStatePill.Text.Contains("未识别"))
            throw new InvalidOperationException("standby frontend preview restore");
        SetPluginDetected(true);
        foreach (bool locked in new[] { true, false })
        {
            SettingsFrontendPreviewBtn.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            UpdateLayout();
            if (!SettingsPanel.IsVisible || StandbyLocked != locked)
                throw new InvalidOperationException("installed frontend preview stays in settings");
            if (locked)
            {
                if (!SettingsModeBanner.IsVisible || !SettingsBannerLead.Text.Contains("未识别预览") ||
                    !SettingsBannerBtn.Content.ToString()!.Contains("恢复正常态") ||
                    !SettingsModeSeal.Text.Contains("未识别预览") ||
                    ((SolidColorBrush)Background).Color != Color.FromRgb(0x0D, 0x0E, 0x10))
                    throw new InvalidOperationException("installed standby preview visuals");
            }
            else if (SettingsModeBanner.IsVisible || !SettingsModeSeal.Text.Contains("实盘通道"))
                throw new InvalidOperationException("installed standby preview exit visuals");
        }
        // 验证详细版下切入未识别预览时同样退出东京晴夜蓝框
        bool prevDetailed = detailed;
        detailed = true;
        SettingsFrontendPreviewBtn.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        if (!StandbyLocked || DetailTokyoFrame || !SettingsModeBanner.IsVisible ||
            ((SolidColorBrush)Background).Color != Color.FromRgb(0x0D, 0x0E, 0x10))
            throw new InvalidOperationException("detailed settings standby isolation");
        SettingsBannerBtn.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        if (StandbyLocked || !DetailTokyoFrame || SettingsModeBanner.IsVisible)
            throw new InvalidOperationException("detailed settings standby banner restore");
        detailed = prevDetailed;
        ApplyTheme();
        ToggleSettings();
        navIndex = 0;
        Refresh();

        CmdInput.Text = "01 4";
        RunCommand();
        if (draft.Values[("240Hz", "DriveTorque")].Current != 2m) throw new InvalidOperationException("cmd 01 4 failed");
        CmdInput.Text = "01";
        RunCommand();
        if (draft.Values[("240Hz", "Drive")].Current == 1) throw new InvalidOperationException("cmd 01 off failed");
        CmdInput.Text = "01";
        RunCommand();
        if (draft.Values[("240Hz", "Drive")].Current != 1 || draft.Values[("240Hz", "DriveTorque")].Current != 2m) throw new InvalidOperationException("cmd 01 preserve failed");
        CmdInput.Text = "10";
        RunCommand();
        if (modHz240) throw new InvalidOperationException("cmd 10 disable module failed");
        CmdInput.Text = "10";
        RunCommand();
        if (!modHz240) throw new InvalidOperationException("cmd 10 enable module failed");
        CmdInput.Text = "23 3";
        RunCommand();
        if (bbDiagLevel != 3) throw new InvalidOperationException("cmd 23 3 failed");
        CmdInput.Text = "diff";
        RunCommand();
        if (!DiffOverlay.IsVisible) throw new InvalidOperationException("cmd diff failed");
        if (DiffSave.Visibility != Visibility.Collapsed)
            throw new InvalidOperationException("diff save should stay hidden in preview mode");
        CloseDiff();

        // 4b) #17/#27 四态纯字符基础控件库、DialogOverlay / DiffOverlay 与顶栏外框回归（RescueLine 已按 #27 暂隐）
        if (!RescueRailL.Text.Contains('║') || !RescueRailR.Text.Contains('║') ||
            RescueLine.Visibility != Visibility.Collapsed || cautiousNavBtn != null)
            throw new InvalidOperationException("rescue rails or hidden rescue line");

        bool prevDet17 = detailed;
        detailed = true;
        ApplyTheme();
        UpdateLayout();
        if (((SolidColorBrush)Resources["EraCtlAccent"]).Color != Color.FromRgb(0x7D, 0xCF, 0xFF))
            throw new InvalidOperationException("tokyo dynamic control accent");

        OpenDiff();
        UpdateLayout();
        if (!DiffOverlay.IsVisible ||
            ((SolidColorBrush)DiffCard.Background).Color != Color.FromRgb(0x0D, 0x11, 0x1C) ||
            ((SolidColorBrush)DiffTopL.Foreground).Color != Color.FromRgb(0x3B, 0x4C, 0x73))
            throw new InvalidOperationException("diff overlay tokyo theme");
        CaptureElement(root, stem + "_diff_tokyo.png");
        CloseDiff();

        var tokyoSave = OpenDialogAsync("备份并保存游戏配置", EraDialogTone.Confirm,
            () => BuildSaveDialogBody(@"E:\steam\steamapps\common\SnowRunner\Sources\Bin",
                ["240Hz.ini", "SR_Tweaks.ini"], draft.Changes.ToArray()),
            true, "备份并保存", "取消返回", "⟦ 903 保存 ⟧");
        UpdateLayout();
        if (!DialogOverlay.IsVisible ||
            ((SolidColorBrush)DialogCard.Background).Color != Color.FromRgb(0x0D, 0x11, 0x1C) ||
            ((SolidColorBrush)DialogTopL.Foreground).Color != Color.FromRgb(0x3B, 0x4C, 0x73))
            throw new InvalidOperationException("save dialog tokyo theme");
        CaptureElement(root, stem + "_dialog_save_tokyo.png");
        CloseDialog(false);
        if (tokyoSave.Result) throw new InvalidOperationException("tokyo save cancel");

        var ctrlTask = OpenDialogAsync("ERA 基础控件四态检查", EraDialogTone.Confirm, () =>
        {
            BuildPlainDialogBody("核对纯字符下拉框、可编辑下拉框、复选框、单选框、折叠面板与表单文本框。", EraDialogTone.Confirm);
            var cb = new ComboBox { ItemsSource = new[] { "单机驾驶", "联机房主", "联机客机" }, SelectedIndex = 1, Margin = new Thickness(0, 4, 0, 6) };
            var editCb = new ComboBox { IsEditable = true, ItemsSource = new[] { "R-20261224-01", "R-20261224-02" }, Text = "R-20261224-01", Margin = new Thickness(0, 0, 0, 6) };
            var tb = new TextBox { Style = (Style)Resources["EraFormTextBox"], Text = "测试输入文本 · 东京晴夜", Margin = new Thickness(0, 0, 0, 6) };
            var chk = new CheckBox { Content = "确认对应最近观测局次", IsChecked = true, Margin = new Thickness(0, 0, 0, 4) };
            var r1 = new RadioButton { GroupName = "t17", Content = "自动选择（推荐）", IsChecked = true, Margin = new Thickness(0, 0, 0, 2) };
            var r2 = new RadioButton { GroupName = "t17", Content = "手动选择自研入口", Margin = new Thickness(0, 0, 0, 4) };
            var exp = new Expander { Header = "高级选项", IsExpanded = true, Content = new StackPanel { Children = { r2 } } };
            DialogBody.Children.Add(cb);
            DialogBody.Children.Add(editCb);
            DialogBody.Children.Add(tb);
            DialogBody.Children.Add(chk);
            DialogBody.Children.Add(r1);
            DialogBody.Children.Add(exp);
        }, true, "确认", "返回", "⟦ 控件验视 ⟧");
        UpdateLayout();
        var editCombo = DialogBody.Children.OfType<ComboBox>().Single(c => c.IsEditable);
        if (editCombo.Template.FindName("PART_EditableTextBox", editCombo) is not TextBox { Visibility: Visibility.Visible })
            throw new InvalidOperationException("editable combo PART_EditableTextBox");
        CaptureElement(root, stem + "_era_controls_tokyo.png");
        SetPluginDetected(false);
        UpdateLayout();
        if (((SolidColorBrush)DialogCard.Background).Color != Color.FromRgb(0x12, 0x15, 0x1B) ||
            ((SolidColorBrush)Resources["EraCtlAccent"]).Color != Color.FromRgb(0xFF, 0xE6, 0x6D))
            throw new InvalidOperationException("dialog live standby refresh");
        SetPluginDetected(true);
        CloseDialog(false);
        if (ctrlTask.Result) throw new InvalidOperationException("controls dialog cancel");

        // 4b-2) #18 [666] 紧急救援主弹层（东京晴夜全控件 + 未识别冷灰态）与回访/导出弹窗回归
        OpenRedModal();
        RedReport.Text = "启动回执校验：已核对 2026-12-24 11:00\n当前生效：标准救援（默认配置单）";
        RedReport.Visibility = Visibility.Visible;
        RedScope.Visibility = Visibility.Visible;
        RedModes.Visibility = Visibility.Visible;
        RedDetail.Visibility = Visibility.Visible;
        RedDetail.IsChecked = true;
        UpdateLayout();
        if (RedDetail.Template.FindName("MarkBox", RedDetail) is not System.Windows.Shapes.Rectangle { Visibility: Visibility.Visible })
            throw new InvalidOperationException("red detail checked mark box");
        if (string.IsNullOrWhiteSpace(RedKaomoji.Text) || !RedKaomojiBox.IsVisible)
            throw new InvalidOperationException("red modal kaomoji strip missing");
        CaptureElement(root, stem + "_red_tokyo_full.png");
        RedDetail.IsChecked = false;
        // 捕获详细版东京晴夜 · 结束救援弹窗（供与简洁版结束救援横向对比）
        bool prevOverride18 = forceDefaultOverride;
        forceDefaultOverride = true;
        SetRescueTheme();
        RefreshRescue();
        RedConfirmBtn.Visibility = Visibility.Visible;
        RedFrameAnimated = true;
        UpdateLayout();
        CaptureElement(root, stem + "_red_tokyo_release.png");
        RedFrameAnimated = false;
        forceDefaultOverride = prevOverride18;
        SetRescueTheme();
        RefreshRescue();
        SetPluginDetected(false);
        UpdateLayout();
        if (RedModalFrame.Mode != "Standby" ||
            ((SolidColorBrush)RedModalCard.Background).Color != Color.FromRgb(0x12, 0x15, 0x1B) ||
            !RedTopTag.Text.Contains("待启动"))
            throw new InvalidOperationException("red modal standby grey theme");
        CaptureElement(root, stem + "_red_standby.png");
        SetPluginDetected(true);
        CloseRedModal();

        TextBox? visitScene = null;
        var visitTask = OpenDialogAsync("第 1 轮 · standard", EraDialogTone.Confirm, () =>
        {
            var tTarget = new ComboBox { ItemsSource = new[] { "新增本轮体验", "更正第 1 轮 18240-demo 崩溃 · #1" }, SelectedIndex = 0, FontSize = 13.5 };
            var tBind = new CheckBox { Content = "确认对应局次 18240-a1b2c3d4", IsChecked = true };
            var tSym = new ComboBox { ItemsSource = PluginTools.Symptoms, SelectedIndex = 0, FontSize = 13.5 };
            var tAns = new ComboBox { ItemsSource = PluginTools.Answers, SelectedIndex = 0, FontSize = 13.5 };
            var tRole = new ComboBox { ItemsSource = PluginTools.Roles, SelectedIndex = 0, FontSize = 13.5 };
            var tScene = visitScene = new TextBox { Style = (Style)Resources["EraFormTextBox"], Text = "黑河 · 泰加 6436", FontSize = 13.5 };
            var tTries = new TextBox { Style = (Style)Resources["EraFormTextBox"], Text = "3", FontSize = 13.5 };
            var tHits = new TextBox { Style = (Style)Resources["EraFormTextBox"], Text = "1", FontSize = 13.5 };
            var tNote = new TextBox { Style = (Style)Resources["EraFormTextBox"], Text = "切高挡爬坡偶发抖动", FontSize = 13.5 };
            BuildVisitRescueBody("本局已识别 18240-a1b2c3d4，未发现异常退出。",
                "轮次 | 模式 | 结论", ["第 1 轮 · 起步抖动 黑河 偶发"],
                tTarget, tBind, tSym, tAns, tRole, tScene, tTries, tHits, tNote);
        }, true, "保存并比较", "暂停", "⟦ 仅记录，不切换模式 ⟧");
        UpdateLayout();
        if (visitScene?.Style != (Style)Resources["EraFormTextBox"] ||
            System.Windows.Automation.AutomationProperties.GetName(visitScene) != "场景 / 车辆（选填）")
            throw new InvalidOperationException("visit rescue form textbox style or automation name");
        if (DialogFooter.TranslatePoint(new Point(0, DialogFooter.ActualHeight), DialogOverlay).Y > DialogOverlay.ActualHeight + 2)
            throw new InvalidOperationException("visit rescue compact form footer clipped");
        CaptureElement(root, stem + "_visit_rescue_tokyo.png");
        CloseDialog(false);
        if (visitTask.Result) throw new InvalidOperationException("visit rescue cancel");

        var expOptTask = OpenDialogAsync("本地反馈 · 不上传", EraDialogTone.Warning, () =>
        {
            var tId = new ComboBox { IsEditable = true, ItemsSource = new[] { "0123456789abcdef0123456789abcdef" }, Text = "0123456789abcdef0123456789abcdef", FontSize = 13.5 };
            System.Windows.Automation.AutomationProperties.SetName(tId, "救援编号");
            var tNotes = new CheckBox { Content = "包含手写场景和备注（含更正前内容）", IsChecked = true };
            var tLogs = new CheckBox { Content = "包含原始日志（可能有路径、联机信息）" };
            BuildExportRescueOptionsBody(tId, tNotes, tLogs);
        }, true, "预览", "返回", "⟦ 导出反馈 ⟧");
        UpdateLayout();
        CaptureElement(root, stem + "_export_rescue_opts.png");
        CloseDialog(false);
        if (expOptTask.Result) throw new InvalidOperationException("export opts cancel");

        var expZipTask = OpenDialogAsync("确认生成本地 ZIP", EraDialogTone.Warning, () =>
            BuildRescueZipPreviewBody("救援编号 0123456789abcdef0123456789abcdef\n输出路径 E:\\Feedback\\SR_Rescue_demo.zip\n+ 240Hz.ini\n+ SR_Tweaks.ini\n+ rescue_summary.json\n⚠ 包含本机路径或日志前请核对隐私\n未包含原始大体积跟踪日志"),
            true, "保存", "取消", "⟦ 清单核对 ⟧");
        UpdateLayout();
        if (DialogBody.Children.OfType<Border>().Count() < 3)
            throw new InvalidOperationException("export zip preview cards");
        CaptureElement(root, stem + "_export_rescue_zip.png");
        CloseDialog(false);
        if (expZipTask.Result) throw new InvalidOperationException("export zip cancel");

        // 4b-3) #19 设置终端环境诊断四态、副本磁带库、问题向导双栏与安装改版核对回归
        ToggleSettings();
        var diagSample = new PluginTools.Diagnosis(
            "文件 · 已安装\n引擎 · 路径已映射\n冲突加载器 · 未发现异常",
            "引擎 · mods\\SR_Engine.dll\n入口文件 · version.dll\n配置 · mods\\240Hz.ini");
        ShowDiagnosis(diagSample);
        UpdateLayout();
        if (!Diagnosis.IsVisible || Evidence.Text != diagSample.Summary || Evidence.Inlines.Count < 5 ||
            ((SolidColorBrush)Diagnosis.Background).Color != Color.FromRgb(0x11, 0x17, 0x26) ||
            ((SolidColorBrush)SettingsReport.BorderBrush).Color != Color.FromRgb(0x25, 0x33, 0x54))
            throw new InvalidOperationException("diagnosis tokyo theme or evidence contract");
        CaptureElement(root, stem + "_diagnosis_tokyo.png");

        RenderCopyBackups([@"E:\Copy\.SRConfig\20261224_110000", @"E:\Copy\.SRConfig\20261223_213000"], _ => { });
        UpdateLayout();
        if (!BackupScroll.IsVisible || BackupRows.Children.Count < 4)
            throw new InvalidOperationException("copy backups tape tree");
        CaptureElement(root, stem + "_copy_backups_tokyo.png");

        var prob1 = OpenDialogAsync("先保留现场 · 选择症状", EraDialogTone.Warning, () =>
        {
            var cb = new ComboBox { ItemsSource = new[] { "[666] 紧急救援", "插件没效果", "怀疑插件冲突" }, SelectedIndex = 1, FontSize = 13.5 };
            var guide = Txt("运行游戏时点环境诊断。分别核对磁盘、实际映射、引擎响应，再说明哪个功能未生效。", "#E0E0E0", 13, false, true);
            BuildProblemSymptomBody(cb, guide);
        }, true, "查看反馈步骤", "返回", "⟦ 反馈 ⟧");
        UpdateLayout();
        CaptureElement(root, stem + "_problem_step1.png");
        CloseDialog(false);
        if (prob1.Result) throw new InvalidOperationException("problem step1 cancel");

        TextBox[] probBoxes = [];
        var prob2 = OpenDialogAsync("记录问题或对照轮次", EraDialogTone.Confirm, () =>
        {
            string[] pLabels = ["异常时间（当地时间）", "操作", "预期表现", "实际表现", "场景 / 车辆（选填）",
                "配置或版本", "实际启用组合", "联机角色或单人", "尝试次数", "复现次数", "人工结论 / 抓拍编号"];
            probBoxes = pLabels.Select(_ => new TextBox { MaxLength = 400, FontSize = 13.5, Style = (Style)Resources["EraFormTextBox"] }).ToArray();
            probBoxes[0].Text = "2026-12-24 11:30";
            probBoxes[1].Text = "坡起挂低速挡";
            probBoxes[8].Text = "3";
            probBoxes[9].Text = "1";
            var pBind = new CheckBox { Content = "确认对应最近观测局次  18240-demo", IsChecked = true };
            var pLost = new CheckBox { Content = "共享宿主失效或其他模块被连带停用" };
            BuildProblemRoundBody(pLabels, probBoxes, pBind, pLost);
        }, true, "保存并比较", "返回", "⟦ 本地记录 ⟧");
        UpdateLayout();
        if (probBoxes.Length != 11 || probBoxes.Any(b => b.Style != (Style)Resources["EraFormTextBox"]))
            throw new InvalidOperationException("problem step2 form textbox styles");
        if (DialogFooter.TranslatePoint(new Point(0, DialogFooter.ActualHeight), DialogOverlay).Y > DialogOverlay.ActualHeight + 2)
            throw new InvalidOperationException("problem step2 footer clipped");
        CaptureElement(root, stem + "_problem_step2.png");
        CloseDialog(false);
        if (prob2.Result) throw new InvalidOperationException("problem step2 cancel");

        var modTask = OpenDialogAsync("逐项核对改版", EraDialogTone.Confirm, () =>
            BuildModifiedFilesBody("检测到 2 项文件与发行包基线不同。", ["SR_Tweaks.asi", "SR_Coop.asi"], []),
            true, "核对最终变更", "取消返回", "⟦ 更新 ⟧");
        UpdateLayout();
        CaptureElement(root, stem + "_install_modified.png");
        CloseDialog(false);
        if (modTask.Result) throw new InvalidOperationException("install modified cancel");

        ToggleSettings();

        // 4b-4) #20 [000] 首页、[109] 黑匣子、[110] 演出页东京晴夜与 Entry 轻量交接结果窗回归
        int prevNav20 = navIndex;
        navIndex = 0;
        Refresh();
        UpdateLayout();
        CaptureElement(root, stem + "_home_tokyo.png");

        navIndex = RecorderNavIndex;
        Refresh();
        UpdateLayout();
        if (RowButtons(StageContent).Count(b => b.Tag is Value v && v.F.Key.StartsWith("Log") && v.F.Key.EndsWith("MiB")) != 10 ||
            !RowButtons(StageContent).Any(b => b.Content?.ToString()?.Contains("查看日志占用与异常现场") == true))
            throw new InvalidOperationException("recorder tokyo layout or evidence cta");
        CaptureElement(root, stem + "_recorder_tokyo.png");

        OpenEffects();
        UpdateLayout();
        if (RowButtons(StageContent).Count(b => b.Tag is StageEffect) != effects.Length)
            throw new InvalidOperationException("effects tokyo 17 toggles");
        CaptureElement(root, stem + "_effects_tokyo.png");

        void CaptureHandoff(string msg, string cap, string outPng)
        {
            var grid = EraHandoffWindow.BuildContent(msg, cap, () => { }, out var copyBtn, out _);
            if (copyBtn == null || FindVisual<TextBox>(grid) is not { IsReadOnly: true } box || box.Text != msg ||
                !grid.Resources.Contains(typeof(System.Windows.Controls.Primitives.ScrollBar)))
                throw new InvalidOperationException("handoff window content or dark scrollbar");
            grid.Width = 660;
            grid.Measure(new Size(660, 480));
            grid.Arrange(new Rect(0, 0, 660, grid.DesiredSize.Height));
            grid.UpdateLayout();
            CaptureElement(grid, outPng);
        }
        CaptureHandoff("程序更新已完成：SR_Engine.asi 与 SRConfig.exe 已更新至 v1.0.0。\n\n保留原有 3 份个人 INI 与全部备份记录。\n备份目录：E:\\SnowRunner\\Sources\\Bin\\SR_Plugin\\Backups\\20261224",
            "程序更新", stem + "_handoff_ok.png");
        CaptureHandoff("卸载未完成：目标目录中 SR_Engine.asi 正被其他进程占用。\n\n请完全退出游戏后，从此恢复终端重新执行卸载核对。\n恢复终端路径：C:\\Temp\\SR-Recovery\\SRConfig.exe",
            "卸载未完成，请核对现场", stem + "_handoff_warn.png");

        navIndex = prevNav20;
        detailed = prevDet17;
        ApplyTheme();
        UpdateLayout();

        // 4c) 左上角标题折叠三页直达导航（均带 SNOWRUNNER 前缀，支持三页任意两两互跳）
        TerminalTitleBtn.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        if (!TerminalNavOverlay.IsVisible) throw new InvalidOperationException("terminal nav open");
        Button NavPageBtn(TerminalPage page) => TerminalNavItems.Children.OfType<Button>().Single(b => Equals(b.Tag, page));
        string NavBtnText(Button b) => string.Concat(((StackPanel)b.Content).Children.OfType<DockPanel>().SelectMany(d => d.Children.OfType<TextBlock>()).Select(t => t.Text));
        if (!NavBtnText(NavPageBtn(TerminalPage.Config)).Contains("SNOWRUNNER 配置终端") ||
            !NavBtnText(NavPageBtn(TerminalPage.Settings)).Contains("SNOWRUNNER 设置终端") ||
            !NavBtnText(NavPageBtn(TerminalPage.Monitor)).Contains("SNOWRUNNER 运行监测"))
            throw new InvalidOperationException("terminal nav SNOWRUNNER prefix");
        CaptureElement(root, stem + "_terminal_nav.png");
        NavPageBtn(TerminalPage.Settings).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        if (!SettingsPanel.IsVisible || TerminalNavOverlay.IsVisible)
            throw new InvalidOperationException("terminal nav to settings");
        TerminalTitleBtn.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        NavPageBtn(TerminalPage.Monitor).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        if (!Monitoring || SettingsPanel.IsVisible || TerminalNavOverlay.IsVisible)
            throw new InvalidOperationException("terminal nav settings to monitor");
        TerminalTitleBtn.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        NavPageBtn(TerminalPage.Settings).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        if (!SettingsPanel.IsVisible || Monitoring || TerminalNavOverlay.IsVisible)
            throw new InvalidOperationException("terminal nav monitor to settings");
        TerminalTitleBtn.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        NavPageBtn(TerminalPage.Config).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        if (!ConfigPanel.IsVisible || SettingsPanel.IsVisible || Monitoring)
            throw new InvalidOperationException("terminal nav back to config");

        // 4d) 纯字符「日志占用与异常现场」弹层视觉与切换验证
        var demoUsage = "本局 18240-a1b2c3d4e5f60708\n" +
            "文件名    已用 / 上限    剩余（MiB）\n" +
            "boot.log    0.184 / 2    余 1.816\n" +
            "240hz.log    0.612 / 2    余 1.388\n" +
            "tweaks.log    3.000 / 3    已写满\n" +
            "coop.log    0.045 / 2    余 1.955\n" +
            "plugin_conflicts.jsonl    0.012 / 未确认";
        var demoIncidents = new[]
        {
            new PluginTools.Incident("demo1.zip", "1", "h1", DateTime.UtcNow.AddMinutes(-12),
                "18240-a1b2c3d4e5f60708\n退出码 0x00000011（17） · 进程意外结束\n已自动归档最近日志与黑匣子快照，导出前请检查路径隐私。", true),
            new PluginTools.Incident("demo2.zip", "2", "h2", DateTime.UtcNow.AddHours(-3),
                "17990-ff00aa11bb22cc33\n未确认的独立现场样本 · 仅支持导出", false)
        };
        ShowEvidenceDemoForTest(@"E:\steam\steamapps\common\SnowRunner\Sources\Bin", demoUsage, demoIncidents);
        UpdateLayout();
        if (!EvidenceOverlay.IsVisible || EvidenceUsageRows.Children.Count < 6 ||
            EvidenceIncidentList.Children.Count != 2 || !EvidenceSummaryText.Text.Contains("0x00000011") ||
            !EvidenceExportBtn.IsEnabled || !EvidenceRemoveBtn.IsEnabled)
            throw new InvalidOperationException("evidence overlay initial");
        CaptureElement(root, stem + "_evidence.png");
        ((Button)EvidenceIncidentList.Children[1]).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        if (!EvidenceSummaryText.Text.Contains("未确认的独立现场样本") || !EvidenceRemoveBtn.IsEnabled || !EvidenceExportBtn.IsEnabled)
            throw new InvalidOperationException("evidence overlay selection");
        EvidenceCloseBtn.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        if (EvidenceOverlay.IsVisible) throw new InvalidOperationException("evidence overlay close");
        CmdInput.Text = "reset";
        RunCommand();
        if (CountTotalChanges() != 0) throw new InvalidOperationException("cmd reset failed");
        LoadTest(stem);
    }

    void CheckRecorderRows(bool narrow)
    {
        UpdateLayout();
        var lines = StageContent.Children.OfType<Grid>().ToArray();
        var left = lines.Select(r => r.Children.OfType<FrameworkElement>().Single(c => Grid.GetColumn(c) == 3)
            .TranslatePoint(new Point(), StageContent).X).ToArray();
        if (left.Max() - left.Min() > 1) throw new InvalidOperationException("recorder alignment");
        if (((TextBlock)lines[4].Children[3]).Text != "[常驻]" || ((TextBlock)lines[4].Children[2]).Text != "")
            throw new InvalidOperationException("resident label");
        foreach (var i in new[] { 3, 5 })
        {
            var panel = lines[i].Children.OfType<WrapPanel>().Single();
            var buttons = panel.Children.OfType<Button>().ToArray();
            var labels = i == 3 ? draft.Values[("SR_Coop", "CoopDiagLevel")].F.Options.Keys.ToArray()
                : new[] { "240Hz", "Tweaks", "Coop" };
            if (buttons.Any(b => b.Content.ToString()!.Contains('●')) ||
                buttons.Count(b => System.Windows.Automation.AutomationProperties.GetItemStatus(b) == "已选") !=
                (i == 3 ? 1 : draft.Values.Values.Count(v => v.F.Key == "Log" && v.Current == 1)))
                throw new InvalidOperationException("recorder choice style");
            if (buttons.Length != labels.Length || buttons.Zip(labels).Any(pair =>
                !pair.First.Content.ToString()!.Contains(pair.Second) ||
                pair.First.TranslatePoint(new Point(), panel).X + pair.First.ActualWidth > panel.ActualWidth + 1))
                throw new InvalidOperationException("recorder labels");
            if (narrow && buttons.Last().TranslatePoint(new Point(), panel).Y < 1)
                throw new InvalidOperationException("recorder wrap");
        }
    }

    void LoadTest(string stem)
    {
        void Check(bool condition, string name)
        {
            if (!condition) throw new InvalidOperationException("ERA " + name);
        }
        void Click(Button b)
        {
            Check(b.IsEnabled, b.Content.ToString()!);
            b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }
        void Command(string text) { CmdInput.Text = text; RunCommand(); UpdateLayout(); }
        var report = new List<string>();
        void Measure(string label, int count, Action<int> action)
        {
            var times = new List<double>();
            for (int i = 0; i < count; i++)
            {
                var timer = Stopwatch.StartNew();
                action(i);
                UpdateLayout();
                times.Add(timer.Elapsed.TotalMilliseconds);
            }
            times.Sort();
            report.Add($"{label} n={count} median={times[count / 2]:F1} ms max={times.Max():F1} ms");
        }

        Check(rows.Select(r => r.Id).Distinct().Count() == rows.Count, "unique id");
        Check(rows.Count(r => r.Quick != null) == 10, "quick controls");
        Check(rows.SelectMany(r => r.Values).Count() == draft.Values.Count &&
            rows.SelectMany(r => r.Values).ToHashSet().SetEquals(draft.Values.Values), "catalog");
        Command("100");
        var root = (FrameworkElement)Content;
        CheckSimpleControls(stem);
        var first = rows.Single(r => r.Id == 1);
        Button Custom(Row target)
        {
            var line = StageContent.Children.OfType<Border>().Single(b => ReferenceEquals(b.Tag, target));
            var panel = ((DockPanel)line.Child).Children.OfType<WrapPanel>().Single();
            return panel.Children.OfType<Button>().Single(b => b.Tag == target.Quick);
        }
        Button ActionAt(string caption) => editor!.Children.OfType<WrapPanel>().Single()
            .Children.OfType<Button>().Single(b => b.Content.ToString()!.Contains(caption));
        void Hover(Button b) => b.RaiseEvent(new MouseEventArgs(Mouse.PrimaryDevice, Environment.TickCount)
            { RoutedEvent = Mouse.MouseEnterEvent });
        Button[] Presets() => ((WrapPanel)Custom(first).Parent).Children.OfType<Button>().ToArray();
        Point[] Positions() => Presets().Select(b => b.TranslatePoint(new Point(), StageContent)).ToArray();
        CheckNavigation(stem);
        simpleOpen.Add(first.Id);
        Refresh();
        var brake = rows.Single(r => r.Id == 2);
        Button More() => RowButtons(StageContent.Children.OfType<Border>().Single(b => ReferenceEquals(b.Tag, brake)))
            .Single(b => b.Content.ToString()!.StartsWith("[更多") || b.Content.ToString() == "[收起]");
        FillLines(int.MaxValue);
        var compactCount = StageContent.Children.OfType<DockPanel>().Count(p => p.Tag is Value);
        var neighbor = Custom(first);
        Measure("one group expand+collapse", 6, _ => {
            Click(More());
            UpdateLayout();
            Check(StageContent.Children.OfType<DockPanel>().Any(p => p.Tag is Value { F.Key: "RetarderStrength" }), "open group");
            Click(More());
            Check(StageContent.Children.OfType<DockPanel>().Count(p => p.Tag is Value) == compactCount &&
                Custom(first) == neighbor, "preserve neighbor");
        });
        CmdInput.Text = "RetarderStrength";
        UpdateLayout();
        Click(More());
        Click(More());
        Check(StageContent.Children.OfType<DockPanel>().Any(p => p.Tag is Value { F.Key: "RetarderStrength" }), "retain search hit");
        Command("100");
        FillLines(int.MaxValue);
        var initial = Positions();
        var old = Presets()[2];
        Check(old.Focus(), "focus preset");
        Click(old);
        UpdateLayout();
        Check(first.Quick!.Current == 1.3m && Presets()[2].IsKeyboardFocused, "preset focus");
        Check(initial.Zip(Positions()).All(p => (p.First - p.Second).Length < 1), "preset positions");
        Click(old);
        DoUndo();
        Check(!draft.Changes.Any() && !draft.CanUndo, "stale preset / single undo");
        Command("01 3");
        Check(first.Quick.Current == 1.3m && draft.Changes.Count() == 1, "command parity");
        Command("undo");
        OpenDiff();
        Click(Presets()[2]);
        Check(!draft.Changes.Any(), "modal click isolation");
        CloseDiff();
        var preset = Presets()[2];
        Hover(preset);
        Check(preset.ToolTip.ToString()!.Contains("1.3") && InfoBody.Text.Contains("更有劲  1.3") &&
            InfoBody.Text.Contains("当前 1 "), "hover target");
        Button Selected() => Presets().Single(b =>
            System.Windows.Automation.AutomationProperties.GetItemStatus(b) == "已选");
        var original = Selected();
        Click(Custom(first));
        Click(Custom(first));
        Check(editor == null && Selected() == original && !draft.CanUndo, "repeat custom cancels");
        Click(Custom(first));
        numberInput!.Text = "6.25";
        numberInput.Text = "1.00";
        Click(Custom(first));
        Check(editor == null && Selected() == original && !draft.CanUndo, "equivalent custom cancels");
        Click(Custom(first));
        numberInput!.Text = "999999";
        Click(Custom(first));
        Check(editor != null && !draft.CanUndo && numberInput.IsKeyboardFocused, "invalid repeat stays open");
        numberInput.Text = "1.3";
        Click(Custom(first));
        Check(editor == null && first.Quick.Current == 1.3m && Selected() == Presets()[2], "repeat custom applies");
        DoUndo();
        Check(!draft.CanUndo && first.Quick.Current == 1m, "repeat custom single undo");
        original = Selected();
        Click(Custom(first));
        Check(Selected() == Custom(first) && !draft.Changes.Any(), "immediate custom marker");
        numberInput!.Text = "6.25";
        Click(ActionAt("取消"));
        Check(Selected() == original && !draft.Changes.Any(), "cancel marker");
        Click(Custom(first));
        Click(ActionAt("确定"));
        Check(Selected() == original && !draft.Changes.Any(), "unchanged preset marker");
        Click(Custom(first));
        Check(OwnedWindows.Count == 0 && StageContent.Children[StageContent.Children.IndexOf(editor) - 1]
            is Border { Tag: Row parent } && parent == first, "inline position");
        Click(Presets()[2]);
        Check(editor == null && first.Quick!.Current == 1.3m, "inline editor yields to external preset click");
        DoUndo();
        Click(Custom(first));
        numberInput!.Text = "999999";
        Click(ActionAt("确定"));
        Check(editor != null && Selected() == Custom(first) && !draft.Changes.Any(), "reject");
        numberInput.Text = "6.25";
        Check(InfoBody.Text.Contains("待确认  6.25") && !draft.Changes.Any(), "preview");
        CaptureElement(root, stem + "_custom.png");
        Click(ActionAt("确定"));
        Check(editor == null && Selected() == Custom(first) && Custom(first).IsKeyboardFocused, "close and return to custom");
        Hover(((WrapPanel)Custom(first).Parent).Children.OfType<Button>().ElementAt(2));
        Check(InfoBody.Text.Contains("当前 6.25") && InfoBody.Text.Contains("更有劲  1.3"), "updated hover");
        CaptureElement(root, stem + "_hover.png");
        Check(first.Quick!.Current == 6.25m && Custom(first).Content.ToString()!.Contains("6.25"), "custom");
        Click(Custom(first));
        numberInput!.Text = "6.250";
        Click(Custom(first));
        Check(editor == null && first.Quick.Current == 6.25m && Selected() == Custom(first), "custom unchanged");
        Command("01");
        Check(Custom(first).IsEnabled && !first.On, "custom remains enabled while switch is off");
        Command("01");
        Check(first.Quick.Current == 6.25m, "preserve");
        Click(FilterBar.Children.OfType<Button>().Single(b => b.Content?.ToString() == "⟨快捷调节⟩"));
        Check(StageContent.Children.OfType<Border>().Count() == rows.Count(r => r.HasOptions), "quick filter");
        CaptureElement(root, stem + "_quick.png");
        foreach (var r in rows.Where(r => r.Quick != null && r != first))
        {
            if (!r.On) { ToggleRow(r); Refresh(); }
            Click(Custom(r));
            numberInput!.Text = "1.125";
            Click(ActionAt("确定"));
            Check(r.Quick!.Current == 1.125m && Custom(r).Content.ToString()!.Contains("1.125"), r.Title);
        }
        Command("109");
        Check(!quickOnly && VisibleRows("").All(r => r.Page == ModulePage), "navigate");
        Command("reset");
        Command("100");
        Measure("all groups first layout", 5, _ => { lastView = null; Refresh(); });
        Measure("all groups full materialization", 3, _ => { lastView = null; Refresh(); FillLines(int.MaxValue); });
        Measure("page switch", 27, i => {
            Command((101 + i % 9).ToString());
            Check(StageContent.Children.OfType<FrameworkElement>().Count(e => e.Tag is Row) == rows.Count(r => r.Page == i % 9), "page");
        });
        Measure("filter", 30, i => {
            CmdInput.Text = new[] {"吊车", "省油", "滑行", "DriveTorque", "浅车辙"}[i % 5];
            Check(StageContent.Children.OfType<Border>().Any(), CmdInput.Text);
        });
        Command("100");
        Click(FilterBar.Children.OfType<Button>().Single(b => b.Content?.ToString() is "⟨全部展开⟩" or "⟨收起参数⟩"));
        UpdateLayout();
        FillLines(int.MaxValue);
        var extras = StageContent.Children.OfType<DockPanel>().Where(p => p.Tag is Value).ToArray();
        Check(extras.Length + rows.Count + rows.Count(r => r.Quick != null) == draft.Values.Count, "expanded");
        Measure("expanded first layout " + draft.Values.Count, 5, _ => { lastView = null; Refresh(); });
        var reentry = new List<double>();
        for (int i = 0; i < 3; i++)
        {
            FillLines(int.MaxValue);
            UpdateLayout();
            Command("000");
            var timer = Stopwatch.StartNew();
            Command("100");
            reentry.Add(timer.Elapsed.TotalMilliseconds);
            Check(StageContent.Children.OfType<DeferredLine>().All(line =>
                line.TranslatePoint(new Point(), StageContent).Y >= ListScroll.ViewportHeight), "initial viewport");
        }
        report.Add($"expanded reentry n=3 median={reentry.Order().ElementAt(1):F1} ms max={reentry.Max():F1} ms");
        Check(StageContent.Children.OfType<DeferredLine>().Any(), "deferred offscreen");
        ListScroll.ScrollToEnd();
        UpdateLayout();
        Check(StageContent.Children[^1] is not DeferredLine, "fast scroll reaches last item");
        ListScroll.ScrollToTop();
        UpdateLayout();
        var batches = new List<double>();
        bool remains;
        do
        {
            var timer = Stopwatch.StartNew();
            remains = FillLines(IdleBatch);
            UpdateLayout();
            batches.Add(timer.Elapsed.TotalMilliseconds);
        } while (remains && batches.Count < draft.Values.Count);
        Check(!remains && !StageContent.Children.OfType<DeferredLine>().Any(), "idle completion");
        report.Add($"expanded idle chunks n={batches.Count} max={batches.Max():F1} ms sum={batches.Sum():F1} ms");
        Measure("expanded full materialization", 3, _ => { lastView = null; Refresh(); FillLines(int.MaxValue); });
        Measure("expanded edit+undo", 12, _ => { Command("01 3"); Command("undo"); });
        CaptureElement(root, stem + "_all.png");
        extras = StageContent.Children.OfType<DockPanel>().Where(p => p.Tag is Value).ToArray();
        var numeric = extras.First(p => p.Tag is Value { F.Key: "DriveOverspeed" });
        Click(RowButtons(numeric).Single(b => b.Tag is Value));
        Check(StageContent.Children.IndexOf(editor) == StageContent.Children.IndexOf(numeric) + 1, "extra position");
        numberInput!.Text = "3.4";
        Click(ActionAt("取消"));
        Check(editor == null && !draft.Changes.Any(), "cancel");
        var child = extras.First(p => p.Tag is Value { F.Key: "AutoAwdMud" });
        Click((Button)child.Children[0]);
        Check(draft.Changes.Single().F.Key == "AutoAwdMud", "nested toggle");
        Command("undo");
        Check(!draft.Changes.Any(), "nested undo");
        Click(FilterBar.Children.OfType<Button>().Single(b => b.Content?.ToString() is "⟨全部展开⟩" or "⟨收起参数⟩"));
        simpleOpen.Add(first.Id);
        Refresh();
        Measure("edit+undo", 12, i => { Command("01 3"); Command("undo"); });
        Check(!draft.Changes.Any(), "undo");
        Command("12");
        Check(!modCoop && draft.Changes.Single().F.Key == "Enabled", "shared home");
        Command("undo");
        Check(modCoop && !draft.Changes.Any(), "home undo");
        Command("01 3");
        Click(FilterBar.Children.OfType<Button>().Single(b => b.Content?.ToString()?.StartsWith("⟨改动") == true));
        UpdateLayout();
        var restore = Presets()[1];
        Check(restore.Focus(), "changed preset focus");
        Click(restore);
        UpdateLayout();
        Check(!draft.Changes.Any() && CmdInput.IsKeyboardFocused, "empty filter focus");
        Command("100");
        LogScroll.ScrollToTop();
        UpdateLayout();
        LogOp("回看", "保持位置");
        UpdateLayout();
        Check(LogScroll.ScrollableHeight > 0 && LogScroll.VerticalOffset == 0, "pause log");
        LogScroll.ScrollToEnd();
        UpdateLayout();
        LogOp("跟随", "回到底部");
        UpdateLayout();
        Check(LogScroll.ScrollableHeight - LogScroll.VerticalOffset < 1, "follow log");
        Width = 1080;
        UpdateLayout();
        Check(!RecentResult.IsVisible && SideInfo.IsVisible, "wide feedback");
        Width = 1079;
        UpdateLayout();
        Check(RecentResult.IsVisible && !SideInfo.IsVisible, "compact feedback");
        Width = MinWidth;
        SetScale(1.4);
        Command("101");
        CaptureElement(root, stem + "_small.png");
        Check(RecentResult.Text.Contains("[101]") && Presets().All(b => b.ActualWidth > 0), "compact result");
        Click(Presets()[2]);
        UpdateLayout();
        Check(RecentResult.Text.Contains("[档位]") && RecentResult.Text.Contains("更有劲"), "compact edit");
        CaptureElement(root, stem + "_compact_edit.png");
        Command("undo");
        Command("000");
        CaptureElement(root, stem + "_narrow.png");
        Check(ListScroll.ScrollableWidth == 0 && captureButton!.ActualWidth <= StageContent.ActualWidth, "narrow home");
        ListScroll.ScrollToEnd();
        UpdateLayout();
        Check(ListScroll.VerticalOffset > 0, "home scroll");
        CaptureElement(root, stem + "_narrow_bottom.png");
        Command("110");
        CaptureElement(root, stem + "_narrow_settings.png");
        CheckRecorderRows(true);
        SettingsSwitch.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        CaptureElement(root, stem + "_narrow_terminal.png");
        if (TerminalTitle.ActualWidth + 1 < TerminalTitle.DesiredSize.Width ||
            DockPanel.GetDock(HeaderControls) != Dock.Bottom)
            throw new InvalidOperationException("narrow header");
        SettingsSwitch.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        Click(LogClearBtn);
        for (int i = 0; i < OpLogLimit + 3; ++i) LogOp("顺序", $"记录 {i}");
        var ordered = OpLog.Children.OfType<Border>().Select(c =>
            ((OpLogEntryChrome)c.Tag).Body.Text);
        Check(ordered.SequenceEqual(Enumerable.Range(3, OpLogLimit).Select(i => $"记录 {i}")), "oldest first");
        File.WriteAllLines(stem + "_load.txt", report);
    }
}
