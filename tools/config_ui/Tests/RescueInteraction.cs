using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;

public partial class EraWindow
{
    static IEnumerable<string> AllTexts(DependencyObject root)
    {
        if (root is TextBlock tb)
        {
            if (!string.IsNullOrEmpty(tb.Text)) yield return tb.Text;
            foreach (var run in tb.Inlines.OfType<System.Windows.Documents.Run>())
                if (!string.IsNullOrEmpty(run.Text)) yield return run.Text;
        }
        int n = VisualTreeHelper.GetChildrenCount(root);
        for (int i = 0; i < n; i++)
            foreach (var t in AllTexts(VisualTreeHelper.GetChild(root, i)))
                yield return t;
    }

    void TestRescueInteraction()
    {
        static void Check(bool ok, string name)
        {
            if (!ok) throw new InvalidOperationException("救援交互 · "+name);
        }
        var original = (Width, Height, scale);
        Width = MinWidth;
        Height = MinHeight;
        SetScale(1.4);
        UpdateLayout();
        var root = (FrameworkElement)Content;
        var center = RescueSwitch.TranslatePoint(new Point(RescueSwitch.ActualWidth / 2, RescueSwitch.ActualHeight / 2),root);
        Check(root.InputHitTest(center) is DependencyObject hit &&
            (hit == RescueSwitch || RescueSwitch.IsAncestorOf(hit)), "最小窗口 140% 入口可点击");
        OpenRedModal();
        Check(RescueLine.Visibility == Visibility.Collapsed && RescueLinks.Children.Count==7, "平时隐藏顶部四项状态条与快捷入口");
        Check(RedPolicyNote.Text.Contains("标准救援") && RedPolicyNote.Text.Contains("保守救援") &&
            RedPolicyNote.Text.Contains("正常配置试用"), "[666] 未进入救援时明确展示三种模式关系与入口");
        var probeSwitch = draft.Values[("240Hz", "Enabled")];
        draft.Set(probeSwitch, probeSwitch.Current == 1 ? 0 : 1);
        UpdateRescueLine();
        Check(RescueLine.Visibility == Visibility.Collapsed, "有草稿改动时顶部四项状态条仍保持隐藏");
        draft.Undo();
        UpdateRescueLine();
        Check(RescueLine.Visibility == Visibility.Collapsed, "撤销草稿后顶部四项状态条保持隐藏");
        Check(AutomationProperties.GetName(RedScenario)!="" && AutomationProperties.GetName(RedMode)!="" &&
            AutomationProperties.GetName(RedReport)!="", "读屏名称");
        RescueResult(string.Join("\n",Enumerable.Repeat("长轮次回访与现场核对",200)));
        UpdateLayout();
        Check(RedReport.ExtentHeight>RedReport.ViewportHeight, "长报告可滚动");
        bool cancelled=false;
        var late=RescueWork("旧页",false,ct=>{
            ct.Register(()=>cancelled=true);
            Check(StopRescueRead.IsVisible && RedBody.IsEnabled, "可取消且不禁用滚动与复制");
            CloseRedModal();
            OpenRedModal();
            return Task.FromResult("迟到");
        });
        Check(cancelled && late.IsCanceled && RedBody.IsEnabled && !RescueBusy &&
            RedReport.Text=="" && !RescueProgress.IsVisible, "离页隔离");
        var cancel=RescueWork("取消",false,ct=>{
            StopRescueRead.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            return Task.FromResult("迟到");
        });
        Check(cancel.IsCanceled && !RescueBusy && RedOverlay.IsVisible, "留页取消");
        var write=RescueWork("提交",true,ct=>{
            Check(!StopRescueRead.IsVisible && RescueProgress.IsVisible, "写入边界");
            CloseRedModal();
            ApplyRedConfirm();
            return Task.FromResult(RedOverlay.IsVisible && !forceDefaultOverride);
        });
        Check(write.IsCompletedSuccessfully && write.Result && !RescueBusy, "写入中防重复与误返回");
        CloseRedModal();
        (Width, Height) = (original.Width, original.Height);
        SetScale(original.scale);
        UpdateLayout();
        Check(!scrambleTimers.TryGetValue(RedModalTitle,out _), "离页停止标题动画");
        // 校验常宽下非救援与救援态均保持干净放大标题（顶部四字段条已移除），窄窗下自动折叠 [运行监测] 至同行
        UpdateRescueLine();
        UpdateLayout();
        Check(Grid.GetRowSpan(TerminalTitleBtn) == 2 && TerminalTitle.FontSize > 18 &&
            ReferenceEquals(MonitorSwitch.Parent, MonitorSlotSub) &&
            MonitorSwitch.TranslatePoint(new Point(), root).Y > HeaderMods.TranslatePoint(new Point(), root).Y,
            "常宽顶栏放大标题且运行监测位于模块下方");
        SetScale(1.4);
        Width = MinWidth;
        UpdateLayout();
        Check(Grid.GetRowSpan(TerminalTitleBtn) == 1 && TerminalTitle.FontSize == 16 &&
            ReferenceEquals(MonitorSwitch.Parent, MonitorSlotInline),
            "窄窗下运行监测自动移至就绪右侧");
        (Width, Height) = (original.Width, original.Height);
        SetScale(original.scale);
        UpdateLayout();
        // 校验存在未保存草稿时仍可进入救援并切换左栏「保守功能配置」，且不丢失草稿
        var dirtySwitch = draft.Values[("240Hz", "Enabled")];
        draft.Set(dirtySwitch, dirtySwitch.Current == 1 ? 0 : 1);
        OpenRedModal();
        Check(RedConfirmBtn.IsVisible && RedAdvisoryHost.IsVisible && RescueAdvisoryText().Contains("未保存草稿"), "草稿状态下 [666] 提示但不拦截");
        ApplyRedConfirm();
        UpdateLayout();
        Check(forceDefaultOverride && draft.Changes.Any() && cautiousNavBtn != null, "草稿状态下可进入救援并保留草稿");
        cautiousNavBtn!.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        Check(CautiousActive && draft.Changes.Any(), "草稿状态下可切换保守功能且草稿不丢失");
        OpenRedModal();
        ApplyRedConfirm();
        UpdateLayout();
        Check(!forceDefaultOverride && draft.Changes.Any(), "解除救援后草稿仍保留");
        draft.Reset();
        // 校验进入救援后左栏「保守功能配置」开关与 [666] 三模式说明
        Check(cautiousNavBtn == null, "非救援态左栏不显示保守功能配置开关");
        OpenRedModal();
        ApplyRedConfirm();
        UpdateLayout();
        Check(forceDefaultOverride && RescueLine.Visibility == Visibility.Visible && cautiousNavBtn != null &&
            ReferenceEquals(NavList.Children[0], cautiousNavBtn) && (string?)cautiousNavBtn.Tag == "[关]",
            "进入救援态后显示左上角三条指导信息并在左栏显示保守功能配置开关");
        string rescueLineText = string.Concat(RescueLine.Inlines.OfType<System.Windows.Documents.Run>().Select(r => r.Text));
        Check(rescueLineText.Contains("当前生效") && rescueLineText.Contains("生效方式") && rescueLineText.Contains("下一步") &&
            !rescueLineText.Contains("第 ") && rescueLineText.Split("│").Length == 3,
            "救援态左上角显示当前生效/生效方式/下一步三条指导信息（不含轮次第四项）");
        // 校验即使存在实机救援记录（Last != null），左上角也仅保留三条指导信息（不回退为四项）
        var prevRescueState = rescueState;
        try
        {
            var fakeCase = new RescueCase(Guid.NewGuid(), 2, "inst", "build", "hash", "target", "mk", "mkh", "src", 0, Guid.NewGuid());
            var fakeEvent = new RescueEvent(1, "", DateTimeOffset.UtcNow, fakeCase, RescueStage.Scheduled);
            rescueState = new RescueView(fakeEvent, "tok", MarkerState.Valid);
            UpdateRescueLine();
            string liveRescueLineText = string.Concat(RescueLine.Inlines.OfType<System.Windows.Documents.Run>().Select(r => r.Text));
            Check(!liveRescueLineText.Contains("第 2 轮") && liveRescueLineText.Split("│").Length == 3 &&
                liveRescueLineText.Contains("当前生效") && liveRescueLineText.Contains("生效方式") && liveRescueLineText.Contains("下一步"),
                "实机救援记录下左上角仍只显示三条指导信息");
        }
        finally
        {
            rescueState = prevRescueState;
            UpdateRescueLine();
        }
        // 校验救援态左上角圆框「?」操作指南按钮可见且可打开操作指南弹窗
        Check(RescueGuideBtn.Visibility == Visibility.Visible && RescueBarHost.Visibility == Visibility.Visible,
            "救援态左上角显示圆框问号操作指南按钮");
        var guideTask = ShowRescueGuideAsync();
        UpdateLayout();
        Check(DialogOverlay.IsVisible && DialogTitle.Text.Contains("救援模式操作指南") &&
            string.Concat(AllTexts(DialogBody)).Contains("仅控制打开和关闭对应模块的所有功能"),
            "点击圆框问号按钮弹出完整救援模式操作指南");
        CloseDialog(true);
        Check(guideTask.IsCompletedSuccessfully && !DialogOverlay.IsVisible, "关闭救援模式操作指南弹窗");
        // 校验主界面「立即抓拍」与「立即重载配置」按钮左右边框完全对齐
        navIndex = 0;
        Refresh();
        UpdateLayout();
        Check(captureButton != null && reloadGameButton != null &&
            Math.Abs(captureButton.ActualWidth - reloadGameButton.ActualWidth) <= 0.5 &&
            Math.Abs(captureButton.TranslatePoint(new Point(), StageContent).X - reloadGameButton.TranslatePoint(new Point(), StageContent).X) <= 0.5,
            "主界面立即抓拍与立即重载配置按钮边框严格对齐");
        // 校验救援态主界面三个模块总开关完整标注「仅控制功能」与「仅控制打开和关闭所有功能，不停用模块」
        string rescueHomeText = string.Concat(AllTexts(StageContent));
        Check(rescueHomeText.Contains("三个模块总开关（仅控制功能）") &&
            rescueHomeText.Contains("仅控制打开和关闭所有功能，不停用模块"),
            "救援态主界面完整标注仅控制功能与仅控制打开和关闭所有功能且不停用模块");
        // 校验救援态保守开关右标与 [100] 大类开关列对齐
        var cautiousTag = (TextBlock)cautiousNavBtn!.Template.FindName("StateTag", cautiousNavBtn);
        var rescueCatAllSw = RowButtons(NavList).Single(b => Equals(b.Tag, "cat-sw:-1"));
        Check(Math.Abs(cautiousTag.TranslatePoint(new Point(), NavList).X - rescueCatAllSw.TranslatePoint(new Point(), NavList).X) <= 1.5,
            "左栏保守功能配置开关与大类开关列严格对齐");
        OpenRedModal();
        UpdateLayout();
        Check(RedModes.Visibility == Visibility.Visible && RedModesNote.Text.Contains("保守救援") &&
            RedModesNote.Text.Contains("正常配置试用"), "救援态 [666] 展示三模式关系与切换条件");
        CloseRedModal();
        cautiousNavBtn!.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        Check(CautiousActive && (string?)cautiousNavBtn!.Tag == "[开]", "点击左栏保守功能配置切至开启");
        OpenRedModal();
        ApplyRedConfirm();
        UpdateLayout();
        Check(!forceDefaultOverride && !CautiousActive && cautiousNavBtn == null, "退出救援态后移除左栏保守功能配置开关");
        // 校验所有正常大类 [101..107] 与 [100] 全部正常配置初始均为 [开]，[108] 特殊情况下可以开启 独立为 [关]
        for (int p = 0; p <= 6; p++)
        {
            var catSw = RowButtons(NavList).Single(b => Equals(b.Tag, $"cat-sw:{p}"));
            Check((string)catSw.Content == "[开]", $"正常大类 [10{1 + p}] 初始全开，大类开关为 [开]");
        }
        var allCatSw = RowButtons(NavList).Single(b => Equals(b.Tag, "cat-sw:-1"));
        Check((string)allCatSw.Content == "[开]", "[100] 全部常规功能不含 [108]/[109]，初始全开为 [开]");
        Check(!RowButtons(NavList).Any(b => Equals(b.Tag, $"cat-sw:{ModulePage}")), "[109] 模块与快捷键不提供大类批量开关");
        var specialCatSw = RowButtons(NavList).Single(b => Equals(b.Tag, $"cat-sw:{SpecialPage}"));
        Check((string)specialCatSw.Content == "[关]", "[108] 特殊情况下可以开启 初始全关，大类开关为 [关]");

        // 校验左栏大类开关（非破坏性关闭与恢复：不误改原本已关闭项）、副行已改、折叠子项开关（平时可点/救援禁用）以及中栏跨页多选（3B）
        var page0Rows = rows.Where(r => r.Page == 0).ToArray();
        var page0InitOn = page0Rows.Where(r => r.On).Select(r => r.Id).ToHashSet();
        Check(page0InitOn.Count == page0Rows.Length, "左栏 [101] 初始全为默认开启");
        var cat0Sw = RowButtons(NavList).Single(b => Equals(b.Tag, "cat-sw:0"));
        Check((string)cat0Sw.Content == "[开]", "左栏 [101] 初始大类开关为 [开]");
        cat0Sw.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        Check(page0Rows.All(r => !r.On), "点击左栏 [101] 开关关闭全部已开项");
        cat0Sw = RowButtons(NavList).Single(b => Equals(b.Tag, "cat-sw:0"));
        Check((string)cat0Sw.Content == "[关]", "关闭后左栏 [101] 大类开关为 [关]");
        var cat0Changed = NavList.Children.OfType<StackPanel>()
            .SelectMany(sp => sp.Children.OfType<TextBlock>())
            .FirstOrDefault(tb => Equals(tb.Tag, "cat-changed:0"));
        Check(cat0Changed != null && cat0Changed.Text.Contains("改动"), "主大类副行显示改动计数");
        cat0Sw.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        Check(page0Rows.All(r => r.On) && !draft.Changes.Any(),
            "再次点击 [101] 恢复关闭前原配置");
        // 校验个人手动关闭某项后，大类开关关闭再打开仍保留个人关闭项不变
        var page0UserOff = page0Rows.First(r => page0InitOn.Contains(r.Id));
        ToggleRow(page0UserOff);
        Refresh();
        UpdateLayout();
        cat0Sw = RowButtons(NavList).Single(b => Equals(b.Tag, "cat-sw:0"));
        Check((string)cat0Sw.Content == "[半]", "手动关闭一项后 [101] 大类开关显示 [半]");
        cat0Sw.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        Check(page0Rows.All(r => !r.On), "含个人关闭项的 [101] 点击大类开关全部关闭");
        var firstPage0Branch = rows.First(r => r.Page == 0 && HasBranch(r) && page0InitOn.Contains(r.Id) && r != page0UserOff);
        openCategories.Add(0);
        Refresh();
        UpdateLayout();
        var childSw = RowButtons(NavList).Single(b => Equals(b.Tag, $"row-sw:{firstPage0Branch.Id}"));
        Check(childSw.IsEnabled && (string)childSw.Content == "[关]", "平时左栏折叠子项带可用开关");
        // 校验左栏三列对齐：页面折叠 FoldDirectory vs 分类折叠 arrow、大类开关 vs 子项开关、以及主/子「改动」副行左对齐
        var page0Arrow = RowButtons(NavList).First(b => Equals(b.Tag, 0));
        cat0Sw = RowButtons(NavList).Single(b => Equals(b.Tag, "cat-sw:0"));
        Check(Math.Abs(FoldDirectory.TranslatePoint(new Point(), NavList).X - page0Arrow.TranslatePoint(new Point(), NavList).X) <= 1.5,
            "页面折叠按钮与分类折叠按钮列对齐");
        Check(Math.Abs(cat0Sw.TranslatePoint(new Point(), NavList).X - childSw.TranslatePoint(new Point(), NavList).X) <= 1.5,
            "大类开关与折叠子项开关列对齐");
        var cat0ChangedAlign = NavList.Children.OfType<StackPanel>()
            .SelectMany(sp => sp.Children.OfType<TextBlock>())
            .FirstOrDefault(tb => Equals(tb.Tag, "cat-changed:0"));
        var childChangedAlign = NavList.Children.OfType<StackPanel>()
            .SelectMany(sp => sp.Children.OfType<StackPanel>())
            .SelectMany(l => l.Children.OfType<StackPanel>())
            .SelectMany(w => w.Children.OfType<TextBlock>())
            .FirstOrDefault(tb => Equals(tb.Tag, $"row-changed:{firstPage0Branch.Id}"));
        Check(cat0ChangedAlign != null && childChangedAlign != null &&
            Math.Abs(cat0ChangedAlign.TranslatePoint(new Point(), NavList).X - childChangedAlign.TranslatePoint(new Point(), NavList).X) <= 1.5,
            "主大类与子功能「改动」标识对齐子功能，不错落");
        childSw.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        Check(firstPage0Branch.On, "点击左栏折叠子项开关直接打开该功能");
        cat0Sw = RowButtons(NavList).Single(b => Equals(b.Tag, "cat-sw:0"));
        Check((string)cat0Sw.Content == "[半]", "部分开启时左栏大类开关显示 [半]");
        // 半开状态下再点 [101] 关闭该单项并保留先前挂起快照，再点 [101] 恢复全部关闭前已开项（仍不误开个人关闭项）
        cat0Sw.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        Check(page0Rows.All(r => !r.On), "单开一项后再点 [101] 回到全关");
        cat0Sw = RowButtons(NavList).Single(b => Equals(b.Tag, "cat-sw:0"));
        cat0Sw.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        Check(!page0UserOff.On &&
              page0Rows.Where(r => r != page0UserOff).All(r => r.On),
            "恢复 [101] 时保留个人关闭项不变");
        // 校验撤销一步同步回滚挂起快照
        DoUndo();
        Check(page0Rows.All(r => !r.On), "撤销恢复回到全关");
        cat0Sw = RowButtons(NavList).Single(b => Equals(b.Tag, "cat-sw:0"));
        cat0Sw.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        Check(!page0UserOff.On &&
              page0Rows.Where(r => r != page0UserOff).All(r => r.On),
            "撤销后再点 [101] 仍可按原快照恢复");
        DoReset();
        Check(!draft.Changes.Any() && bulkPaused.Count == 0, "放弃修改后草稿与挂起快照同步复位");
        // 校验平常模式主界面模块总开关保持停用/启用模块（Enabled）并明确标注停用模块，救援模式才写模块功能停用掩码
        navIndex = 0;
        Refresh();
        UpdateLayout();
        string normalHomeText = string.Concat(AllTexts(StageContent));
        Check(normalHomeText.Contains("关闭将停用整个模块") && !normalHomeText.Contains("不停用模块"),
            "平常模式主界面明确标注关闭将停用整个模块");
        Check(FindHomeSubButton("mod-feat-on:240Hz") != null && FindHomeSubButton("mod-feat-off:240Hz") != null &&
              FindHomeSubButton("mod-feat-on:SR_Tweaks") != null && FindHomeSubButton("mod-feat-off:SR_Tweaks") != null &&
              FindHomeSubButton("mod-feat-on:SR_Coop") != null && FindHomeSubButton("mod-feat-off:SR_Coop") != null,
            "平常模式主界面三个模块下一行均提供开启/关闭全部模块功能选项");
        Check(modTweaks, "平常模式 SR_Tweaks 初始 Enabled=1");
        ToggleModule(11);
        Check(!modTweaks && draft.Changes.Single().F.Key == "Enabled", "平常模式主界面 [11] 停用 SR_Tweaks 模块（修改 Enabled）");
        ToggleModule(11);
        Check(modTweaks && !draft.Changes.Any(), "平常模式主界面 [11] 再次点击恢复启用 SR_Tweaks 模块");
        DoReset();
        // 校验救援模式下左栏大类开关写掩码、主界面模块开关写模块掩码（不改 Enabled）、折叠子项开关禁用且显示子项改动
        OpenRedModal();
        ApplyRedConfirm();
        UpdateLayout();
        ToggleModule(11);
        UpdateLayout();
        Check(IsModuleDisabledInRescue("SR_Tweaks") && modTweaks, "救援态主界面 [11] 关闭模块全部功能且不停用模块本身");
        ToggleModule(11);
        UpdateLayout();
        Check(!IsModuleDisabledInRescue("SR_Tweaks"), "救援态主界面 [11] 再次点击恢复模块功能");
        var rescueCat0Sw = RowButtons(NavList).Single(b => Equals(b.Tag, "cat-sw:0"));
        Check(rescueCat0Sw.IsEnabled && (string)rescueCat0Sw.Content == "[开]", "救援态左栏 [101] 大类开关可用");
        rescueCat0Sw.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        Check(IsCategoryDisabledInRescue(0), "救援态点左栏 [101] 写入大类停用掩码");
        var rescueChildSw = RowButtons(NavList).Single(b => Equals(b.Tag, $"row-sw:{firstPage0Branch.Id}"));
        var rescueChildChanged = NavList.Children.OfType<StackPanel>()
            .SelectMany(sp => sp.Children.OfType<StackPanel>())
            .SelectMany(l => l.Children.OfType<StackPanel>())
            .SelectMany(w => w.Children.OfType<TextBlock>())
            .FirstOrDefault(tb => Equals(tb.Tag, $"row-changed:{firstPage0Branch.Id}"));
        Check(rescueChildSw.IsEnabled && rescueChildChanged != null && rescueChildChanged.Text.Contains("改动 1"),
            "救援态折叠子项开关保持可用以修改个人 INI，且副行显示子项改动");
        var rescueAllSw = RowButtons(NavList).Single(b => Equals(b.Tag, "cat-sw:-1"));
        Check((string)rescueAllSw.Content == "[复]", "救援态有临时停用时 [100] 显示 [复]");
        rescueAllSw.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        Check(ActiveDisableMask == 0u, "点击 [100] [复] 一键清空全部临时停用");
        OpenRedModal();
        ApplyRedConfirm();
        UpdateLayout();
        openCategories.Clear();
        // 校验中栏跨页多选 (3B) 与一步批量关闭/撤销
        navIndex = 2; // [101]
        Refresh();
        UpdateLayout();
        var rPage0 = rows.First(r => r.Page == 0 && r.On);
        RowButtons(StageContent).Single(b => Equals(b.Tag, $"sel:{rPage0.Id}")).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        navIndex = 3; // [102]
        Refresh();
        UpdateLayout();
        var rPage1 = rows.First(r => r.Page == 1 && r.On);
        RowButtons(StageContent).Single(b => Equals(b.Tag, $"sel:{rPage1.Id}")).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        Check(BatchBarHost.IsVisible && BatchBar.Children.OfType<TextBlock>().Any(t => t.Text.Contains("含其他分类 1 组")),
            "3B: 跨页保留多选并提示其他分类数量");
        RowButtons(BatchBar).Single(b => Equals(b.Tag, "batch-off")).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        Check(!rPage0.On && !rPage1.On, "中栏批量关闭跨页所选功能组");
        DoUndo();
        Check(rPage0.On && rPage1.On && !draft.Changes.Any(), "中栏批量开关支持一步撤销");
        selectedRowIds.Clear();
        navIndex = 0;
        Refresh();
        // 校验鼠标点开上栏 [666] 再点返回后，上栏 [666] 不残留焦点选中框
        RescueSwitch.Focus();
        rescueOpenedByMouse = true;
        RescueSwitch.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        Check(RedOverlay.IsVisible && RedConfirmBtn.Content.ToString()!.Contains("░▒▓") && !string.IsNullOrWhiteSpace(RedKaomoji.Text), "救援弹窗装饰与颜文字");
        rescueClosedByMouse = true;
        RedCancelBtn.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        Check(!RedOverlay.IsVisible && !RescueSwitch.IsKeyboardFocused, "鼠标返回后上栏 666 不残留选中框");
        OpenRedModal();
        var target=RescueLinks.Children.OfType<Button>().Single(b=>b.Content.ToString()!.Contains("[110]"));
        target.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        Check(!RedOverlay.IsVisible && navIndex==RecorderNavIndex, "直达黑匣子");
        CmdInput.Text="000";
        RunCommand();
        try {
            PluginTools.Health("",null,cancel:new CancellationToken(true));
            throw new InvalidOperationException("体检忽略取消");
        } catch(OperationCanceledException) {}
    }
}
