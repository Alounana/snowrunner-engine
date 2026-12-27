using System.Windows;
using System.Windows.Media;

public partial class EraWindow
{
    sealed class MagiStandbyDust
    {
        enum DustPhase { Settled, Swept, Waiting, Falling }

        sealed class DustItem
        {
            public int Bi, Shape;
            public double U, V, X, Y, Vx, Vy, Size, BaseAlpha, Alpha, Rot, Spin, Phase, Timer, SwayX, DropH, FallDur;
            public Color Color;
            public DustPhase State = DustPhase.Settled;
        }

        sealed class PuffRing { public double X, Y, R, MaxR, Age, MaxAge; }
        sealed class TrailPt { public double X, Y, Age; }

        static readonly Color[] Palette =
        [
            Color.FromRgb(0x7D, 0x82, 0x8C),
            Color.FromRgb(0x94, 0x99, 0xA4),
            Color.FromRgb(0xAA, 0xB0, 0xBA),
            Color.FromRgb(0x6A, 0x6F, 0x78),
            Color.FromRgb(0xC0, 0xC4, 0xCC)
        ];

        readonly List<DustItem> items = [];
        readonly List<PuffRing> puffs = [];
        readonly List<TrailPt> trail = [];
        readonly double[] cleanRatio = new double[3];
        bool built;
        bool pointerInside;
        Point pointerPos;
        double pointerActiveT;

        public int TotalCount => items.Count;
        public int SettledCount => items.Count(i => i.State == DustPhase.Settled);
        public double CleanRatio(int bi) => cleanRatio[bi];

        static double Hash2(double ix, double iy)
        {
            double s = Math.Sin(ix * 127.1 + iy * 311.7) * 43758.5453123;
            return s - Math.Floor(s);
        }

        public void EnsureBuilt(Point[][] polys, Rect[] bboxes, double[] dxs, double[] dys)
        {
            if (built) return;
            built = true;
            items.Clear();
            int[] counts = [120, 120, 92];
            int seed = 1;
            for (int bi = 0; bi < 3; bi++)
            {
                int placed = 0, tries = 0;
                var bb = bboxes[bi];
                while (placed < counts[bi] && tries < counts[bi] * 14)
                {
                    tries++;
                    seed++;
                    double u = Hash2(seed * 1.17, bi * 13.7 + 1.3);
                    double v = Hash2(bi * 7.9 + 2.1, seed * 1.43);
                    bool inTextBand = Math.Abs(u - 0.5) < 0.24 && Math.Abs(v - 0.5) < 0.22;
                    if (inTextBand && Hash2(seed, 5.7) < 0.45) continue;
                    double lx = bb.Left + u * bb.Width, ly = bb.Top + v * bb.Height;
                    if (!MagiGeometry.PointInPoly(new Point(lx, ly), polys[bi])) continue;

                    double edgeBoost = Math.Max(Math.Abs(u - 0.5), Math.Abs(v - 0.5)) * 2.0;
                    double baseA = 0.44 + Hash2(seed, 3.1) * 0.42;
                    items.Add(new DustItem
                    {
                        Bi = bi, U = u, V = v,
                        X = lx + dxs[bi], Y = ly + dys[bi],
                        Shape = seed % 5, // 0,2=sq, 1=dia, 3=bar, 4=dot
                        Color = Palette[seed % Palette.Length],
                        Size = 1.25 + Hash2(seed, 9.3) * (1.45 + edgeBoost * 0.55),
                        BaseAlpha = baseA, Alpha = baseA,
                        Rot = Hash2(seed, 6.2) * Math.PI * 2.0,
                        Phase = seed * 0.73,
                        SwayX = (Hash2(seed, 8.1) - 0.5) * 16.0,
                        DropH = 20.0 + Hash2(seed, 4.9) * 24.0,
                        FallDur = 1.35 + Hash2(seed, 2.7) * 0.95
                    });
                    placed++;
                }
            }
        }

        public void Reset()
        {
            foreach (var d in items)
            {
                d.State = DustPhase.Settled;
                d.Vx = d.Vy = d.Spin = d.Timer = 0;
                d.Alpha = d.BaseAlpha;
            }
            puffs.Clear();
            trail.Clear();
            pointerActiveT = 0;
            cleanRatio[0] = cleanRatio[1] = cleanRatio[2] = 0;
        }

