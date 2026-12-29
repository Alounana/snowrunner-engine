using System.Runtime.CompilerServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Animation;
using System.Windows.Shapes;
using System.Windows.Threading;

public partial class EraWindow
{
    enum TheaterPreset { Full, Calm, Off, Custom }

    static readonly string CipherChars = "░▒▓█#%&*+=?<>0123456789ABCDEF";
    static readonly string[] BrailleFrames = ["⠋", "⠙", "⠹", "⠸", "⠼", "⠴", "⠦", "⠧", "⠇", "⠏"];
    static readonly string[] CaptureWave = ["[▁▂▃▂▁]", "[▂▃▄▃▂]", "[▃▄▅▄▃]", "[▂▄▆▄▂]"];
    static readonly string[] AlarmWave = ["[▁▇▁▇▁]", "[▇▁▇▁▇]", "[▃█▃█▃]", "[█▂█▂█]"];
    static readonly string[] StandbyWave = ["[▒░░░░]", "[░▒░░░]", "[░░▒░░]", "[░░░▒░]", "[░░░░▒]"];

    public static readonly DependencyProperty RedFrameAnimatedProperty = DependencyProperty.Register(
        nameof(RedFrameAnimated), typeof(bool), typeof(EraWindow), new PropertyMetadata(true));

    public bool RedFrameAnimated
    {
        get => (bool)GetValue(RedFrameAnimatedProperty);
        set => SetValue(RedFrameAnimatedProperty, value);
    }

    TheaterPreset theater = TheaterPreset.Full;

    readonly ConditionalWeakTable<DependencyObject, DispatcherTimer> scrambleTimers = new();
    readonly HashSet<DispatcherTimer> activeTheaterTimers = [];
    DispatcherTimer? twTimer;
    int twToken;
    DispatcherTimer? bootTimer;
    DispatcherTimer? bootHideTimer;
    DispatcherTimer? signalTimer;
    DispatcherTimer? echoTimer;
    bool theaterDisposed;
    string signalMode = "";
    int signalTick;
    string railAnimMode = "";
    string marqueeMode = "";
    bool settingsHighlightAnim;
    string pendingLockWave = ""; // "lock" | "unlock" | ""
    readonly HashSet<int> cascadeRowIds = [];
    bool cascadeGate;

    void InitTheater()
    {
        CrtOverlay.Fill = BuildScanlineBrush();
        TheaterBtn.Click += (_, _) => CycleTheaterPreset();
        BootSkipBtn.Click += (_, _) => StopBootTicker();
        Closed += (_, _) => StopAllTheaterTimers();
        LoadEffects();
        ApplyTheaterPreset();
        StartReadyBreath();
    }

    void StopAllTheaterTimers()
    {
        theaterDisposed = true;
        StopBootTicker();
        signalTimer?.Stop();
        signalTimer = null;
        echoTimer?.Stop();
        echoTimer = null;
        twTimer?.Stop();
        twTimer = null;
        StopTransitionBanner();
        StopSettingsBusyVisual();
        foreach (var timer in activeTheaterTimers.ToArray())
            timer.Stop();
        activeTheaterTimers.Clear();
        scrambleTimers.Clear();
    }

    internal (int Tracked, int Transient) ActiveTheaterTimerCountsForTest()
    {
        int tracked = 0;
        if (bootTimer?.IsEnabled == true) tracked++;
        if (bootHideTimer?.IsEnabled == true) tracked++;
        if (signalTimer?.IsEnabled == true) tracked++;
        if (echoTimer?.IsEnabled == true) tracked++;
        if (twTimer?.IsEnabled == true) tracked++;
        if (bannerHideTimer?.IsEnabled == true) tracked++;
        if (settingsBusyTimer?.IsEnabled == true) tracked++;
        int transient = activeTheaterTimers.Count(t => t.IsEnabled);
        return (tracked, transient);
    }

    internal void TriggerTheaterTimersForTest()
    {
        allowTheaterInTest = true;
        theater = TheaterPreset.Full;
        StartBootTicker();
        PlayTransitionBanner(TransitionKind.SimpleToDetailed);
        ShowCmdEcho("timer-check");
        SetInfo("timer-check", "meta", "typing body text for close cleanup test");
        LogOp(T("测试"), "timer-check");
    }

