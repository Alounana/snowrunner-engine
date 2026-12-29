using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Media;

public partial class EraWindow
{
    bool bbManualKey => draft.Values[("240Hz", "ManualSnapshotHotkey")].Current == 1;
    bool bbCoopDiag => draft.Values[("SR_Coop", "CoopDiag")].Current == 1;
    bool bbAutoExport => draft.Values[("SR_Coop", "CoopDiagAutoExport")].Current == 1;
    int bbDiagLevel => (int)draft.Values[("SR_Coop", "CoopDiagLevel")].Current;
    void ToggleBb(int id, FrameworkElement? anchor = null)
    {
        if (ConfigLocked)
        {
            string label = id switch { 20 => T("[20] 手动抓拍键"), 21 => T("[21] 联机诊断探针"), _ => T("[22] 异常自动导出") };
            DenyEdit(anchor, label);
            return;
        }
        bool nowOn;
        if (id == 20)
        {
            if (!Flip(draft.Values[("240Hz", "ManualSnapshotHotkey")])) return;
            nowOn = bbManualKey;
            LogOp(T("黑匣子"), T("[20] 手动抓拍键 (Ctrl+F12) → {0}", (nowOn ? "开" : "关")), nowOn ? CGreen : COrange,
                T("不影响自动异常记录"));
        }
        else if (id == 21)
        {
            if (!Flip(draft.Values[("SR_Coop", "CoopDiag")])) return;
            nowOn = bbCoopDiag;
            if (!nowOn) TriggerSpCascade();
            LogOp(T("黑匣子"), T("[21] 联机诊断探针 (CoopDiag) → {0}", (nowOn ? "开" : "关")), nowOn ? CGreen : CRed,
                nowOn ? T("只读观测与环形黑匣子恢复") : T("⚠ 联动停用 2 项地形辅助！"));
        }
        else
        {
            if (!Flip(draft.Values[("SR_Coop", "CoopDiagAutoExport")])) return;
            nowOn = bbAutoExport;
            LogOp(T("黑匣子"), T("[22] 异常自动导出 (CoopDiagAutoExport) → {0}", (nowOn ? "开" : "关")), nowOn ? CGreen : COrange,
                T("控制是否自动导出 JSONL 到 anomalies\\"));
        }
        Refresh();
        var swBtn = FindHomeToggleButton(id);
        if (swBtn != null)
        {
            ScrambleTo(swBtn, nowOn ? T("⟦开⟧") : T("⟦关⟧"), 650);
            ShowRowToast(swBtn.Parent as FrameworkElement ?? swBtn, nowOn ? T("▸ 开") : T("▸ 关"), nowOn ? CGreen : COrange);
        }
        cascadeGate = false;
        cascadeRowIds.Clear();
    }

    void SetHistoryLimit(decimal n, FrameworkElement? anchor)
    {
        if (ConfigLocked) { DenyEdit(anchor, T("历史容量")); return; }
        var limit = draft.Values[("240Hz", "HistoryLimitMiB")];
        if (!limit.F.CanWriteRaw(n)) { LogOp(T("黑匣子"), T("请输入整数容量 · 推荐 {0} MiB", LimitsText(limit.F)), COrange); return; }
        if (!TryChange(limit, n)) return;
        string note = limit.F.IsOutOfRecommendedRange(n) ? T("（超出推荐范围）") : "";
        LogOp(T("黑匣子"), T("历史容量 → {0} MiB{1} · 保存后需重启游戏生效", n, note), limit.F.IsOutOfRecommendedRange(n) ? COrange : CGold);
        Refresh();
    }

    void SetDiagLevel(int lvl, FrameworkElement? anchor = null)
    {
        if (ConfigLocked)
        {
            DenyEdit(anchor, T("[23] 联机诊断级别"));
            return;
        }
        int old = bbDiagLevel;
        if (!TryChange(draft.Values[("SR_Coop", "CoopDiagLevel")], lvl)) return;
        LogOp(T("黑匣子"), T("[23] 联机诊断级别: {0} → {1} ({2})", old, lvl, draft.Values[("SR_Coop", "CoopDiagLevel")].F.Label(lvl)), CGold, "SR_Coop.ini / CoopDiagLevel");
        Refresh();
    }

