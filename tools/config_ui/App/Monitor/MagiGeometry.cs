using System.Globalization;
using System.Windows;
using System.Windows.Media;

public partial class EraWindow
{
    readonly record struct MagiPalette(
        Color Bg, Color Panel, Color Border, Color Text, Color Dim,
        Color OkG, Color OkE, Color Hand, Color Load,
        Color Warn, Color WarnDeep, Color WarnHi,
        Color Err, Color ErrHot, Color ErrBg,
        Color Off, Color OffDim, Color Grid, Color Gold)
    {
        public static readonly MagiPalette Tokyo = new(
            Hex("#090E18"), Hex("#131929"), Hex("#3B4C73"), Hex("#C4D0F2"), Hex("#7989B0"),
            Hex("#73E2B8"), Hex("#7DCFFF"), Hex("#7AA2F7"), Hex("#7DCFFF"),
            Hex("#FAB387"), Hex("#F08246"), Hex("#FAD975"),
            Hex("#F38BA8"), Hex("#FF4D73"), Hex("#2A0C16"),
            Hex("#63708F"), Hex("#2A3348"), Color.FromArgb(20, 0x7A, 0xA2, 0xF7), Hex("#FAD975"));

        public static readonly MagiPalette Era = new(
            Hex("#040607"), Hex("#0A0D0F"), Hex("#444444"), Hex("#D6DCD8"), Hex("#7C8886"),
            Hex("#70D088"), Hex("#68C8E8"), Hex("#74B8F0"), Hex("#68D8D8"),
            Hex("#F0A048"), Hex("#E87424"), Hex("#FFD760"),
            Hex("#FF5C5C"), Hex("#FF2E44"), Hex("#220606"),
            Hex("#666E72"), Hex("#282E32"), Color.FromArgb(19, 0x78, 0xB4, 0xA0), Hex("#FFD700"));

        public static readonly MagiPalette Standby = new(
            Hex("#0A0C0F"), Hex("#131519"), Hex("#4A4E56"), Hex("#A8AEB8"), Hex("#6E7480"),
            Hex("#828A96"), Hex("#828A96"), Hex("#828A96"), Hex("#828A96"),
            Hex("#8C8E96"), Hex("#7A7E88"), Hex("#B8C0CC"),
            Hex("#98868A"), Hex("#B8989E"), Hex("#1A181A"),
            Hex("#747B87"), Hex("#2A2E36"), Color.FromArgb(12, 0xA8, 0xB4, 0xC6), Hex("#9AA0AC"));

        public static readonly MagiPalette Override = new(
            Hex("#0F0304"), Hex("#1A0707"), Hex("#8E2C2C"), Hex("#F0D2D2"), Hex("#B07676"),
            Hex("#F5B454"), Hex("#FF8C68"), Hex("#FF9C60"), Hex("#FFC868"),
            Hex("#FF8042"), Hex("#FF4C30"), Hex("#FFE078"),
            Hex("#FF5060"), Hex("#FF2440"), Hex("#2E070A"),
            Hex("#9E6868"), Hex("#3D1618"), Color.FromArgb(22, 0xFF, 0x5C, 0x5C), Hex("#FFD700"));

        public static MagiPalette For(MagiMode mode) => mode switch
        {
            MagiMode.Detailed => Tokyo,
            MagiMode.Standby => Standby,
            MagiMode.Override => Override,
            _ => Era
        };

        public static Color Hex(string hex) => (Color)ColorConverter.ConvertFromString(hex)!;
    }

    static class MagiGeometry
    {
        public readonly record struct CrackBranch(int Order, double Width, Point[] Pts);
        public readonly record struct ShardDef(int Parent, bool IsCore, double FlyX, double FlyY, double Rot, Point[] Pts);
        public readonly record struct DebrisDef(double Ang, double Dist, double Size, double Spin, double DriftPhase, int Shape, bool Hot);

        public static readonly Typeface MonoBold = new(new FontFamily("Consolas"), FontStyles.Normal, FontWeights.Bold, FontStretches.Normal);
        public static readonly Typeface UiBold = new(new FontFamily("SimHei, Consolas"), FontStyles.Normal, FontWeights.Bold, FontStretches.Normal);

