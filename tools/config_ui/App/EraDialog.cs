using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Media;

public partial class EraWindow
{
    enum EraDialogTone { Confirm, Success, Restore, Warning, Danger }

    sealed record DialogPalette(
        string OverlayBg, string CardBg, string FrameCol, string TitleCol,
        string SepCol, string LeadGlyph, string SealText,
        string PrimaryBg, string PrimaryFg, string SecondaryBg, string SecondaryFg,
        string HintFg, bool DoubleFrame);

    TaskCompletionSource<bool>? activeDialog;
    bool dialogIsConfirm;
    Button? dialogPrimaryBtn;
    Button? dialogSecondaryBtn;
    IInputElement? dialogPrevFocus;
    string dialogCaption = "";
    EraDialogTone dialogTone = EraDialogTone.Confirm;
    string? dialogCustomSeal;

    DialogPalette TonePalette(EraDialogTone tone)
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool tokyo = DetailTokyoFrame;

        string overlay = ov ? "#DC080202" : (tone == EraDialogTone.Warning ? "#DC080400" : "#DC000000");
        string secBg = sb ? "#22262E" : ov ? "#301010" : tokyo ? "#18223A" : "#221E10";
        string secFg = sb ? "#DCE0E8" : ov ? "#F0D0D0" : tokyo ? "#DCE6FF" : "#DCDCDC";
        string hintFg = sb ? "#8E949E" : ov ? "#B88484" : tokyo ? "#7989B0" : "#7A7A7A";

