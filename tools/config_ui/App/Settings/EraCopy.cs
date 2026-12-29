using System.IO;
using System.Windows;
using System.Windows.Controls;

public partial class EraWindow
{
    ConfigCopy? copy { get => session.Copy; set => session.Copy = value; }
    bool EditingCopy => session.EditingCopy;
    string Destination => session.Destination;

    async Task ChooseCopyAsync()
    {
        if (PickFolder(T("选择副本根目录（保留 SR_Plugin 相对位置，不含 SnowRunner.exe）")) is string path)
            await OpenCopyAsync(path);
    }

    Task<bool> ConfirmRecovery(string group, SavePlan plan) =>
        ConfirmAsync(T("发现未完成的保存 · 回退到保存前"),
            T("副本目录  {0}\n备份目录  {1}\n\n", plan.Root, group) +
            (plan.Files.Length == 0 ? T("原文件已恢复，只需结束未完成的事务。") :
                string.Join("\n\n", plan.Files.Select(f => f.Describe()))) +
            T("\n\n取消将停止打开并保留现场。"), EraDialogTone.Restore, T("确认回退"), T("保留现场"));

    async Task OpenCopyAsync(string path)
    {
        if (requesting || savingLive) throw new IOException(T("请等待抓拍或保存完成。"));
        var source = new ConfigCopy(path);
        if (!await AllowDiscardAsync()) return;
        var next = await source.OpenAsync(ConfirmRecovery);
        if (next == null || stopped) return;
        coordinator.AdvanceEpoch();
        coordinator.InvalidateReadDomain(ReadDomain.Rescue);
        coordinator.InvalidateReadDomain(ReadDomain.Evidence);
        copy = source;
        previewStandby = false;
        var rescue = host.UseInMemoryFallback
            ? host.InspectRescue(source.Root, source)
            : await Task.Run(() => host.InspectRescue(source.Root, source));
        if (stopped) return;
        BindDraft(next, rescue.Locked);
        rescueState = rescue;
        ReadTrialPreview();
        SetPluginDetected(true);
        SyncSource();
        BinLabel.Text = source.Root;
        BinLabel.ToolTip = source.Root;
        UpdateBinBadge("◇ ", CBlue, T("副本  "), CBlue);
        Report(T("已打开配置副本 · 仅作用于当前副本，不影响真实游戏"),
            T("{0}\n\n[903] 保存、导入/导出/备份/恢复、环境诊断、前端预览、日志打包与 [666] 救援演练均可继续使用，结果仅写入副本目录。\n", source.Root) +
            T("后台游戏监测、抓拍与重载保持独立可用；插件安装/修复/卸载/停用需点右上角「选择目录」切回真实游戏目录。\n\n") +
            string.Join("\n", next.Version!.Layout.Ini.Values.Select(v => v.Display)));
        LogOp(T("副本"), source.Root, CBlue);
    }

    void SyncSource()
    {
        CopyBackups.Visibility = EditingCopy ? Visibility.Visible : Visibility.Collapsed;
        SettingsBinTopTitle.Text = EditingCopy ? T("╭─ ◇ 配置副本 ") : T("╭─ ◈ 游戏目录 · TARGET BIN ");
        TerminalTitle.Text = EditingCopy ? T("SNOWRUNNER 配置副本") :
            SettingsPanel.Visibility == Visibility.Visible ? T("SNOWRUNNER 设置终端") : T("SNOWRUNNER 配置终端");
        Title = TerminalTitle.Text + T(" · ERA 纯字符版") + (EditingCopy ? " · " + copy!.Root : "");
        SyncSettingsChrome();
    }

