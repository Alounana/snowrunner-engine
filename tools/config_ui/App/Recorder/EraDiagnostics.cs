using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;

public partial class EraWindow
{
    void RecorderCommand(int id,string? arg)
    {
        if(ConfigLocked) {DenyEdit(null,T("记录设置"));return;}
        int n=-1;
        if(arg!=null && !int.TryParse(arg,out n)) {LogOp(T("诊断"),T("数值超出范围。"),COrange);return;}
        if(id==29 && n is not (1 or 2 or 3)) {
            LogOp(T("事件日志"),T("29 1 物理 · 29 2 车辆调整 · 29 3 联机，各自切换。"),CBlue);
            return;
        }
        var (section,key)=id switch {
            29=>(n==1?"240Hz":n==2?"SR_Tweaks":"SR_Coop","EventLog"),
            30=>("SR_Coop","CoopDiagKeepOnToggle"),
            31=>("SR_Coop","CoopDiagSummaryMs"),
            32=>("SR_Coop","CoopDiagMask"),
            33=>("240Hz","PhysicsAutoCapture"),
            34=>("240Hz","AutoCaptureCount"),
            35=>("240Hz","ManualCaptureCount"),
            36=>("240Hz","CaptureCooldownSec"),
            37=>("240Hz","HistorySessions"),
            38=>("240Hz","IncidentDays"),
            _=>throw new ArgumentOutOfRangeException(nameof(id))
        };
        var v=draft.Values[(section,key)];
        if(id==29 || (v.F.Kind=="bool" && arg==null)) n=v.Current==1?0:1;
        if(n<0 || !v.F.CanWriteRaw(n)) {
            LogOp(T("诊断"),T("{0} · 输入 {1} 和有效整数，推荐范围 {2} {3}", SimpleName(v), id, LimitsText(v.F), v.F.Unit),COrange);
            return;
        }
        if(TryChange(v,n))
        {
            string extra = v.F.IsOutOfRecommendedRange(n) ? T("（超出推荐范围）") : "";
            LogOp(T("诊断"),$"{section} · {SimpleName(v)} → {v.F.Label(n)}{extra}", v.F.IsOutOfRecommendedRange(n) ? COrange : CGold);
        }
    }

    WrapPanel RecorderNumber(Row row, Value value, Func<string, bool, Action, Button>? create = null,
        Action<decimal, FrameworkElement>? apply = null)
    {
        var strip = new WrapPanel();
        if (!detailed)
        {
            decimal effective = ConfigLocked ? value.F.Default : value.Current;
            foreach (var (caption, n) in value.F.Options)
            {
                void Select()
                {
                    if (apply != null) apply(n, strip);
                    else ChangeChild(row, value, n);
                }
                var choice = create != null ? create(caption, effective == n, Select)
                    : MakeBtn($"[{caption}]", CText, Select);
                if (create == null)
                {
                    choice.FontSize = 13;
                    choice.Margin = new Thickness(0, 1, 6, 1);
                    MarkChoice(choice, effective == n);
                }
                choice.Tag = n;
                DescribeButton(choice, row, value, caption, n);
                strip.Children.Add(choice);
            }
        }
        strip.Children.Add(SingleSetting(row, value));
        return strip;
    }