        public void OnMouseMove(Point p, double dtSec)
        {
            double mvx = pointerInside ? (p.X - pointerPos.X) / Math.Max(0.008, dtSec) : 0;
            double mvy = pointerInside ? (p.Y - pointerPos.Y) / Math.Max(0.008, dtSec) : 0;
            mvx = Math.Clamp(mvx, -900, 900);
            mvy = Math.Clamp(mvy, -900, 900);
            pointerInside = true;
            pointerPos = p;
            pointerActiveT = 1.0;
            trail.Add(new TrailPt { X = p.X, Y = p.Y, Age = 0 });
            if (trail.Count > 9) trail.RemoveAt(0);
            double brushR = 32.0 + Math.Min(18.0, double.Hypot(mvx, mvy) * 0.03);
            Disturb(p.X, p.Y, mvx, mvy, brushR, 1.0);
        }

        public void OnMouseLeave() => pointerInside = false;

        public void OnClickPuff(Point p)
        {
            puffs.Add(new PuffRing { X = p.X, Y = p.Y, R = 8, MaxR = 72, Age = 0, MaxAge = 0.45 });
            Disturb(p.X, p.Y, 0, 0, 76.0, 1.65);
        }

        void Disturb(double px, double py, double mvx, double mvy, double radius, double impulseMul)
        {
            double speed = double.Hypot(mvx, mvy);
            double r2 = radius * radius;
            foreach (var d in items)
            {
                if (d.State == DustPhase.Waiting) continue;
                double dx = d.X - px, dy = d.Y - py;
                double d2 = dx * dx + dy * dy;
                if (d2 > r2) continue;
                double dist = Math.Max(1.0, Math.Sqrt(d2));
                double falloff = 1.0 - dist / radius;
                double nx = dx / dist, ny = dy / dist;
                double curl = (d.Phase % 2.0 > 1.0 ? 1.0 : -1.0) * 34.0 * falloff;
                double push = (52.0 + Math.Min(180.0, speed * 0.55)) * (0.45 + 0.55 * falloff) * impulseMul;
                d.Vx = d.Vx * 0.35 + mvx * 0.24 * falloff * impulseMul + nx * push - ny * curl;
                d.Vy = d.Vy * 0.35 + mvy * 0.24 * falloff * impulseMul + ny * push + nx * curl - 14.0 * falloff;
                d.Spin = (d.Phase % 2.0 > 1.0 ? 1.0 : -1.0) * (3.0 + falloff * 5.5);
                d.State = DustPhase.Swept;
                d.Timer = 0;
                d.Alpha = Math.Min(0.95, d.BaseAlpha + 0.22);
            }
        }

        public void Step(double dt, Rect[] bboxes, double[] dxs, double[] dys, double speedMul)
        {
            double kDt = dt * (speedMul > 0 ? speedMul : 1.0);
            if (pointerActiveT > 0) pointerActiveT = Math.Max(0, pointerActiveT - dt * 2.2);
            for (int i = trail.Count - 1; i >= 0; i--)
            {
                trail[i].Age += dt;
                if (trail[i].Age > 0.28) trail.RemoveAt(i);
            }
            for (int i = puffs.Count - 1; i >= 0; i--)
            {
                var pf = puffs[i];
                pf.Age += kDt;
                pf.R = 8.0 + (1.0 - Math.Pow(1.0 - Math.Min(1.0, pf.Age / pf.MaxAge), 2.2)) * pf.MaxR;
                if (pf.Age >= pf.MaxAge) puffs.RemoveAt(i);
            }

            int[] counts = new int[3], swept = new int[3];
            foreach (var d in items)
            {
                var bb = bboxes[d.Bi];
                double hx = bb.Left + d.U * bb.Width + dxs[d.Bi];
                double hy = bb.Top + d.V * bb.Height + dys[d.Bi];
                counts[d.Bi]++;

                if (d.State == DustPhase.Settled)
                {
                    d.X = hx; d.Y = hy; d.Alpha = d.BaseAlpha;
                    continue;
                }
                swept[d.Bi]++;
                if (d.State == DustPhase.Swept)
                {
                    d.Timer += kDt;
                    d.X += d.Vx * kDt;
                    d.Y += d.Vy * kDt;
                    double drag = Math.Pow(0.08, kDt);
                    d.Vx *= drag;
                    d.Vy = d.Vy * drag + 8.0 * kDt;
                    d.Rot += d.Spin * kDt;
                    d.Spin *= Math.Pow(0.25, kDt);
                    double fadeDur = 0.85 + (d.Phase % 0.55);
                    d.Alpha = Math.Max(0, d.BaseAlpha * (1.0 - d.Timer / fadeDur));
                    if (d.Timer >= fadeDur)
                    {
                        d.State = DustPhase.Waiting;
                        d.Timer = 3.2 + (d.Phase * 1.9 % 3.6);
                    }
                }
                else if (d.State == DustPhase.Waiting)
                {
                    d.Timer -= kDt;
                    d.Alpha = 0;
                    if (d.Timer <= 0)
                    {
                        d.State = DustPhase.Falling;
                        d.Timer = 0;
                        d.X = hx + d.SwayX;
                        d.Y = hy - d.DropH;
                        d.Vx = d.Vy = 0;
                        d.Spin = (d.Phase % 2.0 > 1.0 ? 1.0 : -1.0) * 1.4;
                    }
                }
                else
                {
                    d.Timer += kDt;
                    double p = Math.Min(1.0, d.Timer / d.FallDur);
                    double ease = 1.0 - Math.Pow(1.0 - p, 2.2);
                    d.X = hx + d.SwayX * (1.0 - ease) + Math.Sin(p * Math.PI * 2.0 + d.Phase) * 3.5 * (1.0 - p);
                    d.Y = hy - d.DropH * (1.0 - ease);
                    d.Rot += d.Spin * kDt * (1.0 - p);
                    d.Alpha = d.BaseAlpha * Math.Min(1.0, p * 1.35);
                    if (p >= 1.0)
                    {
                        d.State = DustPhase.Settled;
                        d.X = hx; d.Y = hy; d.Alpha = d.BaseAlpha;
                    }
                }
            }
            for (int i = 0; i < 3; i++)
            {
                double target = counts[i] > 0 ? swept[i] / (double)counts[i] : 0;
                cleanRatio[i] += (target - cleanRatio[i]) * Math.Min(1.0, dt * 6.0);
            }
        }

