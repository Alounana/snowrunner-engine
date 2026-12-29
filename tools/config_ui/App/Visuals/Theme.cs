using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Media;

public partial class EraWindow
{
    const string CText = "#C0C0C0";
    const string CGold = "#FFD700";
    const string CGoldDim = "#B89030";
    const string CGoldBg = "#2A2410";
    const string CGreen = "#70C070";
    const string CBlue = "#8090E0";
    const string COrange = "#FFA500";
    const string CRed = "#FF5555";
    const string CGray = "#707070";
    const string CDarkGray = "#4E4E4E";

    static string DetectActiveFont()
    {
        var names = Fonts.SystemFontFamilies.SelectMany(f => f.FamilyNames.Values).ToHashSet(StringComparer.OrdinalIgnoreCase);
        if (names.Contains("Sarasa Mono SC") || names.Contains("等距更纱黑体 SC")) return "Sarasa Mono SC";
        if (names.Contains("SimHei") || names.Contains(T("黑体"))) return T("SimHei（未装更纱）");
        if (names.Contains("NSimSun") || names.Contains(T("新宋体"))) return "NSimSun";
        return T("默认等宽");
    }

    void FitColumns()
    {
        double width = ActualWidth / scale;
        bool compact = width < 1080;
        DockPanel.SetDock(HeaderControls, width < 900 ? Dock.Bottom : Dock.Right);
        NavColumn.Width = new GridLength(L10n.IsChinese ? 286 : 348);
        InfoColumn.Width = new GridLength(compact ? 0 : (L10n.IsChinese ? 304 : 286));
        InfoRailCol.Width = compact ? new GridLength(0) : GridLength.Auto;
        SettingsLeftCol.Width = new GridLength(L10n.IsChinese ? 284 : 428);
        Diagnosis.Width = L10n.IsChinese ? 232 : 268;
        RecentResult.Visibility = compact ? Visibility.Visible : Visibility.Collapsed;
        SideInfo.Visibility = compact ? Visibility.Collapsed : Visibility.Visible;
        RailInnerR.Visibility = compact ? Visibility.Collapsed : Visibility.Visible;
        SyncHeaderLayout();
    }

    void SetScale(double next)
    {
        scale = Math.Clamp(Math.Round(next, 2), 0.8, 1.4);
        UiScale.ScaleX = UiScale.ScaleY = scale;
        FitColumns();
        ScaleText.Text = $"{(int)Math.Round(scale * 100)}%";
    }