    WrapPanel DiagnosticDomains(Row row, Value mask)
    {
        decimal Effective(Value v)=>ConfigLocked?v.F.Default:v.Current;
        if(!detailed)
        {
            var pair=new WrapPanel();
            int current=(int)Effective(mask);
            const int known=0xff; // coop_diag.h reserves the high byte.
            foreach(var (caption,on) in new[]{(T("开"),true),(T("关"),false)})
            {
                var choice=MakeBtn($"[{caption}]",on?CGreen:CText,null);
                choice.Tag=on;
                choice.Margin=new Thickness(0,1,6,1);
                MarkChoice(choice,((current & known)!=0)==on);
                choice.ToolTip=on?T("开启全部联机诊断类别"):T("关闭联机诊断类别，不关闭联机模块");
                choice.Click+=(_,_)=>{
                    if(!CanInvoke(choice)) return;
                    int bits=(int)mask.Current;
                    if(ConfigLocked) { DenyEdit(choice,T("联机范围")); return; }
                    if(!TryChange(mask,on ? bits|known : bits & ~known)) return;
                    LogOp(T("诊断"),T("联机范围 · ")+caption,CGold);
                    Refresh();
                    ShowInfo(row,mask);
                };
                pair.Children.Add(choice);
            }
            return pair;
        }
        var domains = new WrapPanel();
        bool geek = DetailGeekTheme;
        foreach (var (bit, label) in new[] { (1, "MESH"), (2, "RS"), (4, "REPL"), (8, "OWN"), (16, "SYNC"), (32, "TXCAP"), (64, "WHEEL"), (128, "SYS") })
        {
            bool on = ((int)Effective(mask) & bit) != 0;
            var b = MakeBtn($"[{(on ? "√" : "·")} {label}]",
                on ? (geek ? "#73E2B8" : CGreen) : (geek ? "#7989B0" : CText), null);
            b.Margin = new Thickness(0, 1, 6, 1);
            b.Click += (_, _) => {
                if (!CanInvoke(b)) return;
                if (ConfigLocked) { DenyEdit(b, label); return; }
                if (!TryChange(mask, (int)mask.Current ^ bit)) return;
                LogOp(T("诊断"), T("联机范围 · ") + mask.Current, CGold);
                Refresh();
            };
            domains.Children.Add(b);
        }
        domains.Children.Add(SingleSetting(row,mask));
        return domains;
    }

    void RecorderOptions()
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool geek = DetailGeekTheme;
        decimal Effective(Value v) => ConfigLocked ? v.F.Default : v.Current;
        Row OwnerOf(Value v) => rows.Single(r => r.Values.Contains(v));
        Button Toggle(Value v, string caption)
        {
            bool on = Effective(v) == 1;
            string fg = sb ? "#8A909A" : ov ? "#C89090" : geek ? (on ? "#73E2B8" : "#FAB387") : (on ? CGreen : CText);
            var button = MakeBtn($"[{caption} {v.F.Label(Effective(v))}]", fg, null);
            button.Margin = new Thickness(0, 1, 6, 1);
            button.Click += (_, _) => {
                if (!CanInvoke(button)) return;
                if (ConfigLocked) { DenyEdit(button, caption); return; }
                if (!Flip(v)) return;
                LogOp(T("诊断"), caption + " · " + v.F.Label(v.Current), CGold);
                Refresh();
            };
            DescribeSwitch(button, OwnerOf(v), v);
            return button;
        }
        void Number(int id, string title, string key, string section = "240Hz")
        {
            var v = draft.Values[(section, key)];
            var edit = RecorderNumber(OwnerOf(v), v);
            edit.HorizontalAlignment = HorizontalAlignment.Left;
            string timing = LiveReloadFeedback.IsRestartField(v.F) ? T("需重启游戏生效") : T("当场生效");
            AddRecorderRow(id, title, $"{Effective(v)} {v.F.Unit} · {timing}", edit);
        }
        var events = new WrapPanel();
        foreach (string section in new[] { "240Hz", "SR_Tweaks", "SR_Coop" })
            events.Children.Add(Toggle(draft.Values[(section, "EventLog")], section.Replace("SR_", "")));
        AddRecorderRow(29, T("事件日志"), T("需开启对应模块日志"), events);
        AddRecorderRow(30, T("临时停用时保留诊断"), T("联机模块临时关闭时仍保留诊断"), Toggle(draft.Values[("SR_Coop", "CoopDiagKeepOnToggle")], T("保留")));
        Number(31, T("汇总间隔"), "CoopDiagSummaryMs", "SR_Coop");
        var mask = draft.Values[("SR_Coop", "CoopDiagMask")];
        AddRecorderRow(32, T("联机范围"), detailed ? T("掩码 ") + Effective(mask) : T("联机诊断记录"),
            DiagnosticDomains(OwnerOf(mask), mask));
        AddRecorderRow(33, T("物理自动抓拍"), T("独立于联机 · 当场生效"), Toggle(draft.Values[("240Hz", "PhysicsAutoCapture")], T("自动")));
        Number(34, T("物理自动抓拍上限"), "AutoCaptureCount");
        Number(35, T("手动抓拍上限"), "ManualCaptureCount");
        Number(36, T("同类抓拍冷却"), "CaptureCooldownSec");
        Number(37, T("历史局数"), "HistorySessions");
        Number(38, T("现场保留期"), "IncidentDays");

