using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

public partial class EraWindow
{
    sealed class RangeMeter : FrameworkElement
    {
        const int Cells = 8;
        const double CellW = 8;
        const double CellH = 9;
        const double Step = 10;
        const double PadY = 2;

        readonly int halfSteps;
        readonly double defaultX;
        readonly Brush fill;
        readonly Pen hollowPen;
        readonly Pen? defaultTickPen;

        public RangeMeter(double ratio, double defaultRatio, bool active, bool nonDefault, bool geek)
        {
            halfSteps = Math.Clamp((int)Math.Round(Math.Clamp(ratio, 0, 1) * Cells * 2), 0, Cells * 2);
            double totalW = Cells * Step - 2;
            defaultX = Math.Clamp(defaultRatio, 0, 1) * totalW;

            if (!active)
            {
                fill = Ink(geek ? "#46537A" : "#5C5C5C");
                hollowPen = MakePen(geek ? "#2E3C60" : "#424242", 1.0);
            }
            else if (nonDefault)
            {
                fill = Ink(geek ? "#FAD975" : "#D8B858");
                hollowPen = MakePen(geek ? "#66572D" : "#786A42", 1.0);
            }
            else if (geek)
            {
                fill = Ink("#7AA2F7");
                hollowPen = MakePen("#2E3C60", 1.0);
            }
            else
            {
                fill = Ink("#6EB874");
                hollowPen = MakePen("#4E6E52", 1.0);
            }

            if (geek)
                defaultTickPen = MakePen(active ? (nonDefault ? "#7DCFFF" : "#FAD975") : "#6777A3", 1.5);

            Width = totalW;
            Height = CellH + PadY * 2;
            VerticalAlignment = VerticalAlignment.Center;
            Margin = new Thickness(3, 0, 3, 0);
            IsHitTestVisible = false;
            SnapsToDevicePixels = true;
        }

        static Pen MakePen(string hex, double thickness)
        {
            var p = new Pen(Ink(hex), thickness);
            p.Freeze();
            return p;
        }

        protected override void OnRender(DrawingContext dc)
        {
            for (int i = 0; i < Cells; i++)
            {
                double x = i * Step;
                int state = Math.Clamp(halfSteps - i * 2, 0, 2);
                if (state == 2)
                {
                    dc.DrawRectangle(fill, null, new Rect(x, PadY, CellW, CellH));
                }
                else
                {
                    dc.DrawRectangle(null, hollowPen, new Rect(x + 0.5, PadY + 0.5, CellW - 1, CellH - 1));
                    if (state == 1)
                        dc.DrawRectangle(fill, null, new Rect(x, PadY, CellW / 2, CellH));
                }
            }
            // Y1: 基准默认刻度高挑竖痕（上下各探出 1.5px，零字符错位）
            if (defaultTickPen != null)
            {
                double tx = Math.Round(defaultX) + 0.5;
                dc.DrawLine(defaultTickPen, new Point(tx, 0.5), new Point(tx, Height - 0.5));
            }
        }
    }

    FrameworkElement? BuildRangeGauge(Field f, decimal current, bool active)
    {
        if (f.Kind == "bool" || f.Allowed.Length > 0) return null;
        double min = (double)f.Min, max = (double)f.Max;
        if (!double.IsFinite(min) || !double.IsFinite(max) || max <= min) return null;
        double ratio = (Math.Clamp((double)current, min, max) - min) / (max - min);
        double defRatio = (Math.Clamp((double)f.Default, min, max) - min) / (max - min);
        return new RangeMeter(ratio, defRatio, active, current != f.Default, DetailGeekTheme);
    }
}