    void RenderRecorderSettings()
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool locked = ConfigLocked;
        bool geek = DetailGeekTheme;
        SetInfo(T("[110] 黑匣子与日志"), T("诊断与记录开关 · 需保存后生效"),
            T("集中调整手动抓拍快捷键、联机诊断探针、异常自动导出、诊断级别与三个模块的日志输出；立即抓拍请回 [000] 主界面。"),
            sb ? T("未识别到插件：相关开关已锁定，请到设置终端操作。") : (ov ? T("▲ [666] 救援模式进行中：仍可直接调整并保存黑匣子与日志参数，个人 INI 改动将于解除救援后生效。") : null));
        // 配置与首页抓拍分离，不读取日志内容。
        StageContent.Children.Add(SectionBar(T("黑匣子与日志设置"), sb ? "#90949C" : (geek ? "#7DCFFF" : "#D0D0D0"), 14,
            sb ? "#3E424A" : (geek ? "#27324F" : "#3A3A3A"),
            sb ? T("[未识别 · 锁定]") : (ov ? T("[救援中 · 可编辑个人 INI]") : (geek ? "⟦ DIAG · LOG ⟧" : null))));
        AddHomeToggleRow(20, T("手动抓拍键"), "240Hz / ManualSnapshotHotkey", bbManualKey,
            row => ToggleBb(20, row),
            T("控制游戏内按 Ctrl+F12 手动抓取当前物理与联机快照到 Logs\\latest\\anomalies\\，不影响自动异常记录。"), null, 0);
        AddHomeToggleRow(21, T("联机诊断探针"), "SR_Coop / CoopDiag", bbCoopDiag,
            row => ToggleBb(21, row),
            T("只读记录联机同步状态与环形黑匣子缓冲，不修改游戏通信数据，同时用于联机保护判定。"),
            !bbCoopDiag ? T("⚠ 联动提醒：关闭探针会连带暂停 2 项地形辅助！") : null, 1);
        AddHomeToggleRow(22, T("联机自动导出"), "SR_Coop / CoopDiagAutoExport", bbAutoExport,
            row => ToggleBb(22, row),
            T("检测到联机异常波动时，自动把前后数秒的黑匣子记录导出为 JSONL 文件，方便排查问题。"), null, 2);

        Button Choice(string caption, bool selected, Action click)
        {
            var button = MakeBtn($"[{caption}]", sb ? "#828890" : (ov ? "#B87070" : (geek ? (selected && !locked ? "#FAD975" : "#C4D0F2") : CText)), click);
            if (geek && selected && !locked)
            {
                button.Style = (Style)Resources["DetailSwitchBtn"];
                button.Background = Ink("#1B2945");
                System.Windows.Automation.AutomationProperties.SetItemStatus(button, "已选");
            }
            else
            {
                MarkChoice(button, selected && !locked);
            }
            if (selected && locked) button.Background = Ink(sb ? "#22252B" : "#2E0E0E");
            button.FontSize = 13;
            button.Margin = new Thickness(0, 1, 6, 2);
            return button;
        }

        var levels = new WrapPanel();
        var diag = draft.Values[("SR_Coop", "CoopDiagLevel")];
        var owner = rows.Single(r => r.Values.Contains(diag));
        decimal effDiag = locked ? diag.F.Default : diag.Current;
        foreach (var (caption, n) in diag.F.Options)
        {
            var button = Choice(caption, effDiag == n, () => SetDiagLevel((int)n, levels));
            DescribeButton(button, owner, diag, caption, n);
            levels.Children.Add(button);
        }
        if (ov && diag.Current != diag.F.Default)
            levels.Children.Add(Txt(T("(原本为 {0} · 已被覆盖)", diag.F.Label(diag.Current)), "#E8A040", 11.5));
        AddRecorderRow(23, T("联机诊断级别"), "SR_Coop / CoopDiagLevel", levels);

        var always = Txt(T("[常驻]"), sb ? "#848A94" : (geek ? "#73E2B8" : CBlue), 13);
        always.Padding = new Thickness(2, 1, 0, 1);
        var residentRow = AddRecorderRow(24, T("物理黑匣子"), "", always);
        residentRow.MouseEnter += (_, _) => SetInfo(T("[24] 物理黑匣子"), T("引擎内置 · 常驻运行"),
            T("在内存中持续保留最近数秒的物理与车辆姿态环形缓冲，不提供关闭开关；遇到异常或抓拍时可直接导出排障。"), null);