    void RenderCopyBackups(string[] groups, Action<string> onSelect)
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool tokyo = detailed && !sb && !ov;
        string hdrCol = sb ? "#9CA2AC" : ov ? "#F08888" : tokyo ? "#7DCFFF" : "#6AA8AA";
        string subCol = sb ? "#8A909C" : ov ? "#C49090" : tokyo ? "#8FA0CC" : "#9A9A9A";
        string branchCol = sb ? "#545A66" : ov ? "#6E2828" : tokyo ? "#3B4C73" : "#4C6A6C";
        string badgeCol = tokyo ? "#CBA6F7" : "#7CD0CC";
        string accentCol = sb ? "#6E7480" : ov ? "#C84848" : badgeCol;
        string nameCol = sb ? "#D4D8E0" : ov ? "#F0D2D2" : tokyo ? "#DCE6FF" : "#E0E0E0";
        string btnFg = sb ? "#FFE66D" : ov ? "#FFD780" : tokyo ? "#73E2B8" : CGold;
        string btnBg = sb ? "#22262E" : ov ? "#341212" : tokyo ? "#122B29" : "#221D0D";
        string cardBgEven = sb ? "#14171D" : ov ? "#1E0808" : tokyo ? "#121828" : "#090E10";
        string cardBgOdd = sb ? "#111419" : ov ? "#190606" : tokyo ? "#0F1523" : "#070B0D";
        string cardHover = sb ? "#1D212A" : ov ? "#2A0C0C" : tokyo ? "#1A2540" : "#101B20";
        string cardBorder = sb ? "#313640" : ov ? "#4E1B1B" : tokyo ? "#23304F" : "#1E3034";
        string pillBg = sb ? "#1E222A" : ov ? "#2C0E0E" : tokyo ? "#18223A" : "#101C20";

        Diagnosis.Visibility = SettingsReport.Visibility = CopySettingsReportBtn.Visibility = Visibility.Collapsed;
        BackupRows.Children.Clear();
        BackupScroll.Visibility = Visibility.Visible;
        BackupScroll.ScrollToTop();

        var header = Txt(T("┏━ ◇ 副本备份磁带库 · 共 {0} 组 ━━━━━━━━━━━━━━━━━━━━━", groups.Length), hdrCol, 12);
        header.Margin = new Thickness(0, 2, 0, 4);
        BackupRows.Children.Add(header);
        var intro = Txt(T("  点选「预览并恢复」核对差异，确认后先备份当前副本再覆盖。"), subCol, 12.5, wrap: true);
        intro.Margin = new Thickness(0, 0, 0, 6);
        BackupRows.Children.Add(intro);

