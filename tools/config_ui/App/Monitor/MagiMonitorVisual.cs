using System.Globalization;
using System.Windows;
using System.Windows.Input;
using System.Windows.Media;

public partial class EraWindow
{
    internal enum MagiMode { Simple, Detailed, Standby, Override }
    internal enum MagiState { Offline, Handshake, Normal, Loading, Stalled, BothStalled, EngineLost, Crash }
    internal enum MagiPerf { Full, Calm, Off }

    internal static MagiState ClassifyMonitorState(PluginTools.Observation obs)
    {
        if (obs.Alert || Is(obs.Engine, "初始化中止")) return MagiState.Crash;
        if (!obs.Running)
            return Is(obs.Game, "无法确认") || Is(obs.Engine, "未观测到进程") ? MagiState.EngineLost : MagiState.Offline;
        if (obs.Stalled)
            return obs.Pulse ? MagiState.Stalled : MagiState.BothStalled;
        if (Is(obs.Game, "可能正在加载")) return MagiState.Loading;
        if (Is(obs.Game, "等待窗口") || Is(obs.Game, "等待响应")) return MagiState.Handshake;
        if (Is(obs.Game, "运行中"))
            return obs.Pulse ? MagiState.Normal : Is(obs.Engine, "响应待确认") ? MagiState.Handshake : MagiState.EngineLost;
        return MagiState.Handshake;
    }

    internal static string OverrideLinkLabel(MagiState state) => state switch
    {
        MagiState.Offline => T("救援模式中 · 护盾就位"),
        MagiState.Handshake => T("救援模式中 · 正在同步"),
        MagiState.Normal => T("救援模式中 · 护盾已展开"),
        MagiState.Loading => T("救援模式中 · 高负载读图"),
        MagiState.Stalled => T("窗口阻塞 · 游戏防护中断"),
        MagiState.BothStalled => T("双端无响应 · 仅耦合维持"),
        MagiState.EngineLost => T("插件失联 · 插件防护中断"),
        _ => T("连接中止 · 请核对现场记录")
    };

    internal static (string LinkLabel, string GameColor, string EngColor, string LinkColor) DescribeMonitorState(
        MagiState state, MagiMode mode)
    {
        if (mode == MagiMode.Standby)
        {
            if (state == MagiState.Offline)
                return (T("监测待机 · 等待游戏"), "#8E96A4", "#8E96A4", "#7C8492");
            return state switch
            {
                MagiState.Crash => (T("检测到异常退出（未定位配套插件）"), "#FF5C5C", "#8E96A4", "#FF5C5C"),
                MagiState.Normal => (T("游戏运行中 · 实时遥测有效"), "#70D088", "#68C8E8", "#70D088"),
                MagiState.Loading => (T("游戏加载中 · 实时遥测有效"), "#68D8D8", "#70D088", "#68D8D8"),
                MagiState.Stalled => (T("窗口阻塞 · 持续监测中"), "#F0A048", "#8E96A4", "#F0A048"),
                MagiState.BothStalled => (T("窗口与通道均无响应"), "#E87424", "#E87424", "#FFD760"),
                MagiState.EngineLost => (T("游戏运行中 · 插件未接入"), "#70D088", "#F0A048", "#F0A048"),
                _ => (T("正在观测游戏进程"), "#74B8F0", "#8E96A4", "#74B8F0")
            };
        }
        if (mode == MagiMode.Override)
        {
            string link = OverrideLinkLabel(state);
            return state switch
            {
                MagiState.Offline => (link, "#9E6868", "#9E6868", "#C89878"),
                MagiState.Handshake => (link, "#FF9C60", "#FF9C60", "#FF9C60"),
                MagiState.Normal => (link, "#F5B454", "#FF8C68", "#FFD700"),
                MagiState.Loading => (link, "#FFC868", "#FF8C68", "#FFC868"),
                MagiState.Stalled => (link, "#FF8042", "#FF8C68", "#FFE078"),
                MagiState.BothStalled => (link, "#FF4C30", "#FF4C30", "#FFE078"),
                MagiState.EngineLost => (link, "#F5B454", "#FF8042", "#FFE078"),
                _ => (link, "#FF5060", "#FF5060", "#FF2440")
            };
        }
        bool tokyo = mode == MagiMode.Detailed;
        return state switch
        {
            MagiState.Offline => (T("待机值守 · 监听进程"), tokyo ? "#7989B0" : "#80888C", tokyo ? "#7989B0" : "#80888C", tokyo ? "#7989B0" : "#80888C"),
            MagiState.Handshake => (T("正在建立双向握手"), tokyo ? "#7AA2F7" : "#74B8F0", tokyo ? "#7AA2F7" : "#74B8F0", tokyo ? "#7AA2F7" : "#74B8F0"),
            MagiState.Normal => (T("严密咬合 · 双端同步"), tokyo ? "#73E2B8" : "#70D088", tokyo ? "#7DCFFF" : "#68C8E8", tokyo ? "#73E2B8" : "#70D088"),
            MagiState.Loading => (T("读图高负载 · 插件存活"), tokyo ? "#7DCFFF" : "#68D8D8", tokyo ? "#73E2B8" : "#70D088", tokyo ? "#7DCFFF" : "#68D8D8"),
            MagiState.Stalled => (T("窗口阻塞 · 插件仍存活"), tokyo ? "#FAB387" : "#F0A048", tokyo ? "#73E2B8" : "#70D088", tokyo ? "#FAB387" : "#F0A048"),
            MagiState.BothStalled => (T("双端高压龟裂 · 持续重连"), tokyo ? "#F08246" : "#E87424", tokyo ? "#F08246" : "#E87424", tokyo ? "#FAD975" : "#FFD760"),
            MagiState.EngineLost => (T("仅游戏运行 · 插件失联"), tokyo ? "#73E2B8" : "#70D088", tokyo ? "#FAB387" : "#F0A048", tokyo ? "#FAB387" : "#F0A048"),
            _ => (T("装甲爆裂 · 请核对现场记录"), tokyo ? "#F38BA8" : "#FF5C5C", tokyo ? "#F38BA8" : "#FF5C5C", tokyo ? "#FF4D73" : "#FF5C5C")
        };
    }

    sealed class MagiMonitorVisual : FrameworkElement
    {
        struct Spring { public double X, V, Target; }
        enum Level { Off, Hand, Load, Ok, Warn, Both, Err }
        enum TransKind { None, LockIn, EjectWarn, Shatter, ScanEngage, StandbyOpen }