        var note = Txt(T("※ 现场保留期 0 天表示永久保留；正数允许终端自动释放到期现场，导出的反馈包保留。"),
            sb ? "#8A909A" : ov ? "#E89888" : geek ? "#FAB387" : COrange, 12, wrap: true);
        note.Margin = new Thickness(4, 6, 4, 6);
        StageContent.Children.Add(note);

        // 呼应 EvidenceOverlay 的纯字符档案入口卡片
        var ctaDock = new DockPanel { LastChildFill = true };
        var ctaBtn = MakeBtn(T("⟦ 查看日志占用与异常现场 ⟧"),
            sb ? "#FFE66D" : ov ? CGold : geek ? "#73E2B8" : "#7CD0CC",
            () => OpenEvidence(this),
            sb ? "#22262E" : ov ? "#341010" : geek ? "#122B29" : "#10282A",
            new Thickness(12, 6, 12, 6),
            hoverInfoTitle: T("日志占用与异常现场"),
            hoverMeta: T("现场档案管理 · 导出 / 释放"),
            hoverBody: T("查看当前局次各日志文件占用与已保全的异常现场，支持导出 ZIP 或释放旧现场。"));
        ctaBtn.FontWeight = FontWeights.Bold;
        DockPanel.SetDock(ctaBtn, Dock.Right);
        ctaDock.Children.Add(ctaBtn);

