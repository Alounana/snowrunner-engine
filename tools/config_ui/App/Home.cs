using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Media;

public partial class EraWindow
{
    // 主界面与配置页共享同一份草稿
    bool modHz240 => draft.Values[("240Hz", "Enabled")].Current == 1;
    bool modTweaks => draft.Values[("SR_Tweaks", "Enabled")].Current == 1;
    bool modCoop => draft.Values[("SR_Coop", "Enabled")].Current == 1;

    Row[] ModuleFeatureRows(string section) =>
        rows.Where(r => r.Switch.Schema.Section == section && r.Page is >= 0 and < SpecialPage && r.Switch.F.Key != "Enabled").ToArray();

    (int On, int Total, int Editable) ModuleFeatureStats(string section)
    {
        var list = ModuleFeatureRows(section);
        int on = list.Count(r => r.On);
        int editable = list.Count(r => r.Switch.Available && r.Switch.F.CanWrite(0) && r.Switch.F.CanWrite(1));
        return (on, list.Length, editable);
    }

    bool ModuleFeaturesAllOn(string section)
    {
        var list = ModuleFeatureRows(section)
            .Where(r => r.Switch.Available && r.Switch.F.CanWrite(0) && r.Switch.F.CanWrite(1)).ToArray();
        return list.Length > 0 && list.All(r => r.On);
    }

    bool ModuleFeaturesAnyOn(string section) => ModuleFeatureRows(section).Any(r => r.On);

    void ToggleModule(int id, FrameworkElement? anchor = null)
    {
        string section = id switch { 10 => "240Hz", 11 => "SR_Tweaks", _ => "SR_Coop" };
        string label = id switch { 10 => T("[10] 物理模块"), 11 => T("[11] 驾驶与越野"), _ => T("[12] 联机模块") };
        if (StandbyLocked)
        {
            DenyEdit(anchor, label);
            return;
        }
        if (OverrideLocked)
        {
            ToggleDisableMaskAsync(1u << ModuleMaskBit(section), label + T("全部功能"));
            return;
        }
        if (!Flip(draft.Values[(section, "Enabled")])) return;
        bool nowOn = draft.Values[(section, "Enabled")].Current == 1;
        if (section == "SR_Coop" && !nowOn) TriggerSpCascade();
        string detail = section switch
        {
            "240Hz" => nowOn ? T("保存后当场启用物理模块") : T("保存后当场停用物理模块"),
            "SR_Tweaks" => nowOn ? T("保存后当场启用驾驶与越野模块") : T("保存后当场停用驾驶与越野模块"),
            _ => nowOn ? T("保存后当场启用联机模块（监测仍需 CoopDiag=开启）") : T("⚠ 保存后当场停用，连带暂停 2 项地形辅助")
        };
        LogOp(T("模块"), $"{label} ({section} / Enabled) → {(nowOn ? "开启" : "关闭")}",
            nowOn ? CGreen : (section == "SR_Coop" ? CRed : COrange), detail);
        Refresh();
        var swBtn = FindHomeToggleButton(id);
        if (swBtn != null)
        {
            ScrambleTo(swBtn, nowOn ? T("⟦开启⟧") : T("⟦关闭⟧"), 650);
            ShowRowToast(swBtn.Parent as FrameworkElement ?? swBtn,
                nowOn ? T("▸ 开启") : T("▸ 关闭"),
                nowOn ? CGreen : COrange);
        }
        cascadeGate = false;
        cascadeRowIds.Clear();
    }

    Button? FindHomeToggleButton(int id)
    {
        foreach (var g in StageContent.Children.OfType<Grid>())
            foreach (var b in g.Children.OfType<Button>())
                if (b.Tag is int tid && tid == id) return b;
        return null;
    }

    Button? FindHomeSubButton(string tag)
    {
        foreach (var g in StageContent.Children.OfType<Grid>())
            foreach (var b in RowButtons(g))
                if (Equals(b.Tag, tag)) return b;
        return null;
    }

    void SetModuleAllFeatures(int id, string section, string name, bool turnOn, FrameworkElement? anchor = null)
    {
        string label = T("[{0}] {1} 全部功能", id, name);
        if (StandbyLocked)
        {
            DenyEdit(anchor, label);
            return;
        }
        if (OverrideLocked) return;

        var editable = ModuleFeatureRows(section)
            .Select(r => r.Switch)
            .Where(v => v.Available && v.F.CanWrite(0) && v.F.CanWrite(1))
            .ToArray();
        if (editable.Length == 0)
        {
            LogOp(T("只读"), T("{0} 当前没有可编辑的功能开关", label), COrange);
            return;
        }

        if (turnOn)
        {
            var toEnable = editable.Where(v => v.Current != 1m).ToArray();
            if (toEnable.Length == 0)
            {
                string alreadyMsg = T("{0} 已全部开启（{1}/{2} 组）", label, editable.Length, editable.Length);
                LogOp(T("模块功能"), alreadyMsg, CGray);
                ShowCmdEcho(alreadyMsg, CGray);
                return;
            }
            ClearBulkPausedForEdit(toEnable);
            int changed = draft.SetMany(toEnable.Select(v => (v, 1m)));
            if (changed == 0) return;
            string msg = T("{0} → 全部开启（开启 {1} 项常规功能，保留控制项与特殊项）", label, changed);
            LogOp(T("模块功能"), msg, CGreen, T("按 Ctrl+Z / [901] 可一步撤销，按 [903] 保存配置"));
            ShowCmdEcho(msg, CGreen);
            Refresh();
            var btn = FindHomeSubButton($"mod-feat-on:{section}");
            if (btn != null) ShowRowToast(btn, T("▸ 全开 +{0}", changed), CGreen);
            return;
        }

        var onTargets = editable.Where(v => v.Current == 1m).ToArray();
        if (onTargets.Length == 0)
        {
            string alreadyMsg = T("{0} 已全部关闭（0/{1} 组）", label, editable.Length);
            LogOp(T("模块功能"), alreadyMsg, CGray);
            ShowCmdEcho(alreadyMsg, CGray);
            return;
        }
        bool coopDiagWasOn = section == "SR_Coop" && onTargets.Any(v => v.F.Key == "CoopDiag");
        PushBulkPausedHistory();
        int closed = draft.SetMany(onTargets.Select(v => (v, 0m)));
        if (closed > 0)
            foreach (var v in onTargets) bulkPaused.Add(BulkPauseKey(v));
        else
            RollbackLastBulkPausedHistory();
        if (closed == 0) return;
        if (coopDiagWasOn) TriggerSpCascade();
        string offMsg = T("{0} → 全部关闭（关闭 {1} 项常规功能，保留热重载/快捷键/日志与 Enabled）", label, closed);
        LogOp(T("模块功能"), offMsg, section == "SR_Coop" ? CRed : COrange,
            coopDiagWasOn
                ? T("⚠ 已关闭联机监测等全部功能，连带暂停 2 项地形辅助；可点 [恢复原配置] 或按 Ctrl+Z / [901] 一步撤销")
                : T("可点 [恢复原配置] 还原关闭前开启的条目，或按 Ctrl+Z / [901] 一步撤销"));
        ShowCmdEcho(offMsg, section == "SR_Coop" ? CRed : COrange);
        Refresh();
        var offBtn = FindHomeSubButton($"mod-feat-off:{section}");
        if (offBtn != null) ShowRowToast(offBtn, T("▸ 全关 -{0}", closed), COrange);
        cascadeGate = false;
        cascadeRowIds.Clear();
    }