        return tone switch
        {
            EraDialogTone.Success => tokyo
                ? new("#DC000000", "#0C1520", "#3E8C88", "#73E2B8", "#203C46", "✦", T("⟦ 完成 ⟧"), "#122B29", "#73E2B8", secBg, secFg, hintFg, false)
                : new("#D8000000", sb ? "#101417" : "#06100A", "#3E8A58", "#7AD896", "#1E462C", "✦", T("⟦ 完成 ⟧"), "#142E1B", "#88E098", secBg, secFg, hintFg, false),
            EraDialogTone.Restore => tokyo
                ? new("#DC000000", "#0C1422", "#4B86B8", "#7DCFFF", "#213654", "◄◄", T("⟦ 恢复 ⟧"), "#132940", "#7DCFFF", secBg, secFg, hintFg, true)
                : new("#DC000000", sb ? "#101518" : "#060E0F", "#3E888C", "#7CD0CC", "#1E4448", "◄◄", T("⟦ 恢复 ⟧"), "#102C2E", "#8AE0DC", secBg, secFg, hintFg, true),
            EraDialogTone.Warning => tokyo
                ? new("#DC000000", "#16141F", "#B88450", "#FAB387", "#3A2F42", "▲", T("⟦ 提醒 ⟧"), "#2D221C", "#FAD975", secBg, secFg, hintFg, true)
                : new(overlay, ov ? "#180A06" : "#120B04", "#B06A22", "#F0A040", "#4A2C10", "▲", T("⟦ 提醒 ⟧"), "#342008", "#F5B860", secBg, secFg, hintFg, true),
            EraDialogTone.Danger => tokyo
                ? new("#DC060308", "#180E18", "#B84C68", "#F38BA8", "#422032", "⚠", T("⟦ 警告 ⟧"), "#341624", "#F38BA8", secBg, secFg, hintFg, true)
                : new("#DC080202", "#120303", "#B82C2C", "#F06868", "#4A1C1C", "⚠", T("⟦ 警告 ⟧"), "#3A1010", "#FF8080", secBg, secFg, hintFg, true),
            _ => sb
                ? new("#DC000000", "#12151B", "#545A66", "#D4D8E0", "#323740", "◈", T("⟦ 确认 ⟧"), "#1E3228", "#88E098", secBg, secFg, hintFg, true)
                : ov
                    ? new("#DC080202", "#160505", "#9A2C2C", CGold, "#4E1B1B", "◈", T("⟦ 确认 ⟧"), "#3A1414", "#FFD780", secBg, secFg, hintFg, true)
                    : tokyo
                        ? new("#DC000000", "#0D111C", "#3B4C73", "#7DCFFF", "#25304A", "◈", T("⟦ 确认 ⟧"), "#122B29", "#73E2B8", secBg, secFg, hintFg, true)
                        : new("#DC000000", "#0B0A05", "#A08230", CGold, "#3C3216", "◈", T("⟦ 确认 ⟧"), "#142E1B", "#88E098", secBg, secFg, hintFg, true)
        };
    }

    void RefreshDialogTheme()
    {
        if (!DialogOverlay.IsVisible) return;
        ApplyDialogChrome(dialogCaption, dialogTone, dialogCustomSeal, animateTitle: false);
        var p = TonePalette(dialogTone);
        if (dialogPrimaryBtn != null)
        {
            dialogPrimaryBtn.Background = Ink(p.PrimaryBg);
            dialogPrimaryBtn.Foreground = Ink(p.PrimaryFg);
        }
        if (dialogSecondaryBtn != null)
        {
            dialogSecondaryBtn.Background = Ink(p.SecondaryBg);
            dialogSecondaryBtn.Foreground = Ink(p.SecondaryFg);
        }
        DialogKeyHint.Foreground = Ink(p.HintFg);
    }

    void InitDialogRails()
    {
        var dRail = string.Join("\n", Enumerable.Repeat("║", 90));
        DialogRailL.Text = DialogRailR.Text = dRail;
        DialogFootRailL.Text = DialogFootRailR.Text = "║\n║\n║\n║\n║\n║";
    }

    void ApplyDialogChrome(string caption, EraDialogTone tone, string? customSeal = null, bool animateTitle = true)
    {
        var p = TonePalette(tone);
        DialogOverlay.Background = Ink(p.OverlayBg);
        DialogCard.Background = Ink(p.CardBg);

        string hLine = new(p.DoubleFrame ? '═' : '─', 120);
        string vRail = p.DoubleFrame ? "║" : "│";
        var frameBrush = Ink(p.FrameCol);

        DialogTopL.Text = p.DoubleFrame ? "╔═ " : "┌─ ";
        DialogTopR.Text = p.DoubleFrame ? "╗" : "┐";
        DialogTopM.Text = " " + hLine;
        DialogBotL.Text = p.DoubleFrame ? "╚" : "└";
        DialogBotR.Text = p.DoubleFrame ? "╝" : "┘";
        DialogBotM.Text = hLine;
        DialogRailL.Text = DialogRailR.Text = string.Join("\n", Enumerable.Repeat(vRail, 90));
        DialogFootRailL.Text = DialogFootRailR.Text = string.Join("\n", Enumerable.Repeat(vRail, 8));

        DialogTopL.Foreground = DialogTopR.Foreground = DialogTopM.Foreground =
            DialogBotL.Foreground = DialogBotR.Foreground = DialogBotM.Foreground =
            DialogRailL.Foreground = DialogRailR.Foreground =
            DialogFootRailL.Foreground = DialogFootRailR.Foreground = frameBrush;

        DialogTitle.Foreground = Ink(p.TitleCol);
        DialogTopTag.Text = " " + (customSeal ?? p.SealText) + " ";
        DialogTopTag.Foreground = Ink(p.TitleCol);
        DialogSep.Foreground = Ink(p.SepCol);
        DialogKeyHint.Foreground = Ink(p.HintFg);

        string fullTitle = $"{p.LeadGlyph} □ {caption} □ {p.LeadGlyph}";
        if (animateTitle) ScrambleTo(DialogTitle, fullTitle, 420);
        else DialogTitle.Text = fullTitle;
    }

    void BuildPlainDialogBody(string body, EraDialogTone tone)
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool tokyo = DetailTokyoFrame;
        string sepFg = tone == EraDialogTone.Danger ? (tokyo ? "#422032" : "#3C1818")
            : (sb ? "#323740" : ov ? "#4E1B1B" : tokyo ? "#25304A" : "#262626");
        string pathBg = sb ? "#161920" : ov ? "#1E0909" : tokyo ? "#131929" : "#060A0E";
        string pathFg = sb ? "#B8BEC8" : ov ? "#F0C8C8" : tokyo ? "#7DCFFF" : "#A8D0F0";
        string leadFg = sb ? "#DCE0E8" : ov ? "#F4DCDA" : tokyo ? "#DCE6FF" : "#E0E0E0";
        string bodyFg = sb ? "#B8BEC8" : ov ? "#DDB8B8" : tokyo ? "#C4D0F2" : "#C4C4C4";
        string warnFg = tokyo ? "#FAB387" : COrange;

        DialogBody.Children.Clear();
        string[] blocks = body.Replace("\r\n", "\n").Split("\n\n", StringSplitOptions.RemoveEmptyEntries);
        for (int i = 0; i < blocks.Length; i++)
        {
            string block = blocks[i].Trim();
            if (block.Length == 0) continue;
            if (i > 0)
            {
                DialogBody.Children.Add(new TextBlock
                {
                    Text = new string('┄', 96),
                    Foreground = Ink(sepFg),
                    FontSize = 11,
                    Margin = new Thickness(0, 6, 0, 6),
                    ClipToBounds = true
                });
            }

            foreach (string rawLine in block.Split('\n'))
            {
                string line = rawLine.TrimEnd();
                if (line.Length == 0) continue;
                string trim = line.TrimStart();
                if (trim.StartsWith("◇ ", StringComparison.Ordinal))
                {
                    DialogBody.Children.Add(BuildAdvisoryCard(AdvisoryKind.Copy, T("⟦ 仅作用于副本 ⟧"), T("◇ 独立副本环境 · 可继续操作"), trim[2..].Trim()));
                    continue;
                }
                if (trim.StartsWith("⚡ ", StringComparison.Ordinal))
                {
                    DialogBody.Children.Add(BuildAdvisoryCard(AdvisoryKind.Running, T("⟦ 当场热重载 ⟧"), T("⚡ 游戏运行中 · 可继续操作"), trim[2..].Trim()));
                    continue;
                }
                if (trim.StartsWith("✎ ", StringComparison.Ordinal))
                {
                    DialogBody.Children.Add(BuildAdvisoryCard(AdvisoryKind.Draft, T("⟦ 保留草稿 ⟧"), T("✎ 未保存草稿提示"), trim[2..].Trim()));
                    continue;
                }
                bool isPath = line.Contains(":\\") || line.StartsWith("\\\\");
                bool isWarn = line.Contains("[WARN]") || line.Contains("⚠") || line.Contains(T("冲突")) || line.Contains(T("退出游戏"));
                string fg = isWarn ? warnFg : (isPath ? pathFg : (i == 0 ? leadFg : bodyFg));
                if (isPath)
                {
                    var box = new Border
                    {
                        Background = Ink(pathBg),
                        Padding = new Thickness(8, 5, 8, 5),
                        Margin = new Thickness(0, 2, 0, 2),
                        Child = Txt("▸ " + line, fg, 12.5, false, true)
                    };
                    DialogBody.Children.Add(box);
                }
                else
                {
                    var tb = Txt(line, fg, 13, false, true);
                    tb.LineHeight = 21;
                    tb.Margin = new Thickness(0, 1, 0, 1);
                    DialogBody.Children.Add(tb);
                }
            }
        }
    }

    void BuildSaveDialogBody(string root, string[] fileNames, Value[] changes)
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool tokyo = DetailTokyoFrame;
        string hdrCol = sb ? "#9CA2AC" : ov ? "#D88888" : tokyo ? "#7AA2F7" : "#8A8258";
        string pathBg = sb ? "#161920" : ov ? "#1E0808" : tokyo ? "#131929" : "#070804";
        string pathFg = sb ? "#C8CED8" : ov ? "#F0C8C8" : tokyo ? "#7DCFFF" : "#A8D2F0";
        string statTitleCol = sb ? "#D4D8E0" : ov ? CGold : tokyo ? "#FAD975" : CGold;
        string countCol = tokyo ? "#73E2B8" : "#88E098";
        string metaCol = tokyo ? "#A8B8DC" : "#B8B8B8";
        string modTagCol = tokyo ? "#CBA6F7" : "#78A8C8";
        string oldValCol = tokyo ? "#7989B0" : "#8E8E8E";
        string arrowCol = tokyo ? "#7AA2F7" : CGoldDim;
        string newValCol = tokyo ? "#73E2B8" : "#70D890";
        string nameCol = tokyo ? "#DCE6FF" : "#E2E2E2";
        string keyCol = tokyo ? "#6777A3" : "#6C6C6C";
        string moreCol = tokyo ? "#8FA0CC" : "#989070";
        string warnBg = tokyo ? "#231A26" : "#201006";
        string warnFg = tokyo ? "#FAB387" : "#F5A848";
        string sepCol = sb ? "#323740" : ov ? "#4E1B1B" : tokyo ? "#25304A" : "#383018";
        string tipWarnCol = tokyo ? "#FAD975" : "#F0B048";
        string tipMainCol = tokyo ? "#C4D0F2" : "#B8C4B8";
        string tipSubCol = tokyo ? "#8FA0CC" : "#9E9E9E";

        DialogBody.Children.Clear();

        // 1) 目标目录铭牌
        var dirBox = new StackPanel { Margin = new Thickness(0, 0, 0, 8) };
        dirBox.Children.Add(Txt(EditingCopy ? T("╭─ ◇ 目标副本目录") : T("╭─ ◈ 目标游戏目录 · TARGET BIN"), hdrCol, 12));
        var pathRow = new Border
        {
            Background = Ink(pathBg),
            Padding = new Thickness(10, 5, 10, 5),
            Margin = new Thickness(0, 2, 0, 0),
            Child = Txt("│ " + root, pathFg, 12.5, false, true)
        };
        dirBox.Children.Add(pathRow);
        DialogBody.Children.Add(dirBox);

        // 2) 改动统计头
        var statLine = new WrapPanel { Margin = new Thickness(0, 2, 0, 6) };
        statLine.Children.Add(Txt(T("■ 待写入修改："), statTitleCol, 13, true));
        statLine.Children.Add(Txt(T("共 {0} 项", changes.Length), countCol, 13, true));
        statLine.Children.Add(Txt(T("（涉及 {0} 份 INI：{1}）", fileNames.Length, string.Join(" / ", fileNames)), metaCol, 12.5, false, true));
        DialogBody.Children.Add(statLine);

        // 3) 分色改动明细（前 12 条）
        var listHost = new StackPanel { Margin = new Thickness(2, 0, 0, 4) };
        foreach (var v in changes.Take(12))
        {
            var row = rows.FirstOrDefault(r => r.Values.Contains(v));
            string child = row != null ? ChildLabel(v) : "";
            string title = row == null ? v.F.Key
                : (child.Length == 0 || child == v.F.Key ? row.Title : $"{row.Title} · {child}");
            var line = new DockPanel { Margin = new Thickness(0, 2, 0, 2) };

            var modTag = Txt($"[{v.Source}]", modTagCol, 12);
            modTag.Width = 108;
            DockPanel.SetDock(modTag, Dock.Left);
            line.Children.Add(modTag);

            var diffVal = new TextBlock { FontSize = 12.5, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(8, 0, 0, 0) };
            diffVal.Inlines.Add(new Run(v.Append ? T("新增键") : v.F.Label(v.Opening)) { Foreground = Ink(oldValCol) });
            diffVal.Inlines.Add(new Run("  →  ") { Foreground = Ink(arrowCol) });
            diffVal.Inlines.Add(new Run(v.F.Label(v.Current)) { Foreground = Ink(newValCol), FontWeight = FontWeights.Bold });
            DockPanel.SetDock(diffVal, Dock.Right);
            line.Children.Add(diffVal);

            var nameBlock = new TextBlock { FontSize = 12.5, VerticalAlignment = VerticalAlignment.Center, TextWrapping = TextWrapping.Wrap };
            nameBlock.Inlines.Add(new Run(title) { Foreground = Ink(nameCol) });
            if (title != v.F.Key)
                nameBlock.Inlines.Add(new Run($"  ({v.F.Key})") { Foreground = Ink(keyCol), FontSize = 11.5 });
            line.Children.Add(nameBlock);

            listHost.Children.Add(line);
        }
        if (changes.Length > 12)
        {
            var more = Txt(T("… 其余 {0} 项已省略，完整逐项差异可在 [900] 查看改动 核对。", changes.Length - 12), moreCol, 12, false, true);
            more.Margin = new Thickness(0, 4, 0, 0);
            listHost.Children.Add(more);
        }
        DialogBody.Children.Add(listHost);

        // 4) 关联存档/地形风险警告（如有）
        var warnings = changes.Select(v => v.F.DisplaySaveWarning).Where(w => w.Length > 0).Distinct().ToArray();
        if (warnings.Length > 0)
        {
            var warnBox = new Border
            {
                Background = Ink(warnBg),
                Padding = new Thickness(10, 6, 10, 6),
                Margin = new Thickness(0, 6, 0, 2)
            };
            var ws = new StackPanel();
            foreach (string w in warnings)
            {
                var wt = Txt("⚠ " + w, warnFg, 12.5, false, true);
                wt.LineHeight = 19;
                ws.Children.Add(wt);
            }
            warnBox.Child = ws;
            DialogBody.Children.Add(warnBox);
        }

        // 5) 醒目非阻断状态卡与操作须知区块
        DialogBody.Children.Add(new TextBlock
        {
            Text = new string('┄', 96),
            Foreground = Ink(sepCol),
            FontSize = 11,
            Margin = new Thickness(0, 8, 0, 6),
            ClipToBounds = true
        });
        string[] restartItems = changes.Where(c => c.F.Reload == "重启").Select(c => ChildLabel(c)).Distinct().ToArray();
        if (EditingCopy)
        {
            DialogBody.Children.Add(BuildAdvisoryCard(
                AdvisoryKind.Copy,
                T("⟦ 仅作用于副本 ⟧"),
                T("◇ 独立副本保存 · 可继续操作"),
                T("本次保存仅写入当前副本目录，不会修改真实游戏配置文件。")));
        }
        else if (PluginTools.RescuePhase(seenRescueGame) == GamePhase.Running)
        {
            DialogBody.Children.Add(BuildAdvisoryCard(
                AdvisoryKind.Running,
                restartItems.Length > 0 ? T("⟦ 部分需重启 ⟧") : T("⟦ 当场热重载 ⟧"),
                T("⚡ 检测到游戏正在运行 · 可继续保存"),
                restartItems.Length > 0
                    ? T("除 {0} 需重启游戏生效外，其余改动保存后当场热重载生效（关闭自动监听时请点「立即重载配置」或按 Ctrl+F9）。", string.Join("、", restartItems))
                    : T("保存后将当场热重载生效（关闭自动监听时请点「立即重载配置」或按 Ctrl+F9）。")));
        }
        else
        {
            DialogBody.Children.Add(BuildAdvisoryCard(
                AdvisoryKind.Info,
                restartItems.Length > 0 ? T("⟦ 含重启生效项 ⟧") : T("⟦ 支持热重载 ⟧"),
                T("◈ 保存生效时机"),
                restartItems.Length > 0
                    ? T("除 {0} 需重启游戏生效外，其余改动在游戏运行中均支持保存后当场热重载生效。", string.Join("、", restartItems))
                    : T("写入后即时落盘；游戏运行中修改同样支持当场热重载生效。")));
        }
        var tips = new StackPanel { Margin = new Thickness(2, 2, 0, 0) };
        tips.Children.Add(Txt(T("▸ 写入前自动备份原文件至 SR_Plugin\\Backups（自动轮换保留最近 5 组）。"), tipMainCol, 12, false, true));
        if (!EditingCopy) tips.Children.Add(Txt(T("▸ 恢复配置无法撤销已写入存档的地形变化。"), tipSubCol, 12, false, true));
        foreach (TextBlock t in tips.Children) t.Margin = new Thickness(0, 1, 0, 1);
        DialogBody.Children.Add(tips);
    }

    Task<bool> OpenDialogAsync(string caption, EraDialogTone tone, Action populateBody,
        bool isConfirm, string primaryLabel, string? secondaryLabel = null, string? customSeal = null)
    {
        if (activeDialog != null)
        {
            activeDialog.TrySetResult(false);
            activeDialog = null;
        }
        dialogPrevFocus = Keyboard.FocusedElement;
        dialogIsConfirm = isConfirm;
        dialogCaption = caption;
        dialogTone = tone;
        dialogCustomSeal = customSeal;
        ApplyDialogChrome(caption, tone, customSeal);
        populateBody();

        var p = TonePalette(tone);
        DialogActions.Children.Clear();
        dialogPrimaryBtn = null;
        dialogSecondaryBtn = null;

        var tcs = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        activeDialog = tcs;

        if (isConfirm)
        {
            var confirmBtn = new Button
            {
                Style = (Style)Resources["EraBtn"],
                Content = $"⟦ 1 {primaryLabel} ⟧",
                Background = Ink(p.PrimaryBg),
                Foreground = Ink(p.PrimaryFg),
                FontWeight = FontWeights.Bold,
                FontSize = 13.5,
                Padding = new Thickness(12, 6, 12, 6),
                Margin = new Thickness(0, 0, 10, 0)
            };
            confirmBtn.Click += (_, _) => CloseDialog(true);
            dialogPrimaryBtn = confirmBtn;

            var cancelBtn = new Button
            {
                Style = (Style)Resources["EraBtn"],
                Content = $"⟦ 0 {secondaryLabel ?? T("取消返回")} ⟧",
                Background = Ink(p.SecondaryBg),
                Foreground = Ink(p.SecondaryFg),
                FontSize = 13.5,
                Padding = new Thickness(12, 6, 12, 6)
            };
            cancelBtn.Click += (_, _) => CloseDialog(false);
            dialogSecondaryBtn = cancelBtn;

            DialogActions.Children.Add(confirmBtn);
            DialogActions.Children.Add(cancelBtn);
            DialogKeyHint.Text = T("快捷键：[1] 确认  ·  [0 / Esc] 取消  ·  Enter 执行当前聚焦项");
        }
        else
        {
            var okBtn = new Button
            {
                Style = (Style)Resources["EraBtn"],
                Content = $"⟦ 0 {primaryLabel} ⟧",
                Background = Ink(p.PrimaryBg),
                Foreground = Ink(p.PrimaryFg),
                FontWeight = FontWeights.Bold,
                FontSize = 13.5,
                Padding = new Thickness(14, 6, 14, 6)
            };
            okBtn.Click += (_, _) => CloseDialog(true);
            dialogPrimaryBtn = okBtn;
            DialogActions.Children.Add(okBtn);
            DialogKeyHint.Text = T("快捷键：[0 / Enter / Esc] 关闭提示");
        }

        DialogScroll.ScrollToTop();
        DialogOverlay.Visibility = Visibility.Visible;
        (isConfirm ? dialogSecondaryBtn : dialogPrimaryBtn)?.Focus();
        return tcs.Task;
    }

    void CloseDialog(bool result)
    {
        if (!DialogOverlay.IsVisible && activeDialog == null) return;
        DialogOverlay.Visibility = Visibility.Collapsed;
        var tcs = activeDialog;
        activeDialog = null;
        DialogBody.Children.Clear();
        DialogActions.Children.Clear();
        dialogPrimaryBtn = dialogSecondaryBtn = null;
        var prev = dialogPrevFocus;
        dialogPrevFocus = null;
        if (prev is UIElement el && el.IsVisible && el.IsEnabled) el.Focus();
        else if (SettingsPanel.IsVisible) ChooseBin.Focus();
        else CmdInput.Focus();
        tcs?.TrySetResult(result);
    }

    bool HandleDialogKeyDown(KeyEventArgs e)
    {
        if (!DialogOverlay.IsVisible) return false;
        if (Keyboard.Modifiers != ModifierKeys.None || Keyboard.FocusedElement is ComboBox { IsDropDownOpen:true }) return true;
        if (e.IsRepeat && e.Key is Key.Escape or Key.D0 or Key.D1 or Key.NumPad0 or Key.NumPad1) return true;
        if (e.Key == Key.Escape)
        {
            CloseDialog(!dialogIsConfirm);
            e.Handled = true;
            return true;
        }
        if (Keyboard.FocusedElement is TextBox or ComboBox) return true;
        if (dialogIsConfirm)
        {
            if (e.Key is Key.D0 or Key.NumPad0) { CloseDialog(false); e.Handled = true; return true; }
            if (e.Key is Key.D1 or Key.NumPad1) { CloseDialog(true); e.Handled = true; return true; }
            return false;
        }
        if (e.Key is Key.D0 or Key.NumPad0 or Key.Enter)
        {
            CloseDialog(true);
            e.Handled = true;
            return true;
        }
        return false;
    }

    Task<bool> ConfirmAsync(string caption, string body, EraDialogTone tone = EraDialogTone.Confirm,
        string? confirmLabel = null, string? cancelLabel = null, string? seal = null) =>
        OpenDialogAsync(caption, tone, () => BuildPlainDialogBody(body, tone), true, confirmLabel ?? T("确认执行"), cancelLabel ?? T("取消返回"), seal);

    Task<bool> ConfirmSaveAsync(SavePlan plan, Value[] changes) =>
        OpenDialogAsync(T("备份并保存") + Destination, EraDialogTone.Confirm,
            () => BuildSaveDialogBody(plan.Root, plan.Files.Select(f => f.Target).ToArray(), changes),
            true, T("备份并保存"), T("取消返回"), T("⟦ 903 保存 ⟧"));

    Task ShowNoticeAsync(string caption, string body, EraDialogTone tone = EraDialogTone.Success,
        string? okLabel = null, string? seal = null) =>
        OpenDialogAsync(caption, tone, () => BuildPlainDialogBody(body, tone), false, okLabel ?? T("确定"), null, seal);
}