        readonly MagiStandbyDust standbyDust = new();
        readonly MagiOverrideEngine overrideEngine = new();
        Spring gDx, gDy, eDx, eDy, lDy, stressCrack, shatter;
        Color[] prevCol = [Colors.Gray, Colors.Gray, Colors.Gray];
        Color[] currCol = [Colors.Gray, Colors.Gray, Colors.Gray];
        double colorT = 1.0, transT, shakeAmp, captureT, stallJolt, simTime;
        double lastW = 560, lastH = 276;
        Point lastHub = new(280, 134);
        long lastMoveTick;
        TransKind transKind = TransKind.None;
        bool initialized;
        MagiMode mode = MagiMode.Simple;
        MagiPerf perf = MagiPerf.Full;
        MagiState state = MagiState.Offline;
        string gameSub = T("等待检测"), engSub = T("待确认"), linkSub = T("待机值守 · 监听进程");

        public MagiState CurrentState => state;
        public MagiMode CurrentMode => mode;
        internal int DustTotalCount => standbyDust.TotalCount;
        internal int DustSettledCount => standbyDust.SettledCount;
        internal double OverrideShieldTarget(int bi) => overrideEngine.ShieldTarget(bi);
        internal int OverrideParticleCount => overrideEngine.ParticleCount;
        internal int OverrideShockwaveCount => overrideEngine.ShockwaveCount;

        public MagiMonitorVisual()
        {
            IsHitTestVisible = true;
            ClipToBounds = true;
            SnapsToDevicePixels = false;
            MouseMove += (_, e) => {
                if (mode != MagiMode.Standby || perf == MagiPerf.Off) return;
                long now = Environment.TickCount64;
                double dtSec = lastMoveTick == 0 ? 0.016 : (now - lastMoveTick) / 1000.0;
                lastMoveTick = now;
                standbyDust.OnMouseMove(e.GetPosition(this), dtSec);
            };
            MouseLeave += (_, _) => standbyDust.OnMouseLeave();
            MouseLeftButtonDown += (_, e) => {
                if (mode != MagiMode.Standby || perf == MagiPerf.Off) return;
                standbyDust.OnClickPuff(e.GetPosition(this));
            };
        }

        internal void SimulateDustSweep(Point p) => standbyDust.OnMouseMove(p, 0.016);
        internal void SimulateDustPuff(Point p) => standbyDust.OnClickPuff(p);

        static void StepSpring(ref Spring s, double dt, double k = 195, double d = 17)
        {
            double f = (s.Target - s.X) * k - s.V * d;
            s.V += f * dt;
            s.X += s.V * dt;
        }

        static (Level G, Level E, Level L) LevelsFor(MagiState s) => s switch
        {
            MagiState.Offline => (Level.Off, Level.Off, Level.Off),
            MagiState.Handshake => (Level.Hand, Level.Hand, Level.Hand),
            MagiState.Normal => (Level.Ok, Level.Ok, Level.Ok),
            MagiState.Loading => (Level.Load, Level.Ok, Level.Load),
            MagiState.Stalled => (Level.Warn, Level.Ok, Level.Warn),
            MagiState.BothStalled => (Level.Both, Level.Both, Level.Both),
            MagiState.EngineLost => (Level.Ok, Level.Warn, Level.Warn),
            _ => (Level.Err, Level.Err, Level.Err)
        };

        static Color ColorFor(Level lv, bool isEng, MagiPalette p) => lv switch
        {
            Level.Off => p.Off,
            Level.Hand => p.Hand,
            Level.Load => p.Load,
            Level.Ok => isEng ? p.OkE : p.OkG,
            Level.Warn => p.Warn,
            Level.Both => p.WarnDeep,
            _ => p.Err
        };

        static (double gx, double gy, double ex, double ey, double ly, double stress, double shat) TargetPose(MagiState s, MagiMode m)
        {
            if (m == MagiMode.Standby) return (-13, -10, 13, -10, 11, 0, 0);
            return s switch
            {
                MagiState.Offline => (-12, -9, 12, -9, 10, 0, 0),
                MagiState.Handshake => (-6, -5, 6, -5, 6, 0, 0),
                MagiState.Normal => (-1.5, -1.5, 1.5, -1.5, 1.5, 0, 0),
                MagiState.Loading => (-3, -2, 1.5, -1.5, 2, 0, 0),
                MagiState.Stalled => (-15, -11, 1.5, -1.5, 4, 0.45, 0),
                MagiState.BothStalled => (-17, -11, 17, -11, 11, 1.0, 0),
                MagiState.EngineLost => (-1.5, -1.5, 15, -11, 4, 0.42, 0),
                _ => (-15, -11, 15, -11, 11, 1.0, 1.0)
            };
        }

        public void TriggerCapture()
        {
            if (perf == MagiPerf.Off || mode == MagiMode.Standby) return;
            captureT = 1.0;
            InvalidateVisual();
        }

