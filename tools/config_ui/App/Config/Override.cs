public partial class EraWindow
{
    int CountTotalChanges() => session.CountTotalChanges();
    Dictionary<Field, decimal> trialPreview => session.TrialPreview;
    void ReadTrialPreview()
    {
        trialPreview.Clear();
        if (rescueState is not { Locked: true, Conflict: "", Last.Case.Policy: "normal" } || draft.Version == null) return;
        try
        {
            var values = host.ReadTrialValues(draft.Version.DirectoryPath, rescueState.Last.Case, copy);
            ApplyTrialPreview(values);
        }
        catch (Exception) { trialPreview.Clear(); }
    }

    void ApplyTrialPreview(Dictionary<(string, string), decimal>? values) => session.ApplyTrialPreview(values);

    bool testCautious { get => session.TestCautious; set => session.TestCautious = value; }
    uint testDisableMask { get => session.TestDisableMask; set => session.TestDisableMask = value; }
    Dictionary<Field, string> fieldSections => session.FieldSections;
    bool CautiousActive => session.CautiousActive(workspace.AllowInMemoryFallback);

    uint ActiveDisableMask => session.ActiveDisableMask(workspace.AllowInMemoryFallback);

    static int ModuleMaskBit(string section) => WorkspaceSession.ModuleMaskBit(section);

    bool IsModuleDisabledInRescue(string section) =>
        session.IsModuleDisabledInRescue(section, workspace.AllowInMemoryFallback);

    bool IsCategoryDisabledInRescue(int page) =>
        session.IsCategoryDisabledInRescue(page, workspace.AllowInMemoryFallback);

    bool IsMaskForcedOff(Field field) =>
        session.IsMaskForcedOff(field, workspace.AllowInMemoryFallback);

    bool ForcedOff(Field field) =>
        session.ForcedOff(field, workspace.AllowInMemoryFallback);

    string DescribeActiveDisableMask() =>
        session.DescribeActiveDisableMask(workspace.AllowInMemoryFallback);

    // Directory badges describe policy as well as edits. Saving and [900] use the draft alone plus the rescue marker.
    bool DirectoryChanged(Value value) => session.DirectoryChanged(value, workspace.AllowInMemoryFallback);

    decimal LockedValue(Field field) => session.LockedValue(field, workspace.AllowInMemoryFallback);

    void ApplyRedModalPalette(bool release)
    {
        bool sb = StandbyLocked;
        bool tokyo = !sb && detailed;

        var frameBrush = Ink(sb ? "#545A66" : tokyo ? (release ? "#45B8A8" : "#D95384") : (release ? "#388A58" : "#B82C2C"));
        var sepBrush = Ink(sb ? "#323740" : tokyo ? (release ? "#215058" : "#522646") : (release ? "#1E462E" : "#4A1C1C"));
        string overlayBg = sb ? "#DC000000" : tokyo ? (release ? "#DC050E14" : "#DC0C0814") : (release ? "#DC030A06" : "#DC080202");
        string cardBg = sb ? "#12151B" : tokyo ? (release ? "#0D1A22" : "#151022") : (release ? "#07130C" : "#120303");
        string boxBg = sb ? "#181C24" : tokyo ? (release ? "#11242E" : "#1D152E") : (release ? "#0B1E14" : "#1A0A0C");
        string boxBd = sb ? "#3E4450" : tokyo ? (release ? "#2B6870" : "#643054") : (release ? "#26583A" : "#5C2424");
        string titleCol = sb ? "#D4D8E0" : tokyo ? (release ? "#73E2B8" : "#FF8AB4") : (release ? "#7CE09C" : "#F06060");
        string leadCol = sb ? "#C4C8D0" : tokyo ? (release ? "#C2E4EC" : "#D8CAE8") : (release ? "#BCE0C8" : "#DCBBBB");
        string sec1Col = sb ? "#D4D8E0" : tokyo ? (release ? "#73E2B8" : "#FAD975") : (release ? "#88E098" : CGold);
        string policyCol = sb ? "#A6ACB6" : tokyo ? (release ? "#A4CCD8" : "#C4B4D8") : (release ? "#A8C8B4" : "#C8B8B8");
        string sec2Col = sb ? "#B8BEC8" : tokyo ? (release ? "#7DCFFF" : "#F38BA8") : (release ? "#82DC9E" : "#F08080");
        string sec2NoteCol = sb ? "#9096A2" : tokyo ? (release ? "#8CB8C4" : "#A892B8") : (release ? "#88B098" : "#B08888");
        string btnBg = sb ? "#1D212A" : tokyo ? (release ? "#142B34" : "#241936") : (release ? "#0E2618" : "#221010");
        string btnFg = sb ? "#FFE66D" : tokyo ? (release ? "#73E2B8" : "#FAD975") : (release ? "#88E098" : CGold);
        string subBtnBg = sb ? "#181C23" : tokyo ? (release ? "#11222A" : "#1E152C") : (release ? "#0C1E14" : "#1B0E0E");
        string subBtnFg = sb ? "#C4C8D0" : tokyo ? (release ? "#9CE4D4" : "#E0C4E8") : (release ? "#A8D8B8" : "#E0B898");
        string cancelBg = sb ? "#232730" : tokyo ? (release ? "#172E3A" : "#281C3C") : (release ? "#122B1C" : "#2A1414");
        string cancelFg = sb ? "#DCE0E8" : tokyo ? "#DCE6FF" : "#E6DAD8";
        string linkCol = sb ? "#9AA2B0" : tokyo ? "#7DCFFF" : (release ? "#7AD8C8" : "#85CEFF");

        RedOverlay.Background = Ink(overlayBg);
        RedModalCard.Background = Ink(cardBg);
        RedTopL.Foreground = RedTopR.Foreground = RedTopM.Foreground =
            RedBotL.Foreground = RedBotR.Foreground = RedBotM.Foreground =
            RedRailL.Foreground = RedRailR.Foreground = frameBrush;
        RedSep1.Foreground = RedSep2.Foreground = RedSep3.Foreground = sepBrush;
        RedModalTitle.Foreground = RedTopTag.Foreground = Ink(titleCol);
        RedTopTag.Text = sb ? T(" ⟦ 待启动 ⟧ ") : release ? T(" ⟦ 解除救援 ⟧ ") : T(" ⟦ 666 救援 ⟧ ");
        RedModalLead.Foreground = Ink(leadCol);
        RedKaomojiBox.Background = Ink(boxBg);
        RedKaomojiBox.BorderBrush = Ink(sb ? "#5A606E" : tokyo ? (release ? "#45B8A8" : "#D95384") : (release ? "#388A58" : "#B83030"));
        RedKaomoji.Foreground = Ink(sb ? "#C8CCD4" : tokyo ? (release ? "#8CF0CC" : "#FAD975") : (release ? "#98F0B4" : "#F4C890"));
        RedSection1Title.Foreground = Ink(sec1Col);
        RedPolicyNote.Foreground = Ink(policyCol);
        RedSection2Title.Foreground = Ink(sec2Col);
        RedSection2Note.Foreground = Ink(sec2NoteCol);

        RedReport.Background = Ink(boxBg);
        RedReport.BorderBrush = Ink(boxBd);
        RedReport.Foreground = Ink(sb ? "#D4D8E0" : tokyo ? "#DCE6FF" : "#EEE0DF");
        RedReport.CaretBrush = Ink(btnFg);

        RedScope.Background = RedModes.Background = Ink(boxBg);
        RedScope.BorderBrush = RedModes.BorderBrush = Ink(boxBd);
        RedModesNote.Foreground = Ink(sb ? "#C4C8D0" : tokyo ? "#FAD975" : "#E8C878");
        RescueProgress.Background = Ink(sb ? "#1E222A" : tokyo ? "#192038" : "#24160A");
        RescueProgress.BorderBrush = Ink(sb ? "#545A66" : tokyo ? "#7AA2F7" : "#8A5E24");
        RescueStep.Foreground = StopRescueRead.Foreground = Ink(sb ? "#FFE66D" : tokyo ? "#7DCFFF" : "#FFE080");

        RedVisit.Background = RedFeedback.Background = RedNormal.Background = RedSwitch.Background = RedCheckBtn.Background = Ink(btnBg);
        RedVisit.Foreground = RedFeedback.Foreground = RedNormal.Foreground = RedSwitch.Foreground = RedCheckBtn.Foreground = Ink(btnFg);
        RedEndScene.Background = RedGaps.Background = Ink(subBtnBg);
        RedEndScene.Foreground = RedGaps.Foreground = Ink(subBtnFg);
        RedCancelBtn.Background = Ink(cancelBg);
        RedCancelBtn.Foreground = Ink(cancelFg);
        RedDetail.Foreground = Ink(sb ? "#C4C8D0" : tokyo ? "#FAD975" : (release ? "#A8E0B8" : "#E8C878"));
        RedLinksLabel.Foreground = Ink(sb ? "#8E949E" : tokyo ? "#8FA0CC" : "#988484");
        foreach (var link in RescueLinks.Children.OfType<System.Windows.Controls.Button>())
            link.Foreground = Ink(linkCol);
        RefreshRescueCardThemes();
    }

    void TriggerSpCascade()
    {
        cascadeGate = true;
        cascadeRowIds.Clear();
        foreach (var r in rows.Where(r => StandardRescue.Terrain(r.Switch.F.Key)))
            cascadeRowIds.Add(r.Id);
    }
}
