using System.Windows;
using System.Windows.Input;

public partial class EraWindow
{
    // Keep navigation independent of parameter undo and command recall.
    sealed record Place(int Page, int? Group, bool Quick, bool Changed, SwitchStateFilter SwitchFilter, string Query, string? Module, bool NonDefault, bool Settings, bool Monitor);
    sealed class Visit(Place place)
    {
        public Place Place = place;
        public double Offset;
    }

    readonly List<Visit> visits = [];
    int visitIndex = -1;
    bool browsing;

    void BindBrowse()
    {
        PreviewMouseDown += (_, e) => {
            if (e.ChangedButton is not (MouseButton.XButton1 or MouseButton.XButton2)) return;
            e.Handled = true;
            Browse(e.ChangedButton == MouseButton.XButton1 ? -1 : 1);
        };
        PreviewKeyDown += (_, e) => {
            if (Keyboard.Modifiers != ModifierKeys.Alt || e.SystemKey is not (Key.Left or Key.Right)) return;
            e.Handled = true;
            Browse(e.SystemKey == Key.Left ? -1 : 1);
        };
        ListScroll.ScrollChanged += (_, e) => {
            if (!browsing && !Monitoring && visitIndex >= 0 && !visits[visitIndex].Place.Settings && e.OriginalSource == ListScroll)
                visits[visitIndex].Offset = ListScroll.VerticalOffset;
        };
    }

    void TrackPlace()
    {
        if (browsing) return;
        string query = CmdInput.Text.Trim();
        if (navIndex == 0 || IsCommandText(query)) query = "";
        var place = new Place(navIndex, selectedGroup?.Id, quickOnly, onlyChanged, switchFilter, query, detailModule, nonDefaultOnly,
            SettingsPanel.Visibility == Visibility.Visible, Monitoring);
        if (visitIndex >= 0)
        {
            var last = visits[visitIndex].Place;
            if (last == place) return;
            visits.RemoveRange(visitIndex + 1, visits.Count - visitIndex - 1);
            // Successive keystrokes in the same search form one visit.
            if (last.Query.Length > 0 && query.Length > 0 && (last with { Query = query }) == place)
            {
                visits[visitIndex] = new Visit(place);
                return;
            }
        }
        visits.Add(new Visit(place) { Offset = Monitoring ? monitorReturnOffset : ListScroll.VerticalOffset });
        if (visits.Count > 100) visits.RemoveAt(0);
        visitIndex = visits.Count - 1;
    }

    void Browse(int direction)
    {
        if (browsing || settingsBusy || ActiveScope != null) return;
        DismissInlineEditor(commit: true, refresh: false);
        int next = visitIndex + direction;
        if (next < 0 || next >= visits.Count) return;
        browsing = true;
        try
        {
            visitIndex = next;
            var visit = visits[next];
            var place = visit.Place;
            if (Monitoring) SetMonitorPage(false);
            navIndex = place.Page;
            selectedGroup = rows.FirstOrDefault(r => r.Id == place.Group);
            if (selectedGroup != null && NavList.Visibility == Visibility.Visible) openCategories.Add(selectedGroup.Page);
            quickOnly = !detailed && place.Quick;
            onlyChanged = place.Changed;
            switchFilter = place.SwitchFilter;
            detailModule = detailed ? place.Module : null;
            nonDefaultOnly = detailed && place.NonDefault;
            suppressFilter = true;
            CmdInput.Text = place.Query;
            CmdInput.CaretIndex = place.Query.Length;
            historyIndex = -1;
            suppressFilter = false;
            if (place.Settings != (SettingsPanel.Visibility == Visibility.Visible)) ToggleSettings();
            else Refresh();
            if (!place.Settings)
            {
                ListScroll.UpdateLayout();
                ListScroll.ScrollToVerticalOffset(visit.Offset);
                if (place.Monitor)
                {
                    OpenMonitor();
                    monitorReturnOffset = visit.Offset;
                }
            }
        }
        finally { suppressFilter = browsing = false; }
    }
}