    void RestoreModulePausedFeatures(int id, string section, string name, FrameworkElement? anchor = null)
    {
        string label = T("[{0}] {1} 全部功能", id, name);
        if (StandbyLocked)
        {
            DenyEdit(anchor, label);
            return;
        }
        if (OverrideLocked) return;

        var editable = ModuleFeatureRows(section)
            .Select(r => r.Switch)
            .Where(v => v.Available && v.F.CanWrite(0) && v.F.CanWrite(1))
            .ToArray();
        var paused = editable.Where(v => v.Current == 0m && bulkPaused.Contains(BulkPauseKey(v))).ToArray();
        if (paused.Length == 0) return;

        PushBulkPausedHistory();
        int restored = draft.SetMany(paused.Select(v => (v, 1m)));
        if (restored > 0)
            foreach (var v in paused) bulkPaused.Remove(BulkPauseKey(v));
        else
            RollbackLastBulkPausedHistory();
        if (restored == 0) return;

        string msg = T("{0} → 恢复关闭前配置（开启 {1} 项常规功能，保留控制项）", label, restored);
        LogOp(T("模块功能"), msg, CGreen, T("原本关闭的条目未受影响，按 Ctrl+Z / [901] 可一步撤销"));
        ShowCmdEcho(msg, CGreen);
        Refresh();
        var btn = FindHomeSubButton($"mod-feat-on:{section}");
        if (btn != null) ShowRowToast(btn, T("▸ 恢复 +{0}", restored), CGreen);
    }

    static (string ShortTitle, string FullName, string IniName, string Role, string OffImpact) ModuleProfile(string modKey) => modKey switch
    {
        "240Hz" => (T("240Hz · 物理"), T("物理模块 (240Hz)"), "240Hz.ini",
            T("负责高步频物理核心、动力与极速归一化、悬挂基准、绞盘收绳拉力与水/泥/冰底层物理归一化。"),
            T("关闭后会停用整个物理模块并整体退回原版 60Hz，依赖物理核心的高步频归一化项也会一并停用；随时可重新开启并当场生效。")),
        "SR_Tweaks" => (T("SR_Tweaks · 驾驶"), T("驾驶与越野 (SR_Tweaks)"), "SR_Tweaks.ini",
            T("负责松油减速、自动四驱、油耗、碰撞与进水损伤、越野悬挂动态、拖车与吊臂手感优化。"),
            T("关闭后会跳过全部驾驶与越野手感修正，恢复为游戏原版行为。")),
        _ => (T("SR_Coop · 联机"), T("联机模块 (SR_Coop)"), "SR_Coop.ini",
            T("负责联机同步、网络平滑与只读联机状态监测，同时为地形辅助提供联机保护判定。"),
            T("关闭后会停用联机修正，并连带暂停 2 项地形辅助（冰面离场复原、限制浅车辙）。"))
    };

    Grid BuildStatusCard(string modKey, bool userOn)
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool geek = DetailGeekTheme;
        var enabled = draft.Values[(modKey, "Enabled")];
        bool rescueFeatOff = ov && IsModuleDisabledInRescue(modKey);
        bool readOnly = Live && !enabled.Available;
        bool unsaved = Live && enabled.Available && enabled.Changed;
        bool effOn = !sb && (ov ? !rescueFeatOff : userOn);
        bool forcedOn = ov && !rescueFeatOff && !userOn;

        var (shortTitle, fullName, iniName, role, offImpact) = ModuleProfile(modKey);