        public void Apply(PluginTools.Observation obs, MagiMode nextMode, MagiPerf perfMode)
        {
            var next = ClassifyMonitorState(obs);
            bool modeChanged = mode != nextMode;
            bool stateChanged = !initialized || next != state;
            bool perfChanged = perf != perfMode;

            mode = nextMode;
            perf = perfMode;
            bool isStandby = mode == MagiMode.Standby;
            bool isOverride = mode == MagiMode.Override;
            bool hasRealSignal = obs.Running || obs.Alert || !(Is(obs.Game, "等待检测") || Is(obs.Game, "未定位"));
            var effNext = isStandby && !hasRealSignal ? MagiState.Offline : next;

            gameSub = isStandby && !hasRealSignal ? T("未识别") : obs.Game;
            engSub = isStandby && !hasRealSignal ? T("插件缺失") : obs.Engine;
            linkSub = isStandby && !hasRealSignal ? T("监测休眠 · 等待定位插件") : DescribeMonitorState(next, mode).LinkLabel;

            var pal = MagiPalette.For(mode);
            var (gLv, eLv, lLv) = LevelsFor(effNext);
            Color[] nextCols = [ColorFor(gLv, false, pal), ColorFor(eLv, true, pal), ColorFor(lLv, false, pal)];
            var pose = TargetPose(effNext, mode);

            if (modeChanged)
            {
                if (!isOverride) overrideEngine.Reset();
                if (isStandby) standbyDust.Reset();
            }
            overrideEngine.SyncTargets(effNext, !initialized || perf == MagiPerf.Off || modeChanged);

            if (!initialized || perf == MagiPerf.Off || isStandby)
            {
                state = next;
                prevCol = nextCols; currCol = nextCols; colorT = 1.0;
                gDx = new Spring { X = pose.gx, Target = pose.gx };
                gDy = new Spring { X = pose.gy, Target = pose.gy };
                eDx = new Spring { X = pose.ex, Target = pose.ex };
                eDy = new Spring { X = pose.ey, Target = pose.ey };
                lDy = new Spring { X = pose.ly, Target = pose.ly };
                stressCrack = new Spring { X = pose.stress, Target = pose.stress };
                shatter = new Spring { X = pose.shat, Target = pose.shat };
                transT = 0; shakeAmp = 0; stallJolt = 0;
                initialized = true;
                InvalidateVisual();
                return;
            }

            if (modeChanged && !stateChanged)
            {
                prevCol = nextCols; currCol = nextCols; colorT = 1.0;
                gDx.Target = pose.gx; gDy.Target = pose.gy;
                eDx.Target = pose.ex; eDy.Target = pose.ey;
                lDy.Target = pose.ly;
                stressCrack.Target = pose.stress;
                shatter.Target = pose.shat;
                InvalidateVisual();
                return;
            }

            if (stateChanged)
            {
                prevCol = [MagiGeometry.Lerp(prevCol[0], currCol[0], colorT),
                           MagiGeometry.Lerp(prevCol[1], currCol[1], colorT),
                           MagiGeometry.Lerp(prevCol[2], currCol[2], colorT)];
                currCol = nextCols; colorT = 0;
                state = next;

                gDx.Target = pose.gx; gDy.Target = pose.gy;
                eDx.Target = pose.ex; eDy.Target = pose.ey;
                lDy.Target = pose.ly;
                stressCrack.Target = pose.stress;
                shatter.Target = pose.shat;

                double scale = perf == MagiPerf.Calm ? 0.55 : 1.0;
                if (next == MagiState.Crash)
                {
                    transKind = TransKind.Shatter; transT = 1.0; shakeAmp = (isOverride ? 12.0 : 10.0) * scale;
                    shatter.V += 5.0 * scale; gDx.V -= 135 * scale; eDx.V += 135 * scale; lDy.V += 105 * scale;
                    if (isOverride) overrideEngine.TriggerShockwave(lastHub, lastW, lastH);
                }
                else if (next == MagiState.Normal)
                {
                    transKind = TransKind.LockIn; transT = 1.0; shakeAmp = 2.6 * scale;
                    gDx.V += 110 * scale; eDx.V -= 110 * scale; lDy.V -= 90 * scale;
                }
                else if (next == MagiState.BothStalled)
                {
                    transKind = TransKind.EjectWarn; transT = 1.0; shakeAmp = 7.2 * scale;
                    stressCrack.V += 3.6 * scale; gDx.V -= 125 * scale; eDx.V += 125 * scale; lDy.V += 85 * scale;
                }
                else if (next is MagiState.Stalled or MagiState.EngineLost)
                {
                    transKind = TransKind.EjectWarn; transT = 1.0; shakeAmp = 4.0 * scale;
                    if (next == MagiState.Stalled) gDx.V -= 110 * scale; else eDx.V += 110 * scale;
                }
                else if (next is MagiState.Handshake or MagiState.Loading)
                {
                    transKind = TransKind.ScanEngage; transT = 0.85; shakeAmp = 0;
                }
                else
                {
                    transKind = TransKind.StandbyOpen; transT = 0.8; shakeAmp = 0;
                }
                InvalidateVisual();
            }
            else if (perfChanged)
            {
                InvalidateVisual();
            }
        }

        void ComputeLayout(double w, double h, double tt, double speedMul, bool animate,
            out double cx, out double cy, out double bw, out double bh, out double cut, out double lW,
            out Point[][] polys, out Rect[] bboxes, out double[] dxs, out double[] dys, out Point hub)
        {
            bool isStandby = mode == MagiMode.Standby;
            var effState = isStandby ? MagiState.Offline : state;
            cx = w * 0.5; cy = h * 0.5 - 4;
            bw = Math.Min(w * 0.39, 204);
            bh = Math.Min(h * 0.33, 88);
            cut = Math.Min(18, bh * 0.22);
            lW = bw * 0.84;
            double lBot = cy + bh * 0.90;

            double handBreath = !isStandby && effState == MagiState.Handshake && animate ? Math.Sin(tt * 3.0) * 2.4 * speedMul : 0;
            double gJolt = !isStandby && effState is MagiState.Stalled or MagiState.BothStalled ? stallJolt : 0;
            double eJolt = !isStandby && effState == MagiState.BothStalled ? -stallJolt * 0.9 : 0;

            polys =
            [
                [new(cx - bw, cy - bh + cut), new(cx - bw + cut, cy - bh), new(cx - 4, cy - bh), new(cx - 4, cy - 8), new(cx - 22, cy + 8), new(cx - bw, cy + 8)],
                [new(cx + 4, cy - bh), new(cx + bw - cut, cy - bh), new(cx + bw, cy - bh + cut), new(cx + bw, cy + 8), new(cx + 22, cy + 8), new(cx + 4, cy - 8)],
                [new(cx - lW, cy + 16), new(cx - 20, cy + 16), new(cx, cy - 2), new(cx + 20, cy + 16), new(cx + lW, cy + 16), new(cx + lW - cut, lBot), new(cx - lW + cut, lBot)]
            ];
            bboxes = [MagiGeometry.PolyBounds(polys[0]), MagiGeometry.PolyBounds(polys[1]), MagiGeometry.PolyBounds(polys[2])];
            dxs = [gDx.X + handBreath + gJolt, eDx.X - handBreath + eJolt, 0];
            dys = [gDy.X + handBreath * 0.5, eDy.X + handBreath * 0.5, lDy.X - handBreath * 0.5];

            Point gV3 = new(polys[0][3].X + dxs[0], polys[0][3].Y + dys[0]);
            Point eV5 = new(polys[1][5].X + dxs[1], polys[1][5].Y + dys[1]);
            Point lV2 = new(polys[2][2].X + dxs[2], polys[2][2].Y + dys[2]);
            hub = new((gV3.X + eV5.X + lV2.X) / 3.0, ((gV3.Y + eV5.Y) * 0.5 + lV2.Y) * 0.5 - 2);
        }