        // 归一化多分支应力裂纹树（严格从边界向内撕裂，避开中心文字带）
        public static readonly CrackBranch[][] CrackTrees =
        [
            [
                new(0, 2.7, [new(0.96, 0.84), new(0.84, 0.72), new(0.76, 0.76), new(0.64, 0.62), new(0.56, 0.66), new(0.43, 0.56)]),
                new(1, 1.5, [new(0.84, 0.72), new(0.82, 0.52), new(0.89, 0.36), new(0.85, 0.18)]),
                new(2, 0.9, [new(0.82, 0.52), new(0.71, 0.44), new(0.68, 0.32)]),
                new(1, 1.4, [new(0.64, 0.62), new(0.58, 0.82), new(0.49, 0.96)]),
                new(2, 0.8, [new(0.58, 0.82), new(0.70, 0.91), new(0.75, 0.98)]),
                new(0, 2.3, [new(0.05, 0.12), new(0.16, 0.24), new(0.24, 0.20), new(0.33, 0.33), new(0.28, 0.48)]),
                new(1, 1.3, [new(0.16, 0.24), new(0.09, 0.42), new(0.02, 0.54)]),
                new(2, 0.85, [new(0.24, 0.20), new(0.34, 0.10), new(0.42, 0.02)]),
                new(0, 2.2, [new(0.11, 0.98), new(0.18, 0.81), new(0.27, 0.85), new(0.36, 0.72)]),
                new(1, 1.2, [new(0.18, 0.81), new(0.07, 0.72), new(0.01, 0.68)]),
                new(1, 1.7, [new(0.68, 0.02), new(0.64, 0.16), new(0.72, 0.26), new(0.62, 0.34)]),
                new(2, 0.85, [new(0.64, 0.16), new(0.54, 0.18), new(0.48, 0.10)])
            ],
            [
                new(0, 2.7, [new(0.04, 0.84), new(0.17, 0.70), new(0.26, 0.75), new(0.37, 0.60), new(0.47, 0.65), new(0.58, 0.54)]),
                new(1, 1.5, [new(0.17, 0.70), new(0.20, 0.48), new(0.12, 0.31), new(0.17, 0.14)]),
                new(2, 0.9, [new(0.20, 0.48), new(0.30, 0.38), new(0.34, 0.25)]),
                new(1, 1.4, [new(0.37, 0.60), new(0.44, 0.83), new(0.52, 0.97)]),
                new(2, 0.8, [new(0.44, 0.83), new(0.31, 0.90), new(0.24, 0.98)]),
                new(0, 2.3, [new(0.95, 0.12), new(0.83, 0.25), new(0.76, 0.21), new(0.68, 0.36), new(0.73, 0.51)]),
                new(1, 1.3, [new(0.83, 0.25), new(0.91, 0.44), new(0.98, 0.56)]),
                new(2, 0.85, [new(0.76, 0.21), new(0.65, 0.09), new(0.57, 0.02)]),
                new(0, 2.1, [new(0.88, 0.98), new(0.81, 0.79), new(0.71, 0.84), new(0.63, 0.70)]),
                new(1, 1.2, [new(0.81, 0.79), new(0.93, 0.71), new(0.99, 0.66)]),
                new(1, 1.6, [new(0.33, 0.02), new(0.38, 0.17), new(0.29, 0.28)])
            ],
            [
                new(0, 2.5, [new(0.50, 0.04), new(0.46, 0.24), new(0.39, 0.34), new(0.31, 0.28), new(0.22, 0.46), new(0.16, 0.74)]),
                new(1, 1.4, [new(0.39, 0.34), new(0.36, 0.58), new(0.28, 0.88)]),
                new(2, 0.85, [new(0.22, 0.46), new(0.12, 0.40), new(0.06, 0.28)]),
                new(0, 2.5, [new(0.50, 0.04), new(0.55, 0.25), new(0.63, 0.35), new(0.72, 0.29), new(0.80, 0.48), new(0.86, 0.78)]),
                new(1, 1.4, [new(0.63, 0.35), new(0.66, 0.61), new(0.74, 0.92)]),
                new(2, 0.85, [new(0.80, 0.48), new(0.89, 0.41), new(0.95, 0.30)]),
                new(1, 1.5, [new(0.14, 0.96), new(0.21, 0.76), new(0.11, 0.64)]),
                new(1, 1.5, [new(0.86, 0.96), new(0.78, 0.75), new(0.89, 0.63)])
            ]
        ];

        // 28 枚确定性爆裂飞片参数
        public static readonly DebrisDef[] Debris = BuildDebris();
        static DebrisDef[] BuildDebris()
        {
            var list = new DebrisDef[28];
            for (int i = 0; i < list.Length; i++)
            {
                double ang = (i / 28.0) * Math.PI * 2 + Math.Sin(i * 4.7) * 0.22;
                double dist = 56 + ((i * 37) % 120);
                double size = 3.0 + ((i * 19) % 6);
                double spin = (i % 2 == 0 ? 1 : -1) * (0.4 + ((i * 13) % 14) * 0.08);
                list[i] = new(ang, dist, size, spin, i * 1.37, i % 3 == 0 ? 4 : 3, i % 4 == 0);
            }
            return list;
        }

        public static Color WithAlpha(Color c, double alpha) =>
            Color.FromArgb((byte)Math.Clamp(Math.Round(alpha * 255), 0, 255), c.R, c.G, c.B);

        public static Color Lerp(Color a, Color b, double t)
        {
            double k = Math.Clamp(t, 0, 1);
            return Color.FromArgb(
                (byte)Math.Round(a.A + (b.A - a.A) * k),
                (byte)Math.Round(a.R + (b.R - a.R) * k),
                (byte)Math.Round(a.G + (b.G - a.G) * k),
                (byte)Math.Round(a.B + (b.B - a.B) * k));
        }

        public static SolidColorBrush Solid(Color c, double alpha = 1.0)
        {
            var b = new SolidColorBrush(alpha >= 0.999 ? c : WithAlpha(c, alpha));
            b.Freeze();
            return b;
        }

