using System;
using System.Linq;
using System.Threading;
using System.Windows;
using System.Windows.Controls;
using Microsoft.VisualStudio.TestTools.UnitTesting;

[TestClass]
public sealed class ConfigSearchAndModuleTests
{
    static void RunSta(Action action)
    {
        Exception? failure = null;
        var thread = new Thread(() =>
        {
            try
            {
                if (Application.Current == null)
                    _ = new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
                action();
            }
            catch (Exception ex)
            {
                failure = ex;
            }
        });
        thread.SetApartmentState(ApartmentState.STA);
        thread.Start();
        thread.Join();
        if (failure != null) throw new AssertFailedException(failure.Message, failure);
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("ConfigUI")]
    public void FuzzyAndSemanticSearchMatchesRelatedEntries()
    {
        var catalog = Catalog.Load();
        var items = catalog.Cards.Select(card =>
        {
            var schema = catalog.Files[card.Section];
            var fields = card.Children.Prepend(card.Key).Select(k => schema.Fields[k]).ToArray();
            var doc = ConfigSearch.BuildDocument(
                new[] { card.Title, card.Section, schema.Name }
                    .Concat(fields.SelectMany(f => new[] { f.Key }.Concat(f.Options.Keys))),
                fields.SelectMany(f => new[] { f.Search, f.Hint, f.Effect }));
            return (card.Section, card.Key, card.Title, Doc: doc);
        }).ToArray();

        string[] SearchKeys(string query) =>
            ConfigSearch.FilterAndRank(items, x => x.Doc, query).Select(x => x.Key).ToArray();

        // 1. 简繁/常见误字归一化：档 -> 挡
        CollectionAssert.Contains(SearchKeys("自动降档"), "AutoDownshiftFix");
        CollectionAssert.Contains(SearchKeys("低档扭矩"), "LowGearTorque");

        // 2. 近义词/日常口语：无敌、不扣血、避震、过河淹车、翻车掉货、无限油、联机卡顿
        CollectionAssert.Contains(SearchKeys("无敌"), "Damage");
        CollectionAssert.Contains(SearchKeys("不扣血"), "Damage");
        CollectionAssert.Contains(SearchKeys("避震"), "Suspension");
        CollectionAssert.Contains(SearchKeys("避震"), "SuspDynamic");
        CollectionAssert.Contains(SearchKeys("过河淹车"), "WaterDamage");
        CollectionAssert.Contains(SearchKeys("翻车掉货"), "TiltCargoUnpack");
        CollectionAssert.Contains(SearchKeys("无限油"), "Fuel");
        CollectionAssert.Contains(SearchKeys("联机卡顿"), "CoopNetFix");

        // 3. 有序紧凑模糊子序列：松油减速 -> 松油后减速
        var engineBrakeHits = SearchKeys("松油减速");
        Assert.IsTrue(engineBrakeHits.Length > 0 && engineBrakeHits[0] == "EngineBrake",
            $"Expected EngineBrake first for '松油减速', got: {string.Join(", ", engineBrakeHits.Take(5))}");

        // 4. 多词组合精确收窄：车轮 浮力 -> WheelWaterFix
        CollectionAssert.Contains(SearchKeys("车轮 浮力"), "WheelWaterFix");

        // 5. 英文拼写轻微容错：DriveTorqe -> Drive / Winhc -> Winch
        CollectionAssert.Contains(SearchKeys("DriveTorqe"), "Drive");
        CollectionAssert.Contains(SearchKeys("Winhc"), "Winch");

        // 6. 精确键名排第一
        var exactKeyHits = SearchKeys("DriveTorque");
        Assert.IsTrue(exactKeyHits.Length > 0 && exactKeyHits[0] == "Drive",
            $"Expected Drive first for 'DriveTorque', got: {string.Join(", ", exactKeyHits.Take(5))}");

        // 7. 无关乱码不误命中
        Assert.AreEqual(0, SearchKeys("火星文xyz999").Length);
    }

