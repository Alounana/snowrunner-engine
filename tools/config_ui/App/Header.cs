using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Media;

public partial class EraWindow
{
    enum TerminalPage { Config, Settings, Monitor }

    TerminalPage CurrentTerminalPage => SettingsPanel.Visibility == Visibility.Visible ? TerminalPage.Settings
        : Monitoring ? TerminalPage.Monitor
        : TerminalPage.Config;

    void InitTerminalNav()
    {
        TerminalTitleBtn.Click += (_, _) => {
            if (settingsBusy || ActiveScope != null) return;
            DismissInlineEditor(commit: true, refresh: false);
            if (TerminalNavOverlay.IsVisible) CloseTerminalNav();
            else OpenTerminalNav();
        };
        TerminalNavOverlay.MouseLeftButtonDown += (_, e) => {
            if (ReferenceEquals(e.OriginalSource, TerminalNavOverlay)) CloseTerminalNav();
        };
    }

    void OpenTerminalNav()
    {
        RenderTerminalNav();
        TerminalNavOverlay.Visibility = Visibility.Visible;
        TerminalTitleCaret.Text = " ▴";
    }

    void CloseTerminalNav()
    {
        if (TerminalNavOverlay.Visibility != Visibility.Visible) return;
        TerminalNavOverlay.Visibility = Visibility.Collapsed;
        TerminalTitleCaret.Text = " ▾";
    }

    void SwitchTerminalPage(TerminalPage target)
    {
        CloseTerminalNav();
        if (settingsBusy || ActiveScope != null) return;
        var current = CurrentTerminalPage;
        if (target == current) return;
        if (target == TerminalPage.Config)
        {
            if (current == TerminalPage.Settings) ToggleSettings();
            else if (current == TerminalPage.Monitor) SetMonitorPage(false);
        }
        else if (target == TerminalPage.Settings)
        {
            if (current == TerminalPage.Monitor) SetMonitorPage(false);
            if (SettingsPanel.Visibility != Visibility.Visible) ToggleSettings();
        }
        else if (target == TerminalPage.Monitor)
        {
            if (current == TerminalPage.Settings) ToggleSettings();
            if (!Monitoring) SetMonitorPage(true);
        }
    }

    void RenderTerminalNav()
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool tokyo = DetailTokyoFrame;
        TerminalNavCard.Background = Ink(sb ? "#121418" : ov ? "#180606" : tokyo ? "#111726" : "#090909");
        TerminalNavCard.BorderBrush = Ink(sb ? "#545A66" : ov ? "#8E2C2C" : tokyo ? "#3B4C73" : "#585028");
        TerminalNavHead.Background = Ink(sb ? "#1A1D22" : ov ? "#2A0A0A" : tokyo ? "#182136" : "#121008");
        TerminalNavTopTitle.Foreground = Ink(sb ? "#D0D4DC" : ov ? "#FF8888" : tokyo ? "#7DCFFF" : CGold);
        TerminalNavTopTag.Foreground = Ink(sb ? "#8E949E" : ov ? "#C48888" : tokyo ? "#8FA0CC" : "#8E8E8E");

        TerminalNavItems.Children.Clear();
        var current = CurrentTerminalPage;
        (TerminalPage Page, string Title, string Sub, bool Disabled)[] entries =
        [
            (TerminalPage.Config, EditingCopy ? T("SNOWRUNNER 配置副本") : T("SNOWRUNNER 配置终端"), T("主界面 · 简洁/详细参数 · 快捷指令"), false),
            (TerminalPage.Settings, T("SNOWRUNNER 设置终端"), T("插件安装与卸载 · 导入备份 · 日志打包"), false),
            (TerminalPage.Monitor, T("SNOWRUNNER 运行监测"), EditingCopy ? T("副本模式 · 查看监测视图（未绑定真实游戏进程）") : T("MAGI 三核仪 · 实时记录 · 异常现场"), false)
        ];

        string activeBg = sb ? "#22262E" : ov ? "#361010" : tokyo ? "#1B2945" : "#221D0E";
        string activeFg = sb ? "#E6EAF0" : ov ? CGold : tokyo ? "#FAD975" : CGold;
        string itemFg = sb ? "#B8BEC8" : ov ? "#E8C6C6" : tokyo ? "#D8E2FF" : "#DCDCDC";
        string subFg = sb ? "#7E8490" : ov ? "#B48080" : tokyo ? "#7989B0" : "#808080";