        public static Pen Stroke(Color c, double thickness, double alpha = 1.0, DashStyle? dash = null, PenLineCap cap = PenLineCap.Flat)
        {
            var p = new Pen(Solid(c, alpha), thickness) { StartLineCap = cap, EndLineCap = cap, LineJoin = PenLineJoin.Round };
            if (dash != null) p.DashStyle = dash;
            p.Freeze();
            return p;
        }

        public static Rect PolyBounds(Point[] pts)
        {
            double minX = double.PositiveInfinity, maxX = double.NegativeInfinity;
            double minY = double.PositiveInfinity, maxY = double.NegativeInfinity;
            foreach (var p in pts)
            {
                if (p.X < minX) minX = p.X;
                if (p.X > maxX) maxX = p.X;
                if (p.Y < minY) minY = p.Y;
                if (p.Y > maxY) maxY = p.Y;
            }
            return new Rect(minX, minY, Math.Max(1, maxX - minX), Math.Max(1, maxY - minY));
        }

        public static StreamGeometry MakePoly(Point[] pts, bool closed = true)
        {
            var g = new StreamGeometry();
            using (var ctx = g.Open())
            {
                ctx.BeginFigure(pts[0], closed, closed);
                for (int i = 1; i < pts.Length; i++) ctx.LineTo(pts[i], true, false);
            }
            g.Freeze();
            return g;
        }

        public static void DrawCenteredText(DrawingContext dc, string text, Typeface tf, double size, Brush brush, double x, double y, double dpi)
        {
            var ft = new FormattedText(text, CultureInfo.CurrentUICulture, FlowDirection.LeftToRight, tf, size, brush, dpi);
            dc.DrawText(ft, new Point(x - ft.Width * 0.5, y - ft.Height * 0.5));
        }

        public static void DrawLocalHexPattern(DrawingContext dc, Rect bbox, double ox, double oy, Color color, double waveRadius, double alphaBase)
        {
            const double s = 13.0;
            double dx = s * 1.5;
            double dy = s * Math.Sqrt(3);
            int colMin = (int)Math.Floor((bbox.Left - ox - s) / dx) - 1;
            int colMax = (int)Math.Ceiling((bbox.Right - ox + s) / dx) + 1;
            int rowMin = (int)Math.Floor((bbox.Top - oy - dy) / dy) - 1;
            int rowMax = (int)Math.Ceiling((bbox.Bottom - oy + dy) / dy) + 1;

            var baseGeo = new StreamGeometry();
            var brightGeo = new StreamGeometry();
            using var baseCtx = baseGeo.Open();
            using var brightCtx = brightGeo.Open();

            for (int col = colMin; col <= colMax; col++)
            {
                for (int row = rowMin; row <= rowMax; row++)
                {
                    double hx = ox + col * dx;
                    double hy = oy + row * dy + ((col & 1) != 0 ? dy * 0.5 : 0);
                    if (hx < bbox.Left - s || hx > bbox.Right + s || hy < bbox.Top - s || hy > bbox.Bottom + s) continue;
                    double dist = double.Hypot(hx - ox, hy - oy);
                    double band = Math.Exp(-Math.Pow((dist - waveRadius) / 28.0, 2));
                    var target = band > 0.22 ? brightCtx : baseCtx;
                    double r = s * 0.86;
                    target.BeginFigure(new Point(hx + r, hy), false, true);
                    for (int i = 1; i < 6; i++)
                    {
                        double a = i * Math.PI / 3.0;
                        target.LineTo(new Point(hx + Math.Cos(a) * r, hy + Math.Sin(a) * r), true, false);
                    }
                }
            }
            baseGeo.Freeze();
            brightGeo.Freeze();
            dc.DrawGeometry(null, Stroke(color, 1.0, alphaBase), baseGeo);
            dc.DrawGeometry(null, Stroke(color, 1.15, Math.Min(0.55, alphaBase + 0.30)), brightGeo);
        }

        public static void DrawLocalHazardStripes(DrawingContext dc, Rect bbox, Color color, double offset, int dir, double alpha)
        {
            const double step = 16.0;
            double shift = ((offset * dir) % step + step) % step;
            double x0 = bbox.Left - 24, y0 = bbox.Top - 24, ww = bbox.Width + 48, hh = bbox.Height + 48;
            var g = new StreamGeometry();
            using (var ctx = g.Open())
            {
                for (double i = -hh - step; i < ww + hh + step; i += step)
                {
                    ctx.BeginFigure(new Point(x0 + i + shift, y0), false, false);
                    ctx.LineTo(new Point(dir >= 0 ? x0 + i + shift - hh : x0 + i + shift + hh, y0 + hh), true, false);
                }
            }
            g.Freeze();
            dc.DrawGeometry(null, Stroke(color, 6.0, alpha), g);
        }