        var logs = new WrapPanel();
        foreach (var (section, caption) in new[] { ("240Hz", "240Hz"), ("SR_Tweaks", "Tweaks"), ("SR_Coop", "Coop") })
        {
            var log = draft.Values[(section, "Log")];
            decimal effLog = locked ? log.F.Default : log.Current;
            var button = Choice($"{caption} {log.F.Label(effLog)}", effLog == 1, () => {
                if (locked) { DenyEdit(logs, $"{section} Log"); return; }
                if (!Flip(log)) return;
                LogOp(T("日志"), $"{section} Log → {log.F.Label(log.Current)}", log.Current == 1 ? CGreen : COrange);
                Refresh();
            });
            DescribeSwitch(button, rows.Single(r => r.Switch == log), log);
            logs.Children.Add(button);
        }
        AddRecorderRow(25, T("模块日志输出"), T("三份 INI / Log"), logs);

        RecorderOptions();
        var limit = draft.Values[("240Hz", "HistoryLimitMiB")];
        var limitOwner = rows.Single(r => r.Values.Contains(limit));
        var sizes = RecorderNumber(limitOwner, limit, Choice, SetHistoryLimit);
        decimal effective = locked ? limit.F.Default : limit.Current;
        AddRecorderRow(28, T("历史容量"), T("{0} MiB · 需重启游戏生效", effective), sizes);
        StageContent.Children.Add(SectionBar(T("每局文件容量 · MiB"), sb ? "#90949C" : (geek ? "#7AA2F7" : CBlue), 12,
            sb ? "#3E424A" : (geek ? "#27324F" : "#334353"), T("保存后当场生效")));

