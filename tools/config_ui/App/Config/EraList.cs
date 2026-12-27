using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

public partial class EraWindow
{
    // Offscreen slots carry model identity only. Late work always reads the
    // current panel, so navigation cannot append controls from a previous page.
    sealed class DeferredLine(Row owner, Value? field) : FrameworkElement
    {
        public readonly Row Owner = owner;
        public readonly Value? Field = field;
    }

    const int IdleBatch = 4;
    bool fillQueued, filling;
    readonly Dictionary<(int Row, string? Key, bool Open), double> lineHeights = [];

    void AddSlot(Row row, Value? field)
    {
        var key = (row.Id, field?.F.Key, detailed ? detailExpanded : IsExpanded(row));
        StageContent.Children.Add(new DeferredLine(row, field) {
            Tag = (object?)field ?? row,
            Height = lineHeights.GetValueOrDefault(key, detailed ? (detailExpanded ? 64 : 30) : field == null ? 38 : 28)
        });
    }

    void ScheduleFill()
    {
        if (fillQueued) return;
        fillQueued = true;
        Dispatcher.InvokeAsync(() => {
            fillQueued = false;
            if (IsVisible && StageContent.IsVisible && FillLines(IdleBatch)) ScheduleFill();
        }, DispatcherPriority.ContextIdle);
    }

    void FillViewport()
    {
        if (filling || !StageContent.IsVisible || !fillQueued) return;
        FillLines(0);
    }

    // Realize the viewport and a small scroll buffer before idle work.
    bool FillLines(int budget)
    {
        if (filling) return false;
        filling = true;
        try
        {
            var children = StageContent.Children;
            double top = ListScroll.VerticalOffset, bottom = top + ListScroll.ViewportHeight;
            double y = 0, correction = 0;
            bool pending = false;
            for (int i = 0; i < children.Count; i++)
            {
                if (children[i] is not DeferredLine slot) { y += children[i].DesiredSize.Height; continue; }
                double start = y;
                y += slot.Height;
                if (y < top - 100 || start > bottom + 150)
                {
                    if (budget <= 0) { pending = true; continue; }
                    budget--;
                }
                FrameworkElement line = detailed ? BuildDetail(slot.Owner, slot.Field!) : slot.Field == null ? BuildRow(slot.Owner) : BuildExtra(slot.Owner, slot.Field);
                children.RemoveAt(i);
                children.Insert(i, line);
                if (StageContent.ActualWidth <= 0) continue;
                line.Measure(new Size(StageContent.ActualWidth, double.PositiveInfinity));
                double height = line.DesiredSize.Height;
                lineHeights[(slot.Owner.Id, slot.Field?.F.Key, detailed ? detailExpanded : IsExpanded(slot.Owner))] = height;
                if (y <= top) correction += height - slot.Height;
            }
            if (Math.Abs(correction) > .5) ListScroll.ScrollToVerticalOffset(top + correction);
            return pending;
        }
        finally { filling = false; }
    }
}