        public static void DrawStressCracks(DrawingContext dc, int blockIdx, Rect bbox, double progress, Color hotColor, Color bgCol, double tt, double speedMul, bool animate)
        {
            if (progress <= 0.02) return;
            var branches = CrackTrees[blockIdx];
            double breathe = 0.45 + 0.55 * Math.Sin(tt * 4.4 * speedMul + blockIdx * 1.4);

            foreach (var br in branches)
            {
                double startAt = br.Order * 0.22;
                double localP = Math.Clamp((progress - startAt) / Math.Max(0.25, 1.0 - startAt), 0, 1);
                if (localP <= 0.01) continue;

                var drawPts = new List<Point>(br.Pts.Length);
                var first = new Point(bbox.Left + br.Pts[0].X * bbox.Width, bbox.Top + br.Pts[0].Y * bbox.Height);
                drawPts.Add(first);
                int segCount = br.Pts.Length - 1;
                double reach = localP * segCount;
                for (int i = 0; i < segCount; i++)
                {
                    var p0 = new Point(bbox.Left + br.Pts[i].X * bbox.Width, bbox.Top + br.Pts[i].Y * bbox.Height);
                    var p1 = new Point(bbox.Left + br.Pts[i + 1].X * bbox.Width, bbox.Top + br.Pts[i + 1].Y * bbox.Height);
                    if (reach >= i + 1) drawPts.Add(p1);
                    else if (reach > i)
                    {
                        double f = reach - i;
                        drawPts.Add(new Point(p0.X + (p1.X - p0.X) * f, p0.Y + (p1.Y - p0.Y) * f));
                        break;
                    }
                }
                if (drawPts.Count < 2) continue;

                var poly = MakePoly([.. drawPts], closed: false);
                // 1. 缝隙深处透出的高温热光晕
                dc.DrawGeometry(null, Stroke(hotColor, br.Width * 2.4, (br.Order == 0 ? 0.42 : 0.22) * breathe, cap: PenLineCap.Round), poly);
                // 2. 钢板切口右下 1px 受光亮棱
                var bevelPts = drawPts.Select(p => new Point(p.X + 1.1, p.Y + 1.1)).ToArray();
                dc.DrawGeometry(null, Stroke(Colors.White, Math.Max(0.7, br.Width * 0.65), br.Order == 0 ? 0.30 : 0.16, cap: PenLineCap.Round), MakePoly(bevelPts, false));
                // 3. 逐段渐细的深黑裂谷
                for (int i = 0; i < drawPts.Count - 1; i++)
                {
                    double taper = 1.0 - (i / (double)Math.Max(1, drawPts.Count - 1)) * 0.65;
                    dc.DrawLine(Stroke(bgCol, Math.Max(0.7, br.Width * taper), 1.0, cap: PenLineCap.Round), drawPts[i], drawPts[i + 1]);
                }
                // 4. 节点微火花
                if (br.Order == 0 && animate && drawPts.Count >= 3)
                {
                    double gate = Math.Sin(tt * 9.5 * speedMul + blockIdx * 2.7 + br.Width * 3);
                    if (gate > 0.72)
                    {
                        var sp = drawPts[1];
                        var spPen = Stroke(Colors.White, 1.1, 0.9, cap: PenLineCap.Round);
                        double len = 4 + (gate - 0.72) * 22;
                        for (int k = 0; k < 3; k++)
                        {
                            double ang = tt * 7 + k * 2.1 + blockIdx;
                            dc.DrawLine(spPen, sp, new Point(sp.X + Math.Cos(ang) * len, sp.Y + Math.Sin(ang) * len));
                        }
                    }
                }
            }
        }

        public static ShardDef[] BuildShatterShards(double cx, double cy, double bw, double bh, double cut)
        {
            Point gA = new(cx - bw * 0.44, cy - bh), gB = new(cx - bw * 0.56, cy - bh * 0.48),
                  gC = new(cx - bw * 0.36, cy - bh * 0.24), gD = new(cx - bw * 0.48, cy + 8), gE = new(cx - 4, cy - bh * 0.52);
            Point eA = new(cx + bw * 0.46, cy - bh), eB = new(cx + bw * 0.58, cy - bh * 0.46),
                  eC = new(cx + bw * 0.38, cy - bh * 0.22), eD = new(cx + bw * 0.50, cy + 8), eE = new(cx + 4, cy - bh * 0.50);
            double lW = bw * 0.84, lBot = cy + bh * 0.90;
            Point lL1 = new(cx - bw * 0.26, cy + 16), lL2 = new(cx - bw * 0.35, cy + bh * 0.54), lL3 = new(cx - bw * 0.24, lBot);
            Point lR1 = new(cx + bw * 0.26, cy + 16), lR2 = new(cx + bw * 0.34, cy + bh * 0.56), lR3 = new(cx + bw * 0.23, lBot);

            return
            [
                new(0, false, -14, -9, -6.3, [new(cx - bw, cy - bh + cut), new(cx - bw + cut, cy - bh), gA, gB, gC, gD, new(cx - bw, cy + 8)]),
                new(0, true,  -2,  -10, 2.6, [gA, new(cx - 4, cy - bh), gE, gC, gB]),
                new(0, false, -4,  5,  -4.0, [gE, new(cx - 4, cy - 8), new(cx - 22, cy + 8), gD, gC]),
                new(1, false, 14,  -9,  6.6, [eA, new(cx + bw - cut, cy - bh), new(cx + bw, cy - bh + cut), new(cx + bw, cy + 8), eD, eC, eB]),
                new(1, true,  3,   -10,-2.9, [new(cx + 4, cy - bh), eA, eB, eC, eE]),
                new(1, false, 5,   5,   4.3, [eE, eC, eD, new(cx + 22, cy + 8), new(cx + 4, cy - 8)]),
                new(2, false, -15, 9,  -5.7, [new(cx - lW, cy + 16), lL1, lL2, lL3, new(cx - lW + cut, lBot)]),
                new(2, true,  0,   11,  1.4, [lL1, new(cx - 20, cy + 16), new(cx, cy - 2), new(cx + 20, cy + 16), lR1, lR2, lR3, lL3, lL2]),
                new(2, false, 15,  9,   5.4, [lR1, new(cx + lW, cy + 16), new(cx + lW - cut, lBot), lR3, lR2])
            ];
        }