    void ApplyTheme()
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool inSettings = SettingsPanel.Visibility == Visibility.Visible;
        bool geek = detailed && !inSettings && !sb && !ov;
        bool tokyoFrame = DetailTokyoFrame;
        string bg = sb ? "#0D0E10" : (ov ? "#120303" : (detailed ? "#0D111C" : "#000000"));
        Background = Ink(bg);
        OuterFrame.Background = Ink(bg);
        OuterFrame.BorderBrush = Ink(sb ? "#4A4E56" : (ov ? "#6E2828" : (tokyoFrame ? "#27324F" : "#333333")));
        HeaderBar.Background = Ink(bg);
        RescueLineBar.Background = Ink(bg);
        UpdateRescueLine();
        FooterBar.Background = Ink(bg);
        MonitorFooterBar.Background = Ink(bg);
        MonitorPrompt.Foreground = Ink(sb ? "#8A909C" : (ov ? "#FF7878" : (geek ? "#7DCFFF" : CGold)));
        MonitorFooterTip.Foreground = Ink(sb ? "#828894" : (ov ? "#B07676" : (geek ? "#7989B0" : "#808B89")));
        MonitorBack.Foreground = Ink(sb ? "#B4BAC4" : (ov ? "#FFD700" : (geek ? "#7AA2F7" : "#81C7FF")));
        MonitorModeBanner.Visibility = Monitoring && (sb || ov) ? Visibility.Visible : Visibility.Collapsed;
        if (sb)
        {
            MonitorModeBanner.Background = Ink("#1A1D22");
            MonitorModeBanner.BorderBrush = Ink("#545A66");
            MonitorBannerLead.Text = T("○ 未识别插件  ");
            MonitorBannerLead.Foreground = Ink("#D4D8E0");
            MonitorBannerBtn.Content = T("⟦ ▸ 进入设置终端 ⟧");
            MonitorBannerBtn.Background = Ink("#3A2E0A");
            MonitorBannerBtn.Foreground = Ink("#FFE66D");
            MonitorBannerText.Foreground = Ink("#C4C8D0");
            MonitorBannerText.Text = T("未检测到配套插件（{0}），运行监测已暂停；请前往设置终端安装插件或指定游戏目录。", pluginMissingReason);
        }
        else if (ov)
        {
            MonitorModeBanner.Background = Ink("#320A0A");
            MonitorModeBanner.BorderBrush = Ink("#8E2C2C");
            MonitorBannerLead.Text = T("▲ 紧急救援  ");
            MonitorBannerLead.Foreground = Ink(CGold);
            MonitorBannerBtn.Content = T("⟦ 666 救援 ⟧");
            MonitorBannerBtn.Background = Ink("#521414");
            MonitorBannerBtn.Foreground = Ink(CGold);
            MonitorBannerText.Foreground = Ink("#F59898");
            MonitorBannerText.Text = RescueStatus;
        }
        SettingsModeBanner.Visibility = inSettings && !EditingCopy && (sb || ov) ? Visibility.Visible : Visibility.Collapsed;
        if (sb)
        {
            bool previewing = pluginDetected && previewStandby;
            SettingsModeBanner.Background = Ink("#1A1D22");
            SettingsModeBanner.BorderBrush = Ink("#545A66");
            SettingsBannerLead.Text = previewing ? T("○ 未识别预览  ") : T("○ 未识别插件  ");
            SettingsBannerLead.Foreground = Ink("#D4D8E0");
            SettingsBannerBtn.Content = previewing ? T("⟦ ▸ 恢复正常态 ⟧") : T("⟦ ▸ 选择目录 ⟧");
            SettingsBannerBtn.Background = Ink(previewing ? "#183222" : "#3A2E0A");
            SettingsBannerBtn.Foreground = Ink(previewing ? "#88DC98" : "#FFE66D");
            SettingsBannerText.Foreground = Ink("#C4C8D0");
            SettingsBannerText.Text = previewing
                ? T("当前正预览未识别待启动态：所有设置终端操作仍按实机目录可用，可随时恢复正常态。")
                : T("未检测到配套插件（{0}）：可点右侧「选择目录」定位游戏或左侧「安装插件」，也可在底栏预览前端。", pluginMissingReason);
        }
        else if (ov)
        {
            SettingsModeBanner.Background = Ink("#320A0A");
            SettingsModeBanner.BorderBrush = Ink("#8E2C2C");
            SettingsBannerLead.Text = T("▲ 紧急救援  ");
            SettingsBannerLead.Foreground = Ink(CGold);
            SettingsBannerBtn.Content = T("⟦ 666 救援 ⟧");
            SettingsBannerBtn.Background = Ink("#521414");
            SettingsBannerBtn.Foreground = Ink(CGold);
            SettingsBannerText.Foreground = Ink("#F59898");
            SettingsBannerText.Text = T("救援模式进行中：可更新兼容程序，已拦截全新安装、卸载与配置导入/恢复；导出、备份、诊断与打包日志仍可使用（原 3 份 INI 未被改写）。");
        }
        LeftSidebar.Background = Ink(bg);
        SideInfo.Background = Ink(bg);
        StageHost.Background = Ink(bg);
        FilterRow.Background = Ink(bg);
        BootTicker.Background = Ink(sb ? "#161920" : (ov ? "#220A0A" : (geek ? "#131929" : "#100F08")));
        BootTicker.BorderBrush = Ink(sb ? "#444852" : (ov ? "#5C1C1C" : (geek ? "#27324F" : "#3A3214")));
        BootTickerText.Foreground = Ink(sb ? "#B8BEC8" : (ov ? "#F0B0A0" : (geek ? "#7DCFFF" : "#D8C068")));
        BootSkipBtn.Foreground = Ink(sb ? "#8E949E" : (ov ? "#C88888" : (geek ? "#8FA0CC" : "#9A8848")));
        CmdEchoHost.Background = Ink(sb ? "#17191E" : (ov ? "#240808" : (geek ? "#131929" : "#0E0E0E")));
        CmdEchoHost.BorderBrush = Ink(sb ? "#444852" : (ov ? "#5C1C1C" : (geek ? "#27324F" : "#262626")));
        SyncExternalChangeBanner();
        RefreshOpLogTheme();
        RailInnerL.Foreground = RailInnerR.Foreground = Ink(sb ? "#2C2F35" : (ov ? "#521A1A" : (geek ? "#27324F" : "#303030")));
        TerminalTitle.Foreground = Ink(sb ? "#A4A8B0" : (tokyoFrame ? "#7DCFFF" : CGold));
        TerminalTitleCaret.Foreground = Ink(sb ? "#8A909C" : (ov ? "#D88080" : (tokyoFrame ? "#7AA2F7" : "#A89040")));
        if (TerminalNavOverlay.IsVisible) RenderTerminalNav();
        if (EvidenceOverlay.IsVisible) ApplyEvidenceTheme();
        if (DiffOverlay.IsVisible) ApplyDiffTheme();
        if (RedOverlay.IsVisible) SetRescueTheme();
        if (DialogOverlay.IsVisible) RefreshDialogTheme();
        HeaderSep1.Foreground = Ink(tokyoFrame ? "#27324F" : "#444444");
        SubHeaderSep.Foreground = Ink(tokyoFrame ? "#27324F" : "#3A3A3A");
        TheaterBtn.Foreground = Ink(tokyoFrame ? "#CBA6F7" : "#B89030");
        if (ViewModeSwitch != null)
            ViewModeSwitch.Foreground = Ink(sb ? "#9CA2AC" : ov ? "#E8A088" : tokyoFrame ? "#7DCFFF" : "#80C8E0");