        for (int i = 0; i < groups.Length; i++)
        {
            string group = groups[i];
            bool last = i == groups.Length - 1;
            var line = new DockPanel();

            var btn = MakeBtn(T("[预览并恢复]"), btnFg, () => onSelect(group), btnBg, new Thickness(8, 3, 8, 3));
            btn.FontWeight = FontWeights.Bold;
            btn.FontSize = 12.5;
            btn.ToolTip = group;
            DockPanel.SetDock(btn, Dock.Right);
            line.Children.Add(btn);

            var meta = new WrapPanel { VerticalAlignment = VerticalAlignment.Center };
            var branch = Txt(last ? "└─ " : "├─ ", branchCol, 13);
            branch.VerticalAlignment = VerticalAlignment.Center;
            meta.Children.Add(branch);

            var pill = new Border
            {
                Background = Ink(pillBg),
                BorderBrush = Ink(cardBorder),
                BorderThickness = new Thickness(1),
                Padding = new Thickness(5, 0, 5, 1),
                Margin = new Thickness(0, 0, 8, 0),
                VerticalAlignment = VerticalAlignment.Center,
                ToolTip = group,
                Child = Txt(T("⟦副本⟧"), badgeCol, 11.5, true)
            };
            meta.Children.Add(pill);

            var name = Txt(Path.GetFileName(group), nameCol, 13, true);
            name.FontFamily = new System.Windows.Media.FontFamily("Consolas");
            name.ToolTip = group;
            name.VerticalAlignment = VerticalAlignment.Center;
            meta.Children.Add(name);
            line.Children.Add(meta);

            var restBg = Ink(i % 2 == 0 ? cardBgEven : cardBgOdd);
            var hoverBg = Ink(cardHover);
            var inner = new Border
            {
                Background = restBg,
                BorderBrush = Ink(cardBorder),
                BorderThickness = new Thickness(0, 1, 1, 1),
                Padding = new Thickness(10, 7, 10, 7),
                Child = line
            };
            var dock = new DockPanel();
            var strip = new Border { Width = 3, Background = Ink(accentCol) };
            DockPanel.SetDock(strip, Dock.Left);
            dock.Children.Add(strip);
            dock.Children.Add(inner);

            var card = new Border
            {
                Margin = new Thickness(0, 0, 4, 6),
                ToolTip = group,
                Child = dock
            };
            card.MouseEnter += (_, _) => inner.Background = hoverBg;
            card.MouseLeave += (_, _) => inner.Background = restBg;
            BackupRows.Children.Add(card);
        }
    }

    Task ListCopyBackups()
    {
        if (copy is not { } source) return Task.CompletedTask;
        var groups = source.Store().Groups(false);
        Report(T("副本备份 · 选择一组预览差异"), T("没有已完成的备份。"));
        if (groups.Length != 0)
        {
            ShowSettingsDecor(SettingsDecorKind.BackupList, T("共找到 {0} 组副本备份，点选任意组可预览差异并恢复。", groups.Length), lockBanner: true);
            RenderCopyBackups(groups, group => RunSettings(() => RestoreCopyAsync(source, group)));
        }
        return Task.CompletedTask;
    }

    async Task RestoreCopyAsync(ConfigCopy source, string group)
    {
        if (source != copy) throw new IOException(T("请重新核对副本。"));
        if (!await AllowDiscardAsync()) return;
        var store = source.Store();
        var plan = host.UseInMemoryFallback ? store.Preview(group, false) : await Task.Run(() => store.Preview(group, false));
        if (!await ConfirmAsync(T("恢复副本备份"), group + "\n\n" +
            string.Join("\n", plan.Files.Select(f => f.Describe())), EraDialogTone.Restore, T("备份并恢复"))) return;
        StartSettingsBusyVisual(T("正在备份并恢复配置副本…"));
        Report(T("正在备份并恢复副本…"), source.Root);
        var (saved, rescue, reloaded) = await Task.Run(() =>
        {
            var current = store.Preview(group, false);
            if (!current.Files.Select(f => (f.Target, f.Old, f.New)).SequenceEqual(
                plan.Files.Select(f => (f.Target, f.Old, f.New)))) throw new IOException(T("备份已变化，请重新预览。"));
            string done = source.Save(plan);
            var r = PluginTools.InspectRescue(source.Root, source);
            var d = source.Read();
            return (done, r, d);
        });
        if (stopped || source != copy) return;
        StopSettingsBusyVisual();
        string backupPath = ExtractFirstLine(saved, source.Root);
        Report(T("副本已恢复（仅作用于当前副本，不影响真实游戏）"), saved);
        BindDraft(reloaded, rescue.Locked);
        rescueState = rescue;
        ReadTrialPreview();
        Refresh();
        ShowSettingsDecor(SettingsDecorKind.RestoreDone, T("原副本备份：{0}", backupPath), lockBanner: true);
        ScrambleTo(SettingsStatus, T("副本恢复完成"), 520);
        SetSettingsFlavor(T("副本已恢复 · 原副本已备份至：{0}", backupPath), "#7CD0CC");
        RecordLocalSave(T("恢复副本"), T("副本已恢复 · 原副本已自动备份"), backupPath, "#7CD0CC");
    }

    async Task ReloadConflictAsync(ConfigCopy source, string error)
    {
        source.Store().RequireNoPending();
        var fresh = draft.Reopen(out var conflicts);
        string summary = conflicts.Count == 0 ? T("所有改动都可保留。") :
            T("以下冲突项无法保留：\n") + string.Join("\n", conflicts);
        if (!await ConfirmAsync(T("副本保存冲突"), error + "\n\n" + summary, EraDialogTone.Warning,
            T("重读并保留无冲突改动"), T("保留原草稿"))) return;
        BindDraft(fresh);
        Refresh();
    }

    bool RequireGame(string action) => true;
}