        public void Tick(double dt)
        {
            if (perf == MagiPerf.Off) return;
            dt = Math.Min(dt, 0.05);
            simTime += dt;
            double speedMul = perf == MagiPerf.Calm ? 0.55 : 1.0;

            StepSpring(ref gDx, dt); StepSpring(ref gDy, dt);
            StepSpring(ref eDx, dt); StepSpring(ref eDy, dt);
            StepSpring(ref lDy, dt);
            StepSpring(ref stressCrack, dt, 180, 18);
            StepSpring(ref shatter, dt, 155, 14);

            if (colorT < 1) colorT = Math.Min(1, colorT + dt * 3.8);
            if (transT > 0) transT = Math.Max(0, transT - dt * 1.45);
            if (shakeAmp > 0.05) shakeAmp *= Math.Pow(0.014, dt); else shakeAmp = 0;
            if (captureT > 0) captureT = Math.Max(0, captureT - dt * 1.45);

            if (mode != MagiMode.Standby && state is MagiState.Stalled or MagiState.BothStalled)
            {
                double cyc = (simTime * 0.72) % 1.0;
                stallJolt = cyc < 0.14 ? Math.Sin(cyc / 0.14 * Math.PI * 5) * (state == MagiState.BothStalled ? 3.2 : 2.1) * speedMul : 0;
            }
            else stallJolt = 0;

            double w = ActualWidth > 40 ? ActualWidth : lastW;
            double h = ActualHeight > 40 ? ActualHeight : lastH;
            ComputeLayout(w, h, simTime, speedMul, true, out _, out _, out _, out _, out _, out _,
                out var polys, out var bboxes, out var dxs, out var dys, out var hub);
            lastW = w; lastH = h; lastHub = hub;

            if (mode == MagiMode.Standby)
            {
                standbyDust.EnsureBuilt(polys, bboxes, dxs, dys);
                standbyDust.Step(dt, bboxes, dxs, dys, speedMul);
            }
            else if (mode == MagiMode.Override)
            {
                var worldPolys = new Point[3][];
                for (int bi = 0; bi < 3; bi++)
                    worldPolys[bi] = polys[bi].Select(pt => new Point(pt.X + dxs[bi], pt.Y + dys[bi])).ToArray();
                overrideEngine.Step(dt, w, h, worldPolys, bboxes, dxs, dys, state, speedMul, perf == MagiPerf.Calm);
            }

            InvalidateVisual();
        }

        protected override void OnRender(DrawingContext dc)
        {
            double w = ActualWidth, h = ActualHeight;
            if (w < 40 || h < 40) return;

            bool isStandby = mode == MagiMode.Standby;
            bool isOverride = mode == MagiMode.Override;
            var effState = isStandby ? MagiState.Offline : state;
            var p = MagiPalette.For(mode);
            double dpi = VisualTreeHelper.GetDpi(this).PixelsPerDip;
            bool animate = perf != MagiPerf.Off;
            double speedMul = !animate ? 0 : (perf == MagiPerf.Calm ? 0.55 : 1.0);
            double tt = !animate ? 1.25 : simTime;

            // 1. 静态底盘与坐标网格（含背景飘雪）
            dc.DrawRectangle(MagiGeometry.Solid(p.Bg), null, new Rect(0, 0, w, h));
            var gridGeo = new StreamGeometry();
            using (var gc = gridGeo.Open())
            {
                for (double x = (w * 0.5) % 24; x < w; x += 24) { gc.BeginFigure(new Point(Math.Floor(x) + 0.5, 0), false, false); gc.LineTo(new Point(Math.Floor(x) + 0.5, h), true, false); }
                for (double y = (h * 0.5) % 24; y < h; y += 24) { gc.BeginFigure(new Point(0, Math.Floor(y) + 0.5), false, false); gc.LineTo(new Point(w, Math.Floor(y) + 0.5), true, false); }
            }
            gridGeo.Freeze();
            dc.DrawGeometry(null, MagiGeometry.Stroke(p.Grid, 1.0), gridGeo);
            if (isStandby)
                MagiGeometry.DrawBackgroundSnow(dc, w, h, tt, speedMul, animate, perf == MagiPerf.Calm);

            ComputeLayout(w, h, tt, speedMul, animate, out double cx, out double cy, out double bw, out double bh, out double cut, out double lW,
                out var polys, out var bboxes, out var dxs, out var dys, out var hub);
            lastW = w; lastH = h; lastHub = hub;
            if (isStandby) standbyDust.EnsureBuilt(polys, bboxes, dxs, dys);

            Color colG = MagiGeometry.Lerp(prevCol[0], currCol[0], colorT);
            Color colE = MagiGeometry.Lerp(prevCol[1], currCol[1], colorT);
            Color colL = MagiGeometry.Lerp(prevCol[2], currCol[2], colorT);

            var (gLv, eLv, lLv) = LevelsFor(effState);
            Color[] cols = [colG, colE, colL];
            Level[] levels = [gLv, eLv, lLv];
            string[] ids = ["GAME-01", "PLUG-02", "LINK-03"];
            string[] subs = [gameSub, engSub, linkSub];
            Point[] textPos = [new(cx - bw * 0.53, cy - bh * 0.44), new(cx + bw * 0.53, cy - bh * 0.44), new(cx, cy + bh * 0.52)];
            Point[] dotPos = [new(cx - 20, cy - bh + 14), new(cx + bw - 16, cy - bh + 14), new(cx + lW - 22, cy + 28)];
            Point gV4 = new(polys[0][4].X + dxs[0], polys[0][4].Y + dys[0]);
            Point eV4 = new(polys[1][4].X + dxs[1], polys[1][4].Y + dys[1]);
            double hubX = hub.X, hubY = hub.Y;

            // 全局震颤仅包裹装甲与枢纽层
            double sx = shakeAmp > 0 ? Math.Sin(tt * 58) * shakeAmp : 0;
            double sy = shakeAmp > 0 ? Math.Cos(tt * 47) * shakeAmp * 0.7 : 0;
            dc.PushTransform(new TranslateTransform(sx, sy));

            // 2. 仅非未识别态 Handshake 流动握手光点
            if (!isStandby && effState == MagiState.Handshake && animate)
                DrawHandshakePackets(dc, cx, bw, polys, dxs, dys, gV4, eV4, hubX, hubY, p.Hand, tt, speedMul);

            // 3. 主体：真爆裂或三块局部系渲染
            double shatterK = isStandby ? 0 : Math.Clamp(shatter.X, 0, 1.18);
            double hexWave = (tt * 62 * speedMul) % Math.Max(40, bw * 1.45);
            if (shatterK > 0.04)
            {
                DrawShatteredArmor(dc, cx, cy, bw, bh, cut, hubX, hubY, shatterK, dxs, dys, cols, ids, subs, bboxes, p, tt, speedMul, animate, dpi);
            }
            else
            {
                for (int bi = 0; bi < 3; bi++)
                    DrawIntactPlate(dc, bi, polys[bi], bboxes[bi], dxs[bi], dys[bi], cols[bi], levels[bi], ids[bi], subs[bi],
                        textPos[bi], dotPos[bi], hubX, hubY, hexWave, p, tt, speedMul, animate, dpi);
            }

            // 4. 紧急覆盖态：外向等距护盾 + 多形状异色粒子 + 中心冲击波
            if (isOverride)
            {
                bool isIdleLow = effState == MagiState.Offline;
                if (shatterK <= 0.04)
                {
                    for (int bi = 0; bi < 3; bi++)
                    {
                        dc.PushTransform(new TranslateTransform(dxs[bi], dys[bi]));
                        bool struggling = effState == MagiState.BothStalled && bi == 2;
                        MagiGeometry.DrawOutwardShield(dc, bi, polys[bi], overrideEngine.ShieldPower(bi), isIdleLow, struggling, tt, speedMul);
                        dc.Pop();
                    }
                }
                overrideEngine.RenderParticlesAndWaves(dc, w, h, hub, effState, animate);
            }

            // 5. 三岔中心枢纽与常规锁缝冲击波
            DrawCenterHub(dc, hubX, hubY, p, tt, speedMul, animate, dpi);
            if (transT > 0.01 && animate && !isStandby)
            {
                if (transKind == TransKind.LockIn)
                {
                    double rr = (1 - transT) * bw * 1.15 + 14;
                    var hexPts = new Point[6];
                    for (int i = 0; i < 6; i++)
                    {
                        double a = i * Math.PI / 3.0;
                        hexPts[i] = new Point(hubX + Math.Cos(a) * rr, hubY + Math.Sin(a) * rr * 0.72);
                    }
                    dc.DrawGeometry(null, MagiGeometry.Stroke(Colors.White, 2.2 * transT + 0.8, transT * 0.85), MagiGeometry.MakePoly(hexPts));
                }
                else if (transKind == TransKind.Shatter && !isOverride)
                {
                    dc.DrawEllipse(null, MagiGeometry.Stroke(Colors.White, 2.2, transT * 0.9), new Point(hubX, hubY), (1 - transT) * bw * 1.25 + 10, (1 - transT) * bw * 1.25 + 10);
                }
            }

            dc.Pop(); // 结束全局震颤变换

            // 6. 未识别态：覆在三块模块之上的纯矢量交互灰尘粒子层
            if (isStandby)
                standbyDust.Render(dc, bboxes, dxs, dys, animate);

            // 7. Crash 底部贴边无缝警戒滚屏条
            if (!isStandby && effState == MagiState.Crash)
                DrawCrashMarquee(dc, w, h, p, tt, speedMul, dpi);

            // 8. 全视口转场扫线 / 冲击闪帧 / [26] 抓拍扫描
            if (transT > 0.01 && animate && !isStandby)
            {
                if (transKind == TransKind.EjectWarn)
                {
                    double yLine = (1 - transT) * h;
                    var lg = new LinearGradientBrush(Colors.Transparent, MagiGeometry.WithAlpha(p.WarnHi, transT * 0.62), 90);
                    lg.Freeze();
                    dc.DrawRectangle(lg, null, new Rect(0, yLine - 26, w, 30));
                }
                else if (transKind == TransKind.Shatter)
                {
                    dc.DrawRectangle(MagiGeometry.Solid(p.ErrHot, transT * transT * 0.32), null, new Rect(0, 0, w, h));
                }
            }
            if (captureT > 0.01)
            {
                double scanY = h * captureT;
                var cg = new LinearGradientBrush
                {
                    StartPoint = new Point(0, 0), EndPoint = new Point(0, 1),
                    GradientStops =
                    [
                        new(MagiGeometry.WithAlpha(Colors.White, captureT * 0.85), 0),
                        new(MagiGeometry.WithAlpha(p.OkE, captureT * 0.45), 0.35),
                        new(Colors.Transparent, 1)
                    ]
                };
                cg.Freeze();
                dc.DrawRectangle(cg, null, new Rect(0, scanY, w, 34));
                dc.DrawRectangle(null, MagiGeometry.Stroke(p.OkE, 2.4, captureT), new Rect(2, 2, w - 4, h - 4));
                MagiGeometry.DrawCenteredText(dc, "● SNAPSHOT CAPTURE · BLACKBOX TRIGGERED ●", MagiGeometry.MonoBold, 11, Brushes.White, w * 0.5, 16, dpi);
            }

            // 9. 固定四角精密折角标尺
            DrawCornerBrackets(dc, w, h, !isStandby && effState == MagiState.Crash ? 24 : 8, p.Border);
        }