        string borderCol, fg, badge, detail, detailCol, focusStatus, focusWarn;
        if (sb)
        {
            borderCol = "#4C5058"; fg = "#9096A0"; badge = T("○ 未识别");
            detail = T("待安装 / 定位"); detailCol = "#7C828C";
            focusStatus = T("当前状态：未识别到配套插件，模块处于待启动锁定态。");
            focusWarn = T("请前往右上角「设置终端」安装插件或指定包含 SnowRunner.exe 的游戏目录。");
        }
        else if (ov)
        {
            if (rescueFeatOff)
            {
                borderCol = "#C87030"; fg = "#FFB860"; badge = T("⊘ 关闭");
                detail = T("功能已关闭"); detailCol = "#F0A848";
                focusStatus = T("当前状态：[666] 救援模式已关闭本模块所有功能（不停用模块本身）。");
                focusWarn = T("你的个人配置未被改动；切换后当场生效。");
            }
            else
            {
                borderCol = forcedOn ? "#C87030" : "#A84444";
                fg = forcedOn ? "#FFB860" : "#F09090";
                badge = forcedOn ? T("▲ 强制开启") : T("▣ 开启");
                detail = forcedOn ? T("原关闭 · 已覆盖") : T("救援默认");
                detailCol = forcedOn ? "#E8A040" : "#A87474";
                focusStatus = forcedOn
                    ? T("当前状态：[666] 按默认开启，个人设置为关闭；下方开关仅控制打开和关闭本模块所有功能（不停用模块本身）。")
                    : T("当前状态：[666] 按插件默认开启；下方开关仅控制打开和关闭本模块所有功能（不停用模块本身）。");
                focusWarn = T("你的个人配置未被改动；结束救援后当场恢复个人设置。");
            }
        }
        else if (!Live)
        {
            borderCol = geek ? (effOn ? "#346080" : "#8A5E4B") : (effOn ? "#3A7852" : "#8A6020");
            fg = geek ? (effOn ? "#73E2B8" : "#FAB387") : (effOn ? "#88D898" : "#FFA500");
            badge = effOn ? T("● 开启") : T("○ 关闭");
            detail = T("仅预览 · 不写盘"); detailCol = geek ? "#7DCFFF" : "#7CA8AE";
            focusStatus = T("当前状态：{0}（仅预览，不写盘）。", (effOn ? T("开启") : T("关闭")));
            focusWarn = effOn ? T("当前为无插件预览模式，调整效果不会保存到磁盘。") : offImpact;
        }
        else if (readOnly)
        {
            borderCol = geek ? "#8E6454" : "#9C6828"; fg = geek ? "#FAB387" : "#FFB050"; badge = T("! 只读受限");
            detail = T("配置异常 · 需核对"); detailCol = geek ? "#FAD975" : "#D89848";
            focusStatus = T("当前状态：{0} 中的 Enabled 键当前只读，暂无法通过工具修改。", iniName);
            focusWarn = T("只读原因：{0}", enabled.Lock ?? "请核对文件是否存在重复键、编码错误或写入权限受限。");
        }
        else if (unsaved)
        {
            borderCol = geek ? (effOn ? "#4B7AC8" : "#9E6C54") : (effOn ? "#589A68" : "#B07428");
            fg = geek ? (effOn ? "#73E2B8" : "#FAB387") : (effOn ? "#9AE8A8" : "#FFB858");
            badge = effOn ? T("● 开启") : T("○ 关闭");
            detail = T("未保存 · 按 [903]"); detailCol = geek ? "#FAD975" : "#E8C868";
            focusStatus = T("当前状态：{0}（存在未保存改动）。", (effOn ? T("开启") : T("关闭")));
            focusWarn = (effOn ? "" : offImpact + "\n") + T("按 [903] 保存后当场生效，按 [901] 可撤销。");
        }
        else
        {
            borderCol = geek ? (effOn ? "#346080" : "#8A5E4B") : (effOn ? "#3A7852" : "#8A6020");
            fg = geek ? (effOn ? "#73E2B8" : "#FAB387") : (effOn ? "#88D898" : "#FFA500");
            badge = effOn ? T("● 开启") : T("○ 关闭");
            detail = T("已同步"); detailCol = geek ? "#7989B0" : "#888888";
            focusStatus = T("当前状态：{0}，与 {1} 一致。", (effOn ? T("开启") : T("关闭")), iniName);
            focusWarn = effOn ? "" : offImpact;
        }

