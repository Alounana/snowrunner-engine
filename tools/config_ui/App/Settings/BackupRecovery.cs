using System.IO;
using System.Diagnostics;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Win32;

public partial class EraWindow
{
    async Task ShowBackups()
    {
        var activeCopy = copy;
        if (await GetTargetRootAsync() is not string bin) return;
        StartSettingsBusyVisual(T("正在读取备份列表…"));
        Report(T("正在读取备份列表…"), bin);
        var list = await Task.Run(() => PluginTools.ListBackups(bin, activeCopy));
        StopSettingsBusyVisual();
        RenderBackups(bin, list);
    }

    void RenderBackups(string bin, PluginTools.BackupRow[] rows)
    {
        Report(T("恢复备份 · {0} 份 · 最新在前", rows.Length), T("暂无备份。可先点「备份配置」保存当前 INI。"));
        if (rows.Length == 0)
        {
            ShowSettingsDecor(SettingsDecorKind.BackupEmpty, lockBanner: true);
            SetSettingsFlavor(T("暂无可用备份 · 可先点左侧「备份配置」保存当前 INI"));
            return;
        }
        ShowSettingsDecor(SettingsDecorKind.BackupList, T("共找到 {0} 份可用备份，按本机时间从新到旧排列。", rows.Length), lockBanner: true);
        SetSettingsFlavor(T("已列出 {0} 份备份 · 点「全部」或单个 INI 预览恢复", rows.Length), "#7CD0CC");
        Diagnosis.Visibility = SettingsReport.Visibility = CopySettingsReportBtn.Visibility = Visibility.Collapsed;
        BackupScroll.Visibility = Visibility.Visible;
        BackupScroll.ScrollToTop();
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool tokyo = detailed && !sb && !ov;
        string hdrCol = sb ? "#9CA2AC" : ov ? "#F08888" : tokyo ? "#7DCFFF" : "#6AA8AA";
        string subCol = sb ? "#8A909C" : ov ? "#C49090" : tokyo ? "#8FA0CC" : "#9A9A9A";
        string branchCol = sb ? "#545A66" : ov ? "#6E2828" : tokyo ? "#3B4C73" : "#4C6A6C";
        string timeCol = sb ? "#D4D8E0" : ov ? "#F0D2D2" : tokyo ? "#DCE6FF" : "#E0E0E0";
        string countCol = sb ? "#8A909C" : ov ? "#B88484" : tokyo ? "#7989B0" : "#889A9E";
        string allBtnFg = sb ? "#FFE66D" : ov ? "#FFD780" : tokyo ? "#73E2B8" : CGold;
        string allBtnBg = sb ? "#22262E" : ov ? "#341212" : tokyo ? "#122B29" : "#221D0D";
        string fileBtnFg = sb ? "#B8BEC8" : ov ? "#E0A8A8" : tokyo ? "#7AA2F7" : "#8CC4F0";
        string fileBtnBg = sb ? "#1A1E26" : ov ? "#260C0C" : tokyo ? "#162038" : "#0F171E";
        string cardBgEven = sb ? "#14171D" : ov ? "#1E0808" : tokyo ? "#121828" : "#090E10";
        string cardBgOdd = sb ? "#111419" : ov ? "#190606" : tokyo ? "#0F1523" : "#070B0D";
        string cardHover = sb ? "#1D212A" : ov ? "#2A0C0C" : tokyo ? "#1A2540" : "#101B20";
        string cardBorder = sb ? "#313640" : ov ? "#4E1B1B" : tokyo ? "#23304F" : "#1E3034";
        string pillBg = sb ? "#1E222A" : ov ? "#2C0E0E" : tokyo ? "#18223A" : "#101C20";

        var header = Txt(T("┏━ ◄◄ 备份磁带库 · 按时间倒序 ━━━━━━━━━━━━━━━━━━━━━━━━━━━"), hdrCol, 12);
        header.Margin = new Thickness(0, 2, 0, 4);
        BackupRows.Children.Add(header);
        var intro = Txt(T("  点「全部」或单个文件名预览差异，确认后先备份当前文件再恢复。"), subCol, 12.5, wrap: true);
        intro.Margin = new Thickness(0, 0, 0, 6);
        BackupRows.Children.Add(intro);

        for (int i = 0; i < rows.Length; i++)
        {
            var row = rows[i];
            bool last = i == rows.Length - 1;
            string kindCol = row.Kind switch { "手动" => tokyo ? "#FAD975" : CGold, "自动" => tokyo ? "#73E2B8" : "#7CD0CC", _ => "#9A9A9A" };
            string accentCol = sb ? "#6E7480" : ov ? "#C84848" : kindCol;

            var cardStack = new StackPanel();
            var topRow = new DockPanel { Margin = new Thickness(0, 0, 0, 5) };

            var fileCount = Txt(T("共 {0} 份 INI", row.Files.Length), countCol, 11.5);
            fileCount.VerticalAlignment = VerticalAlignment.Center;
            DockPanel.SetDock(fileCount, Dock.Right);
            topRow.Children.Add(fileCount);

            var leftMeta = new WrapPanel { VerticalAlignment = VerticalAlignment.Center };
            var branch = Txt(last ? "└─ " : "├─ ", branchCol, 13);
            branch.VerticalAlignment = VerticalAlignment.Center;
            leftMeta.Children.Add(branch);

            var time = Txt($"{row.TimeUtc.ToLocalTime():yyyy-MM-dd HH:mm:ss}  ", timeCol, 13, true);
            time.FontFamily = new System.Windows.Media.FontFamily("Consolas");
            time.ToolTip = row.Directory;
            time.VerticalAlignment = VerticalAlignment.Center;
            leftMeta.Children.Add(time);

            var kindPill = new Border
            {
                Background = Ink(pillBg),
                BorderBrush = Ink(cardBorder),
                BorderThickness = new Thickness(1),
                Padding = new Thickness(5, 0, 5, 1),
                VerticalAlignment = VerticalAlignment.Center,
                ToolTip = row.Directory,
                Child = Txt($"⟦{row.Kind}⟧", kindCol, 11.5, true)
            };
            leftMeta.Children.Add(kindPill);
            topRow.Children.Add(leftMeta);
            cardStack.Children.Add(topRow);

            var actions = new WrapPanel { Margin = new Thickness(22, 0, 0, 0) };
            void Add(string? file)
            {
                bool isAll = file == null;
                var button = MakeBtn($"[{file ?? "全部"}]", isAll ? allBtnFg : fileBtnFg,
                    () => RunSettingsRead(() => PreviewBackup(bin, row.Directory, file)),
                    isAll ? allBtnBg : fileBtnBg,
                    new Thickness(7, 3, 7, 3));
                button.FontSize = 12.5;
                if (isAll) button.FontWeight = FontWeights.Bold;
                button.Margin = new Thickness(0, 1, 8, 1);
                button.ToolTip = row.Directory;
                actions.Children.Add(button);
            }
            Add(null);
            foreach (string name in row.Files) Add(name);
            cardStack.Children.Add(actions);

            var restBg = Ink(i % 2 == 0 ? cardBgEven : cardBgOdd);
            var hoverBg = Ink(cardHover);
            var inner = new Border
            {
                Background = restBg,
                BorderBrush = Ink(cardBorder),
                BorderThickness = new Thickness(0, 1, 1, 1),
                Padding = new Thickness(10, 7, 10, 7),
                Child = cardStack
            };
            var dock = new DockPanel();
            var strip = new Border { Width = 3, Background = Ink(accentCol) };
            DockPanel.SetDock(strip, Dock.Left);
            dock.Children.Add(strip);
            dock.Children.Add(inner);

            var card = new Border
            {
                Margin = new Thickness(0, 0, 4, 6),
                ToolTip = row.Directory,
                Child = dock
            };
            card.MouseEnter += (_, _) => inner.Background = hoverBg;
            card.MouseLeave += (_, _) => inner.Background = restBg;
            BackupRows.Children.Add(card);
        }
    }