        public void Render(DrawingContext dc, Rect[] bboxes, double[] dxs, double[] dys, bool animate)
        {
            foreach (var pf in puffs)
            {
                double inv = Math.Max(0, 1.0 - pf.Age / pf.MaxAge);
                dc.DrawEllipse(null, MagiGeometry.Stroke(Color.FromRgb(186, 194, 208), 1.2, inv * 0.42, new DashStyle([4, 5], 0)), new Point(pf.X, pf.Y), pf.R, pf.R);
            }
            if (animate && pointerActiveT > 0.02)
            {
                if (trail.Count > 1)
                {
                    var pts = trail.Select(t => new Point(t.X, t.Y)).ToArray();
                    dc.DrawGeometry(null, MagiGeometry.Stroke(Color.FromRgb(196, 204, 218), 1.1, 0.22 * pointerActiveT, new DashStyle([3, 4], 0)), MagiGeometry.MakePoly(pts, false));
                }
                if (pointerInside)
                    dc.DrawEllipse(null, MagiGeometry.Stroke(Color.FromRgb(196, 204, 218), 1.0, 0.24 * pointerActiveT, new DashStyle([3, 4], 0)), pointerPos, 26, 26);
            }

            foreach (var d in items)
            {
                if (d.Alpha <= 0.015) continue;
                var bb = bboxes[d.Bi];
                double x = animate ? d.X : (bb.Left + d.U * bb.Width + dxs[d.Bi]);
                double y = animate ? d.Y : (bb.Top + d.V * bb.Height + dys[d.Bi]);
                double s = d.Size;
                var brush = MagiGeometry.Solid(d.Color, d.Alpha);
                if (d.Shape == 4)
                {
                    dc.DrawRectangle(brush, null, new Rect(x - s * 0.42, y - s * 0.42, s * 0.84, s * 0.84));
                    continue;
                }
                dc.PushTransform(new TranslateTransform(x, y));
                dc.PushTransform(new RotateTransform(d.Rot * 180.0 / Math.PI));
                if (d.Shape == 1)
                    dc.DrawGeometry(brush, null, MagiGeometry.MakePoly([new(0, -s * 0.72), new(s * 0.72, 0), new(0, s * 0.72), new(-s * 0.72, 0)]));
                else if (d.Shape == 3)
                    dc.DrawRectangle(brush, null, new Rect(-s * 0.85, -s * 0.28, s * 1.7, s * 0.56));
                else
                    dc.DrawRectangle(brush, null, new Rect(-s * 0.5, -s * 0.5, s, s));
                dc.Pop();
                dc.Pop();
            }
        }
    }

