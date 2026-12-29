using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Media;

public partial class EraWindow
{
    void DoUndo()
    {
        if (ConfigLocked)
        {
            DenyEdit(null, T("撤销一步"));
            return;
        }
        if (!draft.CanUndo)
        {
            LogOp(T("撤销"), T("没有可撤销的修改"), CGray);
            ShowCmdEcho(T("[提示] 没有可撤销的修改。"), CGray);
            return;
        }
        draft.Undo();
        SyncBulkPausedAfterUndo();
        PlayScreenSweep("rewind");
        LogOp(T("撤销"), T("已撤销上一步修改"), "#70C8C8");
        ShowCmdEcho(T("[倒带撤销] 已回滚上一步参数改动。"), "#70C8C8");
        Refresh();
    }

    void DoReset()
    {
        if (ConfigLocked)
        {
            DenyEdit(null, T("放弃修改"));
            return;
        }
        if (CountTotalChanges() == 0 && !draft.CanUndo)
        {
            LogOp(T("还原"), T("当前没有任何改动"), CGray);
            ShowCmdEcho(T("[提示] 当前没有任何改动。"), CGray);
            return;
        }
        draft.Reset();
        ResetBulkPausedToInitial();
        PlayScreenSweep("rewind");
        LogOp(T("还原"), T("已放弃未保存的修改"), CGold);
        ShowCmdEcho(T("[放弃修改] 已放弃未保存的修改。"), CGold);
        Refresh();
        NotifyLockModeTransition();
    }

    void ApplyDiffTheme()
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool tokyo = DetailTokyoFrame;

        string overlayBg = ov ? "#DC080202" : "#DC000000";
        string cardBg = sb ? "#12151B" : ov ? "#160505" : tokyo ? "#0D111C" : "#0B0A05";
        string frameCol = sb ? "#545A66" : ov ? "#9A2C2C" : tokyo ? "#3B4C73" : "#A08230";
        string titleCol = sb ? "#D4D8E0" : ov ? CGold : tokyo ? "#7DCFFF" : CGold;
        string sepCol = sb ? "#323740" : ov ? "#4E1B1B" : tokyo ? "#25304A" : "#3C3216";
        string noticeCol = sb ? "#B8BEC8" : ov ? "#F5A888" : tokyo ? "#FAB387" : "#E8A040";
        string saveBg = ov ? "#341414" : tokyo ? "#122B29" : "#142E1B";
        string saveFg = ov ? "#FFD780" : tokyo ? "#73E2B8" : "#88E098";
        string closeBg = sb ? "#22262E" : ov ? "#301010" : tokyo ? "#18223A" : "#28220E";
        string closeFg = sb ? "#DCE0E8" : ov ? CGold : tokyo ? "#DCE6FF" : CGold;

        DiffOverlay.Background = Ink(overlayBg);
        DiffCard.Background = Ink(cardBg);
        var frameBrush = Ink(frameCol);
        DiffTopL.Foreground = DiffTopR.Foreground = DiffTopM.Foreground =
            DiffBotL.Foreground = DiffBotR.Foreground = DiffBotM.Foreground =
            DiffRailL.Foreground = DiffRailR.Foreground = frameBrush;
        DiffTitle.Foreground = DiffTopTag.Foreground = Ink(titleCol);
        DiffSep.Foreground = Ink(sepCol);
        DiffNotice.Foreground = Ink(noticeCol);
        DiffSave.Background = Ink(saveBg);
        DiffSave.Foreground = Ink(saveFg);
        DiffClose.Background = Ink(closeBg);
        DiffClose.Foreground = Ink(closeFg);
    }

    void OpenDiff()
    {
        CloseTerminalNav();
        if (StandbyLocked)
        {
            DenyEdit(null, T("[900] 查看改动"));
            return;
        }
        bool ov = OverrideLocked;
        bool tokyo = DetailTokyoFrame;
        string tagCol = ov ? "#D88888" : tokyo ? "#CBA6F7" : CGoldDim;
        string labelCol = ov ? "#ECD0D0" : tokyo ? "#DCE6FF" : CText;
        string deltaCol = tokyo ? "#73E2B8" : CGreen;
        string redCol = tokyo ? "#F38BA8" : CRed;
        string warnCol = tokyo ? "#FAB387" : COrange;
        string emptyCol = tokyo ? "#8FA0CC" : CGray;
        string countCol = ov ? "#C48A8A" : tokyo ? "#8FA0CC" : "#8E8E8E";

        ApplyDiffTheme();
        DiffNotice.Text = EditingCopy ? T("[903] 仅保存到副本 {0}", copy!.Root)
            : !Live ? T("仅预览，不写入游戏。")
            : ov ? T("[666] 救援期间按 [903] 仅写入个人 INI，解除救援后生效；救援与临时开关当场生效。")
            : LiveReloadFeedback.AnyHotReloadDisabled(draft) ? T("部分模块已关闭自动热重载：按 [903] 写入磁盘后需点 [25] 立即重载或重启生效。")
            : T("普通改动用 [903] 保存后自动热重载生效；救援与临时开关同样当场生效。");
        DiffList.Children.Clear();
        int diffIdx = 0;
        void AddLine(string tag, string label, string delta, string color)
        {
            var row = new Grid { Margin = new Thickness(0, 3, 0, 3) };
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(56) });
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            var c0 = Txt(tag, tagCol, 12);
            var c1 = Txt(label, labelCol, 13, wrap: true);
            var c2 = Txt(delta, color, 13, true);
            Grid.SetColumn(c0, 0); Grid.SetColumn(c1, 1); Grid.SetColumn(c2, 2);
            row.Children.Add(c0); row.Children.Add(c1); row.Children.Add(c2);
            AnimateReveal(row, diffIdx++, 42, 340);
            DiffList.Children.Add(row);
        }

        if (forceDefaultOverride)
            AddLine("[666]", T("紧急救援"), RescueStatus, redCol);

        foreach (var value in draft.Changes)
        {
            var row = rows.Single(r => r.Values.Contains(value));
            string suffix = forceDefaultOverride
                ? (value.F.Kind == "bool" && value.Current == 0 && LockedValue(value.F) == 1 ? T(" (救援强制开启)") : T(" (已覆盖)"))
                : "";
            AddLine($"[{row.Id:00}]", $"{row.Title} · {ChildLabel(value)}",
                $"{value.F.Label(value.Opening)} → {value.F.Label(value.Current)}{suffix}", deltaCol);
            if (value.F.DisplaySaveWarning.Length > 0)
                DiffList.Children.Add(Txt(value.F.DisplaySaveWarning, warnCol, 12, wrap: true));
        }

        if (DiffList.Children.Count == 0)
            DiffList.Children.Add(Txt(T("ヽ(✿ﾟ▽ﾟ)ノ 当前没有任何改动。"), emptyCol, 13));

        DiffSave.Visibility = Live && !ConfigLocked && draft.Changes.Any() ? Visibility.Visible : Visibility.Collapsed;
        PopOdometer(DiffCount, T("共 {0} 项状态变更", CountTotalChanges()), countCol);
        DiffOverlay.Visibility = Visibility.Visible;
        LogOp(T("查看"), T("打开改动清单（{0} 项变更）", CountTotalChanges()), tokyo ? "#7AA2F7" : CBlue);
        DiffClose.Focus();
    }

    void CloseDiff()
    {
        DiffOverlay.Visibility = Visibility.Collapsed;
        CmdInput.Focus();
    }
}