    [TestMethod]
    [TestCategory("ConfigUI")]
    public void NormalHomeModuleFeatureSubRowsAndUiFuzzySearchWork()
    {
        RunSta(() =>
        {
            var win = new EraWindow(inTest: true);
            win.Show();
            try
            {
                win.UpdateLayout();
                win.VerifyNormalModuleFeatureSubRowsAndFuzzySearch();
            }
            finally
            {
                win.Close();
            }
        });
    }
}

public partial class EraWindow
{
    internal void VerifyNormalModuleFeatureSubRowsAndFuzzySearch()
    {
        static void Require(bool ok, string msg)
        {
            if (!ok) throw new InvalidOperationException("Check failed: " + msg);
        }

        void Click(Button b)
        {
            Require(b.IsVisible && b.IsEnabled, "button not clickable: " + b.Content);
            b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            UpdateLayout();
        }

        // 1. 校验普通模式主界面三个模块下方各自紧跟「全部功能」下一行，且具备开启全部/关闭全部选项
        navIndex = 0;
        Refresh();
        UpdateLayout();

        var grids = StageContent.Children.OfType<Grid>().ToArray();
        foreach (var (id, section) in new[] { (10, "240Hz"), (11, "SR_Tweaks"), (12, "SR_Coop") })
        {
            int mainIdx = Array.FindIndex(grids, g => RowButtons(g).Any(b => b.Tag is int tid && tid == id));
            Require(mainIdx >= 0 && mainIdx + 1 < grids.Length, $"module {section} missing row");
            var nextGrid = grids[mainIdx + 1];
            var onBtn = RowButtons(nextGrid).FirstOrDefault(b => Equals(b.Tag, $"mod-feat-on:{section}"));
            var offBtn = RowButtons(nextGrid).FirstOrDefault(b => Equals(b.Tag, $"mod-feat-off:{section}"));
            Require(onBtn != null && offBtn != null, $"module {section} missing all-features sub-row immediately below");
        }

        // 2. 校验 240Hz：1/2/3 已全部默认开启，手动关闭一项后验证 [开启全部] 与 [关闭全部]/[恢复原配置]（不改 Enabled）
        var hzRows = ModuleFeatureRows("240Hz");
        Require(hzRows.All(r => r.On), "240Hz normal features including ContactFriction/WheelImpulse/BodyDigFix are default ON");
        var manualOff = hzRows.First(r => r.Switch.F.Key == "ContactFriction");
        ToggleRow(manualOff);
        Refresh();
        UpdateLayout();
        var hzInitOn = hzRows.Where(r => r.On).Select(r => r.Id).ToHashSet();
        var hzInitOff = hzRows.Where(r => !r.On).Select(r => r.Id).ToHashSet();
        Require(hzInitOn.Count > 0 && hzInitOff.Count == 1, "240Hz test baseline has 1 manually off item");

        Click(FindHomeSubButton("mod-feat-on:240Hz")!);
        Require(hzRows.All(r => r.On) && modHz240 && !draft.Values[("240Hz", "Enabled")].Changed,
            "240Hz 开启全部 turns on all features without changing Enabled");

        // 一步撤销回手动关一项的状态
        DoUndo();
        Require(hzRows.Where(r => hzInitOn.Contains(r.Id)).All(r => r.On) &&
                hzRows.Where(r => hzInitOff.Contains(r.Id)).All(r => !r.On), "240Hz 开启全部 undo");

        // 3. 校验 240Hz：[关闭全部] 关闭全部功能、保留 Enabled，并出现 [恢复原配置]
        Click(FindHomeSubButton("mod-feat-off:240Hz")!);
        Require(hzRows.All(r => !r.On) && modHz240 && !draft.Values[("240Hz", "Enabled")].Changed,
            "240Hz 关闭全部 turns off all features without changing Enabled");
        var restoreBtn = FindHomeSubButton("mod-feat-restore:240Hz");
        Require(restoreBtn != null, "240Hz 关闭全部 shows 恢复原配置 button");

        Click(restoreBtn!);
        Require(hzRows.Where(r => hzInitOn.Contains(r.Id)).All(r => r.On) &&
                hzRows.Where(r => hzInitOff.Contains(r.Id)).All(r => !r.On),
            "240Hz 恢复原配置 restores pre-close features");
        DoReset();

        // 4. 校验 SR_Coop：[关闭全部] 关闭全部功能（触发 LocalGateBlocked），但 Enabled 保持开启
        Click(FindHomeSubButton("mod-feat-off:SR_Coop")!);
        Require(ModuleFeatureRows("SR_Coop").All(r => !r.On) && modCoop && LocalGateBlocked,
            "SR_Coop 关闭全部 closes features and triggers gate while keeping Enabled=1");
        DoReset();

        // 5. 校验救援模式下不重复渲染普通模式下一行（救援主行本身就是控制全部功能）
        OpenRedModal();
        ApplyRedConfirm();
        UpdateLayout();
        Require(FindHomeSubButton("mod-feat-on:240Hz") == null && FindHomeSubButton("mod-feat-off:240Hz") == null,
            "rescue mode does not duplicate normal-mode all-features sub-row");
        OpenRedModal();
        ApplyRedConfirm();
        UpdateLayout();

        // 6. 校验简洁版与详细版 UI 模糊/近义搜索
        navIndex = 1;
        detailed = false;
        CmdInput.Text = "无敌";
        UpdateLayout();
        Require(StageContent.Children.OfType<FrameworkElement>().Any(e => e.Tag is Row { Switch.F.Key: "Damage" }),
            "simple view synonym search '无敌' finds Damage");

        CmdInput.Text = "自动降档";
        UpdateLayout();
        Require(StageContent.Children.OfType<FrameworkElement>().Any(e => e.Tag is Row { Switch.F.Key: "AutoDownshiftFix" }),
            "simple view variant search '自动降档' finds AutoDownshiftFix");

        detailed = true;
        CmdInput.Text = "松油减速";
        Refresh();
        UpdateLayout();
        Require(StageContent.Children.OfType<FrameworkElement>().Any(e => e.Tag is Value { F.Key: "EngineBrake" }),
            "detailed view fuzzy search '松油减速' finds EngineBrake");

        CmdInput.Text = "DriveTorqe";
        Refresh();
        UpdateLayout();
        Require(StageContent.Children.OfType<FrameworkElement>().Any(e => e.Tag is Value { F.Key: "DriveTorque" }),
            "detailed view typo search 'DriveTorqe' finds DriveTorque");

        detailed = false;
        ClearCmd();

        // 7. 校验中栏已开启/已关闭筛选（简洁版 + 详细版）及精简后的底栏输入提示
        Require(CmdHint.Text.Length <= 52 &&
                CmdHint.Text.Contains("输入编号执行/开关功能") &&
                CmdHint.Text.Contains("01 3") &&
                CmdHint.Text.Contains("模糊") &&
                CmdHint.Text.Contains("help"),
            "CmdHint concise with operation hints: " + CmdHint.Text);

        Button Chip(string tag) => FilterBar.Children.OfType<Button>().Single(b => Equals(b.Tag, tag));

        navIndex = 1;
        detailed = false;
        ClearCommonFilters();
        ClearCmd();
        UpdateLayout();

        int expectedOn = rows.Count(r => r.On);
        int expectedOff = rows.Count(r => !r.On);
        Require(expectedOn > 0 && expectedOff > 0, "default catalog has both enabled and disabled rows");

        Click(Chip("state-off"));
        var simpleOff = VisibleRows("").ToArray();
        Require(simpleOff.Length == expectedOff && simpleOff.All(r => !r.On),
            "simple view 已关闭 filter shows only disabled rows");

        // 在「已关闭」筛选下将首项打开，列表立即移出该项
        var turnedOnRow = simpleOff[0];
        ToggleRow(turnedOnRow);
        Refresh();
        UpdateLayout();
        Require(VisibleRows("").Count() == expectedOff - 1 && !VisibleRows("").Contains(turnedOnRow),
            "simple view 已关闭 filter refreshes immediately after toggle");
        DoUndo();

        Click(Chip("state-on"));
        var simpleOn = VisibleRows("").ToArray();
        Require(simpleOn.Length == expectedOn && simpleOn.All(r => r.On),
            "simple view 已开启 filter shows only enabled rows");

        // 再次点击取消筛选
        Click(Chip("state-on"));
        Require(switchFilter == SwitchStateFilter.All && VisibleRows("").Count() == rows.Count,
            "simple view clicking active 已开启 chip clears filter");

        // 详细版：已关闭 + 清空筛选
        detailed = true;
        Refresh();
        UpdateLayout();
        Click(Chip("state-off"));
        var detailOffRows = StageContent.Children.OfType<FrameworkElement>()
            .Where(e => e.Tag is Value v && rows.Any(r => r.Switch == v))
            .Select(e => rows.Single(r => r.Switch == (Value)e.Tag))
            .ToArray();
        Require(detailOffRows.Length == expectedOff && detailOffRows.All(r => !r.On),
            "detailed view 已关闭 filter shows only disabled groups");

        Click(Chip("state-on"));
        var detailOnVisible = StageContent.Children.OfType<FrameworkElement>()
            .Where(e => e.Tag is Value v && rows.Any(r => r.Switch == v))
            .Select(e => rows.Single(r => r.Switch == (Value)e.Tag))
            .ToArray();
        Require(detailOnVisible.Length > 0 && detailOnVisible.All(r => r.On),
            "detailed view 已开启 filter shows only enabled groups");

        Click(Chip("clear"));
        Require(switchFilter == SwitchStateFilter.All, "detailed view clear chip resets switchFilter");

        detailed = false;
        ClearCommonFilters();
        ClearDetailFilters();
        ClearCmd();

        // 8. 校验「特殊情况下可以开启」独立大类与第 6 项 MudThrustDirFix 标亮
        var specialRows = rows.Where(r => r.Page == SpecialPage).ToArray();
        Require(WorkspaceSession.ConfigPageNames[SpecialPage + 1] == "特殊情况下可以开启",
            "special category name matches user request");
        Require(specialRows.Select(r => r.Switch.F.Key).OrderBy(k => k)
                .SequenceEqual(new[] { "MudThrustDirFix", "RoadLoad", "SteerControl" }),
            "special category holds exactly the 3 default-off cards");
        Require(specialRows.All(r => !r.On), "all 3 special category items default OFF");
        Require(rows.Where(r => r.Page is >= 0 and <= 6).All(r => r.On),
            "all 7 normal categories default 100% ON");
        foreach (string key in new[] { "ContactFriction", "WheelImpulse", "BodyDigFix" })
        {
            var r = rows.Single(x => x.Switch.F.Key == key);
            Require(r.Page == 2 && r.On && r.Switch.F.Default == 1m, $"{key} default ON in Page 2");
        }

        // [100] 全部正常配置开关不影响 [108] 特殊情况下可以开启
        ToggleCategorySwitch(-1);
        Require(specialRows.All(r => !r.On) && rows.Where(r => r.Page is >= 0 and <= 6).All(r => !r.On),
            "[100] toggles normal categories only without touching special category");
        ToggleCategorySwitch(-1);
        Require(specialRows.All(r => !r.On) && rows.Where(r => r.Page is >= 0 and <= 6).All(r => r.On),
            "[100] restore keeps special category untouched");

        // 进入 [108] 特殊情况下可以开启，验证 MudThrustDirFix 在简洁版与详细版均被标亮
        navIndex = SpecialPage + 2;
        detailed = false;
        Refresh();
        UpdateLayout();
        var mudSimpleBorder = StageContent.Children.OfType<Border>()
            .Single(b => b.Tag is Row { Switch.F.Key: "MudThrustDirFix" });
        Require(mudSimpleBorder.BorderThickness.Left >= 3 &&
                AllTexts(mudSimpleBorder).Any(t => t.Contains("魔改")),
            "MudThrustDirFix is highlighted in simple view with modded-tire hint");

        detailed = true;
        Refresh();
        UpdateLayout();
        var mudDetailBorder = StageContent.Children.OfType<Border>()
            .Single(b => b.Tag is Value { F.Key: "MudThrustDirFix" });
        Require(mudDetailBorder.BorderThickness.Left >= 3 &&
                AllTexts(mudDetailBorder).Any(t => t.Contains("魔改")),
            "MudThrustDirFix is highlighted in detailed view with modded-tire hint");

        // 搜索「魔改」可命中 MudThrustDirFix
        CmdInput.Text = "魔改";
        Refresh();
        UpdateLayout();
        Require(StageContent.Children.OfType<FrameworkElement>().Any(e => e.Tag is Value { F.Key: "MudThrustDirFix" }),
            "searching '魔改' finds MudThrustDirFix");

        // 9. 校验 help / ? 指令弹出可见帮助弹窗，且 IME 拼音组合期间不触发卡顿刷屏
        CmdInput.Text = "help";
        RunCommand();
        UpdateLayout();
        Require(DialogOverlay.IsVisible && DialogTitle.Text.Contains("终端指令帮助") &&
                AllTexts(DialogBody).Any(t => t.Contains("打开或关闭该功能")),
            "help command opens visible command help dialog");
        CloseDialog(true);
        UpdateLayout();
        Require(!DialogOverlay.IsVisible, "help dialog closes cleanly");

        // 模拟 IME 组合输入中：TextChanged 不触发即时重排，提交后才刷新
        navIndex = 1;
        detailed = false;
        ClearCmd();
        UpdateLayout();
        int beforeImeCount = StageContent.Children.OfType<FrameworkElement>().Count(e => e.Tag is Row);
        imeComposing = true;
        CmdInput.Text = "wudi";
        UpdateLayout();
        int duringImeCount = StageContent.Children.OfType<FrameworkElement>().Count(e => e.Tag is Row);
        Require(duringImeCount == beforeImeCount, "IME composition suppresses intermediate search rebuild");
        imeComposing = false;
        CmdInput.Text = "无敌";
        UpdateLayout();
        Require(StageContent.Children.OfType<FrameworkElement>().Any(e => e.Tag is Row { Switch.F.Key: "Damage" }) &&
                StageContent.Children.OfType<FrameworkElement>().Count(e => e.Tag is Row) < beforeImeCount,
            "committed Chinese text filters immediately after IME composition ends");

        // 10. #36: 搜索纯数字关键词（如 240、60、120）返回参数而非误判为未知指令
        navIndex = 1;
        detailed = false;
        ClearCommonFilters();
        ClearDetailFilters();
        CmdInput.Text = "240";
        Require(!IsCommandText("240") && !IsCommandText("60") && !IsCommandText("120"),
            "non-command numbers are treated as search keywords");
        Require(IsCommandText("01") && IsCommandText("100") && IsCommandText("666") && IsCommandText("903"),
            "registered numeric commands remain recognized");
        RunCommand();
        UpdateLayout();
        Require(StageContent.Children.OfType<FrameworkElement>().Any(e => e.Tag is Row r && r.Switch.Schema.Name == "240Hz.ini"),
            "searching '240' returns 240Hz physics rows instead of error");
        ClearCmd();

        // 11. #36: 有未保存改动且 DialogOverlay 打开时，ConfirmCloseAsync 先收口弹窗再弹出放弃确认（不再死锁）
        string tempLiveDir = System.IO.Directory.CreateTempSubdirectory("sr-close-test-").FullName;
        var prevDraft = draft;
        try
        {
            string? eng = System.Environment.GetEnvironmentVariable("SR_TEST_ENGINE");
            if (string.IsNullOrEmpty(eng) || !System.IO.File.Exists(eng))
            {
                string cwd = System.Environment.CurrentDirectory;
                string? dir = cwd;
                while (dir != null)
                {
                    string cand = System.IO.Path.Combine(dir, "build", "SR_Engine.asi");
                    if (System.IO.File.Exists(cand)) { eng = cand; break; }
                    dir = System.IO.Directory.GetParent(dir)?.FullName;
                }
            }
            Require(!string.IsNullOrEmpty(eng) && System.IO.File.Exists(eng), "SR_Engine.asi fixture required for ConfirmCloseAsync test");
            string cfgDir = PluginTools.ConfigFixture(tempLiveDir, eng!);
            foreach (string name in new[] { "240Hz.ini", "SR_Tweaks.ini", "SR_Coop.ini" })
                System.IO.File.WriteAllText(System.IO.Path.Combine(cfgDir, name), "Enabled=1\r\n");
            BindDraft(new Draft(tempLiveDir));
            SetPluginDetected(true);
            var closeTestRow = rows[0];
            ToggleRow(closeTestRow);
            var helpNotice = ShowNoticeAsync("测试弹窗", "验证关窗不死锁", EraDialogTone.Restore, "关闭", "⟦ TEST ⟧");
            UpdateLayout();
            Require(DialogOverlay.IsVisible, "precondition: dialog overlay open");
            var closeTask = ConfirmCloseAsync();
            UpdateLayout();
            Require(helpNotice.IsCompleted && DialogOverlay.IsVisible && DialogTitle.Text.Contains("放弃尚未保存"),
                "ConfirmCloseAsync closes blocking dialog and shows discard confirmation");
            CloseDialog(false);
            UpdateLayout();
            Require(closeTask.IsCompleted && !allowClose && !DialogOverlay.IsVisible, "cancelling discard returns cleanly without closing");
            DoUndo();
        }
        finally
        {
            BindDraft(prevDraft);
            try { System.IO.Directory.Delete(tempLiveDir, true); } catch { }
        }

        // 12. #36: EraHandoffWindow 在按钮聚焦时按 Enter 执行按钮而不被窗口快捷键吞掉关窗
        var handoff = new EraHandoffWindow("测试结果报告", "测试交接窗");
        handoff.Show();
        try
        {
            var copyBtn = FindDescendant<Button>(handoff, b => b.Content is string s && s.Contains("复制"));
            Require(copyBtn != null, "handoff window has copy button");
            copyBtn!.Focus();
            var enterArgs = new System.Windows.Input.KeyEventArgs(
                System.Windows.Input.Keyboard.PrimaryDevice,
                PresentationSource.FromVisual(handoff)!, 0,
                System.Windows.Input.Key.Enter)
            {
                RoutedEvent = UIElement.PreviewKeyDownEvent
            };
            handoff.RaiseEvent(enterArgs);
            Require(!enterArgs.Handled && handoff.IsVisible, "Enter on focused copy button is not swallowed by window PreviewKeyDown");
        }
        finally
        {
            if (handoff.IsVisible) handoff.Close();
        }

        // 13. #40: 持有 SettingsMaintenance 写租约时普通 Close() 仍受保护，BeginHandoffClose() 可放行交接关闭
        var handoffWin = new EraWindow(inTest: true)
        {
            ShowInTaskbar = false,
            ShowActivated = false,
            WindowStartupLocation = WindowStartupLocation.Manual,
            Left = -32000,
            Top = -32000
        };
        handoffWin.Show();
        try
        {
            handoffWin.StopBootTicker();
            Require(handoffWin.coordinator.TryBeginWrite(WriteOperationKind.SettingsMaintenance, out var writeLease) && writeLease != null,
                "handoff close test acquires SettingsMaintenance write lease");
            using (writeLease)
            {
                handoffWin.Close();
                Require(handoffWin.IsLoaded, "normal Close() stays blocked while SettingsMaintenance write lease is held");

                handoffWin.BeginHandoffClose();
                var drain = new System.Windows.Threading.DispatcherFrame();
                handoffWin.Dispatcher.BeginInvoke(System.Windows.Threading.DispatcherPriority.Loaded, new Action(() => drain.Continue = false));
                System.Windows.Threading.Dispatcher.PushFrame(drain);
                Require(!handoffWin.IsVisible && handoffWin.stopped && !handoffWin.IsLoaded, "BeginHandoffClose() must close window even while SettingsMaintenance lease is held");
            }
        }
        finally
        {
            if (handoffWin.IsLoaded) handoffWin.BeginHandoffClose();
        }

        detailed = false;
        navIndex = 0;
        ClearCommonFilters();
        ClearDetailFilters();
        ClearCmd();
    }

    static T? FindDescendant<T>(DependencyObject root, Func<T, bool> predicate) where T : DependencyObject
    {
        int count = System.Windows.Media.VisualTreeHelper.GetChildrenCount(root);
        for (int i = 0; i < count; i++)
        {
            var child = System.Windows.Media.VisualTreeHelper.GetChild(root, i);
            if (child is T matched && predicate(matched)) return matched;
            if (FindDescendant(child, predicate) is T nested) return nested;
        }
        return null;
    }
}