        public readonly record struct BgSnowDef(double X0, double Y0, double Vx, double Vy, double Sway, double Phase, double Size, double Alpha, bool Diamond);
        public readonly record struct ShieldHit(double Dist, Vector Normal, Point HitPoint);

        public static readonly BgSnowDef[] BgSnow = BuildBgSnow();
        static BgSnowDef[] BuildBgSnow()
        {
            var list = new BgSnowDef[44];
            for (int i = 0; i < list.Length; i++)
            {
                double depth = i % 3 == 0 ? 1.0 : (i % 2 == 0 ? 0.68 : 0.42);
                list[i] = new(
                    ((i * 73 + 17) % 100) / 100.0,
                    ((i * 41 + 7) % 100) / 100.0,
                    (-0.009 - ((i * 7) % 5) * 0.002) * depth,
                    (0.018 + ((i * 13) % 10) * 0.0022) * (0.65 + depth * 0.55),
                    (5 + ((i * 17) % 10)) * depth,
                    i * 1.73,
                    0.9 + depth * 1.45,
                    0.16 + depth * 0.34,
                    i % 3 == 0);
            }
            return list;
        }

        public static Point[] OutwardChainFor(int bi, Point[] pts) => bi switch
        {
            0 => [pts[5], pts[0], pts[1], pts[2]],
            1 => [pts[0], pts[1], pts[2], pts[3]],
            _ => [pts[4], pts[5], pts[6], pts[0]]
        };

        public static (Point[] Pts, Vector[] Normals) OffsetOutwardChain(Point[] chain, double dist, double capExt = 0)
        {
            int n = chain.Length - 1;
            var normals = new Vector[n];
            var tangents = new Vector[n];
            for (int i = 0; i < n; i++)
            {
                double dx = chain[i + 1].X - chain[i].X;
                double dy = chain[i + 1].Y - chain[i].Y;
                double len = Math.Max(1e-6, double.Hypot(dx, dy));
                tangents[i] = new Vector(dx / len, dy / len);
                normals[i] = new Vector(dy / len, -dx / len);
            }
            var outPts = new Point[chain.Length];
            outPts[0] = new(
                chain[0].X + normals[0].X * dist - tangents[0].X * capExt,
                chain[0].Y + normals[0].Y * dist - tangents[0].Y * capExt);
            for (int i = 1; i < n; i++)
            {
                var n1 = normals[i - 1];
                var n2 = normals[i];
                double denom = Math.Max(0.25, 1.0 + n1.X * n2.X + n1.Y * n2.Y);
                double sc = dist / denom;
                outPts[i] = new(chain[i].X + (n1.X + n2.X) * sc, chain[i].Y + (n1.Y + n2.Y) * sc);
            }
            outPts[n] = new(
                chain[n].X + normals[n - 1].X * dist + tangents[n - 1].X * capExt,
                chain[n].Y + normals[n - 1].Y * dist + tangents[n - 1].Y * capExt);
            return (outPts, normals);
        }

        public static bool PointInPoly(Point p, Point[] poly)
        {
            bool inside = false;
            for (int i = 0, j = poly.Length - 1; i < poly.Length; j = i++)
            {
                double xi = poly[i].X, yi = poly[i].Y, xj = poly[j].X, yj = poly[j].Y;
                if (((yi > p.Y) != (yj > p.Y)) && (p.X < (xj - xi) * (p.Y - yi) / (Math.Abs(yj - yi) < 1e-6 ? 1e-6 : (yj - yi)) + xi))
                    inside = !inside;
            }
            return inside;
        }

        public static ShieldHit NearestEdgeNormal(Point p, Point[] poly)
        {
            double bestDist = double.PositiveInfinity;
            Vector bestN = new(0, -1);
            Point bestHit = p;
            var b = PolyBounds(poly);
            double bcx = b.Left + b.Width * 0.5, bcy = b.Top + b.Height * 0.5;
            for (int i = 0; i < poly.Length; i++)
            {
                var a = poly[i];
                var c = poly[(i + 1) % poly.Length];
                double ex = c.X - a.X, ey = c.Y - a.Y;
                double l2 = Math.Max(1e-6, ex * ex + ey * ey);
                double t = Math.Clamp(((p.X - a.X) * ex + (p.Y - a.Y) * ey) / l2, 0, 1);
                double hx = a.X + ex * t, hy = a.Y + ey * t;
                double d = double.Hypot(p.X - hx, p.Y - hy);
                if (d < bestDist)
                {
                    bestDist = d;
                    bestHit = new Point(hx, hy);
                    double nx = ey, ny = -ex;
                    double nl = Math.Max(1e-6, double.Hypot(nx, ny));
                    nx /= nl; ny /= nl;
                    if ((hx - bcx) * nx + (hy - bcy) * ny < 0) { nx = -nx; ny = -ny; }
                    bestN = new Vector(nx, ny);
                }
            }
            return new(bestDist, bestN, bestHit);
        }