    sealed class MagiOverrideEngine
    {
        sealed class Particle
        {
            public int Id, Shape;
            public double X, Y, Vx, Vy, Size, Rot, Spin, Life, MaxLife;
            public Color Color;
            public bool Bounced, Pushed;
            public readonly List<Point> Trail = [];
        }
        sealed class Ripple { public double X, Y, Nx, Ny, Age, MaxAge; public Color Color; public bool IsShield; }
        sealed class Spark { public double X, Y, Vx, Vy, Age, MaxAge, Size; public Color Color; }
        sealed class Shockwave
        {
            public double X, Y, R, MaxR, Age, MaxAge;
            public bool Primary;
            public readonly HashSet<int> Pushed = [];
        }

        static readonly Color[] ColorsPool =
        [
            Color.FromRgb(0x8A, 0xF0, 0xFF),
            Color.FromRgb(0xD2, 0xA6, 0xFF),
            Color.FromRgb(0xFF, 0x78, 0xB8),
            Color.FromRgb(0xFF, 0xF0, 0xC4),
            Color.FromRgb(0x98, 0xF5, 0xD8)
        ];

        readonly Random rng = new(240666);
        readonly List<Particle> particles = [];
        readonly List<Ripple> ripples = [];
        readonly List<Spark> sparks = [];
        readonly List<Shockwave> shockwaves = [];
        readonly double[] shieldPower = [1.0, 1.0, 1.0];
        readonly double[] shieldTarget = [1.0, 1.0, 1.0];
        readonly double[] hitFlash = new double[3];
        double spawnAcc;
        int seq = 1;

        public double ShieldPower(int bi) => shieldPower[bi];
        public double ShieldTarget(int bi) => shieldTarget[bi];
        public double HitFlash(int bi) => hitFlash[bi];
        public int ParticleCount => particles.Count;
        public int ShockwaveCount => shockwaves.Count;

        public static double[] DesiredShieldTargets(MagiState st) => st switch
        {
            MagiState.Offline => [0.52, 0.52, 0.52],
            MagiState.Handshake or MagiState.Normal or MagiState.Loading => [1.0, 1.0, 1.0],
            MagiState.Stalled => [0.0, 1.0, 1.0],
            MagiState.EngineLost => [1.0, 0.0, 1.0],
            MagiState.BothStalled => [0.0, 0.0, 0.52],
            _ => [0.0, 0.0, 0.0]
        };

        public void SyncTargets(MagiState st, bool snapImmediate)
        {
            var t = DesiredShieldTargets(st);
            for (int i = 0; i < 3; i++)
            {
                shieldTarget[i] = t[i];
                if (snapImmediate) shieldPower[i] = t[i];
            }
        }

        public void Reset()
        {
            particles.Clear();
            ripples.Clear();
            sparks.Clear();
            shockwaves.Clear();
            hitFlash[0] = hitFlash[1] = hitFlash[2] = 0;
            spawnAcc = 0;
        }

        public void TriggerShockwave(Point hub, double w, double h)
        {
            double maxR = double.Hypot(Math.Max(200, w), Math.Max(160, h)) * 0.68;
            shockwaves.Add(new Shockwave { X = hub.X, Y = hub.Y, R = 6, MaxR = maxR, Age = 0, MaxAge = 0.92, Primary = true });
            shockwaves.Add(new Shockwave { X = hub.X, Y = hub.Y, R = 0, MaxR = maxR * 0.85, Age = -0.14, MaxAge = 0.78, Primary = false });
        }