        void DrawHandshakePackets(DrawingContext dc, double cx, double bw, Point[][] polys, double[] dxs, double[] dys,
            Point gV4, Point eV4, double hubX, double hubY, Color col, double tt, double speedMul)
        {
            double leftY = (polys[0][5].Y + dys[0] + polys[2][0].Y + dys[2]) * 0.5;
            double rightY = (polys[1][3].Y + dys[1] + polys[2][4].Y + dys[2]) * 0.5;
            double leftTurnX = (gV4.X + polys[2][1].X + dxs[2]) * 0.5;
            double rightTurnX = (eV4.X + polys[2][3].X + dxs[2]) * 0.5;

            Point[][] paths =
            [
                [new(cx - bw * 0.82, leftY), new(leftTurnX, leftY), new(hubX, hubY)],
                [new(cx + bw * 0.82, rightY), new(rightTurnX, rightY), new(hubX, hubY)]
            ];
            var guidePen = MagiGeometry.Stroke(col, 1.1, 0.24, new DashStyle([4, 4], 0));
            foreach (var path in paths)
            {
                dc.DrawGeometry(null, guidePen, MagiGeometry.MakePoly(path, false));
                double d1 = double.Hypot(path[1].X - path[0].X, path[1].Y - path[0].Y);
                double d2 = double.Hypot(path[2].X - path[1].X, path[2].Y - path[1].Y);
                for (int i = 0; i < 3; i++)
                {
                    double pr = (tt * 0.95 * speedMul + i / 3.0) % 1.0;
                    double target = pr * (d1 + d2);
                    Point pt = target <= d1
                        ? new(path[0].X + (path[1].X - path[0].X) * (target / Math.Max(1, d1)), path[0].Y + (path[1].Y - path[0].Y) * (target / Math.Max(1, d1)))
                        : new(path[1].X + (path[2].X - path[1].X) * ((target - d1) / Math.Max(1, d2)), path[1].Y + (path[2].Y - path[1].Y) * ((target - d1) / Math.Max(1, d2)));
                    dc.DrawEllipse(MagiGeometry.Solid(col, Math.Sin(pr * Math.PI)), null, pt, 2.8, 2.8);
                }
            }
        }