        public static ShieldHit? HitOutwardShield(Point p, Vector v, Point[] linePts, Vector[] normals, double tol = 7.0)
        {
            ShieldHit? best = null;
            for (int i = 0; i < normals.Length; i++)
            {
                var n = normals[i];
                if (v.X * n.X + v.Y * n.Y >= 0) continue;
                var a = linePts[i];
                var c = linePts[i + 1];
                double ex = c.X - a.X, ey = c.Y - a.Y;
                double l2 = Math.Max(1e-6, ex * ex + ey * ey);
                double t = Math.Clamp(((p.X - a.X) * ex + (p.Y - a.Y) * ey) / l2, 0, 1);
                double hx = a.X + ex * t, hy = a.Y + ey * t;
                double d = double.Hypot(p.X - hx, p.Y - hy);
                if (d <= tol && (best == null || d < best.Value.Dist))
                    best = new(d, n, new Point(hx, hy));
            }
            return best;
        }

        public static void DrawBackgroundSnow(DrawingContext dc, double w, double h, double tt, double speedMul, bool animate, bool calm)
        {
            int limit = calm ? 22 : BgSnow.Length;
            Color snowCol = Color.FromRgb(210, 224, 240);
            for (int i = 0; i < limit; i++)
            {
                var f = BgSnow[i];
                double py = ((f.Y0 + (animate ? tt * f.Vy * speedMul : 0)) % 1.0 + 1.0) % 1.0;
                double pxBase = ((f.X0 + (animate ? tt * f.Vx * speedMul : 0)) % 1.0 + 1.0) % 1.0;
                double x = pxBase * w + Math.Sin((animate ? tt * 0.65 * speedMul : 0.4) + f.Phase) * f.Sway;
                double y = py * h;
                double edgeFade = Math.Sin(py * Math.PI);
                var brush = Solid(snowCol, f.Alpha * (0.25 + 0.75 * edgeFade));
                if (f.Diamond)
                {
                    double s = f.Size;
                    dc.DrawGeometry(brush, null, MakePoly([new(x, y - s), new(x + s, y), new(x, y + s), new(x - s, y)]));
                }
                else
                {
                    dc.DrawRectangle(brush, null, new Rect(x - f.Size * 0.5, y - f.Size * 0.5, f.Size, f.Size));
                }
            }
        }