    static DrawingBrush BuildScanlineBrush()
    {
        var group = new DrawingGroup();
        group.Children.Add(new GeometryDrawing(
            new SolidColorBrush(Color.FromArgb(14, 255, 255, 255)),
            null,
            new RectangleGeometry(new Rect(0, 0, 4, 1))));
        group.Children.Add(new GeometryDrawing(
            Brushes.Transparent,
            null,
            new RectangleGeometry(new Rect(0, 1, 4, 2))));
        var brush = new DrawingBrush(group)
        {
            TileMode = TileMode.Tile,
            Viewport = new Rect(0, 0, 4, 3),
            ViewportUnits = BrushMappingMode.Absolute
        };
        brush.Freeze();
        return brush;
    }

    void CycleTheaterPreset()
    {
        SetEffects((TheaterPreset)(((int)theater + 1) % Enum.GetValues<TheaterPreset>().Length));
        LogOp(T("演出"), T("文字演出强度 → {0}", ModeName(theater)), CBlue);
    }

    void ApplyTheaterPreset()
    {
        TheaterBtn.Content = T("[演出:{0}]", ModeName(theater));
        if (!Play(StageEffect.Boot)) StopBootTicker();
        CrtOverlay.Visibility = Play(StageEffect.Scan) ? Visibility.Visible : Visibility.Collapsed;
        RedFrameAnimated = Play(StageEffect.RedFrame);
        if (!Play(StageEffect.Transition)) StopTransitionBanner();
        UpdateReadyBreathState();
        UpdateSignalLoop();
        UpdateOverrideVisualLoops();
        if (Monitoring) drawMonitor?.Invoke();
    }

    void StartReadyBreath()
    {
        UpdateReadyBreathState();
    }

    void UpdateReadyBreathState()
    {
        if (Play(StageEffect.Breath) && !ConfigLocked && !requesting)
        {
            if (HeaderReadyDot.HasAnimatedProperties) return;
            var anim = new DoubleAnimation(0.40, 1.0, TimeSpan.FromSeconds(1.6))
            {
                AutoReverse = true,
                RepeatBehavior = RepeatBehavior.Forever,
                EasingFunction = new SineEase { EasingMode = EasingMode.EaseInOut }
            };
            HeaderReadyDot.BeginAnimation(OpacityProperty, anim);
        }
        else
        {
            HeaderReadyDot.BeginAnimation(OpacityProperty, null);
            HeaderReadyDot.Opacity = 1.0;
        }
    }

    // 紧凑 5 格双节律纯 SimHei:Y 心电波（Beat 1 经典 P-QRS-T 搏动 + Beat 2 轻快双搏动，零抖动）
    static readonly string[] ReadyHeartWave =
    [
        "[─▂───]", "[─╱╲──]", "[▁╱╲──]", "[─▁╱╲─]", "[──▁╱╲]", "[───▂╲]", "[────▂]",
        "[─────]", "[─────]", "[─────]", "[─────]", "[─────]",
        "[▂────]", "[╱╲───]", "[╲▂╱──]", "[─▂╱╲─]", "[──╲▄─]", "[───▂─]", "[────▁]",
        "[─────]", "[─────]", "[─────]", "[─────]", "[─────]"
    ];

    void UpdateSignalLoop()
    {
        if (theaterDisposed)
        {
            signalTimer?.Stop();
            signalTimer = null;
            return;
        }
        bool tokyo = DetailTokyoFrame;
        bool readyAnim = Play(StageEffect.Signal);
        string next = requesting ? (readyAnim ? "capturing" : "capture-static")
            : StandbyLocked ? (readyAnim ? "standby-anim" : "standby-static")
            : OverrideLocked ? (readyAnim ? "override-anim" : "override-static")
            : (readyAnim ? (tokyo ? "ready-heart-tokyo" : "ready-heart") : (tokyo ? "ready-tokyo" : "ready"));
        if (next == signalMode)
        {
            UpdateReadyBreathState();
            return;
        }
        signalMode = next;
        signalTimer?.Stop();
        signalTimer = null;

        if (next is "ready" or "ready-tokyo")
        {
            HeaderReadyDot.Visibility = Visibility.Visible;
            HeaderSignalText.Text = PreviewWithoutPlugin ? T(" 预览 [─────]") : T(" 就绪 [─────]");
            string col = PreviewWithoutPlugin ? (tokyo ? "#7DCFFF" : "#78CECE") : (tokyo ? "#73E2B8" : "#5CA87C");
            HeaderSignalText.Foreground = Ink(col);
            HeaderReadyDot.Foreground = Ink(col);
            UpdateReadyBreathState();
            return;
        }
        if (next is "ready-heart" or "ready-heart-tokyo")
        {
            HeaderReadyDot.Visibility = Visibility.Visible;
            string baseCol = PreviewWithoutPlugin ? (tokyo ? "#7DCFFF" : "#78CECE") : (tokyo ? "#73E2B8" : "#5CA87C");
            string peakCol = PreviewWithoutPlugin ? (tokyo ? "#A8ECFF" : "#9EEAE8") : (tokyo ? "#9CF7D8" : "#84E0AC");
            HeaderReadyDot.Foreground = Ink(baseCol);
            UpdateReadyBreathState();
            int heartTick = 0;
            void HeartStep()
            {
                string wave = ReadyHeartWave[heartTick % ReadyHeartWave.Length];
                string label = PreviewWithoutPlugin ? T(" 预览 ") : T(" 就绪 ");
                HeaderSignalText.Text = label + wave;
                HeaderSignalText.Foreground = Ink(wave.Contains('╱') || wave.Contains('▄') ? peakCol : baseCol);
                heartTick++;
            }
            HeartStep();
            signalTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(115) };
            signalTimer.Tick += (_, _) => HeartStep();
            signalTimer.Start();
            return;
        }
        HeaderReadyDot.Visibility = Visibility.Collapsed;
        UpdateReadyBreathState();