        // 方案 2 · 东京晴夜（Tokyo Breeze）：去掉对不齐的 ▸ 小箭头，统一用等宽 ┏━ 与 6 色柔亮生态
        static void SetDualHeader(TextBlock tb, bool on, string plainText, string plainCol, string lead, string title, string sub, string tail)
        {
            tb.Inlines.Clear();
            if (!on)
            {
                tb.Inlines.Add(new Run(plainText) { Foreground = Ink(plainCol) });
                return;
            }
            tb.Inlines.Add(new Run(lead) { Foreground = Ink("#FAB387") });
            tb.Inlines.Add(new Run(title) { Foreground = Ink("#7AA2F7") });
            tb.Inlines.Add(new Run(sub) { Foreground = Ink("#CBA6F7") });
            tb.Inlines.Add(new Run(tail) { Foreground = Ink("#27324F") });
        }

        SetDualHeader(NavHdrMain, geek, T("┏━ ◈ 主控 ━━━━━━━━━━"), "#7A7A7A", "┏━ ", T("主控"), " · CTRL ", "━━━━━━━━");
        SetDualHeader(NavHdrCfg, geek, T("┏━ ◈ 配置终端 ━━━━━━"), "#7A7A7A", "┏━ ", T("参数目录"), " · TREE ", "━━━━");
        SetDualHeader(NavHdrAct, geek, T("┏━ ◈ 快捷指令 ━━━━━━"), "#7A7A7A", "┏━ ", T("快捷指令"), " · OPS ", "━━━━━");
        NavFootRule.Foreground = Ink(geek ? "#25304A" : "#2A2A2A");
        FontInfo.Foreground = Ink(geek ? "#6777A3" : "#787878");

        // 筛选条与统计徽标
        FilterRailL.Foreground = FilterRailR.Foreground = Ink(geek ? "#3B4C73" : "#555555");
        SummaryBadge.Foreground = Ink(geek ? "#CBA6F7" : "#7A7A7A");
        FilterRuleText.Foreground = Ink(geek ? "#25304A" : "#262626");