        foreach (var (page, title, sub, disabled) in entries)
        {
            bool active = page == current;
            var body = new StackPanel();
            var head = new DockPanel();
            var tag = Txt(active ? T("⟦ 当前 ⟧") : (disabled ? T("⟦ 暂停 ⟧") : "▸"),
                active ? (sb ? "#D4D8E0" : ov ? "#FF8888" : tokyo ? "#73E2B8" : CGreen)
                    : (disabled ? "#6E7480" : subFg), 11.5, active);
            DockPanel.SetDock(tag, Dock.Right);
            head.Children.Add(tag);
            head.Children.Add(Txt((active ? "● " : "○ ") + title, disabled ? "#6E7480" : (active ? activeFg : itemFg), 13.5, active));
            body.Children.Add(head);
            var note = Txt("   " + sub, subFg, 11.5);
            note.Margin = new Thickness(0, 2, 0, 0);
            body.Children.Add(note);

            var btn = new Button
            {
                Style = (Style)Resources["EraPanelBtn"],
                Content = body,
                Tag = page,
                HorizontalContentAlignment = HorizontalAlignment.Stretch,
                Background = Ink(active ? activeBg : "Transparent"),
                Padding = new Thickness(8, 6, 8, 6),
                Margin = new Thickness(0, 2, 0, 2),
                IsEnabled = !disabled
            };
            btn.Click += (_, _) => SwitchTerminalPage(page);
            TerminalNavItems.Children.Add(btn);
        }
    }

    void UpdateHeaderAndNav(bool searching)
    {
        ApplyTheme();
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool geek = DetailGeekTheme;
        string navText = sb ? "#8A8E96" : (geek ? "#C4D0F2" : CText);
        string navActive = sb ? "#C8CCD4" : (geek ? "#FAD975" : CGold);
        int activeMods = sb ? 0 : (ov ? 3 : (modHz240 ? 1 : 0) + (modTweaks ? 1 : 0) + (modCoop ? 1 : 0));
        int changes = CountTotalChanges();
        PopOdometer(HeaderMods, $"{activeMods}/3", sb ? "#828890" : (ov ? CRed : (activeMods == 3 ? (geek ? "#73E2B8" : "#88C888") : (geek ? "#FAB387" : COrange))));
        PopOdometer(HeaderChanges, changes.ToString(), sb ? "#828890" : (changes > 0 ? (geek ? "#FAD975" : CGold) : (geek ? "#E6EEFF" : "#E8E8E8")));
        OverrideBanner.Visibility = sb || ov ? Visibility.Visible : Visibility.Collapsed;
        SyncExternalChangeBanner();
        FilterRow.Visibility = navIndex > 0 && (navIndex < RecorderNavIndex || searching) ? Visibility.Visible : Visibility.Collapsed;

        // 左栏主控
        MainNavList.Children.Clear();
        bool onHome = navIndex == 0;
        var homeBtn = MakeNavBtn(T("[000] 主界面"), onHome ? navActive : navText, () => {
            navIndex = 0; ClearCommonFilters(); ListScroll.ScrollToTop(); ClearCmd();
            LogOp(T("切页"), T("进入 [000] 主界面（系统状态 · 总开关 · 黑匣子 · 紧急救援）"), CBlue);
        }, onHome, isLast: true,
            T("[000] 主界面"), T("系统总览与快捷入口"),
            T("查看三个模块的实时状态、切换模块总开关、触发黑匣子抓拍以及管理 [666] 紧急救援。"),
            sb ? T("未识别到插件：当前仅可浏览，请前往右上角「设置终端」安装插件或选择游戏目录。") : null);
        MainNavList.Children.Add(homeBtn);

        // 左栏配置终端
        NavList.Children.Clear();
        cautiousNavBtn = null;
        if (ov)
        {
            bool cautiousOn = CautiousActive;
            var cautiousBtn = new Button
            {
                FontFamily = FontFamily,
                FontSize = 13,
                Style = (Style)Resources["NavBtnCautious"],
                Content = T("保守功能配置"),
                Tag = cautiousSwitching ? T("[切]") : (cautiousOn ? T("[开]") : T("[关]")),
                Padding = new Thickness(0, 2, 0, 2),
                Margin = new Thickness(0, 1, 0, 1),
                IsEnabled = !cautiousSwitching,
                ToolTip = cautiousOn
                    ? T("当前开启保守救援（仅保留基础物理与常用辅助）；点击关闭并切回标准救援，当场生效且不改动个人配置")
                    : T("当前为标准救援；点击开启保守救援（进一步停用高阶驾驶与悬挂辅助），当场生效且不改动个人配置")
            };
            AutomationProperties.SetItemStatus(cautiousBtn, cautiousOn ? "已选" : "");
            AutomationProperties.SetName(cautiousBtn, cautiousOn ? T("保守功能配置 开启") : T("保守功能配置 关闭"));
            void DescribeCautious() => SetInfo(
                T("保守功能配置 · ") + (cautiousSwitching ? T("切换中") : (cautiousOn ? T("开启") : T("关闭"))),
                EditingCopy ? T("救援模式专属开关 · 仅作用于当前副本") : T("救援模式专属开关 · 当场生效"),
                PluginTools.CautiousPreview,
                cautiousOn
                    ? T("点击即可关闭保守救援并切回标准救援，当场生效，不会改动你的个人配置或未保存草稿。")
                    : T("点击即可开启保守救援，当场生效，不会改动你的个人配置或未保存草稿，结束救援后恢复原配置。"));
            cautiousBtn.MouseEnter += (_, _) => DescribeCautious();
            cautiousBtn.GotKeyboardFocus += (_, _) => DescribeCautious();
            cautiousBtn.Click += (_, _) => { if (CanInvoke(cautiousBtn)) ToggleCautiousFromSidebar(); };
            cautiousNavBtn = cautiousBtn;
            NavList.Children.Add(cautiousBtn);
        }
        for (int i = 0; i < configPageNames.Length; i++)
        {
            int targetNav = i + 1;
            int id = 100 + i;
            int page = i - 1;
            bool active = selectedGroup == null && navIndex == targetNav;
            int cnt = i == 0 ? rows.Count : rows.Count(x => x.Page == page);
            int changedCnt = sb ? 0 : (ov
                ? rows.Where(r => i == 0 || r.Page == page).Sum(r => r.Values.Count(v => ForcedOff(v.F)))
                : rows.Where(r => i == 0 || r.Page == page).Sum(r => r.Values.Count(v => v.Changed)));
            string badge = changedCnt > 0 ? T(" · 改动 {0}", changedCnt) : "";
            var btn = MakeNavBtn($"[{id}] {configPageNames[i]}", active ? navActive : navText, () => {
                selectedGroup = null;
                navIndex = targetNav; ClearCommonFilters(); ListScroll.ScrollToTop(); ClearCmd();
                LogOp(T("切页"), T("进入 [{0}] {1}", id, configPageNames[targetNav - 1]), CBlue);
            }, active, isLast: false,
                $"[{id}] {configPageNames[i]}", T("配置分类 · 共 {0} 组设置{1}", cnt, badge),
                page == ModulePage
                    ? T("浏览并逐项调整「{0}」中的模块总开关、日志、热重载与快捷键（不参与批量开关）。", configPageNames[i])
                    : T("浏览并调整「{0}」相关开关与档位；右侧按钮可直接开关整类（支持在底栏搜索筛选）。", configPageNames[i]),
                sb ? T("未识别到插件：当前仅可浏览，暂不可修改，请到设置终端操作。") : (ov ? T("救援模式：大类开关可临时关闭或恢复整类功能，当场生效，单项编辑已锁定。") : null));
            btn.ToolTip = T("{0} · {1} 组{2}", configPageNames[i], cnt, badge);
            AutomationProperties.SetName(btn, configPageNames[i] + badge);
            AddCategory(btn, page, changedCnt);
        }

        var recorder = MakeNavBtn(T("[110] 黑匣子与日志"), navIndex == RecorderNavIndex ? navActive : navText,
            () => { navIndex = RecorderNavIndex; ClearCommonFilters(); ListScroll.ScrollToTop(); ClearCmd(); },
            navIndex == RecorderNavIndex, isLast: false,
            T("[110] 黑匣子与日志"), T("诊断开关 · 需保存后生效"),
            T("集中调整手动抓拍快捷键、联机诊断探针、异常自动导出、诊断级别与三个模块的日志输出。"),
            sb ? T("未识别到插件：相关开关已锁定，请到设置终端操作。") : (ov ? T("救援模式进行中：相关开关已锁定不可修改。") : null));
        AddCategory(recorder, -2);
        AddCategory(MakeNavBtn(T("[111] 演出设置"), navIndex == EffectsNavIndex ? navActive : (geek ? "#C4D0F2" : CText),
            OpenEffects, navIndex == EffectsNavIndex && !searching, isLast: true,
            T("[111] 演出设置"), T("本机界面偏好 · 自动保存"),
            T("逐项开关终端的扫描线、呼吸灯、解码、打字机、扫屏与抖动等文字演出效果，不影响游戏配置文件。")), -3);

        // 左栏快捷指令
        ActionList.Children.Clear();
        ActionList.Children.Add(MakeNavBtn(StandardRescue.Entry, geek ? "#F38BA8" : "#D87878", OpenRedModal,
            false, isLast: false, T("[666] 紧急救援"), T("打开救援页 · 不写入"),
            ov ? RescueStatus : StandardRescue.Policy));
        ActionList.Children.Add(MakeNavBtn(T("[900] 查看改动{0}", (sb ? " ○" : $" ({changes})")), sb ? "#787C84" : (changes > 0 ? (geek ? "#FAD975" : CGold) : (geek ? "#6777A3" : "#787878")), OpenDiff,
            false, isLast: false,
            T("[900] 查看改动"), sb ? T("未识别 · 不可用") : (Live ? T("待保存差异 · {0} 项", changes) : T("预览改动 · {0} 项", changes)),
            sb ? T("当前未识别到插件，请先前往右上角「设置终端」安装插件或指定游戏目录。")
                : (Live ? T("集中核对尚未写入当前 INI 的全部修改项，确认无误后再按 [903] 保存。")
                    : T("汇总当前界面内的全部预览改动（仅内存演示，不会写入游戏目录）。"))));
        var undoBtn = MakeNavBtn(T("[901] 撤销一步{0}", (sb ? " ○" : (ov ? " ▣" : ""))), sb ? "#787C84" : (ov ? "#B07070" : (draft.CanUndo ? navText : (geek ? "#46537A" : "#5C5C5C"))), DoUndo,
            false, isLast: false,
            T("[901] 撤销一步"), T("快捷键 Ctrl+Z"),
            T("退回最近一次开关或数值改动；使用 [904] 恢复默认后也可整组一步撤回。"),
            sb ? T("未识别到插件，当前不可修改。") : (ov ? T("覆盖锁定中，解除覆盖后可继续撤销。") : null));
        undoBtn.IsEnabled = ConfigLocked || draft.CanUndo;
        ActionList.Children.Add(undoBtn);
        var resetBtn = MakeNavBtn(T("[902] 放弃修改{0}", (sb ? " ○" : (ov ? " ▣" : ""))), sb ? "#787C84" : (ov ? "#B07070" : (changes > 0 ? (geek ? "#FAB387" : COrange) : (geek ? "#46537A" : "#5C5C5C"))), DoReset,
            false, isLast: false,
            T("[902] 放弃修改"), T("还原到打开时的状态"),
            T("撤销全部尚未保存的改动，恢复为刚打开配置时的数值，不会改写磁盘文件。"),
            sb ? T("未识别到插件，当前不可修改。") : (ov ? T("覆盖锁定中，解除覆盖后可操作。") : null));
        resetBtn.IsEnabled = ConfigLocked || changes > 0 || draft.CanUndo;
        ActionList.Children.Add(resetBtn);
        ActionList.Children.Add(MakeNavBtn(T("[904] 恢复默认配置{0}", (sb ? " ○" : (ov ? " ▣" : ""))), sb ? "#787C84" : (ov ? "#B07070" : (geek ? "#FAB387" : CGold)),
            DoDefaults, false, false,
            T("[904] 恢复默认配置"), T("重置三个模块的可编辑项"),
            T("将所有可编辑的模块开关、日志与参数恢复为插件推荐默认值。按 [901] 可整组撤销，按 [903] 才真正写入当前 INI。"),
            sb ? T("未识别到插件，当前不可修改。") : (ov ? T("覆盖锁定中，解除覆盖后可操作。") : null)));
        if (Live) ActionList.Children.Add(MakeNavBtn(T("[903] 保存配置"), geek ? "#73E2B8" : CGreen, SaveLive, false, false,
            T("[903] 保存配置"), T("自动备份并写入") + Destination,
            T("先自动备份原文件（保留最近 5 组），再把当前修改写入当前目录中的 INI 文件。"),
            EditingCopy ? T("仅作用于副本 {0}，不影响真实游戏。", copy!.Root)
                : ov ? T("[666] 救援模式进行中：仅写入个人 INI，解除救援后生效。")
                : LiveReloadFeedback.AnyHotReloadDisabled(draft) ? T("部分模块已关闭自动热重载：保存后需点 [25] 立即重载配置或重启游戏生效。")
                : T("开启自动热重载时支持运行中自动生效（仅历史日志轮转参数需重启游戏生效）。")));
        ActionList.Children.Add(MakeNavBtn(T("[999] 退出"), geek ? "#8FA0CC" : "#7E7E7E", Close, false, isLast: true,
            T("[999] 退出配置终端"), T("关闭当前窗口"),
            Live ? T("关闭配置工具；如果还有尚未保存的修改，退出前会弹出确认提醒。")
                : T("关闭配置工具（预览改动仅存于内存，退出后自动清空）。")));
    }
}
