using System.Windows;

public partial class EraWindow
{
    async Task LoadRescuePage(string bin)
    {
        int generation = scenePage;
        var source = draft;
        var previous = rescueState;
        var activeCopy = copy;
        bool seen = seenRescueGame;
        RedConfirmBtn.Visibility = RedSkipSceneBtn.Visibility = RedSaveNewSceneBtn.Visibility =
            RedStartModes.Visibility = RedVisit.Visibility = RedModes.Visibility = RedDetail.Visibility =
            RedEndScene.Visibility = RedGaps.Visibility = RedScope.Visibility =
            RedBlockHost.Visibility = RedAdvisoryHost.Visibility = Visibility.Collapsed;
        RedBlockHost.Children.Clear();
        RedAdvisoryHost.Children.Clear();
        RedMode.ItemsSource = null;
        RedSection2Note.Text = RedSection2Title.Text = RedPolicyNote.Text = "";
        RedModalLead.Text = T("正在核对救援记录与现场…");
        exitToken = normalCandidate = null;
        needScene = false;
        try
        {
            var page = await RescueWork(T("核对救援记录与现场"), false,
                ct => Task.Run(() => workspace.ReadRescuePageSync(bin, seen, previous, ct, activeCopy), ct));
            if (generation != scenePage || stopped) return;
            if (draft != source || rescueState != previous || copy != activeCopy || StandbyLocked ||
                coordinator.HasActiveWrite)
            {
                RedModalLead.Text = T("目录或配置已变化，请返回后重新打开救援。");
                return;
            }
            if (page.View != previous)
            {
                session.ApplyRescueView(page.View, page.Trial);
                lastView = null;
                Refresh();
                SetRescueTheme();
            }
            RefreshRescue(page);
        }
        catch (Exception ex)
        {
            if (generation != scenePage || stopped) return;
            RedConfirmBtn.Visibility = RedModes.Visibility = Visibility.Collapsed;
            RedModalLead.Text = ex is OperationCanceledException ? T("已取消读取，请返回后重新打开救援。") : T("救援核对失败 · ") + ex.Message;
        }
    }

    async Task RefreshRescueAfterWrite(string bin)
    {
        var source = draft;
        var previous = rescueState;
        var activeCopy = copy;
        long capturedEpoch = coordinator.Epoch;
        try
        {
            var page = await Task.Run(() => workspace.ReadRescuePageSync(bin, seenRescueGame, previous,
                coordinator.ShutdownToken, activeCopy));
            if (!coordinator.IsCurrent(capturedEpoch) || draft != source || copy != activeCopy ||
                draft.Version?.DirectoryPath != bin) return;
            session.ApplyRescueView(page.View, page.Trial);
            lastView = null;
            Refresh();
        }
        catch (Exception) { /* The committed write remains valid, and the next open retries the read. */ }
    }
}