        // 右栏检视器与操作记录
        SetDualHeader(InfoHeaderTitle, geek, T("┏━ ◇ 当前焦点 ◇ ━━━━━━━━"), "#8E8E8E", "┏━ ", T("当前焦点"), " · INSPECT ", "━━");
        SetDualHeader(LogHeaderTitle, geek, T("┏━ ◇ 操作记录 ◇ ━━━━━━"), "#8E8E8E", ">>— ", L10n.IsChinese ? T("操作记录") : "LOG", L10n.IsChinese ? " · LOG " : " ", "━━━━");
        InfoTitle.Foreground = Ink(geek ? "#FAD975" : CGold);
        InfoMeta.Foreground = Ink(geek ? "#CBA6F7" : "#8098E0");
        InfoBody.Foreground = Ink(geek ? "#C4D0F2" : "#C4C4C4");
        InfoDivider.Foreground = Ink(geek ? "#25304A" : "#2A2A2A");
        SideMidRule.Foreground = Ink(geek ? "#25304A" : "#2A2A2A");
        LogClearBtn.Foreground = Ink(geek ? "#8FA0CC" : "#848484");

        // 底栏命令行
        CmdPromptText.Foreground = Ink(geek ? "#7DCFFF" : CGold);
        CmdRun.Foreground = Ink(geek ? "#FAD975" : CGold);
        CmdInput.CaretBrush = Ink(geek ? "#7DCFFF" : CGold);
        CmdInput.Foreground = Ink(geek ? "#E6EEFF" : "#E8E8E8");
        CmdHint.Foreground = Ink(geek ? "#6777A3" : "#5A5A5A");

        // 右下角纯字符水印仅用于待启动态 / 覆盖锁定态，常态详细版保持干净
        OverrideCorners.Visibility = !Monitoring && !inSettings && (sb || ov) ? Visibility.Visible : Visibility.Collapsed;
        if (sb)
        {
            WatermarkFrame.Opacity = 0.34;
            WatermarkFrame.SetValue(TextElement.ForegroundProperty, Ink("#8C929C"));
            WatermarkTitle.Text = "┌─ STANDBY ";
            WatermarkLine1.Text = "PLUGIN MISSING";
            WatermarkLine2.Text = "OPEN SETTINGS";
        }
        else if (ov)
        {
            WatermarkFrame.Opacity = 0.34;
            WatermarkFrame.SetValue(TextElement.ForegroundProperty, Ink("#FF5555"));
            WatermarkTitle.Text = "┌─ OVERRIDE ";
            WatermarkLine1.Text = "DEFAULTS ONLY";
            WatermarkLine2.Text = "USER INI SAFE";
        }

        if (sb)
        {
            OverrideBanner.Background = Ink("#1A1D22");
            OverrideBanner.BorderBrush = Ink("#545A66");
            OverrideBannerLead.Text = T("○ 未识别  ");
            OverrideBannerLead.Foreground = Ink("#D4D8E0");
            BannerRestoreBtn.Content = T("⟦ ▸ 进入设置终端 ⟧");
            BannerRestoreBtn.Background = Ink("#3A2E0A");
            BannerRestoreBtn.Foreground = Ink("#FFE66D");
            OverrideBannerText.Foreground = Ink("#C4C8D0");
            OverrideBannerText.Text = T("※ 未识别到插件（{0}）：配置终端已进入灰色待启动锁定态，选择配置键暂不可操作，请点击右上角「设置终端」安装插件或指定游戏目录  ───  [STANDBY · PLUGIN NOT DETECTED]  ※", pluginMissingReason);
        }
        else if (ov)
        {
            OverrideBanner.Background = Ink("#320A0A");
            OverrideBanner.BorderBrush = Ink("#8E2C2C");
            OverrideBannerLead.Text = T("▲ 覆盖锁定  ");
            OverrideBannerLead.Foreground = Ink(CGold);
            BannerRestoreBtn.Content = T("⟦ 666 救援 ⟧");
            BannerRestoreBtn.Background = Ink("#521414");
            BannerRestoreBtn.Foreground = Ink(CGold);
            OverrideBannerText.Foreground = Ink("#F59898");
            OverrideBannerText.Text = RescueStatus;
        }