        var ctaInfo = new StackPanel { VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 12, 0) };
        ctaInfo.Children.Add(Txt(T("◈ 现场档案与磁盘占用 · EVIDENCE ARCHIVE"),
            sb ? "#D4D8E0" : ov ? "#FF8888" : geek ? "#7DCFFF" : "#7CD0CC", 12.5, true));
        ctaInfo.Children.Add(Txt(T("核对本局日志文件大小与已保全异常现场，支持导出反馈或手动释放。"),
            sb ? "#8E949E" : ov ? "#C49090" : geek ? "#8FA0CC" : "#9AA8AE", 12, wrap: true));
        ctaDock.Children.Add(ctaInfo);

        StageContent.Children.Add(new Border
        {
            Background = Ink(sb ? "#15181E" : ov ? "#1E0808" : geek ? "#111726" : "#081012"),
            BorderBrush = Ink(sb ? "#3E4450" : ov ? "#6E2828" : geek ? "#2B4668" : "#28585C"),
            BorderThickness = new Thickness(1),
            Padding = new Thickness(12, 8, 12, 8),
            Margin = new Thickness(2, 2, 2, 6),
            Child = ctaDock
        });
    }

    string? evidenceBin;
    ConfigCopy? evidenceCopy;
    PluginTools.Incident[] evidenceItems = [];
    PluginTools.Incident? selectedIncident;
    bool evidenceBusy => coordinator.IsReading(ReadDomain.Evidence) || coordinator.IsWriteActive(WriteOperationKind.EvidenceWrite);
    IInputElement? evidencePrevFocus;

    void InitEvidenceModal()
    {
        EvidenceCloseBtn.Click += (_, _) => CloseEvidence();
        EvidenceRefreshBtn.Click += (_, _) => coordinator.FireAndForget(RefreshEvidenceAsync);
        EvidenceExportBtn.Click += (_, _) => coordinator.FireAndForget(() => ManageEvidenceAsync(false));
        EvidenceRemoveBtn.Click += (_, _) => coordinator.FireAndForget(() => ManageEvidenceAsync(true));
    }

    void ApplyEvidenceTheme()
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool tokyo = DetailTokyoFrame;

        string frameCol = sb ? "#545A66" : ov ? "#9A2C2C" : tokyo ? "#3B4C73" : "#3C7E82";
        string titleCol = sb ? "#D4D8E0" : ov ? "#FF7878" : tokyo ? "#7DCFFF" : "#7CD0CC";
        string cardBg = sb ? "#101216" : ov ? "#160505" : tokyo ? "#0D111C" : "#080B0E";
        string boxBg = sb ? "#15181E" : ov ? "#1E0808" : tokyo ? "#131929" : "#0B1014";
        string boxBd = sb ? "#383D47" : ov ? "#5C1C1C" : tokyo ? "#253354" : "#243238";
        string sepCol = sb ? "#343942" : ov ? "#521A1A" : tokyo ? "#25304A" : "#243438";

        EvidenceOverlay.Background = Ink(ov ? "#DC080202" : "#DC000000");
        EvidenceCard.Background = Ink(cardBg);
        var frameBrush = Ink(frameCol);
        EvidenceTopL.Foreground = EvidenceTopR.Foreground = EvidenceTopM.Foreground =
            EvidenceBotL.Foreground = EvidenceBotR.Foreground = EvidenceBotM.Foreground =
            EvidenceRailL.Foreground = EvidenceRailR.Foreground =
            EvidenceFootRailL.Foreground = EvidenceFootRailR.Foreground = frameBrush;
        EvidenceTitle.Foreground = EvidenceTopTag.Foreground = Ink(titleCol);
        EvidenceSep.Foreground = Ink(sepCol);

        EvidenceBinBar.Background = EvidenceUsageBox.Background = EvidenceListBox.Background = EvidenceSummaryBox.Background = Ink(boxBg);
        EvidenceBinBar.BorderBrush = EvidenceUsageBox.BorderBrush = EvidenceListBox.BorderBrush = EvidenceSummaryBox.BorderBrush = Ink(boxBd);
        EvidenceBinText.Foreground = Ink(sb ? "#B8BEC8" : ov ? "#E8C6C6" : tokyo ? "#C4D0F2" : "#A8D0F0");
        EvidenceSessionTag.Foreground = Ink(sb ? "#9CA2AC" : ov ? CGold : tokyo ? "#73E2B8" : "#7CD0CC");
        EvidenceUsageHdr.Foreground = Ink(sb ? "#C4C8D0" : ov ? "#FF8888" : tokyo ? "#7AA2F7" : "#7CD0CC");
        EvidenceIncHdr.Foreground = Ink(sb ? "#C4C8D0" : ov ? CGold : tokyo ? "#FAD975" : CGold);
        EvidenceSummaryHdr.Foreground = Ink(sb ? "#8E949E" : ov ? "#C48888" : tokyo ? "#8FA0CC" : "#7E98A8");
        EvidenceSummaryText.Foreground = Ink(sb ? "#C4C8D0" : ov ? "#ECD0D0" : tokyo ? "#DCE6FF" : "#D4DCE2");

        EvidenceInfoBar.Background = Ink(sb ? "#1B1E24" : ov ? "#260A0A" : tokyo ? "#192038" : "#141108");
        EvidenceInfoBar.BorderBrush = Ink(sb ? "#6E7480" : ov ? "#C84040" : tokyo ? "#7AA2F7" : "#B89030");
        EvidenceInfoText.Foreground = Ink(sb ? "#C8CCD4" : ov ? "#F0B8B8" : tokyo ? "#DCE6FF" : "#E8C878");

        EvidenceCloseBtn.Background = Ink(sb ? "#22262E" : ov ? "#341010" : tokyo ? "#1B2945" : "#1A2228");
        EvidenceCloseBtn.Foreground = Ink(sb ? "#DCE0E8" : ov ? CGold : tokyo ? "#E6EEFF" : "#E2E8EE");
        EvidenceRefreshBtn.Foreground = Ink(sb ? "#C4C8D0" : ov ? "#F0A888" : tokyo ? "#7DCFFF" : "#7CD0CC");
        EvidenceExportBtn.Foreground = Ink(sb ? "#FFE66D" : ov ? CGold : tokyo ? "#FAD975" : CGold);
        EvidenceRemoveBtn.Foreground = Ink(sb ? "#D89898" : ov ? "#FF7878" : tokyo ? "#F38BA8" : "#EF8585");
    }

    void RenderEvidenceUsage(string raw)
    {
        EvidenceUsageRows.Children.Clear();
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool tokyo = DetailTokyoFrame;
        string[] lines = raw.Replace("\r\n", "\n").Split('\n', StringSplitOptions.RemoveEmptyEntries);
        if (lines.Length == 0)
        {
            EvidenceSessionTag.Text = "";
            EvidenceUsageRows.Children.Add(Txt(T("暂无占用记录。"), "#8A909C", 12.5));
            return;
        }
        bool isStructured = lines.Length >= 2 && lines[1].Contains(T("文件名"));
        if (!isStructured)
        {
            EvidenceSessionTag.Text = T("状态待确认");
            foreach (string l in lines)
            {
                var tb = Txt(l, l.Contains(T("待确认")) || l.Contains(T("失败")) ? COrange : "#C8D0D8", 12.5, wrap: true);
                tb.Margin = new Thickness(0, 1, 0, 1);
                EvidenceUsageRows.Children.Add(tb);
            }
            return;
        }

        EvidenceSessionTag.Text = "◈ " + lines[0].Trim();
        Grid MakeRow(string c0, string c1, string c2, string col0, string col1, string col2, bool bold, string? rowBg)
        {
            var g = new Grid { Margin = new Thickness(0, 1, 0, 1) };
            g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(210) });
            g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(170) });
            g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            var t0 = Txt(c0, col0, bold ? 12 : 12.5, bold);
            var t1 = Txt(c1, col1, bold ? 12 : 12.5, bold);
            var t2 = Txt(c2, col2, bold ? 12 : 12.5, bold);
            t0.FontFamily = t1.FontFamily = new System.Windows.Media.FontFamily("Consolas");
            Grid.SetColumn(t0, 0); Grid.SetColumn(t1, 1); Grid.SetColumn(t2, 2);
            g.Children.Add(t0); g.Children.Add(t1); g.Children.Add(t2);
            if (rowBg != null) g.Background = Ink(rowBg);
            return g;
        }

        string hdrCol = sb ? "#8E949E" : ov ? "#C48888" : tokyo ? "#7989B0" : "#7E94A0";
        EvidenceUsageRows.Children.Add(MakeRow(T("文件名"), T("已用 / 上限 (MiB)"), T("剩余与状态"), hdrCol, hdrCol, hdrCol, true, null));
        EvidenceUsageRows.Children.Add(new Border
        {
            Height = 1,
            Background = Ink(sb ? "#2E333C" : ov ? "#4A1818" : tokyo ? "#23304F" : "#1E2B30"),
            Margin = new Thickness(0, 3, 0, 4)
        });

        string zebra = sb ? "#1A1E25" : ov ? "#260B0B" : tokyo ? "#182136" : "#0F151A";
        for (int i = 2; i < lines.Length; i++)
        {
            string[] parts = lines[i].Split("    ", StringSplitOptions.RemoveEmptyEntries);
            string name = parts.Length > 0 ? parts[0] : lines[i];
            string used = parts.Length > 1 ? parts[1] : "";
            string state = parts.Length > 2 ? parts[2] : (used.Contains(T("无法读取")) || used.Contains(T("未确认")) ? used : "");
            if (parts.Length == 2 && (used.Contains(T("无法读取")) || used.Contains(T("未确认")))) used = "-";

            bool isFull = state.Contains(T("已写满"));
            bool isWarn = state.Contains(T("无法读取")) || state.Contains(T("未确认"));
            string stateLabel = isFull ? "▲ " + state : isWarn ? "○ " + state : "● " + state;
            string stateCol = isFull ? CRed : isWarn ? COrange : (sb ? "#98D4AA" : tokyo ? "#73E2B8" : CGreen);
            string nameCol = sb ? "#C8CCD4" : ov ? "#ECD0D0" : tokyo ? "#DCE6FF" : "#D4DCE2";
            string usedCol = sb ? "#9CA2AC" : ov ? "#D0A0A0" : tokyo ? "#A8B8E0" : "#A8B8C0";
            EvidenceUsageRows.Children.Add(MakeRow(name, used, stateLabel, nameCol, usedCol, stateCol, false, i % 2 == 1 ? zebra : null));
        }
    }

    void RenderEvidenceIncidents()
    {
        EvidenceIncidentList.Children.Clear();
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool tokyo = DetailTokyoFrame;
        if (evidenceItems.Length == 0)
        {
            var empty = Txt(T("(´・ω・`) 当前目录没有已保全的异常现场压缩包。"), sb ? "#8E949E" : ov ? "#C48888" : tokyo ? "#8FA0CC" : "#8A96A0", 12.5, wrap: true);
            empty.Margin = new Thickness(6, 6, 6, 6);
            EvidenceIncidentList.Children.Add(empty);
            EvidenceSummaryText.Text = T("暂无异常现场；当游戏异常退出并自动保全后，可在此查看摘要、导出反馈包或释放空间。");
            EvidenceExportBtn.IsEnabled = EvidenceRemoveBtn.IsEnabled = false;
            return;
        }

        string selBg = sb ? "#252932" : ov ? "#3A1212" : tokyo ? "#1D2C4A" : "#18282C";
        string selFg = sb ? "#ECEFF4" : ov ? CGold : tokyo ? "#FAD975" : CGold;
        string itemFg = sb ? "#B8BEC8" : ov ? "#E8C6C6" : tokyo ? "#D0DCFA" : "#CCD6DC";

        for (int i = 0; i < evidenceItems.Length; i++)
        {
            var item = evidenceItems[i];
            bool picked = ReferenceEquals(item, selectedIncident);
            var row = new DockPanel();
            var regBadge = Txt(item.Registered ? (item.Migrated ? T("⟦已迁移⟧") : T("⟦已登记⟧")) : T("⟦未登记⟧"),
                item.Registered ? (item.Migrated ? CGold : (tokyo ? "#73E2B8" : CGreen)) : COrange, 11.5, picked);
            DockPanel.SetDock(regBadge, Dock.Right);
            row.Children.Add(regBadge);
            var label = Txt($"{(picked ? "▸ " : "  ")}[{i + 1}] {item}", picked ? selFg : itemFg, 12.5, picked);
            label.TextTrimming = TextTrimming.CharacterEllipsis;
            row.Children.Add(label);

            var btn = new Button
            {
                Style = (Style)Resources["EraPanelBtn"],
                Content = row,
                HorizontalContentAlignment = HorizontalAlignment.Stretch,
                Background = Ink(picked ? selBg : "Transparent"),
                Padding = new Thickness(6, 4, 6, 4),
                Margin = new Thickness(0, 1, 0, 1)
            };
            var captured = item;
            btn.Click += (_, _) => {
                if (evidenceBusy) return;
                selectedIncident = captured;
                RenderEvidenceIncidents();
            };
            EvidenceIncidentList.Children.Add(btn);
        }

        EvidenceSummaryText.Text = selectedIncident?.Summary ?? T("选择上方保全现场后显示本局摘要。");
        EvidenceExportBtn.IsEnabled = !evidenceBusy && selectedIncident != null;
        EvidenceRemoveBtn.IsEnabled = !evidenceBusy && selectedIncident != null;
    }

    async Task RefreshEvidenceAsync()
    {
        if (coordinator.IsWriteActive(WriteOperationKind.EvidenceWrite) || evidenceBin is not string bin) return;
        if (!coordinator.TryBeginRead(ReadDomain.Evidence, out var lease, rejectIfWriteActive: false) || lease == null) return;
        var activeCopy = evidenceCopy;
        EvidenceRefreshBtn.IsEnabled = EvidenceExportBtn.IsEnabled = EvidenceRemoveBtn.IsEnabled = false;
        EvidenceInfoText.Text = T("正在核对本地日志占用与保全现场…");
        string? expected = activeCopy == null && reading.Bin == bin && reading.Running ? reading.Session : null;
        try
        {
            using (lease)
            {
                string usageText;
                try { usageText = await Task.Run(() => PluginTools.Usage(bin, expected, activeCopy), lease.Token); }
                catch (OperationCanceledException)
                {
                    if (lease.IsScopeCurrent && !stopped)
                        EvidenceInfoText.Text = T("已取消核对本地现场。");
                    return;
                }
                catch (Exception e) { usageText = T("占用情况待确认 · ") + e.Message; }
                if (!lease.IsCurrent) return;
                RenderEvidenceUsage(usageText);

                var result = await Task.Run(() => PluginTools.Incidents(bin, activeCopy), lease.Token);
                if (!lease.IsCurrent) return;
                evidenceItems = result.Items;
                selectedIncident = evidenceItems.Length > 0 ? evidenceItems[0] : null;
                EvidenceInfoText.Text = T("保全现场 {0} 份 · 无法核实 {1} 份。导出仅写入本机，不会自动上传。", result.Items.Length, result.Skipped);
            }
        }
        catch (OperationCanceledException)
        {
            if (lease.IsScopeCurrent && !stopped)
                EvidenceInfoText.Text = T("已取消核对本地现场。");
        }
        catch (Exception e)
        {
            if (!lease.IsCurrent) return;
            evidenceItems = [];
            selectedIncident = null;
            EvidenceInfoText.Text = T("未能核对现场 · ") + e.Message;
        }
        finally
        {
            if (lease.IsScopeCurrent && !stopped)
            {
                EvidenceRefreshBtn.IsEnabled = true;
                RenderEvidenceIncidents();
            }
        }
    }

    async Task ManageEvidenceAsync(bool release)
    {
        if (coordinator.IsWriteActive(WriteOperationKind.EvidenceWrite) || evidenceBin is not string bin || selectedIncident is not { } item) return;
        var activeCopy = evidenceCopy;
        string extraNote = !item.Registered
            ? T("\n\n⚠ 提示：此现场缺少或未通过密封登记，已按压缩包内容核对，确认后将一并删除。")
            : item.Migrated
                ? T("\n\nℹ 提示：此现场曾随目录迁移/换盘，已按内容 SHA-256 校验通过。")
                : "";
        if (release && !await ConfirmAsync(T("永久释放保全现场"),
            T("确认永久删除此保全包？\n\n{0}{1}\n\n保留已导出的反馈包和退出报告，此操作不可撤销。", item, extraNote),
            EraDialogTone.Danger, T("确认永久删除"), T("取消保留"), T("⟦ 释放现场 ⟧"))) return;
        if (!coordinator.TryBeginWrite(WriteOperationKind.EvidenceWrite, out var lease) || lease == null) return;
        EvidenceRefreshBtn.IsEnabled = EvidenceExportBtn.IsEnabled = EvidenceRemoveBtn.IsEnabled = false;
        bool shouldRefresh = false;
        using (lease)
        {
            try
            {
                string result = await Task.Run(() => PluginTools.ManageIncident(bin, item, release, activeCopy));
                if (!lease.IsCurrent) return;
                if (release)
                {
                    if (incident?.Archive == item.Path) incident = null;
                    drawMonitor?.Invoke();
                    shouldRefresh = true;
                }
                else
                {
                    EvidenceInfoText.Text = T("已导出至本机（请检查隐私后自行发送）：\n") + result;
                    RecordLocalSave(T("异常现场"), T("保全现场反馈包已导出至本机（未上传）"), result, CGold);
                }
            }
            catch (Exception e)
            {
                if (lease.IsCurrent)
                    EvidenceInfoText.Text = T("操作失败 · ") + e.Message;
            }
        }
        if (stopped) return;
        if (shouldRefresh)
        {
            await RefreshEvidenceAsync();
            return;
        }
        EvidenceRefreshBtn.IsEnabled = true;
        RenderEvidenceIncidents();
    }

    void OpenEvidence(Window parent)
    {
        CloseTerminalNav();
        string? bin = gameBin ?? copy?.Root ?? draft.Version?.DirectoryPath;
        ConfigCopy? activeCopy = gameBin == null ? copy : null;
        if (bin == null)
        {
            string? picked = PickFolder(T("选择游戏根目录、Sources\\Bin 或配置副本目录（查看日志占用与异常现场）"));
            if (picked == null) return;
            bin = PluginTools.TryResolveLogSourceDirectory(picked);
            if (!File.Exists(Path.Combine(bin, "SnowRunner.exe")))
                activeCopy = new ConfigCopy(bin);
        }
        coordinator.InvalidateReadDomain(ReadDomain.Evidence);
        evidencePrevFocus = Keyboard.FocusedElement;
        evidenceBin = bin;
        evidenceCopy = activeCopy;
        EvidenceBinText.Text = (activeCopy != null ? T("▸ 目标副本：") : T("▸ 目标目录：")) + bin;
        EvidenceBinText.ToolTip = bin;
        ApplyEvidenceTheme();
        ScrambleTo(EvidenceTitle, T("◈ □ 日志占用与异常现场 □ ◈"), 380);
        EvidenceScroll.ScrollToTop();
        EvidenceOverlay.Visibility = Visibility.Visible;
        EvidenceCloseBtn.Focus();
        coordinator.FireAndForget(RefreshEvidenceAsync);
    }

    internal void ShowEvidenceDemoForTest(string bin, string usageText, PluginTools.Incident[] items)
    {
        CloseTerminalNav();
        evidenceBin = bin;
        evidenceItems = items;
        selectedIncident = items.Length > 0 ? items[0] : null;
        EvidenceBinText.Text = T("▸ 目标目录：") + bin;
        ApplyEvidenceTheme();
        RenderEvidenceUsage(usageText);
        EvidenceInfoText.Text = T("保全现场 {0} 份 · 无法核实 0 份。导出仅写入本机，不会自动上传。", items.Length);
        RenderEvidenceIncidents();
        EvidenceScroll.ScrollToTop();
        EvidenceOverlay.Visibility = Visibility.Visible;
        EvidenceCloseBtn.Focus();
    }

    void CloseEvidence()
    {
        if (!EvidenceOverlay.IsVisible) return;
        coordinator.InvalidateReadDomain(ReadDomain.Evidence);
        EvidenceOverlay.Visibility = Visibility.Collapsed;
        var prev = evidencePrevFocus;
        evidencePrevFocus = null;
        if (prev is UIElement el && el.IsVisible && el.IsEnabled) el.Focus();
        else if (Monitoring) MonitorBack.Focus();
        else CmdInput.Focus();
    }
}