        public void Step(double dt, double w, double h, Point[][] worldPolys, Rect[] bboxes, double[] dxs, double[] dys,
            MagiState state, double speedMul, bool calm)
        {
            double kDt = dt * (speedMul > 0 ? speedMul : 1.0);
            for (int i = 0; i < 3; i++)
            {
                double rate = shieldTarget[i] < shieldPower[i] ? 1.35 : 3.2;
                shieldPower[i] += (shieldTarget[i] - shieldPower[i]) * Math.Min(1.0, kDt * rate);
                if (Math.Abs(shieldTarget[i] - shieldPower[i]) < 0.005) shieldPower[i] = shieldTarget[i];
                if (hitFlash[i] > 0) hitFlash[i] = Math.Max(0, hitFlash[i] - dt * 3.6);
            }

            bool isCrash = state == MagiState.Crash;
            bool isIdleLow = state == MagiState.Offline;
            if (!isCrash)
            {
                double interval = (isIdleLow ? 0.34 : 0.11) / Math.Max(0.4, speedMul);
                spawnAcc += dt;
                while (spawnAcc >= interval)
                {
                    spawnAcc -= interval;
                    SpawnParticle(w, h, bboxes, dxs, dys, isIdleLow, calm);
                }
            }

            // 预计算当前帧三块外向等距护盾外沿折线
            var shields = new (Point[] Pts, Vector[] Normals)[3];
            for (int bi = 0; bi < 3; bi++)
            {
                double pw = shieldPower[bi];
                double retract = isIdleLow ? 0.92 : (0.28 + 0.72 * pw);
                double outerDist = (10.0 + 6.0 * (isIdleLow ? 0.72 : Math.Min(1.0, pw * 1.1))) * retract;
                double capExt = isIdleLow ? 2.0 : 3.5 * pw;
                shields[bi] = MagiGeometry.OffsetOutwardChain(MagiGeometry.OutwardChainFor(bi, worldPolys[bi]), outerDist, capExt);
            }

            for (int i = shockwaves.Count - 1; i >= 0; i--)
            {
                var sw = shockwaves[i];
                sw.Age += kDt;
                if (sw.Age < 0) continue;
                double p = Math.Min(1.0, sw.Age / sw.MaxAge);
                double prevR = sw.R;
                sw.R = 6.0 + (1.0 - Math.Pow(1.0 - p, 2.35)) * sw.MaxR;
                foreach (var pt in particles)
                {
                    if (sw.Pushed.Contains(pt.Id)) continue;
                    double dist = double.Hypot(pt.X - sw.X, pt.Y - sw.Y);
                    if (dist <= sw.R + 14.0 && dist >= prevR - 36.0)
                    {
                        sw.Pushed.Add(pt.Id);
                        double ang = Math.Atan2(pt.Y - sw.Y, pt.X - sw.X);
                        double blast = (sw.Primary ? 490.0 : 320.0) + rng.NextDouble() * 140.0;
                        pt.Vx = Math.Cos(ang) * blast;
                        pt.Vy = Math.Sin(ang) * blast;
                        pt.Pushed = true;
                        pt.Bounced = true;
                        pt.Spin *= 3.2;
                    }
                }
                if (sw.Age >= sw.MaxAge) shockwaves.RemoveAt(i);
            }

            for (int i = particles.Count - 1; i >= 0; i--)
            {
                var pt = particles[i];
                pt.Life += dt;
                pt.Trail.Add(new Point(pt.X, pt.Y));
                if (pt.Trail.Count > (pt.Pushed ? 9 : 4)) pt.Trail.RemoveAt(0);
                pt.X += pt.Vx * kDt;
                pt.Y += pt.Vy * kDt;
                pt.Rot += pt.Spin * kDt;

                bool outOfBounds = pt.X < -70 || pt.X > w + 70 || pt.Y < -70 || pt.Y > h + 70;
                if ((pt.Bounced && pt.Life > pt.MaxLife) || (outOfBounds && (pt.Bounced || pt.Pushed || pt.Life > 1.2)) || pt.Life > 28.0)
                {
                    particles.RemoveAt(i);
                    continue;
                }
                if (pt.Bounced || isCrash) continue;

                bool handled = false;
                for (int bi = 0; bi < 3; bi++)
                {
                    if (shieldPower[bi] <= 0.25) continue;
                    var hit = MagiGeometry.HitOutwardShield(new Point(pt.X, pt.Y), new Vector(pt.Vx, pt.Vy), shields[bi].Pts, shields[bi].Normals, 7.0);
                    if (hit is not { } hInfo) continue;
                    double dot = pt.Vx * hInfo.Normal.X + pt.Vy * hInfo.Normal.Y;
                    pt.Vx = (pt.Vx - 2.0 * dot * hInfo.Normal.X) * 0.90 + hInfo.Normal.X * 58.0;
                    pt.Vy = (pt.Vy - 2.0 * dot * hInfo.Normal.Y) * 0.90 + hInfo.Normal.Y * 58.0;
                    pt.X = hInfo.HitPoint.X + hInfo.Normal.X * 3.5;
                    pt.Y = hInfo.HitPoint.Y + hInfo.Normal.Y * 3.5;
                    pt.Bounced = true;
                    pt.MaxLife = pt.Life + 0.56;
                    ripples.Add(new Ripple { X = hInfo.HitPoint.X, Y = hInfo.HitPoint.Y, Nx = hInfo.Normal.X, Ny = hInfo.Normal.Y, MaxAge = 0.44, Color = Color.FromRgb(0xFF, 0xD8, 0x78), IsShield = true });
                    for (int k = 0; k < 3; k++)
                    {
                        double sa = Math.Atan2(hInfo.Normal.Y, hInfo.Normal.X) + (rng.NextDouble() - 0.5) * 1.4;
                        double ss = 48.0 + rng.NextDouble() * 68.0;
                        sparks.Add(new Spark { X = hInfo.HitPoint.X, Y = hInfo.HitPoint.Y, Vx = Math.Cos(sa) * ss, Vy = Math.Sin(sa) * ss, MaxAge = 0.30, Color = Color.FromRgb(0xFF, 0xF0, 0xB8), Size = 1.6 });
                    }
                    handled = true;
                    break;
                }
                if (handled) continue;

                for (int bi = 0; bi < 3; bi++)
                {
                    if (shieldPower[bi] > 0.25) continue;
                    if (!MagiGeometry.PointInPoly(new Point(pt.X, pt.Y), worldPolys[bi])) continue;
                    var hit = MagiGeometry.NearestEdgeNormal(new Point(pt.X, pt.Y), worldPolys[bi]);
                    hitFlash[bi] = Math.Min(1.0, hitFlash[bi] + 0.55);
                    ripples.Add(new Ripple { X = pt.X, Y = pt.Y, Nx = hit.Normal.X, Ny = hit.Normal.Y, MaxAge = 0.48, Color = Color.FromRgb(0xFF, 0x4A, 0x3C), IsShield = false });
                    for (int k = 0; k < 7; k++)
                    {
                        double sa = Math.Atan2(hit.Normal.Y, hit.Normal.X) + (rng.NextDouble() - 0.5) * 2.1;
                        double ss = 65.0 + rng.NextDouble() * 115.0;
                        sparks.Add(new Spark
                        {
                            X = pt.X, Y = pt.Y, Vx = Math.Cos(sa) * ss, Vy = Math.Sin(sa) * ss,
                            MaxAge = 0.36 + rng.NextDouble() * 0.16,
                            Color = k % 2 == 0 ? Colors.White : Color.FromRgb(0xFF, 0x76, 0x38), Size = 2.0
                        });
                    }
                    particles.RemoveAt(i);
                    break;
                }
            }

            for (int i = ripples.Count - 1; i >= 0; i--)
            {
                ripples[i].Age += kDt;
                if (ripples[i].Age >= ripples[i].MaxAge) ripples.RemoveAt(i);
            }
            for (int i = sparks.Count - 1; i >= 0; i--)
            {
                var sp = sparks[i];
                sp.Age += kDt;
                sp.X += sp.Vx * dt;
                sp.Y += sp.Vy * dt;
                sp.Vx *= 0.94; sp.Vy *= 0.94;
                if (sp.Age >= sp.MaxAge) sparks.RemoveAt(i);
            }
        }