        void DrawIntactPlate(DrawingContext dc, int bi, Point[] pts, Rect bbox, double dx, double dy, Color col, Level lv,
            string id, string sub, Point textPos, Point dotPos, double hubX, double hubY, double hexWave,
            MagiPalette p, double tt, double speedMul, bool animate, double dpi)
        {
            dc.PushTransform(new TranslateTransform(dx, dy));
            var geo = MagiGeometry.MakePoly(pts);
            dc.PushClip(geo);

            bool isStandby = mode == MagiMode.Standby;
            bool isOverride = mode == MagiMode.Override;

            if (isStandby)
            {
                MagiGeometry.DrawDerelictPlateBase(dc, bi, pts, bbox, standbyDust.CleanRatio(bi), dpi);
            }
            else if (lv == Level.Off)
            {
                dc.DrawRectangle(MagiGeometry.Solid(p.OffDim, 0.28), null, bbox);
                if (animate)
                {
                    double sx0 = bbox.Left + ((tt * 55 * speedMul) % (bbox.Width * 2.2)) - bbox.Width * 0.6;
                    var lg = new LinearGradientBrush { StartPoint = new(0, 0), EndPoint = new(1, 0), GradientStops = [new(Colors.Transparent, 0), new(MagiGeometry.WithAlpha(p.Off, 0.16), 0.5), new(Colors.Transparent, 1)] };
                    lg.Freeze();
                    dc.DrawRectangle(lg, null, new Rect(sx0 - 36, bbox.Top - 4, 72, bbox.Height + 8));
                }
            }
            else if (lv == Level.Hand)
            {
                dc.DrawRectangle(MagiGeometry.Solid(col, 0.12), null, bbox);
                double pos = bbox.Left - 45 + ((tt * 110 * speedMul + bi * 55) % (bbox.Width + 90));
                var lg = new LinearGradientBrush { StartPoint = new(0, 0), EndPoint = new(1, 0.35), GradientStops = [new(Colors.Transparent, 0), new(MagiGeometry.WithAlpha(col, 0.34), 0.5), new(Colors.Transparent, 1)] };
                lg.Freeze();
                dc.DrawRectangle(lg, null, new Rect(pos - 34, bbox.Top - 4, 68, bbox.Height + 8));
            }
            else if (lv == Level.Load)
            {
                dc.DrawRectangle(MagiGeometry.Solid(col, 0.15), null, bbox);
                MagiGeometry.DrawLocalHazardStripes(dc, bbox, col, tt * 52 * speedMul, 1, 0.22);
            }
            else if (lv == Level.Ok)
            {
                dc.DrawRectangle(MagiGeometry.Solid(col, 0.14), null, bbox);
                MagiGeometry.DrawLocalHexPattern(dc, bbox, hubX - dx, hubY - dy, col, hexWave, 0.09);
            }
            else
            {
                bool isBoth = lv == Level.Both;
                dc.DrawRectangle(MagiGeometry.Solid(col, isBoth ? 0.20 : 0.14), null, bbox);
                if (state == MagiState.EngineLost && bi == 1)
                {
                    double scanY = bbox.Top + ((tt * 90 * speedMul) % bbox.Height);
                    dc.DrawRectangle(MagiGeometry.Solid(col, 0.28), null, new Rect(bbox.Left, scanY - 4, bbox.Width, 8));
                    int stepTick = (int)(tt * 14 * speedMul);
                    var nBrush = MagiGeometry.Solid(col, 0.18);
                    for (int k = 0; k < 8; k++)
                    {
                        double ny = bbox.Top + ((k * 15 + stepTick * 11) % Math.Max(10, (int)bbox.Height - 4));
                        double nx = bbox.Left + ((k * 31 + stepTick * 7) % Math.Max(10, (int)bbox.Width - 40));
                        dc.DrawRectangle(nBrush, null, new Rect(nx, ny, 18 + (k * 23) % 48, 2));
                    }
                }
                else if (isBoth && bi == 2)
                {
                    double ping = Math.Sin(tt * 3.4 * speedMul);
                    double px = bbox.Left + bbox.Width * 0.5 + ping * bbox.Width * 0.46;
                    var pg = new LinearGradientBrush { StartPoint = new(0, 0), EndPoint = new(1, 0), GradientStops = [new(Colors.Transparent, 0), new(MagiGeometry.WithAlpha(p.WarnHi, 0.56), 0.5), new(Colors.Transparent, 1)] };
                    pg.Freeze();
                    dc.DrawRectangle(pg, null, new Rect(px - 44, bbox.Top, 88, bbox.Height));
                    if (Math.Abs(ping) > 0.88)
                    {
                        double a = ((Math.Abs(ping) - 0.88) / 0.12) * 0.72;
                        var hitPen = MagiGeometry.Stroke(p.WarnHi, 7.0, a);
                        if (ping < 0) dc.DrawLine(hitPen, new Point(pts[0].X + 4, pts[0].Y), new Point(pts[6].X + 4, pts[6].Y));
                        else dc.DrawLine(hitPen, new Point(pts[4].X - 4, pts[4].Y), new Point(pts[5].X - 4, pts[5].Y));
                    }
                }
                else
                {
                    MagiGeometry.DrawLocalHazardStripes(dc, bbox, col, tt * 36 * speedMul, bi == 1 ? -1 : 1, isBoth ? 0.28 : 0.22);
                    if (isBoth && animate && Math.Abs(stallJolt) > 0.5)
                        dc.DrawRectangle(MagiGeometry.Solid(p.WarnHi, 0.28), null, new Rect(bbox.Left, bbox.Top + ((tt * 175) % bbox.Height), bbox.Width, 4.5));
                }
            }

            if (isOverride && overrideEngine.HitFlash(bi) > 0.02)
                dc.DrawRectangle(MagiGeometry.Solid(Color.FromRgb(0xFF, 0x6A, 0x48), overrideEngine.HitFlash(bi) * 0.36), null, bbox);

            double blockStress = isStandby ? 0
                : state == MagiState.BothStalled ? stressCrack.X
                : (state == MagiState.Stalled && bi == 0) ? stressCrack.X
                : (state == MagiState.EngineLost && bi == 1) ? stressCrack.X : 0;
            if (blockStress > 0.02)
                MagiGeometry.DrawStressCracks(dc, bi, bbox, blockStress, p.WarnHi, p.Bg, tt, speedMul, animate);

            dc.Pop(); // clip

            // 外框描边
            if (isStandby)
            {
                double clean = standbyDust.CleanRatio(bi);
                dc.DrawGeometry(null, MagiGeometry.Stroke(Color.FromRgb(88, 93, 104), 1.3, 1.0, new DashStyle([5, 5], 0)), geo);
                if (clean > 0.08)
                    dc.DrawGeometry(null, MagiGeometry.Stroke(Color.FromRgb(176, 186, 202), 1.4, clean * 0.38), geo);
            }
            else if (lv == Level.Off)
                dc.DrawGeometry(null, MagiGeometry.Stroke(col, 1.3, 1.0, new DashStyle([6, 4], -(tt * 10 * speedMul) / 1.3)), geo);
            else
                dc.DrawGeometry(null, MagiGeometry.Stroke(isOverride && overrideEngine.HitFlash(bi) > 0.2 ? Colors.White : col, lv == Level.Both ? 2.4 : 2.0), geo);

            // 右上几何指示灯
            if (isStandby)
            {
                dc.DrawEllipse(null, MagiGeometry.Stroke(Color.FromRgb(96, 104, 118), 1.3), dotPos, 3.6, 3.6);
            }
            else
            {
                double dotPulse = lv == Level.Off ? 0.3 + 0.45 * Math.Sin(tt * 1.8 * speedMul + bi)
                    : lv == Level.Ok ? 0.55 + 0.45 * Math.Sin(tt * 2.8 * speedMul + bi)
                    : 0.35 + 0.65 * Math.Abs(Math.Sin(tt * 6.5 * speedMul + bi));
                var dotBrush = MagiGeometry.Solid(col, dotPulse);
                if (lv is Level.Warn or Level.Both)
                    dc.DrawGeometry(dotBrush, null, MagiGeometry.MakePoly([new(dotPos.X, dotPos.Y - 4.5), new(dotPos.X + 4.5, dotPos.Y + 3.5), new(dotPos.X - 4.5, dotPos.Y + 3.5)]));
                else if (lv is Level.Hand or Level.Load)
                    dc.DrawGeometry(dotBrush, null, MagiGeometry.MakePoly([new(dotPos.X, dotPos.Y - 4.5), new(dotPos.X + 4.5, dotPos.Y), new(dotPos.X, dotPos.Y + 4.5), new(dotPos.X - 4.5, dotPos.Y)]));
                else
                    dc.DrawEllipse(dotBrush, null, dotPos, 3.6, 3.6);
            }

            MagiGeometry.DrawCenteredText(dc, id, MagiGeometry.MonoBold, 11.5, MagiGeometry.Solid(isStandby ? Color.FromRgb(123, 128, 138) : col), textPos.X, textPos.Y - 8, dpi);
            MagiGeometry.DrawCenteredText(dc, sub, MagiGeometry.UiBold, 13, MagiGeometry.Solid(isStandby ? Color.FromRgb(156, 162, 172) : (lv == Level.Off ? p.Off : p.Text)), textPos.X, textPos.Y + 10, dpi);
            dc.Pop(); // translate
        }

