using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;

public partial class EraWindow
{
    Button? editOrigin;
    FrameworkElement? ActiveScope => DialogOverlay.IsVisible ? DialogOverlay :
        RedOverlay.IsVisible ? RedOverlay :
        EvidenceOverlay.IsVisible ? EvidenceOverlay :
        DiffOverlay.IsVisible ? DiffOverlay : editor;

    // Only a live button belonging to the current interaction can change the draft.
    bool CanInvoke(Button button) => button.IsEnabled && button.IsVisible && IsAncestorOf(button) &&
        (ActiveScope == null || ActiveScope.IsAncestorOf(button) ||
            (ActiveScope == editor && button == editOrigin));

    void ApplyChoice(Row row, decimal? preset = null)
    {
        if (ActiveScope != null) return;
        if (preset is decimal n) SetQuick(row, n);
        else ToggleRow(row);
    }

    static IEnumerable<Button> RowButtons(FrameworkElement element)
    {
        if (element is Button b) yield return b;
        else if (element is Border { Child: FrameworkElement content })
            foreach (var button in RowButtons(content)) yield return button;
        else if (element is Panel panel)
            foreach (FrameworkElement child in panel.Children)
                foreach (var button in RowButtons(child)) yield return button;
    }

    // The row tag survives replacement. Within a row the same controls stay in
    // order even as the selected preset, custom value and change marker vary.
    Action? RememberFocus()
    {
        var button = editOrigin ?? Keyboard.FocusedElement as Button;
        if (button == null || !StageContent.IsAncestorOf(button)) return null;
        var lines = StageContent.Children.OfType<FrameworkElement>().Where(e => e.Tag is Row or Value).ToList();
        int index = lines.FindIndex(e => e.IsAncestorOf(button));
        if (index < 0) return null;
        int slot = RowButtons(lines[index]).ToList().IndexOf(button);
        return () => {
            if (button.IsVisible && button.IsEnabled && StageContent.IsAncestorOf(button))
            {
                if (!button.IsKeyboardFocused) button.Focus();
                return;
            }
            var current = StageContent.Children.OfType<FrameworkElement>()
                .Where(e => e.Tag is Row or Value).ToDictionary(e => e.Tag);
            foreach (var line in lines.Skip(index).Concat(lines.Take(index).Reverse()))
            {
                if (!current.TryGetValue(line.Tag, out var replacement)) continue;
                var choices = RowButtons(replacement).ToList();
                var target = line != lines[index] ? null : button.Tag is Row
                    ? choices.FirstOrDefault(b => ReferenceEquals(b.Tag, button.Tag))
                    : choices.ElementAtOrDefault(slot);
                if (target?.IsEnabled != true) target = choices.FirstOrDefault(b => b.IsEnabled);
                if (target != null && target.Focus()) return;
            }
            CmdInput.Focus();
        };
    }

    sealed class PresetMeter : FrameworkElement
    {
        readonly int count, selected;
        readonly Brush fill, empty;

        public PresetMeter(int count, int selected, bool enabled)
        {
            this.count = count;
            this.selected = selected;
            fill = Ink(enabled ? "#72BA72" : "#606060");
            empty = Ink(enabled ? "#283D28" : "#292929");
            Width = count * 10 - 2;
            Height = 9;
            VerticalAlignment = VerticalAlignment.Center;
            Margin = new Thickness(6, 0, 4, 0);
            IsHitTestVisible = false;
            SnapsToDevicePixels = true;
        }

        protected override void OnRender(DrawingContext dc)
        {
            for (int i = 0; i < count; i++)
                dc.DrawRectangle(i < selected ? fill : empty, null, new Rect(i * 10, 0, 8, Height));
        }
    }
}