        Brush restBg = geek ? Ink("#111726") : Brushes.Transparent;
        var card = new Grid { Width = L10n.IsChinese ? 206 : 198, Margin = new Thickness(0, 0, 5, 4), Background = restBg };
        card.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        card.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        card.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });

        var top = new DockPanel { ClipToBounds = true };
        var tl = Txt($"╭─ {shortTitle} ", geek ? "#7AA2F7" : borderCol, 12);
        var tr = Txt("╮", borderCol, 12);
        var tm = Txt(new string('─', 40), borderCol, 12);
        DockPanel.SetDock(tl, Dock.Left);
        DockPanel.SetDock(tr, Dock.Right);
        top.Children.Add(tl); top.Children.Add(tr); top.Children.Add(tm);
        Grid.SetRow(top, 0);

        var mid = new DockPanel();
        var ml = Txt("│ ", borderCol, 12);
        var mr = Txt(" │", borderCol, 12);
        var detailTxt = Txt(detail, detailCol, L10n.IsChinese ? 11.5 : 10.5);
        var badgeTxt = Txt(badge, fg, 12, true);
        badgeTxt.Margin = new Thickness(0, 0, 4, 0);
        DockPanel.SetDock(ml, Dock.Left);
        DockPanel.SetDock(mr, Dock.Right);
        DockPanel.SetDock(detailTxt, Dock.Right);
        mid.Children.Add(ml); mid.Children.Add(mr); mid.Children.Add(detailTxt); mid.Children.Add(badgeTxt);
        Grid.SetRow(mid, 1);

        var bot = new DockPanel { ClipToBounds = true };
        var bl = Txt("╰", borderCol, 12);
        var br = Txt("╯", borderCol, 12);
        var bm = Txt(new string('─', 40), borderCol, 12);
        DockPanel.SetDock(bl, Dock.Left);
        DockPanel.SetDock(br, Dock.Right);
        bot.Children.Add(bl); bot.Children.Add(br); bot.Children.Add(bm);
        Grid.SetRow(bot, 2);

        card.Children.Add(top); card.Children.Add(mid); card.Children.Add(bot);
        card.MouseEnter += (_, _) => {
            card.Background = Ink(sb ? "#16181D" : (ov ? "#220A0A" : (geek ? "#1A243C" : "#111311")));
            SetInfo(fullName, $"{iniName} · {badge}（{detail}）", $"{focusStatus}\n\n{role}",
                string.IsNullOrEmpty(focusWarn) ? null : focusWarn);
        };
        card.MouseLeave += (_, _) => card.Background = restBg;
        return card;
    }

    void RenderHomeStage()
    {
        int revIdx = 0;
        void AddRev(UIElement el)
        {
            AnimateReveal(el, revIdx++);
            StageContent.Children.Add(el);
        }

        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool geek = DetailGeekTheme;
        int activeMods = sb ? 0 : (ov ? 3 : (modHz240 ? 1 : 0) + (modTweaks ? 1 : 0) + (modCoop ? 1 : 0));

        if (string.IsNullOrEmpty(pendingLockWave))
        {
            string homeMeta = EditingCopy ? T("副本 · {0}", copy!.Root) : sb ? T("未识别插件 · 待启动")
                : ov ? T("紧急覆盖锁定中 · 原 INI 未改写")
                : PreviewWithoutPlugin ? T("无插件预览模式 · 不写盘")
                : Live ? (draft.Changes.Any() ? T("已接入游戏目录 · 待保存 {0} 项", draft.Changes.Count()) : T("已接入游戏目录 · 与配置同步"))
                : T("正在读取游戏配置");
            string homeBody = EditingCopy ? T("当前编辑独立副本：[903] 保存、备份恢复、环境诊断、前端预览、监测视图与 [666] 救援演练均可继续使用，结果仅写入副本目录，不影响真实游戏。") : sb
                ? T("未在游戏目录中检测到配套插件，所有配置键已暂时锁定。点击右上角「设置终端」可安装插件、指定游戏目录或临时预览前端。")
                : ov
                    ? RescueStatus
                    : PreviewWithoutPlugin
                        ? T("当前为无插件预览模式，可以自由体验各页面开关、档位与演出，退出后自动清空，不会修改任何文件。")
                        : T("将鼠标移到左侧三张模块卡片或任意开关上，可查看中文作用、当前同步状态与生效时机；改完后按 [903] 保存到游戏目录。");
            string? disabledControls = !sb && !ov ? LiveReloadFeedback.DescribeDisabledControls(draft) : null;
            var warnParts = new List<string>();
            if (!sb && !ov && LocalGateBlocked)
                warnParts.Add(T("联机保护监测已停用（SR_Coop 或联机诊断探针已关），2 项地形辅助将暂停生效。"));
            if (!string.IsNullOrEmpty(disabledControls))
                warnParts.Add(T("部分控制项已关闭：{0}（可在 [109] 模块与快捷键恢复）。", disabledControls));
            string? homeWarn = warnParts.Count > 0 ? string.Join("\n", warnParts) : null;
            SetInfo(T("[000] 主界面"), homeMeta, homeBody, homeWarn);
        }

        // 系统概览（纯文字对齐流 + 三联状态铭牌）
        AddRev(SectionBar(T("系统状态"), sb ? "#A4A8B0" : (geek ? "#7DCFFF" : CGold), 0,
            sb ? "#464A52" : (geek ? "#27324F" : "#5A4B1E"),
            sb ? "⟦ STANDBY ⟧" : (ov ? "⟦ LOCKED ⟧" : (PreviewWithoutPlugin ? "⟦ PREVIEW ⟧" : (geek ? "⟦ TOKYO ⟧" : "⟦ STD ⟧")))));
        var cards = new WrapPanel { Margin = new Thickness(4, 2, 0, 2) };
        cards.Children.Add(BuildStatusCard("240Hz", modHz240));
        cards.Children.Add(BuildStatusCard("SR_Tweaks", modTweaks));
        cards.Children.Add(BuildStatusCard("SR_Coop", modCoop));
        AddRev(cards);

        var sys = new StackPanel { Margin = new Thickness(6, 2, 0, 2) };
        string lblCol = geek ? "#7989B0" : "#888888";
        string gateText = sb
            ? T("未识别到插件，等待安装或定位游戏目录")
            : ov
                ?  RescueStatus
                : (LocalGateBlocked
                    ? T("监测已停用（SR_Coop 或联机诊断探针已关 → 2 项地形辅助将暂停）")
                    : T("两项地形功能支持单机和联机，需监测与角色判定，可能影响存档"));

        var modeLine = new WrapPanel();
        modeLine.Children.Add(Txt(T("运行模式 : "), lblCol, 13));
        modeLine.Children.Add(Txt(
            sb ? T("○ 未识别 · 待启动（所有配置键已锁定，请前往右上角「设置终端」操作）")
                : ov ? RescueStatus
                : PreviewWithoutPlugin ? T("预览模式（未接入游戏目录 · 仅界面演示，不保存）")
                : EditingCopy ? T("副本 · {0} · 待保存 {1} 项（按 [903] 保存）", copy!.Root, draft.Changes.Count())
                : Live ? (draft.Changes.Any() ? T("已接入游戏目录 · 有 {0} 项未保存修改（按 [903] 保存）", draft.Changes.Count()) : draft.Version!.Layout.Ini.Values.Any(i=>i.Error!=null) ? T("有配置缺失或不可读 · 按 [903] 保存可创建缺失文件") : T("已接入游戏目录 · 已与游戏 INI 同步")) : T("正在读取游戏配置…"),
            sb ? "#9CA2AC" : (ov ? CRed : (PreviewWithoutPlugin ? (geek ? "#7DCFFF" : "#78CECE") : (geek ? "#73E2B8" : CGreen))), 13, true, true));
        sys.Children.Add(modeLine);

        var gateLine = new WrapPanel { Margin = new Thickness(0, 2, 0, 0) };
        gateLine.Children.Add(Txt(T("联机保护 : "), lblCol, 13));
        gateLine.Children.Add(Txt(gateText, sb ? "#848890" : (ov ? "#F09090" : (LocalGateBlocked ? (geek ? "#FAB387" : COrange) : (geek ? "#C4D0F2" : CText))), 12.5, false, true));
        if (cascadeGate) FlashElementBackground(gateLine, Color.FromArgb(95, 0xFF, 0x78, 0x28), Colors.Transparent, 0, 680);
        sys.Children.Add(gateLine);

        if (!sb && !ov && LiveReloadFeedback.DescribeDisabledControls(draft) is { } disabledCtrlLine)
        {
            var ctrlLine = new WrapPanel { Margin = new Thickness(0, 2, 0, 0) };
            ctrlLine.Children.Add(Txt(T("控制提醒 : "), lblCol, 13));
            ctrlLine.Children.Add(Txt(T("{0} 已关闭（可在 [109] 恢复；运行中改配置可点下方 [25] 立即重载）", disabledCtrlLine),
                geek ? "#FAB387" : COrange, 12.5, false, true));
            sys.Children.Add(ctrlLine);
        }

        var barLine = new WrapPanel { Margin = new Thickness(0, 3, 0, 0) };
        barLine.Children.Add(Txt(T("开启模块 : ["), lblCol, 12.5));
        var modBar = new TextBlock { FontSize = 12.5, VerticalAlignment = VerticalAlignment.Center };
        modBar.Inlines.Add(new System.Windows.Documents.Run(new string('■', activeMods * 2))
        {
            Foreground = Ink(ov ? "#D85858" : (activeMods == 3 ? (geek ? "#73E2B8" : "#6EB86E") : (geek ? "#FAB387" : COrange)))
        });
        modBar.Inlines.Add(new System.Windows.Documents.Run(new string('■', (3 - activeMods) * 2)) { Foreground = Ink(geek ? "#222D48" : "#2A2A2A") });
        barLine.Children.Add(modBar);
        barLine.Children.Add(Txt($"] {activeMods}/3{(sb ? "  ○ 待启动" : (ov ? "  ▣ 覆盖锁定" : ""))}",
            sb ? "#8A909A" : (ov ? "#F07878" : (activeMods == 3 ? (geek ? "#73E2B8" : "#88C888") : (geek ? "#FAB387" : COrange))), 12.5));
        var barTip = Txt(sb ? T("点右上角「设置终端」安装插件、选择游戏目录或预览前端") : T("悬停卡片看详情 · [903] 保存 · [904] 恢复默认"),
            geek ? "#6777A3" : "#707070", 12, false, true);
        barTip.Margin = new Thickness(10, 0, 0, 0);
        barLine.Children.Add(barTip);
        sys.Children.Add(barLine);
        AddRev(sys);

        // 一、三个模块总开关（平常模式关闭 = 停用整个模块；救援模式仅控制打开和关闭所有功能，不停用模块）
        AddRev(SectionBar(ov ? T("三个模块总开关（仅控制功能）") : T("三个模块总开关"), sb ? "#90949C" : (geek ? "#7AA2F7" : "#D0D0D0"), 13,
            sb ? "#3E424A" : (geek ? "#27324F" : "#3A3A3A"),
            sb ? T("[未识别 · 锁定]") : (ov ? T("[仅控制打开和关闭所有功能，不停用模块]") : T("[关闭将停用整个模块]"))));
        AddHomeModuleFeatureRow(10, "240Hz", T("物理模块"),
            ov ? T("救援模式下该开关仅控制打开和关闭 240Hz 模块的所有功能，不停用模块本身（当场生效）。")
                : T("平常模式下关闭将停用整个物理模块并整体退回原版 60Hz（含高步频物理核心、动力与极速归一化、悬挂基准、绞盘收绳拉力与水/泥/冰底层物理归一化）。"), 0);
        AddHomeModuleFeatureRow(11, "SR_Tweaks", T("驾驶与越野"),
            ov ? T("救援模式下该开关仅控制打开和关闭 SR_Tweaks 模块的所有功能，不停用模块本身（当场生效）。")
                : T("平常模式下关闭将停用整个驾驶与越野模块（含松油减速、自动四驱、油耗、碰撞与进水损伤、越野悬挂动态、拖车与吊臂手感优化）。"), 1);
        AddHomeModuleFeatureRow(12, "SR_Coop", T("联机模块"),
            ov ? T("救援模式下该开关仅控制打开和关闭 SR_Coop 模块的所有功能，不停用模块本身（当场生效）。")
                : T("平常模式下关闭将停用整个联机模块（含联机同步、网络平滑与联机状态监测），并连带暂停 2 项地形辅助。"), 2);

        RenderCapture();

        // 三、大红按钮区（详细版东京晴夜专属莓果樱红/极光青绿棱镜框，未识别态呈铁灰封锁状）
        bool tokyoRed = detailed && !sb;
        AddRev(SectionBar(T("紧急救援 · [666]"), sb ? "#8A8E96" : (tokyoRed ? (ov ? "#73E2B8" : "#F38BA8") : "#E07070"), 15,
            sb ? "#444850" : (tokyoRed ? (ov ? "#2B665F" : "#6E3254") : "#6E2626"),
            sb ? "⟦ HELP ⟧" : (ov ? "⟦ ▲ ON ⟧" : "⟦ STANDBY ⟧")));
        var redStack = new StackPanel { Margin = new Thickness(6, 2, 0, 8) };
        string bigRedLabel = sb ? $"▪ □  {StandardRescue.Entry}  □ ▪"
            : tokyoRed ? (ov ? $"✦ ★  {StandardRescue.Entry}  ★ ✦" : $"◈ ◆  {StandardRescue.Entry}  ◆ ◈")
            : $"░▒▓  {StandardRescue.Entry}  ▓▒░";
        var bigRed = new Button { Style = (Style)Resources["RedBtn"], Content = bigRedLabel };
        RedMarqueeFrame.SetMode(bigRed, sb ? "Standby" : (ov ? "Release" : "Normal"));
        RedMarqueeFrame.SetThemeStyle(bigRed, tokyoRed ? "Tokyo" : "Classic");
        if (sb)
        {
            bigRed.Background = Ink("#14161B");
            bigRed.BorderBrush = Ink("#5A606E");
            bigRed.Foreground = Ink("#8E95A2");
            bigRed.Opacity = 0.92;
        }
        bigRed.PreviewMouseDown += (_, _) => rescueOpenedByMouse = true;
        bigRed.Click += (_, _) => OpenRedModal();
        void ExplainBigRed() => SetInfo(StandardRescue.Entry, T("打开救援页 · 不写入"),
            ov ? RescueStatus : StandardRescue.Policy, StandardRescue.Risk);
        bigRed.MouseEnter += (_, _) => ExplainBigRed();
        bigRed.GotKeyboardFocus += (_, _) => ExplainBigRed();
        redStack.Children.Add(bigRed);
        AddRev(redStack);

        // 四、快捷进入配置终端
        AddRev(SectionBar(T("进入配置终端"), sb ? "#90949C" : (geek ? "#7AA2F7" : "#A8A8A8"), 8,
            sb ? "#3E424A" : (geek ? "#27324F" : "#3A3A3A")));
        var jump = new WrapPanel { Margin = new Thickness(2, 2, 0, 4) };
        string jumpCol = sb ? "#9CA2AC" : (ov ? "#D8B0B0" : (geek ? "#C4D0F2" : "#C0C0C0"));
        for (int i = 0; i < configPageNames.Length; i++)
        {
            int targetNav = i + 1;
            int id = 100 + i;
            int cnt = i == 0 ? rows.Count : rows.Count(x => x.Page == i - 1);
            var jb = MakeBtn($"⟨{id}⟩ {configPageNames[i]}", jumpCol, () => {
                JumpFromHome(targetNav);
                LogOp(T("切页"), T("从主界面进入 [{0}] {1}", id, configPageNames[targetNav - 1]), geek ? "#7AA2F7" : CBlue);
            }, pad: new Thickness(6, 2, 14, 2),
                hoverInfoTitle: $"[{id}] {configPageNames[i]}",
                hoverMeta: T("快捷跳转 · 共 {0} 组设置", cnt),
                hoverBody: T("直接进入「{0}」页面浏览或调整相关开关与参数。", configPageNames[i]),
                hoverWarn: sb ? T("未识别到插件：进入后仅可浏览，暂不可修改。") : (ov ? T("救援模式进行中：单项参数已锁定仅可浏览，左栏分类开关仍可临时关闭或恢复。") : null));
            jump.Children.Add(jb);
        }
        jump.Children.Add(MakeBtn(T("⟨111⟩ 演出设置"), geek ? "#CBA6F7" : jumpCol, OpenEffects, pad: new Thickness(6, 2, 14, 2),
            hoverInfoTitle: T("[111] 演出设置"),
            hoverMeta: T("本机界面偏好 · 自动保存"),
            hoverBody: T("单独开启或关闭终端的扫描线、呼吸灯、解码、逐字显示与扫屏等文字演出，不影响游戏配置。")));
        AddRev(jump);

        var tip = Txt(T("※ 提示：任意页按 Ctrl+F 支持模糊与近义词搜索；输入 01 3 直接切档；输入 diff 查看改动。"),
            geek ? "#6777A3" : "#686868", 12, false, true);
        tip.Margin = new Thickness(6, 10, 0, 2);
        AddRev(tip);
    }

    void AddHomeModuleFeatureRow(int id, string section, string name, string desc, int order)
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool geek = DetailGeekTheme;
        var enabledVal = draft.Values[(section, "Enabled")];
        bool userOn = enabledVal.Current == 1;
        var (_, totalCount, _) = ModuleFeatureStats(section);
        bool rescueOff = ov && IsModuleDisabledInRescue(section);
        bool rescueBlocked = ov && (disableMaskSwitching || rescueState is { Conflict.Length: > 0 } || rescueState?.Interrupted == true);
        var row = new Grid { Margin = new Thickness(2, 3, 2, 3) };
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(40) });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(L10n.IsChinese ? 92 : 144) });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = L10n.IsChinese ? new GridLength(0.85, GridUnitType.Star) : new GridLength(168) });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(L10n.IsChinese ? 88 : 58) });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1.45, GridUnitType.Star) });
        Brush restBg = sb ? Ink("#14161A") : (ov ? Ink("#240A0A") : (geek ? Ink("#131929") : Brushes.Transparent));
        row.Background = restBg;
        if (pendingLockWave == "lock") FlashElementBackground(row, Color.FromArgb(100, 0xFF, 0x40, 0x40), Color.FromRgb(0x24, 0x0A, 0x0A), order * 50, 420);
        else if (pendingLockWave == "unlock") FlashElementBackground(row, Color.FromArgb(80, 0x70, 0xD0, 0x90), geek ? Color.FromRgb(0x13, 0x19, 0x29) : Colors.Transparent, order * 50, 420);

        string keyPath = ov ? T("{0} · 全部功能 ({1} 组)", section, totalCount) : $"{section}.ini · Enabled";
        string swText, swFg, swBg, statusText, statusColor, effectiveWarn;
        if (sb)
        {
            swText = T("⟦○ 待启动⟧"); swFg = "#9096A0"; swBg = "#1E2026";
            statusText = T("请到设置终端操作"); statusColor = "#7A808A";
            effectiveWarn = T("未识别到插件（待启动锁定）：请前往右上角「设置终端」安装插件或选择游戏目录。");
        }
        else if (ov)
        {
            swText = disableMaskSwitching ? T("⟦切换中⟧") : (rescueOff ? T("⟦关闭⟧") : T("⟦开启⟧"));
            swFg = rescueOff ? "#FFB860" : "#5CE8DC";
            swBg = rescueOff ? "#3A1510" : "#0E383A";
            statusText = rescueOff ? T("已关闭所有功能（不停用模块 · 当场生效）") : T("仅控制打开和关闭所有功能，不停用模块");
            statusColor = rescueOff ? "#F0A848" : "#8CC8C4";
            effectiveWarn = T("救援模式下该开关仅控制打开和关闭本模块所有功能，不停用模块本身，也不改动个人配置，当场生效。");
        }
        else
        {
            swText = userOn ? T("⟦开启⟧") : T("⟦关闭⟧");
            swFg = userOn ? (geek ? "#73E2B8" : CGreen) : (geek ? "#FAB387" : COrange);
            swBg = userOn ? (geek ? "#122B29" : "Transparent") : (geek ? "#281C26" : "#261800");
            bool coopWarn = section == "SR_Coop" && !userOn;
            bool watchOff = draft.Values.TryGetValue((section, "HotReload"), out var hrVal) && hrVal.Current == 0m;
            if (Live && !enabledVal.Available)
                statusText = T("只读 · 请核对配置文件");
            else if (coopWarn)
                statusText = Live && enabledVal.Changed ? T("将停用整个模块，连带暂停 2 项地形辅助（按 [903] 保存）") : T("已停用整个模块，连带暂停 2 项地形辅助");
            else if (!Live)
                statusText = userOn ? T("关闭将停用整个模块（仅预览）") : T("已停用整个模块（仅预览）");
            else if (enabledVal.Changed)
                statusText = userOn ? T("将启用整个模块 · 按 [903] 保存") : T("将停用整个模块 · 按 [903] 保存");
            else if (watchOff)
                statusText = userOn ? T("关闭将停用整个模块 · 自动热重载已关") : T("已停用整个模块 · 自动热重载已关");
            else
                statusText = userOn ? T("关闭将停用整个模块 · 保存后当场生效") : T("已停用整个模块 · 保存后当场生效");
            statusColor = coopWarn ? (geek ? "#FAB387" : COrange) : (Live && enabledVal.Changed ? (geek ? "#FAD975" : "#E8C868") : (geek ? "#7989B0" : "#7A7A7A"));
            effectiveWarn = userOn
                ? (watchOff
                    ? T("平常模式下关闭将停用整个模块（Enabled=0）；当前模块已关闭自动热重载，保存后需点 [25] 立即重载或重启生效。")
                    : T("平常模式下关闭将停用整个模块（Enabled=0，按 [903] 保存后当场生效，按 Ctrl+Z 可撤销）。"))
                : (watchOff
                    ? T("平常模式下开启将重新启用整个模块（Enabled=1）；当前模块已关闭自动热重载，保存后需点 [25] 立即重载或重启生效。")
                    : T("平常模式下开启将重新启用整个模块（Enabled=1，按 [903] 保存后当场生效，按 Ctrl+Z 可撤销）。"));
        }

        var c0 = MakeBtn($"[{id}]", sb ? "#6C7078" : (ov ? "#8CC8C4" : (geek ? "#7AA2F7" : CGoldDim)), () => ToggleModule(id, row), pad: new Thickness(0, 1, 0, 1));
        var c1 = Txt(name, sb ? "#8C9098" : (ov ? (rescueOff ? "#FFB860" : "#D8F4F0") : (geek ? (userOn ? "#DCE6FF" : "#6777A3") : (userOn ? CText : CGray))), 13, !sb && (ov || userOn));
        c1.Margin = new Thickness(0, 0, 6, 0);
        var c2 = Txt(keyPath, sb ? "#686C74" : (ov ? "#A88888" : (geek ? "#CBA6F7" : "#949494")), L10n.IsChinese ? 12 : 11.5);
        c2.TextWrapping = TextWrapping.Wrap;
        var c3 = MakeBtn(swText, swFg, () => ToggleModule(id, row), swBg, new Thickness(3, 1, 5, 1));
        c3.Tag = id;
        c3.IsEnabled = !rescueBlocked;
        c0.IsEnabled = !rescueBlocked;

        foreach (var button in new[] { c0, c3 })
        {
            button.ToolTip = keyPath + "\n" + desc;
            button.MouseEnter += (_, _) => SetInfo($"[{id}] {name}", keyPath, desc, effectiveWarn);
            button.GotKeyboardFocus += (_, _) => SetInfo($"[{id}] {name}", keyPath, desc, effectiveWarn);
        }
        var c4 = Txt(statusText, statusColor, 12, false, true);
        c4.Margin = new Thickness(6, 0, 0, 0);

        Grid.SetColumn(c0, 0); Grid.SetColumn(c1, 1); Grid.SetColumn(c2, 2); Grid.SetColumn(c3, 3); Grid.SetColumn(c4, 4);
        row.Children.Add(c0); row.Children.Add(c1); row.Children.Add(c2); row.Children.Add(c3); row.Children.Add(c4);
        row.MouseEnter += (_, _) => {
            if (geek) row.Background = Ink("#1A2338");
            SetInfo($"[{id}] {name}", keyPath, desc, effectiveWarn);
        };
        if (geek) row.MouseLeave += (_, _) => row.Background = restBg;
        StageContent.Children.Add(row);
        if (!ov) AddHomeModuleFeatureSubRow(id, section, name, order);
    }

    void AddHomeModuleFeatureSubRow(int id, string section, string name, int order)
    {
        bool sb = StandbyLocked;
        bool geek = DetailGeekTheme;
        var enabledVal = draft.Values[(section, "Enabled")];
        bool userOn = enabledVal.Current == 1;
        var featureRows = ModuleFeatureRows(section);
        var (onCount, totalCount, _) = ModuleFeatureStats(section);
        var editable = featureRows
            .Select(r => r.Switch)
            .Where(v => v.Available && v.F.CanWrite(0) && v.F.CanWrite(1))
            .ToArray();
        int editableOn = editable.Count(v => v.Current == 1m);
        int pausedCount = editable.Count(v => v.Current == 0m && bulkPaused.Contains(BulkPauseKey(v)));
        bool allOn = editable.Length > 0 && editableOn == editable.Length;
        bool allOff = editable.Length > 0 && editableOn == 0;
        bool anyFeatChanged = featureRows.Any(r => r.Switch.Changed);

        var subRow = new Grid { Margin = new Thickness(2, 0, 2, 5) };
        subRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(40) });
        subRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(L10n.IsChinese ? 92 : 144) });
        subRow.ColumnDefinitions.Add(new ColumnDefinition { Width = L10n.IsChinese ? new GridLength(0.85, GridUnitType.Star) : new GridLength(168) });
        subRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(L10n.IsChinese ? 88 : 58) });
        subRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1.45, GridUnitType.Star) });
        Brush restBg = sb ? Ink("#111317") : (geek ? Ink("#0F1523") : Brushes.Transparent);
        subRow.Background = restBg;
        if (pendingLockWave == "unlock")
            FlashElementBackground(subRow, Color.FromArgb(65, 0x70, 0xD0, 0x90), geek ? Color.FromRgb(0x0F, 0x15, 0x23) : Colors.Transparent, order * 50 + 20, 420);

        string infoTitle = T("[{0}] {1} · 全部常规功能", id, name);
        string infoMeta = sb
            ? T("{0} · 未识别锁定", section)
            : T("{0} · 已开启 {1}/{2} 组常规功能 · 不影响 [108]/[109]", section, onCount, totalCount);
        string infoBody = T("直接开启或关闭 {0}（{1}）下的全部 {2} 组常规功能，不影响 {3}.ini · Enabled、热重载、快捷键、日志与 [108] 特殊项。", name, section, totalCount, section);
        string? infoWarn = sb
            ? T("未识别到插件（待启动锁定）：请前往右上角「设置终端」安装插件或选择游戏目录。")
            : (!userOn
                ? T("当前 {0} 总开关（Enabled）处于关闭状态；此处仍可预先调整功能开关，重新开启模块后生效。", name)
                : T("批量开关后按 Ctrl+Z / [901] 可一步撤销，按 [903] 保存配置。"));

        var s0 = Txt("  └─", sb ? "#4E525A" : (geek ? "#3B4C73" : "#555555"), 12);
        s0.VerticalAlignment = VerticalAlignment.Center;
        var s1 = Txt(T("全部功能"), sb ? "#7C8088" : (geek ? "#9AAAD4" : "#A6A6A6"), 12);
        s1.VerticalAlignment = VerticalAlignment.Center;

        string countCol = sb ? "#686C74"
            : allOn ? (geek ? "#73E2B8" : "#78BE78")
            : allOff ? (geek ? "#FAB387" : COrange)
            : (geek ? "#FAD975" : CGold);
        var s2 = Txt(T("{0}/{1} 组已开", onCount, totalCount), countCol, 12, false, true);
        s2.VerticalAlignment = VerticalAlignment.Center;

        var actions = new WrapPanel { VerticalAlignment = VerticalAlignment.Center };
        var onBtn = MakeBtn(
            sb ? T("[○ 开启全部]") : T("[开启全部]"),
            sb ? "#828890" : (allOn ? (geek ? "#73E2B8" : CGreen) : (geek ? "#8CE0C0" : "#82CC82")),
            () => SetModuleAllFeatures(id, section, name, true, subRow),
            sb ? "#1A1D22" : (allOn ? (geek ? "#122B29" : "#102418") : "Transparent"),
            new Thickness(4, 1, 4, 1));
        onBtn.FontSize = 12;
        onBtn.Margin = new Thickness(0, 1, 6, 1);
        onBtn.Tag = $"mod-feat-on:{section}";
        onBtn.ToolTip = sb ? infoWarn : T("开启 {0} 全部可编辑常规功能（共 {1} 组，不含 [108]/[109]）", name, editable.Length);
        AutomationProperties.SetName(onBtn, T("{0} 开启全部功能", name));
        onBtn.MouseEnter += (_, _) => SetInfo(infoTitle, infoMeta, infoBody, infoWarn);
        onBtn.GotKeyboardFocus += (_, _) => SetInfo(infoTitle, infoMeta, infoBody, infoWarn);
        actions.Children.Add(onBtn);

        var offBtn = MakeBtn(
            sb ? T("[○ 关闭全部]") : T("[关闭全部]"),
            sb ? "#828890" : (allOff ? (geek ? "#FAB387" : COrange) : (geek ? "#E8A888" : "#D89858")),
            () => SetModuleAllFeatures(id, section, name, false, subRow),
            sb ? "#1A1D22" : (allOff ? (geek ? "#2B1E1A" : "#261808") : "Transparent"),
            new Thickness(4, 1, 4, 1));
        offBtn.FontSize = 12;
        offBtn.Margin = new Thickness(0, 1, 6, 1);
        offBtn.Tag = $"mod-feat-off:{section}";
        offBtn.ToolTip = sb ? infoWarn : T("关闭 {0} 全部可编辑常规功能（保留热重载、快捷键、日志与 Enabled，关闭前状态可一键恢复）", name);
        AutomationProperties.SetName(offBtn, T("{0} 关闭全部功能", name));
        offBtn.MouseEnter += (_, _) => SetInfo(infoTitle, infoMeta, infoBody, infoWarn);
        offBtn.GotKeyboardFocus += (_, _) => SetInfo(infoTitle, infoMeta, infoBody, infoWarn);
        actions.Children.Add(offBtn);

        if (!sb && pausedCount > 0)
        {
            var restoreBtn = MakeBtn(T("[恢复原配置]"), geek ? "#7DCFFF" : CGold,
                () => RestoreModulePausedFeatures(id, section, name, subRow),
                geek ? "#14243D" : "#241E0A", new Thickness(4, 1, 4, 1));
            restoreBtn.FontSize = 12;
            restoreBtn.Margin = new Thickness(0, 1, 6, 1);
            restoreBtn.Tag = $"mod-feat-restore:{section}";
            restoreBtn.ToolTip = T("恢复关闭前原本开启的 {0} 组功能（原本关闭项保持关闭）", pausedCount);
            AutomationProperties.SetName(restoreBtn, T("{0} 恢复原配置", name));
            restoreBtn.MouseEnter += (_, _) => SetInfo(infoTitle, infoMeta, T("恢复关闭前原本开启的 {0} 组 {1} 功能，原本关闭项不受影响。", pausedCount, name), infoWarn);
            restoreBtn.GotKeyboardFocus += (_, _) => SetInfo(infoTitle, infoMeta, T("恢复关闭前原本开启的 {0} 组 {1} 功能，原本关闭项不受影响。", pausedCount, name), infoWarn);
            actions.Children.Add(restoreBtn);
        }

        bool coopWarn = !sb && section == "SR_Coop" && onCount == 0;
        string noteText = sb
            ? T("未识别锁定")
            : coopWarn
                ? T("⚠ 连带暂停 2 项地形辅助（保留热重载/日志/Enabled）")
                : (Live && editable.Length == 0
                    ? T("当前没有可编辑功能")
                    : (anyFeatChanged ? T("仅批量开关常规功能 · 按 [903] 保存") : T("仅批量开关常规功能（不含热重载/日志/特殊项）")));
        string noteCol = sb ? "#6E747E"
            : coopWarn ? (geek ? "#FAB387" : COrange)
            : (Live && anyFeatChanged ? (geek ? "#FAD975" : "#E8C868") : (geek ? "#6777A3" : "#707070"));
        var note = Txt(noteText, noteCol, 11.5, false, true);
        note.VerticalAlignment = VerticalAlignment.Center;
        note.Margin = new Thickness(2, 1, 0, 1);
        actions.Children.Add(note);

        Grid.SetColumn(s0, 0);
        Grid.SetColumn(s1, 1);
        Grid.SetColumn(s2, 2);
        Grid.SetColumn(actions, 3);
        Grid.SetColumnSpan(actions, 2);
        subRow.Children.Add(s0);
        subRow.Children.Add(s1);
        subRow.Children.Add(s2);
        subRow.Children.Add(actions);

        subRow.MouseEnter += (_, _) => {
            if (geek) subRow.Background = Ink("#161F33");
            SetInfo(infoTitle, infoMeta, infoBody, infoWarn);
        };
        if (geek) subRow.MouseLeave += (_, _) => subRow.Background = restBg;
        StageContent.Children.Add(subRow);
    }
}