        void SpawnParticle(double w, double h, Rect[] bboxes, double[] dxs, double[] dys, bool isIdleLow, bool calm)
        {
            int maxCount = calm ? 20 : (isIdleLow ? 14 : 36);
            if (particles.Count >= maxCount) return;

            var exposed = new List<int>(3);
            for (int i = 0; i < 3; i++) if (shieldTarget[i] < 0.15) exposed.Add(i);
            int targetIdx = exposed.Count > 0 && rng.NextDouble() < 0.64 ? exposed[rng.Next(exposed.Count)] : rng.Next(3);
            var bb = bboxes[targetIdx];
            double tx = bb.Left + bb.Width * 0.5 + dxs[targetIdx] + (rng.NextDouble() - 0.5) * bb.Width * 0.52;
            double ty = bb.Top + bb.Height * 0.5 + dys[targetIdx] + (rng.NextDouble() - 0.5) * bb.Height * 0.44;

            double sx, sy, r = rng.NextDouble();
            if (targetIdx == 0)
            {
                if (r < 0.52) { sx = -10; sy = rng.NextDouble() * (h * 0.62); }
                else { sx = rng.NextDouble() * (w * 0.48); sy = -10; }
            }
            else if (targetIdx == 1)
            {
                if (r < 0.52) { sx = w + 10; sy = rng.NextDouble() * (h * 0.62); }
                else { sx = w * 0.52 + rng.NextDouble() * (w * 0.48); sy = -10; }
            }
            else
            {
                if (r < 0.68) { sx = w * 0.08 + rng.NextDouble() * (w * 0.84); sy = h + 10; }
                else if (r < 0.84) { sx = -10; sy = h * 0.60 + rng.NextDouble() * (h * 0.40); }
                else { sx = w + 10; sy = h * 0.60 + rng.NextDouble() * (h * 0.40); }
            }

            double ang = Math.Atan2(ty - sy, tx - sx);
            double spd = isIdleLow ? (68.0 + rng.NextDouble() * 28.0) : (104.0 + rng.NextDouble() * 82.0);
            int id = seq++;
            particles.Add(new Particle
            {
                Id = id, X = sx, Y = sy, Vx = Math.Cos(ang) * spd, Vy = Math.Sin(ang) * spd,
                Shape = id % 5, Color = ColorsPool[id % ColorsPool.Length],
                Size = 3.6 + (id % 4) * 1.1,
                Rot = rng.NextDouble() * Math.PI * 2.0,
                Spin = (id % 2 == 0 ? 1.0 : -1.0) * (2.0 + (id % 5) * 0.8),
                MaxLife = 24.0
            });
        }