        bool allDefault = IsAllDefaultConfig;
        string badgeTarget = EditingCopy ? T("⟦ 独立配置副本 ⟧") : sb ? T("⟦ ○ 未识别 · 待启动 ⟧")
            : ov ? T("⟦ ▲ 覆盖锁 · 强制默认 ⟧")
            : PreviewWithoutPlugin ? T("⟦ 预览 · 未装插件 ⟧")
            : allDefault ? T("⟦ 标准 · 默认配置单 ⟧")
            : T("⟦ 自定义 · 玩家配置单 ⟧");
        if (lastModeBadge != badgeTarget)
        {
            lastModeBadge = badgeTarget;
            ScrambleTo(HeaderModeBadge, badgeTarget, 620);
        }
        HeaderModeBadge.Foreground = Ink(sb ? "#9CA2AC"
            : ov ? "#F07878"
            : PreviewWithoutPlugin ? "#78CECE"
            : allDefault ? "#70C070" : "#68B8F0");
        SyncDynamicControlPalette();
        SyncSettingsChrome();
        UpdateSignalLoop();
        UpdateOverrideVisualLoops();
    }

    void SyncDynamicControlPalette()
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool tokyo = DetailTokyoFrame;

        Resources["EraBtnHoverBg"] = Ink(sb ? "#22262E" : ov ? "#361010" : tokyo ? "#1A2540" : "#242010");
        Resources["EraBtnHoverFg"] = Ink(sb ? "#FFE66D" : ov ? "#FFD780" : tokyo ? "#7DCFFF" : CGold);
        Resources["EraBtnFocusBg"] = Ink(sb ? "#282E38" : ov ? "#421414" : tokyo ? "#213154" : "#2C2510");
        Resources["EraBtnFocusFg"] = Ink(sb ? "#FFF099" : ov ? "#FFE299" : tokyo ? "#E6EEFF" : "#FFE266");
        Resources["EraBtnPressedBg"] = Ink(sb ? "#313844" : ov ? "#541A1A" : tokyo ? "#2A3E6A" : "#3D3212");
        Resources["EraBtnSelectedBg"] = Ink(sb ? "#262B36" : ov ? "#381212" : tokyo ? "#1B2945" : CGoldBg);
        Resources["EraBtnSelectedFg"] = Ink(sb ? "#FFE66D" : ov ? "#FFD780" : tokyo ? "#FAD975" : CGold);
        Resources["EraBtnSelectedBar"] = Ink(sb ? "#FFE66D" : ov ? "#FF8888" : tokyo ? "#7DCFFF" : CGold);
        Resources["EraScrollTrack"] = Ink(sb ? "#16181D" : ov ? "#1C0707" : tokyo ? "#101626" : "#121212");
        Resources["EraScrollThumb"] = Ink(sb ? "#484E5A" : ov ? "#6E2828" : tokyo ? "#314266" : "#464646");
        Resources["EraScrollThumbHover"] = Ink(sb ? "#626A78" : ov ? "#9A3838" : tokyo ? "#4D669C" : "#686868");
        Resources["EraScrollThumbDrag"] = Ink(sb ? "#7C8696" : ov ? "#C84C4C" : tokyo ? "#7AA2F7" : "#8A8A8A");
        Resources["EraCtlBg"] = Ink(sb ? "#16181D" : ov ? "#1D0808" : tokyo ? "#111727" : "#0E0E0E");
        Resources["EraCtlHoverBg"] = Ink(sb ? "#22262E" : ov ? "#2E0E0E" : tokyo ? "#1A243C" : "#1C1A12");
        Resources["EraCtlBorder"] = Ink(sb ? "#545A66" : ov ? "#8E2C2C" : tokyo ? "#3B4C73" : "#5A5236");
        Resources["EraCtlAccent"] = Ink(sb ? "#FFE66D" : ov ? "#FFB878" : tokyo ? "#7DCFFF" : CGold);
        Resources["EraCtlFg"] = Ink(sb ? "#D4D8E0" : ov ? "#F0D8D8" : tokyo ? "#DCE6FF" : "#E6E6E6");
        Resources["EraCtlMutedFg"] = Ink(sb ? "#9096A2" : ov ? "#C48A8A" : tokyo ? "#8FA0CC" : "#9A9A9A");
        Resources["EraCtlPopupBg"] = Ink(sb ? "#121419" : ov ? "#160505" : tokyo ? "#0E1424" : "#0B0A07");
        Resources["EraCtlSelectBg"] = Ink(sb ? "#282D37" : ov ? "#3B1212" : tokyo ? "#1B2945" : CGoldBg);
        Resources["EraCtlDisabledFg"] = Ink(sb ? "#6E7480" : ov ? "#7A5252" : tokyo ? "#5D6B90" : "#666666");
    }
}