    async Task PreviewBackup(string bin, string source, string? only)
    {
        var activeCopy = copy;
        StartSettingsBusyVisual(T("正在核对备份清单与文件校验…"));
        Report(T("正在核对备份…"), source);
        var plan = await Task.Run(() => PluginTools.PreviewRestore(bin, source, only, activeCopy));
        StopSettingsBusyVisual();
        if (plan == null)
        {
            string rescueNote = OverrideLocked ? T("▲ 当前处于 [666] 救援模式：个人 INI 改动将于解除救援后生效。\n\n") : "";
            ShowImport(await Task.Run(() => PluginTools.PreviewIni(bin, source, only == null ? null : [only], activeCopy)),
                rescueNote + T("备份缺少校验清单，仅按导入方式合并兼容的配置值，保留当前注释和其他键。\n\n"));
            BackToBackups.Visibility = Visibility.Visible;
            return;
        }
        string scopeNote = activeCopy != null ? T("\n◇ 目标为独立副本，恢复仅作用于当前副本，不影响真实游戏。") : "";
        string noticeBlock = string.IsNullOrWhiteSpace(plan.Notice) ? "" : "\n\n" + plan.Notice;
        string details = T("备份 {0}\n目标 {1}{2}\n\n", source, bin, scopeNote) +
            string.Join("\n", plan.Files.Select(f => f.Missing
                ? T("{0}    缺失 → {1} 字节（将从备份补回）", f.Target, f.After.Length)
                : T("{0}    {1} → {2} 字节", f.Target, f.Before.Length, f.After.Length))) +
            noticeBlock;
        if (plan.Files.Length == 0)
        {
            Report(T("所选配置与备份一致"), details);
            ShowSettingsDecor(SettingsDecorKind.ImportSame, T("所选文件与这份备份内容完全一致，无需恢复。"), lockBanner: true);
            SetSettingsFlavor(T("当前配置与备份一致，未做任何写入"), CGreen);
            BackToBackups.Visibility = Visibility.Visible;
            return;
        }
        Report(T("恢复预览 · 尚未写入"), details + T("\n\n确认后将先自动备份当前现场再恢复以上文件，其他 INI 保持不变。"));
        ShowSettingsDecor(SettingsDecorKind.ImportPreview, T("准备恢复 {0} 份配置，确认后先备份当前文件再替换。", plan.Files.Length),
            lockBanner: true, pillText: T("◄◄ 恢复预览"), pillColor: "#7CD0CC");
        SetSettingsFlavor(T("恢复预览就绪：将替换 {0} 份 INI（尚未写入）", plan.Files.Length), "#7CD0CC");
        BackToBackups.Visibility = Visibility.Visible;
        pendingSave = plan;
        pendingSaveIsCommentRewrite = false;
        ApplyImport.Content = T("◄◄ [备份当前配置并恢复] ◄◄");
        ApplyImport.Visibility = Visibility.Visible;
    }
}