        public void RenderParticlesAndWaves(DrawingContext dc, double w, double h, Point hub, MagiState state, bool animate)
        {
            foreach (var rp in ripples)
            {
                double p = rp.Age / rp.MaxAge, inv = 1.0 - p;
                if (rp.IsShield)
                {
                    double ang = Math.Atan2(rp.Ny, rp.Nx);
                    double r = 6.0 + p * 22.0;
                    double ox = rp.X - rp.Nx * 5.0, oy = rp.Y - rp.Ny * 5.0;
                    var arcPts = new Point[9];
                    for (int k = 0; k < arcPts.Length; k++)
                    {
                        double a = ang - 0.95 + (1.90 * k / (arcPts.Length - 1));
                        arcPts[k] = new(ox + Math.Cos(a) * r, oy + Math.Sin(a) * r);
                    }
                    dc.DrawGeometry(null, MagiGeometry.Stroke(rp.Color, 2.4 * inv + 0.6, inv * 0.92, cap: PenLineCap.Round), MagiGeometry.MakePoly(arcPts, false));
                    dc.DrawEllipse(MagiGeometry.Solid(Colors.White, inv * 0.85), null, new(rp.X, rp.Y), 2.5 * inv + 0.8, 2.5 * inv + 0.8);
                }
                else
                {
                    dc.DrawEllipse(null, MagiGeometry.Stroke(Color.FromRgb(0xFF, 0x4E, 0x3A), 2.8 * inv + 0.8, inv * 0.95), new(rp.X, rp.Y), 4.0 + p * 18.0, 4.0 + p * 18.0);
                    dc.DrawEllipse(MagiGeometry.Solid(Colors.White, inv * 0.90), null, new(rp.X, rp.Y), 4.2 * inv, 4.2 * inv);
                }
            }

            foreach (var sp in sparks)
            {
                double inv = 1.0 - sp.Age / sp.MaxAge;
                dc.DrawLine(MagiGeometry.Stroke(sp.Color, sp.Size * inv + 0.5, inv, cap: PenLineCap.Round),
                    new(sp.X, sp.Y), new(sp.X - sp.Vx * 0.032, sp.Y - sp.Vy * 0.032));
            }

            if (animate)
            {
                foreach (var pt in particles)
                {
                    double fade = pt.Bounced && !pt.Pushed ? Math.Max(0, (pt.MaxLife - pt.Life) / 0.56) : 1.0;
                    if (pt.Trail.Count > 1)
                    {
                        var tp = new Point[pt.Trail.Count + 1];
                        for (int k = 0; k < pt.Trail.Count; k++) tp[k] = pt.Trail[k];
                        tp[^1] = new Point(pt.X, pt.Y);
                        dc.DrawGeometry(null, MagiGeometry.Stroke(pt.Pushed ? Color.FromRgb(0xFF, 0xD6, 0x99) : pt.Color, pt.Pushed ? 2.2 : 1.2, (pt.Pushed ? 0.65 : 0.28) * fade), MagiGeometry.MakePoly(tp, false));
                    }
                    DrawParticleGlyph(dc, pt.X, pt.Y, pt.Rot, pt.Shape, pt.Size, pt.Pushed ? Color.FromRgb(0xFF, 0xF2, 0xD6) : pt.Color, fade);
                }
            }
            else
            {
                bool isCrash = state == MagiState.Crash;
                for (int i = 0; i < 18; i++)
                {
                    double ang = (i / 18.0) * Math.PI * 2.0 + 0.25;
                    double dist = isCrash ? (Math.Min(w, h) * 0.44 + (i % 3) * 18.0) : (108.0 + (i % 4) * 26.0);
                    double px = hub.X + Math.Cos(ang) * dist * 1.25;
                    double py = hub.Y + Math.Sin(ang) * dist * 0.78;
                    if (isCrash)
                        dc.DrawLine(MagiGeometry.Stroke(Color.FromRgb(0xFF, 0xD6, 0x99), 2.0, 0.55), new(px, py), new(px - Math.Cos(ang) * 20, py - Math.Sin(ang) * 20));
                    DrawParticleGlyph(dc, px, py, i * 0.9, i % 5, 4.0 + (i % 3) * 1.1, isCrash ? Color.FromRgb(0xFF, 0xF2, 0xD6) : ColorsPool[i % ColorsPool.Length], 1.0);
                }
            }

            if (animate)
            {
                foreach (var sw in shockwaves)
                    if (sw.Age >= 0) DrawShockwaveRing(dc, sw.X, sw.Y, sw.R, Math.Min(1.0, sw.Age / sw.MaxAge), sw.Primary);
            }
            else if (state == MagiState.Crash)
            {
                DrawShockwaveRing(dc, hub.X, hub.Y, Math.Min(w, h) * 0.42, 0.45, true);
            }
        }