        if (next == "capture-static")
        {
            HeaderSignalText.Text = T(" 抓拍中");
            HeaderSignalText.Foreground = Ink(CGold);
            return;
        }
        if (next == "standby-static")
        {
            HeaderSignalText.Text = T("○ 待启动 [░░░░░]");
            HeaderSignalText.Foreground = Ink("#8E949E");
            return;
        }
        if (next == "override-static")
        {
            HeaderSignalText.Text = T("▲ 覆盖锁定 [▣▣▣▣▣]");
            HeaderSignalText.Foreground = Ink("#FF6B6B");
            return;
        }

        void Step()
        {
            signalTick++;
            if (requesting)
            {
                HeaderSignalText.Text = T("{0} 导出中 {1}", BrailleFrames[signalTick % BrailleFrames.Length], CaptureWave[signalTick % CaptureWave.Length]);
                HeaderSignalText.Foreground = Ink("#8AD8A0");
            }
            else if (StandbyLocked)
            {
                HeaderSignalText.Text = T("{0} 待启动 {1}", BrailleFrames[signalTick % BrailleFrames.Length], StandbyWave[signalTick % StandbyWave.Length]);
                HeaderSignalText.Foreground = Ink("#949AA4");
            }
            else if (OverrideLocked)
            {
                HeaderSignalText.Text = T("{0} 覆盖锁 {1}", BrailleFrames[signalTick % BrailleFrames.Length], AlarmWave[signalTick % AlarmWave.Length]);
                HeaderSignalText.Foreground = Ink("#FF6B6B");
            }
        }
        Step();
        signalTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(150) };
        signalTimer.Tick += (_, _) => Step();
        signalTimer.Start();
    }

    void UpdateSettingsSwitchVisual()
    {
        bool inSettings = SettingsPanel.Visibility == Visibility.Visible;
        if (inSettings)
        {
            settingsHighlightAnim = false;
            SettingsSwitch.Content = T("[配置终端]");
            SettingsSwitch.Background = Brushes.Transparent;
            SettingsSwitch.Foreground = Ink(StandbyLocked ? "#B4BAC4" : (OverrideLocked ? CGold : (DetailTokyoFrame ? "#7DCFFF" : CGold)));
            SettingsSwitch.FontWeight = FontWeights.Normal;
            SettingsSwitch.Padding = new Thickness(4, 2, 4, 2);
            SettingsSwitch.ToolTip = T("返回配置终端（Esc）");
            return;
        }
        if (StandbyLocked)
        {
            SettingsSwitch.Content = T("✦ ⟦ 设置终端 ⟧ ✦");
            SettingsSwitch.Foreground = Ink("#FFE66D");
            SettingsSwitch.FontWeight = FontWeights.Bold;
            SettingsSwitch.Padding = new Thickness(7, 2, 7, 2);
            SettingsSwitch.ToolTip = T("未识别到插件：请点击进入设置终端安装插件、指定游戏目录或预览前端");
            if (Play(StageEffect.Breath) || Play(StageEffect.Rail))
            {
                if (!settingsHighlightAnim)
                {
                    settingsHighlightAnim = true;
                    var glow = new SolidColorBrush(Color.FromRgb(0x36, 0x2B, 0x08));
                    glow.BeginAnimation(SolidColorBrush.ColorProperty, new ColorAnimation(
                        Color.FromRgb(0x2E, 0x24, 0x06), Color.FromRgb(0x5A, 0x46, 0x10), TimeSpan.FromSeconds(1.1))
                    {
                        AutoReverse = true,
                        RepeatBehavior = RepeatBehavior.Forever
                    });
                    SettingsSwitch.Background = glow;
                }
            }
            else
            {
                settingsHighlightAnim = false;
                SettingsSwitch.Background = Ink("#3D3008");
            }
            return;
        }
        settingsHighlightAnim = false;
        SettingsSwitch.Content = T("[设置终端]");
        SettingsSwitch.Background = Brushes.Transparent;
        SettingsSwitch.Foreground = Ink(DetailGeekTheme ? "#FAD975" : CGold);
        SettingsSwitch.FontWeight = FontWeights.Normal;
        SettingsSwitch.Padding = new Thickness(4, 2, 4, 2);
        SettingsSwitch.ToolTip = T("进入设置终端（安装/删除插件、配置导入备份、打包日志）");
    }

    void UpdateOverrideVisualLoops()
    {
        string wantRail = StandbyLocked && Play(StageEffect.Rail) ? "standby"
            : OverrideLocked && Play(StageEffect.Rail) ? "override" : "";
        if (wantRail != railAnimMode)
        {
            railAnimMode = wantRail;
            if (wantRail == "override")
            {
                var b = new SolidColorBrush(Color.FromRgb(0x7C, 0x22, 0x22));
                b.BeginAnimation(SolidColorBrush.ColorProperty, new ColorAnimation(
                    Color.FromRgb(0x7C, 0x22, 0x22), Color.FromRgb(0xD8, 0x48, 0x48), TimeSpan.FromSeconds(1.3))
                {
                    AutoReverse = true,
                    RepeatBehavior = RepeatBehavior.Forever
                });
                SetOuterRailBrush(b);
            }
            else if (wantRail == "standby")
            {
                var b = new SolidColorBrush(Color.FromRgb(0x4A, 0x4E, 0x56));
                b.BeginAnimation(SolidColorBrush.ColorProperty, new ColorAnimation(
                    Color.FromRgb(0x46, 0x4A, 0x52), Color.FromRgb(0x7A, 0x80, 0x8C), TimeSpan.FromSeconds(1.8))
                {
                    AutoReverse = true,
                    RepeatBehavior = RepeatBehavior.Forever
                });
                SetOuterRailBrush(b);
            }
            else
            {
                SetOuterRailBrush(Ink(StandbyLocked ? "#565A62" : (OverrideLocked ? "#9A2C2C" : "#444444")));
            }
        }
        else if (wantRail == "")
        {
            SetOuterRailBrush(Ink(StandbyLocked ? "#565A62" : (OverrideLocked ? "#9A2C2C" : "#444444")));
        }

        string wantMarquee = StandbyLocked && Play(StageEffect.Banner) ? "standby"
            : OverrideLocked && Play(StageEffect.Banner) ? "override" : "";
        if (wantMarquee != marqueeMode)
        {
            marqueeMode = wantMarquee;
            OverrideMarqueeX.BeginAnimation(TranslateTransform.XProperty, null);
            OverrideMarqueeX.X = 0;
            if (wantMarquee != "")
            {
                string capturedMode = wantMarquee;
                Dispatcher.BeginInvoke(DispatcherPriority.Loaded, () => {
                    if (marqueeMode != capturedMode || !Play(StageEffect.Banner)) return;
                    OverrideBannerText.Measure(new Size(double.PositiveInfinity, double.PositiveInfinity));
                    double hostW = Math.Max(320, OverrideMarqueeHost.ActualWidth);
                    double textW = Math.Max(OverrideBannerText.ActualWidth, OverrideBannerText.DesiredSize.Width);
                    double secs = Math.Max(14.0, (hostW + textW + 24) / 92.0);
                    var anim = new DoubleAnimation(hostW, -(textW + 24), TimeSpan.FromSeconds(secs))
                    {
                        RepeatBehavior = RepeatBehavior.Forever
                    };
                    OverrideMarqueeX.BeginAnimation(TranslateTransform.XProperty, anim);
                });
            }
        }
        UpdateSettingsSwitchVisual();
    }

    void ApplyDetailCornerGradients()
    {
        var baseIndigo = Color.FromRgb(0x3B, 0x4C, 0x73);
        var midBlue = Color.FromRgb(0x7A, 0xA2, 0xF7);
        var hiAqua = Color.FromRgb(0x7D, 0xCF, 0xFF);
        var neutral = Ink("#3B4C73");

        // 东京晴夜外框：底色 #3B4C73，左上角与右下角柔和透出冰川天青→矢车菊亮蓝对角微光
        var topGrad = new LinearGradientBrush(new GradientStopCollection
        {
            new(hiAqua, 0.0),
            new(midBlue, 0.45),
            new(baseIndigo, 1.0)
        }, new Point(0, 0), new Point(340, 0))
        {
            MappingMode = BrushMappingMode.Absolute,
            SpreadMethod = GradientSpreadMethod.Pad
        };
        topGrad.Freeze();

        var leftGrad = new LinearGradientBrush(new GradientStopCollection
        {
            new(midBlue, 0.0),
            new(baseIndigo, 1.0)
        }, new Point(0, 0), new Point(0, 200))
        {
            MappingMode = BrushMappingMode.Absolute,
            SpreadMethod = GradientSpreadMethod.Pad
        };
        leftGrad.Freeze();

        double botW = BotRailM.ActualWidth > 0 ? BotRailM.ActualWidth : 1200;
        var botGrad = new LinearGradientBrush(new GradientStopCollection
        {
            new(baseIndigo, 0.0),
            new(midBlue, 0.55),
            new(hiAqua, 1.0)
        }, new Point(Math.Max(0, botW - 340), 0), new Point(botW, 0))
        {
            MappingMode = BrushMappingMode.Absolute,
            SpreadMethod = GradientSpreadMethod.Pad
        };
        botGrad.Freeze();

        double rightH = Math.Max(RailOuterR.ActualHeight, Math.Max(MonitorRailR.ActualHeight, SettingsRailR.ActualHeight));
        if (rightH <= 0) rightH = 580;
        var rightGrad = new LinearGradientBrush(new GradientStopCollection
        {
            new(baseIndigo, 0.0),
            new(midBlue, 1.0)
        }, new Point(0, Math.Max(0, rightH - 200)), new Point(0, rightH))
        {
            MappingMode = BrushMappingMode.Absolute,
            SpreadMethod = GradientSpreadMethod.Pad
        };
        rightGrad.Freeze();

        TopRailL.Foreground = Ink("#7DCFFF");
        TopRailM.Foreground = topGrad;
        TopRailR.Foreground = neutral;
        HdrRailL.Foreground = Ink("#7AA2F7");
        HdrRailR.Foreground = neutral;
        RescueRailL.Foreground = Ink("#7094E8");
        RescueRailR.Foreground = neutral;
        MidRailL.Foreground = Ink("#688CE0");
        MidRailM.Foreground = MidRailR.Foreground = neutral;
        RailOuterL.Foreground = leftGrad;
        RailOuterR.Foreground = rightGrad;
        MonitorRailL.Foreground = leftGrad;
        MonitorRailR.Foreground = rightGrad;
        SettingsRailL.Foreground = leftGrad;
        SettingsRailR.Foreground = rightGrad;
        BotMidRailL.Foreground = BotMidRailM.Foreground = neutral;
        BotMidRailR.Foreground = Ink("#688CE0");
        FtrRailL.Foreground = MonitorFtrL.Foreground = SettingsFtrL.Foreground = neutral;
        FtrRailR.Foreground = MonitorFtrR.Foreground = SettingsFtrR.Foreground = Ink("#7AA2F7");
        BotRailL.Foreground = neutral;
        BotRailM.Foreground = botGrad;
        BotRailR.Foreground = Ink("#7DCFFF");
    }

    void SetOuterRailBrush(Brush brush)
    {
        if (DetailTokyoFrame)
        {
            ApplyDetailCornerGradients();
            return;
        }
        TopRailL.Foreground = TopRailM.Foreground = TopRailR.Foreground = brush;
        MidRailL.Foreground = MidRailM.Foreground = MidRailR.Foreground = brush;
        BotMidRailL.Foreground = BotMidRailM.Foreground = BotMidRailR.Foreground = brush;
        BotRailL.Foreground = BotRailM.Foreground = BotRailR.Foreground = brush;
        HdrRailL.Foreground = HdrRailR.Foreground = brush;
        RescueRailL.Foreground = RescueRailR.Foreground = brush;
        FtrRailL.Foreground = FtrRailR.Foreground = brush;
        MonitorFtrL.Foreground = MonitorFtrR.Foreground = brush;
        SettingsFtrL.Foreground = SettingsFtrR.Foreground = brush;
        RailOuterL.Foreground = RailOuterR.Foreground = brush;
        MonitorRailL.Foreground = MonitorRailR.Foreground = brush;
        SettingsRailL.Foreground = SettingsRailR.Foreground = brush;
    }

    void StartBootTicker()
    {
        if (theaterDisposed || !Play(StageEffect.Boot))
        {
            BootTicker.Visibility = Visibility.Collapsed;
            return;
        }
        StopBootTicker();
        string[] steps =
        [
            T("[BOOT 1/4] 正在挂载 SR_Engine 协议层 (零阻塞异步)……"),
            T("[BOOT 2/4] 校验配置基准: 3 份配置文件 · {0} 组参数 OK", rows.Count),
            T("[BOOT 3/4] 预热纯字符渲染层与等宽列起点……"),
            T("[READY] 全部通道就绪 · 常态静止，随时可交互")
        ];
        int i = 0;
        BootTicker.Visibility = Visibility.Visible;
        ScrambleTo(BootTickerText, steps[0], 220);
        bootTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(640) };
        bootTimer.Tick += (_, _) => {
            if (theaterDisposed) { StopBootTicker(); return; }
            i++;
            if (i >= steps.Length)
            {
                bootTimer?.Stop();
                bootTimer = null;
                bootHideTimer?.Stop();
                var hide = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(1100) };
                bootHideTimer = hide;
                hide.Tick += (_, _) => {
                    hide.Stop();
                    if (bootHideTimer == hide) bootHideTimer = null;
                    if (!theaterDisposed) BootTicker.Visibility = Visibility.Collapsed;
                };
                hide.Start();
                return;
            }
            ScrambleTo(BootTickerText, steps[i], 240);
        };
        bootTimer.Start();
    }

    void StopBootTicker()
    {
        bootTimer?.Stop();
        bootTimer = null;
        bootHideTimer?.Stop();
        bootHideTimer = null;
        BootTicker.Visibility = Visibility.Collapsed;
    }

    void ScrambleTo(DependencyObject target, string finalText, int ms = 650)
    {
        void SetText(string value)
        {
            if (target is TextBlock tb) tb.Text = value;
            else if (target is ContentControl cc) cc.Content = value;
        }

        if (scrambleTimers.TryGetValue(target, out var prev))
        {
            prev.Stop();
            activeTheaterTimers.Remove(prev);
            scrambleTimers.Remove(target);
        }
        if (theaterDisposed || !Play(StageEffect.Cipher) || string.IsNullOrEmpty(finalText))
        {
            SetText(finalText);
            return;
        }
        var start = Environment.TickCount64;
        var chars = finalText.ToCharArray();
        var timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(48) };
        timer.Tick += (_, _) => {
            double p = (Environment.TickCount64 - start) / (double)ms;
            if (theaterDisposed || p >= 1.0 || !Play(StageEffect.Cipher))
            {
                timer.Stop();
                activeTheaterTimers.Remove(timer);
                scrambleTimers.Remove(target);
                SetText(finalText);
                return;
            }
            int locked = (int)(chars.Length * p);
            var buf = new char[chars.Length];
            for (int idx = 0; idx < chars.Length; idx++)
            {
                char ch = chars[idx];
                if (idx < locked || " []⟦⟧⟨⟩:·▓▒░".Contains(ch)) buf[idx] = ch;
                else buf[idx] = CipherChars[Random.Shared.Next(CipherChars.Length)];
            }
            SetText(new string(buf));
        };
        activeTheaterTimers.Add(timer);
        scrambleTimers.Add(target, timer);
        timer.Start();
    }

    void PopOdometer(TextBlock target, string nextText, string color)
    {
        bool changed = target.Text != nextText;
        target.Text = nextText;
        target.Foreground = Ink(color);
        if (!changed || !Play(StageEffect.Counter)) return;
        var tt = target.RenderTransform as TranslateTransform ?? new TranslateTransform();
        target.RenderTransform = tt;
        var anim = new DoubleAnimation(-5, 0, TimeSpan.FromMilliseconds(260))
        {
            EasingFunction = new QuadraticEase { EasingMode = EasingMode.EaseOut }
        };
        tt.BeginAnimation(TranslateTransform.YProperty, anim);
    }

    void PlayScreenSweep(string kind)
    {
        if (!Play(StageEffect.Sweep)) return;
        SweepLine.BeginAnimation(Canvas.TopProperty, null);
        SweepLine.BeginAnimation(Canvas.LeftProperty, null);
        SweepLine.BeginAnimation(OpacityProperty, null);

        double w = Math.Max(400, SweepOverlay.ActualWidth);
        double h = Math.Max(300, SweepOverlay.ActualHeight);

        if (kind is "red" or "green" or "amber")
        {
            SweepLine.Width = w;
            SweepLine.Height = kind == "red" ? 3 : 2;
            SweepLine.Fill = Ink(kind == "red" ? "#FF5555" : kind == "amber" ? "#F0A040" : "#70D090");
            Canvas.SetLeft(SweepLine, 0);
            SweepLine.BeginAnimation(Canvas.TopProperty, new DoubleAnimation(0, h, TimeSpan.FromMilliseconds(kind == "red" ? 460 : 360))
            {
                EasingFunction = new QuadraticEase { EasingMode = EasingMode.EaseOut }
            });
            SweepLine.BeginAnimation(OpacityProperty, new DoubleAnimation(0.88, 0, TimeSpan.FromMilliseconds(kind == "red" ? 480 : 380)));
        }
        else if (kind == "rewind")
        {
            SweepLine.Width = Math.Max(60, w * 0.12);
            SweepLine.Height = h;
            var g = new LinearGradientBrush(Colors.Transparent, Color.FromArgb(95, 0x70, 0xC8, 0xC8), 0);
            g.GradientStops.Add(new GradientStop(Colors.Transparent, 1.0));
            SweepLine.Fill = g;
            Canvas.SetTop(SweepLine, 0);
            SweepLine.BeginAnimation(Canvas.LeftProperty, new DoubleAnimation(w, -SweepLine.Width, TimeSpan.FromMilliseconds(420)));
            SweepLine.BeginAnimation(OpacityProperty, new DoubleAnimation(0.95, 0, TimeSpan.FromMilliseconds(440)));
        }
    }

    void ShowRowToast(FrameworkElement? anchor, string text, string color = CGold)
    {
        if (!Play(StageEffect.Toast) || anchor == null || !anchor.IsLoaded || !ToastOverlay.IsLoaded) return;
        try
        {
            var pt = anchor.TranslatePoint(new Point(Math.Max(20, anchor.ActualWidth - 10), anchor.ActualHeight * 0.5), ToastOverlay);
            var badge = new TextBlock
            {
                Text = " " + text + " ",
                Foreground = Ink(color),
                Background = Ink("#E6000000"),
                FontSize = 12,
                FontWeight = FontWeights.Bold,
                IsHitTestVisible = false
            };
            badge.Measure(new Size(double.PositiveInfinity, double.PositiveInfinity));
            double left = Math.Max(8, pt.X - badge.DesiredSize.Width - 6);
            double top = Math.Max(4, pt.Y - badge.DesiredSize.Height * 0.5);
            Canvas.SetLeft(badge, left);
            Canvas.SetTop(badge, top);
            ToastOverlay.Children.Add(badge);

            var tt = new TranslateTransform();
            badge.RenderTransform = tt;
            tt.BeginAnimation(TranslateTransform.YProperty, new DoubleAnimation(2, -10, TimeSpan.FromMilliseconds(1100))
            {
                EasingFunction = new QuadraticEase { EasingMode = EasingMode.EaseOut }
            });
            var fade = new DoubleAnimation(1.0, 0.0, TimeSpan.FromMilliseconds(420))
            {
                BeginTime = TimeSpan.FromMilliseconds(680)
            };
            fade.Completed += (_, _) => ToastOverlay.Children.Remove(badge);
            badge.BeginAnimation(OpacityProperty, fade);
        }
        catch (InvalidOperationException) { }
    }

    void ShakeElement(FrameworkElement? target)
    {
        if (!Play(StageEffect.Shake) || target == null) return;
        var tt = target.RenderTransform as TranslateTransform ?? new TranslateTransform();
        target.RenderTransform = tt;
        var anim = new DoubleAnimationUsingKeyFrames { Duration = TimeSpan.FromMilliseconds(240) };
        anim.KeyFrames.Add(new LinearDoubleKeyFrame(-4, KeyTime.FromPercent(0.2)));
        anim.KeyFrames.Add(new LinearDoubleKeyFrame(4, KeyTime.FromPercent(0.45)));
        anim.KeyFrames.Add(new LinearDoubleKeyFrame(-2, KeyTime.FromPercent(0.7)));
        anim.KeyFrames.Add(new LinearDoubleKeyFrame(2, KeyTime.FromPercent(0.88)));
        anim.KeyFrames.Add(new LinearDoubleKeyFrame(0, KeyTime.FromPercent(1.0)));
        tt.BeginAnimation(TranslateTransform.XProperty, anim);
    }

    void ShowCmdEcho(string text, string color = CGreen, bool shake = false)
    {
        bool geek = DetailGeekTheme;
        CmdEchoBar.Text = text;
        CmdEchoBar.Foreground = Ink(color);
        CmdEchoHost.Background = Ink(StandbyLocked ? "#17191E" : (OverrideLocked ? "#240808" : (geek ? "#131929" : "#0E0E0E")));
        CmdEchoHost.BorderBrush = Ink(StandbyLocked ? "#444852" : (OverrideLocked ? "#5C1C1C" : (geek ? "#27324F" : "#262626")));
        CmdEchoHost.Visibility = Visibility.Visible;
        if (shake) ShakeElement(FooterBar);
        echoTimer?.Stop();
        if (theaterDisposed)
        {
            echoTimer = null;
            return;
        }
        echoTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(4000) };
        echoTimer.Tick += (_, _) => { echoTimer?.Stop(); CmdEchoHost.Visibility = Visibility.Collapsed; };
        echoTimer.Start();
    }

    void DenyEdit(FrameworkElement? anchor, string label)
    {
        if (StandbyLocked)
        {
            ShowCmdEcho(T("[未识别到插件] 当前未识别到插件，「{0}」已锁定，请到右上角「设置终端」安装插件或选择游戏目录。", label), "#E8C868", shake: true);
            LogOp(T("未识别"), T("拦截对「{0}」的操作（未识别到插件，请到设置终端操作）", label), "#9CA2AC", T("点击右上角「设置终端」安装插件、指定目录或预览前端"));
            ShakeElement(SettingsSwitch);
            if (anchor != null)
            {
                ShakeElement(anchor);
                ShowRowToast(anchor, T("○ 未识别 · 请到设置终端"), "#E8C868");
            }
            return;
        }
        ShowCmdEcho(T("[已拦截] 救援模式进行中，「{0}」已锁定不可修改（请在 [666] 确认结束救援）。", label), CRed, shake: true);
        LogOp(T("锁定"), T("拦截对「{0}」的修改（救援设置只读）", label), CRed, T("在 [666] 确认解除后即可恢复编辑"));
        if (anchor != null)
        {
            ShakeElement(anchor);
            ShowRowToast(anchor, T("▣ 已覆盖锁定"), CRed);
        }
    }

    void DenyOverrideEdit(FrameworkElement? anchor, string label) => DenyEdit(anchor, label);

    void AnimateReveal(UIElement element, int index, int stepMs = 16, int capMs = 240)
    {
        if (!Play(StageEffect.Reveal)) return;
        element.Opacity = 0.2;
        var anim = new DoubleAnimation(0.2, 1.0, TimeSpan.FromMilliseconds(160))
        {
            BeginTime = TimeSpan.FromMilliseconds(Math.Min(index * stepMs, capMs))
        };
        element.BeginAnimation(OpacityProperty, anim);
    }

    void FlashElementBackground(FrameworkElement element, Color flashColor, Color endColor, int delayMs = 0, int durationMs = 460)
    {
        if (!Play(StageEffect.Flash)) return;
        var brush = new SolidColorBrush(flashColor);
        if (element is Panel p) p.Background = brush;
        else if (element is Border b) b.Background = brush;
        var anim = new ColorAnimation(flashColor, endColor, TimeSpan.FromMilliseconds(durationMs))
        {
            BeginTime = TimeSpan.FromMilliseconds(delayMs)
        };
        brush.BeginAnimation(SolidColorBrush.ColorProperty, anim);
    }

    void FlashLogTag(TextBlock tagBlock, TextBlock? arrow)
    {
        if (!Play(StageEffect.Log)) return;
        var bg = new SolidColorBrush(Color.FromArgb(170, 0xFF, 0xD7, 0x00));
        tagBlock.Background = bg;
        bg.BeginAnimation(SolidColorBrush.ColorProperty, new ColorAnimation(
            Color.FromArgb(170, 0xFF, 0xD7, 0x00), Colors.Transparent, TimeSpan.FromMilliseconds(480)));
        if (arrow != null && !theaterDisposed)
        {
            var t = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(2400) };
            t.Tick += (_, _) => {
                t.Stop();
                activeTheaterTimers.Remove(t);
                arrow.Visibility = Visibility.Collapsed;
            };
            activeTheaterTimers.Add(t);
            t.Start();
        }
    }
}