        public static void DrawDerelictPlateBase(DrawingContext dc, int bi, Point[] pts, Rect bbox, double clean, double dpi)
        {
            dc.DrawRectangle(Solid(Color.FromRgb(17, 19, 23)), null, bbox);
            double cx = bbox.Left + bbox.Width * 0.5, cy = bbox.Top + bbox.Height * 0.5;
            var insetPts = pts.Select(p => new Point(cx + (p.X - cx) * 0.94, cy + (p.Y - cy) * 0.89)).ToArray();
            dc.DrawGeometry(null, Stroke(Color.FromRgb(92, 98, 112), 1.0, 0.20 + clean * 0.14, new DashStyle([8, 4, 2, 4], 0)), MakePoly(insetPts));

            var tracePen = Stroke(Color.FromRgb(88, 95, 110), 1.0, 0.22 + clean * 0.16);
            void DrawTrace(Point[] uv)
            {
                var wp = uv.Select(p => new Point(bbox.Left + p.X * bbox.Width, bbox.Top + p.Y * bbox.Height)).ToArray();
                dc.DrawGeometry(null, tracePen, MakePoly(wp, false));
                dc.DrawEllipse(null, tracePen, wp[^1], 2.0, 2.0);
            }
            if (bi == 0)
            {
                DrawTrace([new(0.05, 0.72), new(0.16, 0.72), new(0.22, 0.62)]);
                DrawTrace([new(0.74, 0.14), new(0.84, 0.14), new(0.90, 0.28)]);
                DrawTrace([new(0.10, 0.30), new(0.18, 0.30), new(0.23, 0.22)]);
            }
            else if (bi == 1)
            {
                DrawTrace([new(0.95, 0.72), new(0.84, 0.72), new(0.78, 0.62)]);
                DrawTrace([new(0.26, 0.14), new(0.16, 0.14), new(0.10, 0.28)]);
                DrawTrace([new(0.90, 0.30), new(0.82, 0.30), new(0.77, 0.22)]);
            }
            else
            {
                DrawTrace([new(0.12, 0.56), new(0.22, 0.56), new(0.27, 0.44)]);
                DrawTrace([new(0.88, 0.56), new(0.78, 0.56), new(0.73, 0.44)]);
            }

            var hatchPen = Stroke(Color.FromRgb(116, 122, 134), 1.0, 0.14 + clean * 0.08);
            void HatchCorner(double x0, double y0, int dirX, int dirY, int count)
            {
                for (int i = 0; i < count; i++)
                {
                    double off = 5 + i * 4.5;
                    dc.DrawLine(hatchPen, new(x0 + dirX * off, y0), new(x0, y0 + dirY * off));
                }
            }
            if (bi == 0) { HatchCorner(bbox.Left + 2, bbox.Bottom - 2, 1, -1, 5); HatchCorner(bbox.Right - 2, bbox.Top + 2, -1, 1, 3); }
            else if (bi == 1) { HatchCorner(bbox.Right - 2, bbox.Bottom - 2, -1, -1, 5); HatchCorner(bbox.Left + 2, bbox.Top + 2, 1, 1, 3); }
            else { HatchCorner(bbox.Left + 12, bbox.Bottom - 2, 1, -1, 4); HatchCorner(bbox.Right - 12, bbox.Bottom - 2, -1, -1, 4); }

            Point[][] scratches = bi switch
            {
                0 => [[new(0.18, 0.16), new(0.25, 0.24), new(0.29, 0.26)], [new(0.68, 0.78), new(0.75, 0.71)], [new(0.09, 0.50), new(0.14, 0.55)]],
                1 => [[new(0.82, 0.18), new(0.76, 0.25), new(0.72, 0.27)], [new(0.28, 0.76), new(0.34, 0.70)], [new(0.90, 0.48), new(0.85, 0.54)]],
                _ => [[new(0.26, 0.72), new(0.32, 0.66)], [new(0.73, 0.70), new(0.68, 0.76)]]
            };
            var scDark = Stroke(Color.FromRgb(6, 7, 9), 1.1, 0.72);
            var scLight = Stroke(Color.FromRgb(128, 134, 146), 0.9, 0.26 + clean * 0.16);
            foreach (var sc in scratches)
            {
                var sh = sc.Select(p => new Point(bbox.Left + p.X * bbox.Width + 0.8, bbox.Top + p.Y * bbox.Height + 0.8)).ToArray();
                var hi = sc.Select(p => new Point(bbox.Left + p.X * bbox.Width, bbox.Top + p.Y * bbox.Height)).ToArray();
                dc.DrawGeometry(null, scDark, MakePoly(sh, false));
                dc.DrawGeometry(null, scLight, MakePoly(hi, false));
            }

            var rivetPen = Stroke(Color.FromRgb(110, 116, 128), 1.0, 0.36 + clean * 0.18);
            void DrawRivet(double rx, double ry, double ang)
            {
                dc.DrawEllipse(null, rivetPen, new(rx, ry), 2.7, 2.7);
                dc.DrawLine(rivetPen, new(rx - Math.Cos(ang) * 1.9, ry - Math.Sin(ang) * 1.9), new(rx + Math.Cos(ang) * 1.9, ry + Math.Sin(ang) * 1.9));
            }
            if (bi == 0) { DrawRivet(bbox.Left + 10, bbox.Bottom - 10, 0.6); DrawRivet(bbox.Right - 10, bbox.Top + 10, -0.4); }
            else if (bi == 1) { DrawRivet(bbox.Right - 10, bbox.Bottom - 10, -0.7); DrawRivet(bbox.Left + 10, bbox.Top + 10, 0.5); }
            else { DrawRivet(bbox.Left + 26, bbox.Bottom - 10, 0.3); DrawRivet(bbox.Right - 26, bbox.Bottom - 10, -0.5); }

            var tickPen = Stroke(Color.FromRgb(104, 110, 124), 1.0, 0.24 + clean * 0.20);
            double tickY = bbox.Bottom - 6;
            double x0 = bbox.Left + bbox.Width * 0.24, x1 = bbox.Right - bbox.Width * 0.24;
            int idx = 0;
            for (double x = x0; x <= x1; x += 6, idx++)
                dc.DrawLine(tickPen, new(x, tickY), new(x, tickY - (idx % 4 == 0 ? 4.5 : 2.5)));

            var stencilBrush = Solid(Color.FromRgb(108, 114, 128), 0.30 + clean * 0.26);
            string code = bi == 0 ? "CH-01 // IDLE" : bi == 1 ? "IDLE // CH-02" : "SYS-BUS // STANDBY";
            var ft = new FormattedText(code, CultureInfo.CurrentUICulture, FlowDirection.LeftToRight, MonoBold, 8.5, stencilBrush, dpi);
            double tx = bi == 0 ? bbox.Left + 16 : bi == 1 ? bbox.Right - 28 - ft.Width : cx - ft.Width * 0.5;
            double ty = bi == 2 ? bbox.Bottom - 19 : bbox.Top + 6;
            dc.DrawText(ft, new Point(tx, ty));
        }