        static void DrawParticleGlyph(DrawingContext dc, double x, double y, double rot, int shape, double s, Color col, double fade)
        {
            dc.PushTransform(new TranslateTransform(x, y));
            dc.PushTransform(new RotateTransform(rot * 180.0 / Math.PI));
            Point[] pts = shape switch
            {
                0 => [new(s * 1.35, 0), new(-s * 0.9, -s * 0.85), new(-s * 0.9, s * 0.85)],
                1 => [new(s * 1.25, 0), new(0, -s * 0.78), new(-s * 1.25, 0), new(0, s * 0.78)],
                2 => [new(-s * 0.75, -s * 0.75), new(s * 0.75, -s * 0.75), new(s * 0.75, s * 0.75), new(-s * 0.75, s * 0.75)],
                3 => BuildStarPts(s),
                _ => [new(s * 1.65, 0), new(0, -s * 0.45), new(-s * 1.2, 0), new(0, s * 0.45)]
            };
            dc.DrawGeometry(MagiGeometry.Solid(col, 0.88 * fade), MagiGeometry.Stroke(Colors.White, 0.9, 0.72 * fade), MagiGeometry.MakePoly(pts));
            dc.Pop();
            dc.Pop();
        }

        static Point[] BuildStarPts(double s)
        {
            var pts = new Point[8];
            for (int k = 0; k < 8; k++)
            {
                double a = k * Math.PI * 0.25;
                double r = k % 2 == 0 ? s * 1.25 : s * 0.36;
                pts[k] = new(Math.Cos(a) * r, Math.Sin(a) * r);
            }
            return pts;
        }

        static void DrawShockwaveRing(DrawingContext dc, double cx, double cy, double r, double p, bool primary)
        {
            double inv = 1.0 - p;
            dc.DrawEllipse(null, MagiGeometry.Stroke(primary ? Color.FromRgb(0xFF, 0x52, 0x48) : Color.FromRgb(0xFF, 0xD4, 0x78), (primary ? 18.0 : 10.0) * inv + 2.0, inv * (primary ? 0.55 : 0.35)), new(cx, cy), r, r);
            dc.DrawEllipse(null, MagiGeometry.Stroke(Colors.White, (primary ? 3.4 : 1.8) * inv + 0.8, inv * (primary ? 0.95 : 0.65)), new(cx, cy), r, r);
            if (primary && inv > 0.15)
            {
                var rayPen = MagiGeometry.Stroke(Color.FromRgb(0xFF, 0xE2, 0x9A), 1.4, inv * 0.65, cap: PenLineCap.Round);
                for (int k = 0; k < 16; k++)
                {
                    double a = (k / 16.0) * Math.PI * 2.0 + p * 0.18;
                    double r0 = Math.Max(8.0, r - 28.0 * inv), r1 = r + 8.0 * inv;
                    dc.DrawLine(rayPen, new(cx + Math.Cos(a) * r0, cy + Math.Sin(a) * r0), new(cx + Math.Cos(a) * r1, cy + Math.Sin(a) * r1));
                }
            }
        }
    }
}