        void DrawShatteredArmor(DrawingContext dc, double cx, double cy, double bw, double bh, double cut, double hubX, double hubY,
            double shatterK, double[] dxs, double[] dys, Color[] cols, string[] ids, string[] subs, Rect[] bboxes,
            MagiPalette p, double tt, double speedMul, bool animate, double dpi)
        {
            var shards = MagiGeometry.BuildShatterShards(cx, cy, bw, bh, cut);
            double pulse = 0.78 + 0.16 * Math.Sin(tt * 3.8 * speedMul);
            var centers = new Point[shards.Length];

            for (int si = 0; si < shards.Length; si++)
            {
                var sh = shards[si];
                var sb = MagiGeometry.PolyBounds(sh.Pts);
                double scx = sb.Left + sb.Width * 0.5, scy = sb.Top + sb.Height * 0.5;
                double driftX = animate ? Math.Sin(tt * 1.9 * speedMul + si * 1.7) * 1.1 * shatterK : 0;
                double driftY = animate ? Math.Cos(tt * 1.6 * speedMul + si) * 0.9 * shatterK : 0;
                double pivotX = scx + dxs[sh.Parent] + sh.FlyX * shatterK + driftX;
                double pivotY = scy + dys[sh.Parent] + sh.FlyY * shatterK + driftY;
                centers[si] = new Point(pivotX, pivotY);

                dc.PushTransform(new TranslateTransform(pivotX - scx, pivotY - scy));
                dc.PushTransform(new RotateTransform(sh.Rot * shatterK, scx, scy));

                var geo = MagiGeometry.MakePoly(sh.Pts);
                dc.PushClip(geo);
                dc.DrawRectangle(MagiGeometry.Solid(cols[sh.Parent], pulse * (sh.IsCore ? 0.88 : 0.76)), null, sb);
                MagiGeometry.DrawLocalHazardStripes(dc, sb, p.ErrBg, tt * 22 * speedMul, sh.Parent == 1 ? -1 : 1, 0.34);
                MagiGeometry.DrawStressCracks(dc, sh.Parent, bboxes[sh.Parent], Math.Clamp(stressCrack.X, 0, 1), Colors.White, p.Bg, tt, speedMul, animate);
                dc.Pop();

                dc.DrawGeometry(null, MagiGeometry.Stroke(p.ErrHot, 3.0, 0.55 + 0.45 * Math.Sin(tt * 5.2 * speedMul + si)), geo);
                dc.DrawGeometry(null, MagiGeometry.Stroke(Colors.White, 1.3, (0.6 + 0.4 * Math.Sin(tt * 7.2 * speedMul + si * 0.5)) * 0.75), geo);

                if (sh.IsCore)
                {
                    var darkText = MagiGeometry.Solid(Color.FromRgb(9, 3, 6));
                    double ty = sh.Parent == 2 ? scy - 6 : scy - 4;
                    MagiGeometry.DrawCenteredText(dc, ids[sh.Parent], MagiGeometry.MonoBold, 11, darkText, scx, ty - 4, dpi);
                    MagiGeometry.DrawCenteredText(dc, sh.Parent == 2 ? "ABORT // SEALED" : subs[sh.Parent], MagiGeometry.UiBold, 11.5, darkText, scx, ty + 11, dpi);
                }

                dc.Pop();
                dc.Pop();
            }

            if (animate)
            {
                (int A, int B)[] pairs = [(0, 1), (1, 2), (3, 4), (4, 5), (6, 7), (7, 8), (2, 7), (5, 7)];
                for (int pi = 0; pi < pairs.Length; pi++)
                {
                    if (Math.Sin(tt * 5.8 * speedMul + pi * 2.35) > 0.58)
                        MagiGeometry.DrawElectricArc(dc, centers[pairs[pi].A], centers[pairs[pi].B], (int)(tt * 14) + pi * 7, pi % 2 == 0 ? p.ErrHot : p.OkE);
                }
            }

            // 28 枚漂浮微碎屑
            var hotFill = MagiGeometry.Solid(Colors.White, 0.80);
            var errFill = MagiGeometry.Solid(p.Err, 0.75);
            var debPen = MagiGeometry.Stroke(p.ErrHot, 1.0);
            foreach (var d in MagiGeometry.Debris)
            {
                double drift = animate ? Math.Sin(tt * 1.4 * speedMul + d.DriftPhase) * 4 : 0;
                double dist = d.Dist * Math.Pow(Math.Min(1, shatterK), 0.75) + drift;
                double px = hubX + Math.Cos(d.Ang) * dist * 1.32;
                double py = hubY + Math.Sin(d.Ang) * dist * 0.84;
                double rot = d.DriftPhase + (animate ? tt * d.Spin * speedMul : 0);
                var pts = new Point[d.Shape];
                for (int k = 0; k < d.Shape; k++)
                {
                    double a = rot + k * Math.PI * 2.0 / d.Shape;
                    double r = d.Size * (k == 0 ? 1.3 : 0.85);
                    pts[k] = new Point(px + Math.Cos(a) * r, py + Math.Sin(a) * r);
                }
                dc.DrawGeometry(d.Hot ? hotFill : errFill, debPen, MagiGeometry.MakePoly(pts));
            }
        }