        void AddFileLimitGroup(string groupTitle, (string Key, string File, string Label)[] items)
        {
            var sub = Txt(T("▸ {0}（{1} 项）", groupTitle, items.Length),
                sb ? "#8A909A" : (ov ? "#C88888" : (geek ? "#CBA6F7" : "#7EA8C0")), 12, true);
            sub.Margin = new Thickness(4, 6, 0, 2);
            StageContent.Children.Add(sub);

            for (int i = 0; i < items.Length; i++)
            {
                var (key, file, label) = items[i];
                var value = draft.Values[("240Hz", key)];
                var group = rows.Single(r => r.Values.Contains(value));
                var row = SettingsGrid();
                row.Margin = new Thickness(2, 1, 2, 1);
                Brush restBg = sb ? Ink("#14161A") : (ov ? Ink("#200A0A") : (geek ? Ink(i % 2 == 0 ? "#131929" : "#101524") : (i % 2 == 0 ? Ink("#0A0C0F") : Brushes.Transparent)));
                Brush hoverBg = Ink(sb ? "#1C1F26" : (ov ? "#2E0E0E" : (geek ? "#1B253E" : "#16191F")));
                row.Background = restBg;

                var name = Txt(label, sb ? "#90949C" : (ov ? "#C89898" : (geek ? "#DCE6FF" : CText)), 12.5, true);
                name.Margin = new Thickness(6, 3, 4, 3);
                Grid.SetColumn(name, 0);
                Grid.SetColumnSpan(name, 2);
                row.Children.Add(name);

                var fileCol = new WrapPanel { VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 3, 4, 3) };
                fileCol.Children.Add(Txt(file + "  ", sb ? "#6C7078" : (ov ? "#9A6868" : (geek ? "#7989B0" : "#8A8A8A")), 12));
                fileCol.Children.Add(Txt($"{(locked ? value.F.Default : value.Current)} MiB",
                    value.Changed ? (geek ? "#FAD975" : CGold) : (geek ? "#73E2B8" : CBlue), 12.5, value.Changed));
                Grid.SetColumn(fileCol, 2);
                row.Children.Add(fileCol);

                var edit = RecorderNumber(group, value);
                edit.HorizontalAlignment = HorizontalAlignment.Left;
                edit.VerticalAlignment = VerticalAlignment.Center;
                edit.Margin = new Thickness(0, 2, 4, 2);
                Grid.SetColumn(edit, 3);
                Grid.SetColumnSpan(edit, 2);
                row.Children.Add(edit);

                row.MouseEnter += (_, _) => { row.Background = hoverBg; ShowInfo(group, value); };
                row.MouseLeave += (_, _) => row.Background = restBg;
                StageContent.Children.Add(row);
            }
        }

        AddFileLimitGroup(T("核心与联机日志"), [
            ("LogBootMiB", "boot.log", T("启动")),
            ("LogPhysicsMiB", "240hz.log", T("物理")),
            ("LogTweaksMiB", "tweaks.log", T("车辆调整")),
            ("LogCoopMiB", "coop.log", T("联机")),
            ("LogTraceMiB", "trace.log", T("跟踪"))
        ]);
        AddFileLimitGroup(T("冲突与越野剖析"), [
            ("LogConflictMiB", "plugin_conflicts.jsonl", T("冲突诊断")),
            ("LogOffroadMiB", "offroad_prof.csv", T("越野概况")),
            ("LogStepsMiB", "offroad_steps.csv", T("物理步")),
            ("LogRutsMiB", "offroad_ruts.csv", T("车辙")),
            ("LogSoilMiB", "offroad_soil.csv", T("土壤"))
        ]);
    }

    static Grid SettingsGrid()
    {
        var row = new Grid { Margin = new Thickness(2, 3, 2, 3) };
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(44) });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(136) });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(106) });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        return row;
    }

    Grid AddRecorderRow(int id, string name, string key, FrameworkElement controls)
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool geek = DetailGeekTheme;
        var row = SettingsGrid();
        Brush restBg = sb ? Ink("#14161A") : (ov ? Ink("#200A0A") : (geek ? Ink("#131929") : Brushes.Transparent));
        row.Background = restBg;
        var labels = new[] {
            Txt($"[{id}]", sb ? "#6C7078" : (ov ? "#8C4A4A" : (geek ? "#7AA2F7" : CGoldDim)), 13),
            Txt(name, sb ? "#8C9098" : (ov ? "#B88888" : (geek ? "#DCE6FF" : CText)), 13, true),
            Txt(key, sb ? "#686C74" : (geek ? "#CBA6F7" : "#949494"), 12, wrap: true)
        };
        for (int i = 0; i < labels.Length; i++)
        {
            labels[i].VerticalAlignment = VerticalAlignment.Top;
            labels[i].Margin = new Thickness(0, 1, 4, 0);
            Grid.SetColumn(labels[i], i);
            row.Children.Add(labels[i]);
        }
        controls.VerticalAlignment = VerticalAlignment.Top;
        Grid.SetColumn(controls, 3);
        Grid.SetColumnSpan(controls, 2);
        row.Children.Add(controls);
        if (geek)
        {
            row.MouseEnter += (_, _) => row.Background = Ink("#1A2338");
            row.MouseLeave += (_, _) => row.Background = restBg;
        }
        StageContent.Children.Add(row);
        return row;
    }

    void AddHomeToggleRow(int id, string name, string keyPath, bool on, Action<FrameworkElement> toggle, string desc, string? warn, int order = 0)
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool locked = ConfigLocked;
        bool geek = DetailGeekTheme;
        bool forcedOn = ov && !on;
        var row = SettingsGrid();
        Brush restBg = sb ? Ink("#14161A") : (ov ? Ink("#240A0A") : (geek ? Ink("#131929") : Brushes.Transparent));
        row.Background = restBg;
        if (pendingLockWave == "lock") FlashElementBackground(row, Color.FromArgb(100, 0xFF, 0x40, 0x40), Color.FromRgb(0x24, 0x0A, 0x0A), order * 50, 420);
        else if (pendingLockWave == "unlock") FlashElementBackground(row, Color.FromArgb(80, 0x70, 0xD0, 0x90), geek ? Color.FromRgb(0x13, 0x19, 0x29) : Colors.Transparent, order * 50, 420);

        string effectiveWarn = sb
            ? T("未识别到插件（待启动锁定）：请前往右上角「设置终端」安装插件或选择游戏目录。")
            : ov
                ? T("▲ [666] 救援模式进行中{0}", (forcedOn ? T("：此项在个人配置中关闭，救援期间默认覆盖开启；仍可直接编辑个人 INI，改动将于解除救援后生效。") : T("：仍可直接编辑并保存个人 INI，改动将于解除救援后生效。")))
                : (warn ?? "");
        var c0 = MakeBtn($"[{id}]", sb ? "#6C7078" : (ov ? "#C87878" : (geek ? "#7AA2F7" : CGoldDim)), () => toggle(row), pad: new Thickness(0, 1, 0, 1));
        var c1 = Txt(name, sb ? "#8C9098" : (ov ? "#ECD0D0" : (geek ? (on ? "#DCE6FF" : "#6777A3") : (on ? CText : CGray))), 13, !sb && (ov || on));
        var c2 = Txt(keyPath, sb ? "#686C74" : (geek ? "#CBA6F7" : "#949494"), 12);
        c2.TextWrapping = TextWrapping.Wrap;

        string swText = sb ? T("⟦○ 待启动⟧") : (on ? T("⟦开⟧") : T("⟦关⟧"));
        string swFg = sb ? "#9096A0" : (ov ? (on ? "#8CE0A0" : "#FFB860") : (geek ? (on ? "#73E2B8" : "#FAB387") : (on ? CGreen : COrange)));
        string swBg = sb ? "#1E2026" : (ov ? (on ? "#162A1C" : "#341B08") : (geek ? (on ? "#122B29" : "#281C26") : (on ? "Transparent" : "#261800")));
        var c3 = MakeBtn(swText, swFg, () => toggle(row), swBg, new Thickness(2, 1, 4, 1));
        c3.Tag = id;

        var value = id switch {
            10 => draft.Values[("240Hz", "Enabled")], 11 => draft.Values[("SR_Tweaks", "Enabled")],
            12 => draft.Values[("SR_Coop", "Enabled")], 20 => draft.Values[("240Hz", "ManualSnapshotHotkey")],
            21 => draft.Values[("SR_Coop", "CoopDiag")], 22 => draft.Values[("SR_Coop", "CoopDiagAutoExport")],
            _ => throw new ArgumentOutOfRangeException(nameof(id))
        };
        string actionCaption = sb ? T("未识别锁定") : (on ? T("点击关闭") : T("点击开启"));
        decimal actionTarget = sb ? value.F.Default : (on ? 0 : 1);
        string details = DetailsFor(value, actionCaption, actionTarget, desc);
        foreach (var button in new[] { c0, c3 })
        {
            button.ToolTip = keyPath + "\n" + details;
            button.MouseEnter += (_, _) => SetInfo($"[{id}] {name}", keyPath, details, effectiveWarn);
            button.GotKeyboardFocus += (_, _) => SetInfo($"[{id}] {name}", keyPath, details, effectiveWarn);
        }
        string statusText = sb
            ? T("未识别到插件 · 请到设置终端操作")
            : ov
                ? (value.Changed ? T("未保存 · 救援解除后生效") : (forcedOn ? T("个人 INI 关闭 · 救援期间默认开启（可编辑）") : T("救援中可编辑个人 INI（解除后生效）")))
                : (warn ?? (id < 20 ? ModuleState(id switch { 10 => "240Hz", 11 => "SR_Tweaks", _ => "SR_Coop" }) : (Live ? (value.Changed ? T("未保存 · 按 [903] 保存") : T("已与配置同步")) : T("仅预览"))));
        string statusColor = sb ? "#7A808A" : (ov ? (value.Changed ? "#FAD975" : (forcedOn ? "#F0A848" : "#D4A090")) : (warn != null ? (geek ? "#FAB387" : COrange) : (Live && value.Changed ? (geek ? "#FAD975" : "#E8C868") : (geek ? "#7989B0" : "#7A7A7A"))));
        var c4 = Txt(statusText, statusColor, 12, false, true);

        Grid.SetColumn(c0, 0); Grid.SetColumn(c1, 1); Grid.SetColumn(c2, 2); Grid.SetColumn(c3, 3); Grid.SetColumn(c4, 4);
        row.Children.Add(c0); row.Children.Add(c1); row.Children.Add(c2); row.Children.Add(c3); row.Children.Add(c4);
        row.MouseEnter += (_, _) => {
            if (geek) row.Background = Ink("#1A2338");
            SetInfo($"[{id}] {name}", keyPath, DetailsFor(value, null, null, desc), effectiveWarn);
        };
        if (geek) row.MouseLeave += (_, _) => row.Background = restBg;
        StageContent.Children.Add(row);
    }
}