        public static void DrawOutwardShield(DrawingContext dc, int bi, Point[] pts, double power, bool isIdleLow, bool isStruggling, double tt, double speedMul)
        {
            if (power <= 0.02) return;
            var chain = OutwardChainFor(bi, pts);
            double retractScale = isIdleLow ? 0.92 : (0.28 + 0.72 * power);
            double innerDist = 10.0 * retractScale;
            double outerDist = (10.0 + 6.0 * (isIdleLow ? 0.72 : Math.Min(1.0, power * 1.1))) * retractScale;
            double capExt = isIdleLow ? 2.0 : 3.5 * power;

            var inner = OffsetOutwardChain(chain, innerDist, capExt * 0.4);
            var outer = OffsetOutwardChain(chain, outerDist, capExt);

            double flick = 1.0;
            if (isStruggling || (power < 0.92 && !isIdleLow))
            {
                double wave = Math.Sin(tt * 24 * speedMul + bi * 2.3) * Math.Cos(tt * 13 * speedMul + bi);
                flick = 0.45 + 0.55 * (wave > -0.35 ? 1.0 : 0.18);
            }
            double alpha = Math.Min(1.0, isIdleLow ? 0.78 : power) * flick;
            Color mainCol = isStruggling ? Color.FromRgb(0xFF, 0x5E, 0x48) : Color.FromRgb(0xFF, 0xB8, 0x4D);
            Color hiCol = isStruggling ? Color.FromRgb(0xFF, 0xE0, 0x8A) : Color.FromRgb(0xFF, 0xF0, 0xB8);

            var ribbonPts = new Point[outer.Pts.Length + inner.Pts.Length];
            for (int i = 0; i < outer.Pts.Length; i++) ribbonPts[i] = outer.Pts[i];
            for (int i = 0; i < inner.Pts.Length; i++) ribbonPts[outer.Pts.Length + i] = inner.Pts[inner.Pts.Length - 1 - i];
            var ribbonGeo = MakePoly(ribbonPts);
            dc.DrawGeometry(Solid(mainCol, (isIdleLow ? 0.14 : 0.24) * alpha), null, ribbonGeo);

            dc.PushClip(ribbonGeo);
            var rb = PolyBounds(ribbonPts);
            const double step = 11.0;
            double shift = ((tt * 24 * speedMul) % step + step) % step;
            var tickGeo = new StreamGeometry();
            using (var tc = tickGeo.Open())
            {
                for (double i = -rb.Height - step; i < rb.Width + rb.Height + step; i += step)
                {
                    tc.BeginFigure(new Point(rb.Left + i + shift, rb.Top - 4), false, false);
                    tc.LineTo(new Point(rb.Left + i + shift - rb.Height - 8, rb.Bottom + 4), true, false);
                }
            }
            tickGeo.Freeze();
            dc.DrawGeometry(null, Stroke(hiCol, 1.1, (isIdleLow ? 0.18 : 0.34) * alpha), tickGeo);
            dc.Pop();

            var outerGeo = MakePoly(outer.Pts, false);
            var innerGeo = MakePoly(inner.Pts, false);
            dc.DrawGeometry(null, Stroke(mainCol, isIdleLow ? 4.4 : 6.4, (isIdleLow ? 0.30 : 0.48) * alpha, cap: PenLineCap.Round), outerGeo);
            DashStyle? dash = (isIdleLow || power < 0.88) ? new DashStyle([10, 6], -(tt * 26 * speedMul) / 2.0) : null;
            dc.DrawGeometry(null, Stroke(hiCol, isIdleLow ? 1.6 : 2.2, (isIdleLow ? 0.68 : 0.96) * alpha, dash, PenLineCap.Round), outerGeo);
            dc.DrawGeometry(null, Stroke(mainCol, 1.1, (isIdleLow ? 0.36 : 0.62) * alpha), innerGeo);

            var anchorPen = Stroke(mainCol, 1.0, (isIdleLow ? 0.28 : 0.48) * alpha, new DashStyle([2, 3], 0));
            for (int i = 0; i < chain.Length; i++)
                dc.DrawLine(anchorPen, chain[i], inner.Pts[i]);

            if (power < 0.92 && power > 0.08 && !isIdleLow)
            {
                var fragBrush = Solid(hiCol, alpha * 0.85);
                for (int k = 0; k < outer.Normals.Length; k++)
                {
                    var a = outer.Pts[k];
                    var b = outer.Pts[k + 1];
                    var n = outer.Normals[k];
                    double mx = (a.X + b.X) * 0.5, my = (a.Y + b.Y) * 0.5;
                    double drift = (1.0 - power) * 16.0;
                    dc.DrawRectangle(fragBrush, null, new Rect(mx + n.X * drift - 2.5, my + n.Y * drift - 2.5, 5, 5));
                }
            }
        }

        public static void DrawElectricArc(DrawingContext dc, Point a, Point b, int seed, Color color)
        {
            const int segs = 6;
            double dx = b.X - a.X, dy = b.Y - a.Y;
            double len = double.Hypot(dx, dy);
            if (len < 1) return;
            double nx = -dy / len, ny = dx / len;
            var pts = new Point[segs + 1];
            pts[0] = a; pts[segs] = b;
            for (int i = 1; i < segs; i++)
            {
                double f = i / (double)segs;
                double jitter = Math.Sin(seed * 31.7 + i * 13.3) * Math.Min(10, len * 0.24);
                pts[i] = new Point(a.X + dx * f + nx * jitter, a.Y + dy * f + ny * jitter);
            }
            var geo = MakePoly(pts, false);
            dc.DrawGeometry(null, Stroke(color, 3.6, 0.45, cap: PenLineCap.Round), geo);
            dc.DrawGeometry(null, Stroke(Colors.White, 1.2, 0.92, cap: PenLineCap.Round), geo);
        }
    }
}