        void DrawCenterHub(DrawingContext dc, double hubX, double hubY, MagiPalette p, double tt, double speedMul, bool animate, double dpi)
        {
            if (mode == MagiMode.Standby)
            {
                var pts = new Point[] { new(hubX, hubY - 9.5), new(hubX + 9.5, hubY), new(hubX, hubY + 9.5), new(hubX - 9.5, hubY) };
                dc.DrawGeometry(MagiGeometry.Solid(p.Bg), MagiGeometry.Stroke(Color.FromRgb(98, 106, 120), 1.6), MagiGeometry.MakePoly(pts));
                var xPen = MagiGeometry.Stroke(Color.FromRgb(140, 148, 162), 1.0, 0.55);
                dc.DrawLine(xPen, new(hubX - 3.5, hubY), new(hubX + 3.5, hubY));
                dc.DrawLine(xPen, new(hubX, hubY - 3.5), new(hubX, hubY + 3.5));
                return;
            }
            Color hubCol = state == MagiState.Normal ? (mode == MagiMode.Override ? Color.FromRgb(0xFF, 0xD4, 0x78) : p.OkG)
                : state == MagiState.Crash ? p.ErrHot
                : state is MagiState.BothStalled or MagiState.Stalled or MagiState.EngineLost ? p.WarnHi
                : state == MagiState.Offline ? p.Off : p.Load;
            var bgFill = MagiGeometry.Solid(p.Bg);
            var pen = MagiGeometry.Stroke(hubCol, 1.8);

            if (state == MagiState.Normal)
            {
                var pts = new Point[6];
                double rot = animate ? tt * 0.4 * speedMul : 0;
                for (int i = 0; i < 6; i++) { double a = rot + i * Math.PI / 3.0; pts[i] = new(hubX + Math.Cos(a) * 10.5, hubY + Math.Sin(a) * 10.5); }
                dc.DrawGeometry(bgFill, pen, MagiGeometry.MakePoly(pts));
                dc.DrawEllipse(MagiGeometry.Solid(hubCol), null, new Point(hubX, hubY), 3.2, 3.2);
            }
            else if (state == MagiState.Crash)
            {
                double rot = animate ? tt * 1.4 * speedMul : 0;
                for (int i = 0; i < 3; i++)
                {
                    double a0 = rot + i * Math.PI * 2.0 / 3.0, a1 = a0 + 1.1;
                    var arcPts = new Point[7];
                    for (int k = 0; k < 7; k++) { double a = a0 + (a1 - a0) * k / 6.0; arcPts[k] = new(hubX + Math.Cos(a) * 13, hubY + Math.Sin(a) * 13); }
                    dc.DrawGeometry(null, pen, MagiGeometry.MakePoly(arcPts, false));
                }
                var xPen = MagiGeometry.Stroke(hubCol, 2.4);
                dc.DrawLine(xPen, new(hubX - 5, hubY - 5), new(hubX + 5, hubY + 5));
                dc.DrawLine(xPen, new(hubX + 5, hubY - 5), new(hubX - 5, hubY + 5));
            }
            else if (state is MagiState.BothStalled or MagiState.Stalled or MagiState.EngineLost)
            {
                dc.DrawGeometry(bgFill, pen, MagiGeometry.MakePoly([new(hubX, hubY - 10), new(hubX + 10.5, hubY + 8), new(hubX - 10.5, hubY + 8)]));
                MagiGeometry.DrawCenteredText(dc, "!", MagiGeometry.MonoBold, 11.5, MagiGeometry.Solid(hubCol), hubX, hubY + 1.5, dpi);
            }
            else
            {
                double rot = state == MagiState.Offline || !animate ? 0 : tt * 2.2 * speedMul;
                var pts = new Point[4];
                for (int i = 0; i < 4; i++) { double a = rot + i * Math.PI * 0.5; pts[i] = new(hubX + Math.Cos(a) * 9.5, hubY + Math.Sin(a) * 9.5); }
                dc.DrawGeometry(bgFill, pen, MagiGeometry.MakePoly(pts));
            }
        }

        void DrawCrashMarquee(DrawingContext dc, double w, double h, MagiPalette p, double tt, double speedMul, double dpi)
        {
            const double stripH = 18;
            double stripY = h - stripH;
            dc.DrawRectangle(MagiGeometry.Solid(p.ErrBg, 0.94), null, new Rect(0, stripY, w, stripH));
            dc.DrawLine(MagiGeometry.Stroke(p.ErrHot, 1.0, 0.75), new Point(0, stripY + 0.5), new Point(w, stripY + 0.5));
            string msg = mode == MagiMode.Override
                ? "OVERRIDE ABORT // FAULT DETECTED // INCIDENT ARCHIVED // "
                : "FAULT // ABORT // INCIDENT ARCHIVED // ";
            var ft = new FormattedText(msg, CultureInfo.CurrentUICulture, FlowDirection.LeftToRight, MagiGeometry.MonoBold, 10.5, MagiGeometry.Solid(p.ErrHot), dpi);
            double msgW = Math.Max(80, ft.WidthIncludingTrailingWhitespace);
            double offset = (tt * 54 * speedMul) % msgW;
            dc.PushClip(new RectangleGeometry(new Rect(0, stripY, w, stripH)));
            for (double x = -offset; x < w + msgW; x += msgW)
                dc.DrawText(ft, new Point(x, stripY + (stripH - ft.Height) * 0.5));
            dc.Pop();
        }

        static void DrawCornerBrackets(DrawingContext dc, double w, double h, double botM, Color border)
        {
            const double m = 8, L = 12;
            var pen = MagiGeometry.Stroke(border, 1.5, 0.85);
            dc.DrawLine(pen, new(m, m + L), new(m, m)); dc.DrawLine(pen, new(m, m), new(m + L, m));
            dc.DrawLine(pen, new(w - m - L, m), new(w - m, m)); dc.DrawLine(pen, new(w - m, m), new(w - m, m + L));
            dc.DrawLine(pen, new(m, h - botM - L), new(m, h - botM)); dc.DrawLine(pen, new(m, h - botM), new(m + L, h - botM));
            dc.DrawLine(pen, new(w - m - L, h - botM), new(w - m, h - botM)); dc.DrawLine(pen, new(w - m, h - botM), new(w - m, h - botM - L));
        }
    }
}
