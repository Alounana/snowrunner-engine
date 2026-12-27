using System.Globalization;
using System.Windows;
using System.Windows.Media;
using System.Windows.Threading;

/// <summary>
/// 纯字符四边警示/巡航框：
/// - Normal（准备进入覆盖 · 红）：Bold ▓▒░═║╬ 顺时针 + Calm ◇▪▫·─│┼ 逆时针；未悬停平静慢速，悬停 [1] 加速提亮。
/// - Release（准备解除覆盖 · 绿）：Bold ✦◈◇◆·═║ 顺时针 + Calm ✦✧∘·─│┼ 逆时针；未悬停快速（与进覆盖悬停同速），悬停 [1] 放慢至平静流速。
/// - Standby（未识别插件 · 灰）：冷灰静态双线框，不滚动。
/// 按实际尺寸与当前 DPI 精确落格，零热区漂移、零布局重排、不可见时自动停表。
/// </summary>
public sealed class RedMarqueeFrame : FrameworkElement
{
    public static readonly DependencyProperty ModeProperty = DependencyProperty.Register(
        nameof(Mode), typeof(string), typeof(RedMarqueeFrame),
        new FrameworkPropertyMetadata("Normal", FrameworkPropertyMetadataOptions.AffectsRender, OnStateChanged));

    public static readonly DependencyProperty ThemeStyleProperty = DependencyProperty.Register(
        nameof(ThemeStyle), typeof(string), typeof(RedMarqueeFrame),
        new FrameworkPropertyMetadata("Classic", FrameworkPropertyMetadataOptions.AffectsRender));

    public static readonly DependencyProperty AllowScrollProperty = DependencyProperty.Register(
        nameof(AllowScroll), typeof(bool), typeof(RedMarqueeFrame),
        new FrameworkPropertyMetadata(false, FrameworkPropertyMetadataOptions.AffectsRender, OnStateChanged));

    public static readonly DependencyProperty VariantProperty = DependencyProperty.Register(
        nameof(Variant), typeof(string), typeof(RedMarqueeFrame),
        new FrameworkPropertyMetadata("Bold", FrameworkPropertyMetadataOptions.AffectsRender));

    public static readonly DependencyProperty DirectionProperty = DependencyProperty.Register(
        nameof(Direction), typeof(int), typeof(RedMarqueeFrame),
        new FrameworkPropertyMetadata(1, FrameworkPropertyMetadataOptions.AffectsRender));

    public static readonly DependencyProperty IsHotProperty = DependencyProperty.Register(
        nameof(IsHot), typeof(bool), typeof(RedMarqueeFrame),
        new FrameworkPropertyMetadata(false, FrameworkPropertyMetadataOptions.AffectsRender));

    public static readonly DependencyProperty IsFocusedHostProperty = DependencyProperty.Register(
        nameof(IsFocusedHost), typeof(bool), typeof(RedMarqueeFrame),
        new FrameworkPropertyMetadata(false, FrameworkPropertyMetadataOptions.AffectsRender));

    public static readonly DependencyProperty AnimateProperty = DependencyProperty.Register(
        nameof(Animate), typeof(bool), typeof(RedMarqueeFrame),
        new FrameworkPropertyMetadata(true, FrameworkPropertyMetadataOptions.AffectsRender, OnStateChanged));

    public string Mode
    {
        get => (string)GetValue(ModeProperty);
        set => SetValue(ModeProperty, value);
    }

    public static string GetMode(DependencyObject obj) => (string)obj.GetValue(ModeProperty);
    public static void SetMode(DependencyObject obj, string value) => obj.SetValue(ModeProperty, value);

    public string ThemeStyle
    {
        get => (string)GetValue(ThemeStyleProperty);
        set => SetValue(ThemeStyleProperty, value);
    }

    public static string GetThemeStyle(DependencyObject obj) => (string)obj.GetValue(ThemeStyleProperty);
    public static void SetThemeStyle(DependencyObject obj, string value) => obj.SetValue(ThemeStyleProperty, value);

    public bool AllowScroll
    {
        get => (bool)GetValue(AllowScrollProperty);
        set => SetValue(AllowScrollProperty, value);
    }

    public static bool GetAllowScroll(DependencyObject obj) => (bool)obj.GetValue(AllowScrollProperty);
    public static void SetAllowScroll(DependencyObject obj, bool value) => obj.SetValue(AllowScrollProperty, value);

    public string Variant
    {
        get => (string)GetValue(VariantProperty);
        set => SetValue(VariantProperty, value);
    }

    public int Direction
    {
        get => (int)GetValue(DirectionProperty);
        set => SetValue(DirectionProperty, value);
    }

    public bool IsHot
    {
        get => (bool)GetValue(IsHotProperty);
        set => SetValue(IsHotProperty, value);
    }

    public bool IsFocusedHost
    {
        get => (bool)GetValue(IsFocusedHostProperty);
        set => SetValue(IsFocusedHostProperty, value);
    }

    public bool Animate
    {
        get => (bool)GetValue(AnimateProperty);
        set => SetValue(AnimateProperty, value);
    }

    const int BoldPeriod = 10;
    const int CalmPeriod = 16;
    const double CellSize = 12.0;
    const double GlyphFontSize = 11.5;

    static readonly HashSet<RedMarqueeFrame> ActiveFrames = [];
    static readonly Dictionary<(char Ch, string Color, double Dpi, string Font), FormattedText> GlyphCache = [];
    static DispatcherTimer? SharedTimer;

    int phase;
    int subTick;

    public int Phase => phase;
    public bool IsActivelyScrolling => ShouldRun;
    public static int ActiveTimerCount => SharedTimer?.IsEnabled == true ? ActiveFrames.Count : 0;

    /// <summary>
    /// 镜像流速分频：
    /// - 进入覆盖（Normal）：未悬停平静（Bold=3 / Calm=5），悬停加速（Bold=1 / Calm=2）；
    /// - 解除覆盖（Release）：未悬停快速（Bold=1 / Calm=2，与进入态悬停完全同速），悬停放慢回归平静（Bold=3 / Calm=5）。
    /// </summary>
    public int CurrentDivider
    {
        get
        {
            bool fast = Mode == "Release" ? !IsHot : IsHot;
            bool calm = Variant == "Calm";
            return calm ? (fast ? 2 : 5) : (fast ? 1 : 3);
        }
    }

    public RedMarqueeFrame()
    {
        IsHitTestVisible = false;
        SnapsToDevicePixels = true;
        Loaded += (_, _) => SyncRegistration();
        Unloaded += (_, _) => Unregister();
        IsVisibleChanged += (_, _) => SyncRegistration();
    }

    static void OnStateChanged(DependencyObject d, DependencyPropertyChangedEventArgs e)
    {
        if (d is RedMarqueeFrame frame) frame.SyncRegistration();
    }

    bool ShouldRun => IsLoaded && IsVisible && AllowScroll && Animate && Mode != "Standby";

    void SyncRegistration()
    {
        if (ShouldRun)
        {
            ActiveFrames.Add(this);
            EnsureTimer(Dispatcher);
        }
        else
        {
            Unregister();
        }
        InvalidateVisual();
    }

    void Unregister()
    {
        ActiveFrames.Remove(this);
        if (ActiveFrames.Count == 0 && SharedTimer != null)
            SharedTimer.Stop();
    }

    static void EnsureTimer(Dispatcher dispatcher)
    {
        if (SharedTimer != null &&
            (SharedTimer.Dispatcher != dispatcher ||
             SharedTimer.Dispatcher.HasShutdownStarted ||
             SharedTimer.Dispatcher.HasShutdownFinished))
        {
            try { SharedTimer.Stop(); } catch { }
            SharedTimer = null;
            ActiveFrames.RemoveWhere(f =>
                f.Dispatcher != dispatcher ||
                f.Dispatcher.HasShutdownStarted ||
                f.Dispatcher.HasShutdownFinished);
        }
        if (SharedTimer == null)
        {
            SharedTimer = new DispatcherTimer(DispatcherPriority.Render, dispatcher)
            {
                Interval = TimeSpan.FromMilliseconds(35)
            };
            SharedTimer.Tick += (_, _) => {
                foreach (var frame in ActiveFrames.ToArray())
                {
                    if (!frame.ShouldRun)
                    {
                        ActiveFrames.Remove(frame);
                        continue;
                    }
                    frame.subTick++;
                    if (frame.subTick >= frame.CurrentDivider)
                    {
                        frame.subTick = 0;
                        frame.AdvanceStep();
                    }
                }
                if (ActiveFrames.Count == 0) SharedTimer?.Stop();
            };
        }
        if (!SharedTimer.IsEnabled && ActiveFrames.Count > 0) SharedTimer.Start();
    }

    public void AdvanceStep()
    {
        phase = (phase + 1) % 1000000;
        InvalidateVisual();
    }

    static readonly Dictionary<string, Brush> BrushCache = [];
    static Brush GetBrush(string hex)
    {
        if (BrushCache.TryGetValue(hex, out var b)) return b;
        b = (Brush)new BrushConverter().ConvertFromString(hex)!;
        b.Freeze();
        return BrushCache[hex] = b;
    }

    static FormattedText GetGlyph(char ch, string hex, Typeface typeface, double dpi, string fontKey)
    {
        var key = (ch, hex, dpi, fontKey);
        if (GlyphCache.TryGetValue(key, out var cached)) return cached;
        if (GlyphCache.Count > 512) GlyphCache.Clear();
        var ft = new FormattedText(
            ch.ToString(),
            CultureInfo.InvariantCulture,
            FlowDirection.LeftToRight,
            typeface,
            GlyphFontSize,
            GetBrush(hex),
            null,
            TextFormattingMode.Display,
            dpi);
        GlyphCache[key] = ft;
        return ft;
    }

    protected override void OnRender(DrawingContext dc)
    {
        double w = ActualWidth;
        double h = ActualHeight;
        if (w < CellSize * 3 || h < CellSize * 3) return;

        double dpi = VisualTreeHelper.GetDpi(this).PixelsPerDip;
        var fontFamily = (FontFamily?)GetValue(System.Windows.Documents.TextElement.FontFamilyProperty)
            ?? new FontFamily("Sarasa Mono SC, 等距更纱黑体 SC, SimHei, Consolas, NSimSun");
        var typeface = new Typeface(fontFamily, FontStyles.Normal, FontWeights.Normal, FontStretches.Normal);
        string fontKey = fontFamily.Source ?? "";

        int cols = Math.Max(6, (int)Math.Floor(w / CellSize));
        int sideRows = Math.Max(2, (int)Math.Round((h - 2 * CellSize) / CellSize));
        double stepX = (w - CellSize) / (cols - 1);
        double stepY = (h - CellSize) / (sideRows + 1);

        bool standby = Mode == "Standby";
        bool release = Mode == "Release";
        bool tokyo = ThemeStyle == "Tokyo";
        bool calm = Variant == "Calm";
        bool hot = IsHot && !standby;
        bool focused = IsFocusedHost && !standby;
        bool moving = AllowScroll && Animate && !standby;
        bool energetic = release ? !hot : hot;
        int dir = Direction < 0 ? -1 : 1;

        void DrawCell(int ringIndex, int edge, double x, double y, bool isHorizontal, bool isCorner)
        {
            char ch;
            string hex;
            // 顺时针方向箭头：0=顶(→) 1=右(↓) 2=底(←) 3=左(↑)
            char ArrowSolid() => edge switch { 0 => '▸', 1 => '▾', 2 => '◂', _ => '▴' };
            char ArrowHollow() => edge switch { 0 => '▹', 1 => '▿', 2 => '◃', _ => '▵' };

            if (standby)
            {
                // 未识别模式：沉稳休眠封存框（▣ 封角 + ─ · □ 静音封条，摒弃尖锐斜杠/交叉刺线）
                if (isCorner) { ch = '▣'; hex = "#8A8268"; }
                else if (isHorizontal)
                {
                    int m = ringIndex % 8;
                    if (m == 0) { ch = '▣'; hex = "#787668"; }
                    else if (m == 4) { ch = '□'; hex = "#626876"; }
                    else if (m is 2 or 6) { ch = '·'; hex = "#545A68"; }
                    else { ch = '─'; hex = "#444A56"; }
                }
                else
                {
                    ch = ringIndex % 2 == 0 ? '▫' : '│';
                    hex = ringIndex % 2 == 0 ? "#666C7A" : "#444A56";
                }
            }
            else if (release && tokyo)
            {
                // 详细版东京晴夜解除覆盖：极光青绿星芒花纹（★✦✧━┃╋ / ✦✧∘─│┼）
                if (calm)
                {
                    if (!moving)
                    {
                        if (isCorner) { ch = '✦'; hex = hot ? "#9CEEFF" : "#7DCFFF"; }
                        else if (isHorizontal && ringIndex % 8 == 4) { ch = '✧'; hex = hot ? "#73E2B8" : "#4CA89C"; }
                        else { ch = isHorizontal ? '─' : '│'; hex = hot ? "#347A7C" : "#22545A"; }
                    }
                    else
                    {
                        int slot = ((ringIndex - dir * (phase % CalmPeriod)) % CalmPeriod + CalmPeriod) % CalmPeriod;
                        if (slot == 0) { ch = '✦'; hex = energetic ? "#A8F4FF" : "#7DCFFF"; }
                        else if (slot == 1) { ch = '✧'; hex = energetic ? "#73E2B8" : "#56C2A8"; }
                        else if (slot == 2) { ch = '∘'; hex = energetic ? "#4EB0A6" : "#3B8C8A"; }
                        else if (slot == 3) { ch = '·'; hex = energetic ? "#357E80" : "#286268"; }
                        else if (slot == CalmPeriod - 1) { ch = '·'; hex = energetic ? "#409494" : "#307276"; }
                        else
                        {
                            ch = isCorner ? '┼' : (isHorizontal ? '─' : '│');
                            hex = isCorner ? (energetic ? "#4E9EA2" : "#38747A") : (energetic ? "#23525A" : "#183B42");
                        }
                    }
                }
                else if (!moving)
                {
                    // 首页东京晴夜解除态：全周极光星轨（★ 锚角 + ✦✧ 全边循环）
                    if (isCorner) { ch = '★'; hex = focused ? "#FAD975" : (hot ? "#A8F4FF" : "#7DCFFF"); }
                    else if (isHorizontal)
                    {
                        int m = ringIndex % 8;
                        if (m == 0) { ch = '✦'; hex = focused ? "#E8C460" : (hot ? "#8CF0CC" : "#73E2B8"); }
                        else if (m == 4) { ch = '✧'; hex = focused ? "#B89A48" : (hot ? "#5AC4B2" : "#42968E"); }
                        else if (m is 2 or 6) { ch = '·'; hex = focused ? "#9E843C" : (hot ? "#4CA8A4" : "#32787A"); }
                        else { ch = '━'; hex = focused ? "#C8A84E" : (hot ? "#4CA8A4" : "#2E6A6E"); }
                    }
                    else
                    {
                        ch = ringIndex % 2 == 0 ? '✦' : '┃';
                        hex = ringIndex % 2 == 0 ? (focused ? "#E8C460" : (hot ? "#8CF0CC" : "#73E2B8"))
                            : (focused ? "#C8A84E" : (hot ? "#4CA8A4" : "#2E6A6E"));
                    }
                }
                else
                {
                    int slot = ((ringIndex - dir * (phase % BoldPeriod)) % BoldPeriod + BoldPeriod) % BoldPeriod;
                    if (slot == 0) { ch = '★'; hex = focused ? "#FFE880" : (energetic ? "#A8F4FF" : "#7DCFFF"); }
                    else if (slot == 1) { ch = '✦'; hex = focused ? "#FAD975" : (energetic ? "#88F0CC" : "#73E2B8"); }
                    else if (slot == 2) { ch = '◇'; hex = focused ? "#D8B656" : (energetic ? "#5AC2B0" : "#469E94"); }
                    else if (slot == 3) { ch = '·'; hex = focused ? "#9E843C" : (energetic ? "#3E8E88" : "#307270"); }
                    else if (slot == 4) { ch = '·'; hex = focused ? "#74602A" : (energetic ? "#2B6868" : "#225054"); }
                    else if (slot == BoldPeriod - 1) { ch = '·'; hex = focused ? "#A88C42" : (energetic ? "#449A94" : "#347A78"); }
                    else
                    {
                        ch = isCorner ? '╋' : (isHorizontal ? '━' : '┃');
                        hex = isCorner ? (focused ? "#D8B656" : (energetic ? "#52AAA6" : "#3A7E80"))
                            : (focused ? "#78642E" : (energetic ? "#285C62" : "#1D444A"));
                    }
                }
            }
            else if (tokyo && !release)
            {
                // 详细版东京晴夜进入覆盖：莓果樱红 × 紫藤棱镜花纹（◆◈◇━┃╋ / ✦✧·─│┼）
                if (calm)
                {
                    if (!moving)
                    {
                        if (isCorner) { ch = '✦'; hex = hot ? "#FFA2C2" : "#F38BA8"; }
                        else if (isHorizontal && ringIndex % 8 == 4) { ch = '✧'; hex = hot ? "#CBA6F7" : "#9668B8"; }
                        else { ch = isHorizontal ? '─' : '│'; hex = hot ? "#74365C" : "#4A2442"; }
                    }
                    else
                    {
                        int slot = ((ringIndex - dir * (phase % CalmPeriod)) % CalmPeriod + CalmPeriod) % CalmPeriod;
                        if (slot == 0) { ch = '✦'; hex = hot ? "#FFAAC8" : "#F38BA8"; }
                        else if (slot == 1) { ch = '✧'; hex = hot ? "#DF96EE" : "#CBA6F7"; }
                        else if (slot == 2) { ch = '·'; hex = hot ? "#B6649E" : "#8E4A7E"; }
                        else if (slot == 3) { ch = '·'; hex = hot ? "#844472" : "#64325A"; }
                        else if (slot == CalmPeriod - 1) { ch = '·'; hex = hot ? "#9A4E82" : "#743A68"; }
                        else
                        {
                            ch = isCorner ? '┼' : (isHorizontal ? '─' : '│');
                            hex = isCorner ? (hot ? "#B45684" : "#7A385C") : (hot ? "#642C4E" : "#401E38");
                        }
                    }
                }
                else if (!moving)
                {
                    // 首页东京晴夜进入态：全周棱镜刻度（◆ 锚角 + ◈◇ 全边均匀点缀）
                    if (isCorner) { ch = '◆'; hex = focused ? "#FAD975" : (hot ? "#FFA2C2" : "#FF7AA8"); }
                    else if (isHorizontal)
                    {
                        int m = ringIndex % 8;
                        if (m == 0) { ch = '◈'; hex = focused ? "#E8C460" : (hot ? "#F38BA8" : "#E05288"); }
                        else if (m == 4) { ch = '◇'; hex = focused ? "#CBA6F7" : (hot ? "#D682CE" : "#A64B82"); }
                        else if (m is 2 or 6) { ch = '·'; hex = focused ? "#9E843C" : (hot ? "#C44E80" : "#863A66"); }
                        else { ch = '━'; hex = focused ? "#C8A84E" : (hot ? "#C44E80" : "#7A325A"); }
                    }
                    else
                    {
                        ch = ringIndex % 2 == 0 ? '◈' : '┃';
                        hex = ringIndex % 2 == 0 ? (focused ? "#E8C460" : (hot ? "#F38BA8" : "#E05288"))
                            : (focused ? "#C8A84E" : (hot ? "#C44E80" : "#7A325A"));
                    }
                }
                else
                {
                    int slot = ((ringIndex - dir * (phase % BoldPeriod)) % BoldPeriod + BoldPeriod) % BoldPeriod;
                    if (slot == 0) { ch = '◆'; hex = focused ? "#FFE880" : (hot ? "#FFB4D0" : "#FF7AA8"); }
                    else if (slot == 1) { ch = '◈'; hex = focused ? "#FAD975" : (hot ? "#F38BA8" : "#E8588E"); }
                    else if (slot == 2) { ch = '◇'; hex = focused ? "#CBA6F7" : (hot ? "#D882D0" : "#BA4E8C"); }
                    else if (slot == 3) { ch = '·'; hex = focused ? "#9E843C" : (hot ? "#A84C84" : "#883868"); }
                    else if (slot == 4) { ch = '·'; hex = focused ? "#74602A" : (hot ? "#7C3664" : "#5E264A"); }
                    else if (slot == BoldPeriod - 1) { ch = '·'; hex = focused ? "#A88C42" : (hot ? "#984478" : "#76305C"); }
                    else
                    {
                        ch = isCorner ? '╋' : (isHorizontal ? '━' : '┃');
                        hex = isCorner ? (focused ? "#D8B656" : (hot ? "#D4588A" : "#983C68"))
                            : (focused ? "#78642E" : (hot ? "#742C52" : "#4E1E3A"));
                    }
                }
            }
            else if (release)
            {
                // 简洁版解除覆盖（机械翠绿回流风：完全区别于详细版 ★✦✧ 极光星芒）
                if (calm)
                {
                    // 外圈：复古方格回流信号（▣ □ ▫ · ─ │ ┼）
                    if (!moving)
                    {
                        if (isCorner) { ch = '▣'; hex = hot ? "#92F5B4" : "#70D894"; }
                        else if (isHorizontal && ringIndex % 8 == 4) { ch = '□'; hex = hot ? "#62C284" : "#3E925C"; }
                        else { ch = isHorizontal ? '─' : '│'; hex = hot ? "#2B6842" : "#1C482C"; }
                    }
                    else
                    {
                        int slot = ((ringIndex - dir * (phase % CalmPeriod)) % CalmPeriod + CalmPeriod) % CalmPeriod;
                        if (slot == 0) { ch = '▣'; hex = energetic ? "#98FFC0" : "#74DF9A"; }
                        else if (slot == 1) { ch = '□'; hex = energetic ? "#6AE096" : "#52BC78"; }
                        else if (slot == 2) { ch = '▫'; hex = energetic ? "#46B470" : "#389058"; }
                        else if (slot == 3) { ch = '·'; hex = energetic ? "#2F8450" : "#26663E"; }
                        else if (slot == CalmPeriod - 1) { ch = '·'; hex = energetic ? "#3A985E" : "#2E7448"; }
                        else
                        {
                            ch = isCorner ? '┼' : (isHorizontal ? '─' : '│');
                            hex = isCorner
                                ? (energetic ? "#48A86C" : "#347A4E")
                                : (energetic ? "#205434" : "#163822");
                        }
                    }
                }
                else if (!moving)
                {
                    // 首页简洁版解除态：全周均匀机械翡翠刻度（╬ 锚角 + ▸ ▣ ◂ 全边均匀装饰）
                    if (isCorner) { ch = '╬'; hex = focused ? "#FFD700" : (hot ? "#A8FFC4" : "#74E29A"); }
                    else if (isHorizontal)
                    {
                        int m = ringIndex % 8;
                        if (m == 0) { ch = '▣'; hex = focused ? "#E8C048" : (hot ? "#8CF5B0" : "#5AD086"); }
                        else if (m == 2) { ch = ArrowSolid(); hex = focused ? "#D8B040" : (hot ? "#70D898" : "#44AA6A"); }
                        else if (m == 4) { ch = '□'; hex = focused ? "#B89430" : (hot ? "#56B47A" : "#38905A"); }
                        else if (m == 6) { ch = ArrowHollow(); hex = focused ? "#9E7E28" : (hot ? "#4AA86E" : "#2E784C"); }
                        else { ch = '═'; hex = focused ? "#C8A438" : (hot ? "#48A46A" : "#286842"); }
                    }
                    else
                    {
                        ch = ringIndex % 2 == 0 ? ArrowSolid() : '║';
                        hex = ringIndex % 2 == 0 ? (focused ? "#E8C048" : (hot ? "#7CE0A0" : "#4EB874"))
                            : (focused ? "#C8A438" : (hot ? "#48A46A" : "#286842"));
                    }
                }
                else
                {
                    // 弹窗简洁版解除按钮：顺时针方向机械回流箭头光带（▸/▾/◂/▴ → ▹/▿/◃/▵ → ▪ → ▫）
                    int slot = ((ringIndex - dir * (phase % BoldPeriod)) % BoldPeriod + BoldPeriod) % BoldPeriod;
                    if (slot == 0) { ch = ArrowSolid(); hex = focused ? "#FFE866" : (energetic ? "#A4FFC4" : "#80ECAA"); }
                    else if (slot == 1) { ch = ArrowHollow(); hex = focused ? "#FFD700" : (energetic ? "#76EA9E" : "#5CD086"); }
                    else if (slot == 2) { ch = '▪'; hex = focused ? "#D8AE38" : (energetic ? "#4EC27A" : "#3FA464"); }
                    else if (slot == 3) { ch = '▫'; hex = focused ? "#9E7E28" : (energetic ? "#349058" : "#2A7646"); }
                    else if (slot == 4) { ch = '·'; hex = focused ? "#745C1E" : (energetic ? "#24683E" : "#1E5232"); }
                    else if (slot == BoldPeriod - 1) { ch = '·'; hex = focused ? "#A8882C" : (energetic ? "#3C9E62" : "#307E4E"); }
                    else
                    {
                        ch = isCorner ? '╬' : (isHorizontal ? '═' : '║');
                        hex = isCorner
                            ? (focused ? "#D8B440" : (energetic ? "#4CB674" : "#368654"))
                            : (focused ? "#786220" : (energetic ? "#255E3A" : "#1B462B"));
                    }
                }
            }
            else if (calm)
            {
                // 简洁版进入覆盖外圈：经典工业方阵脉冲（■ ▪ ▫ · ─ │ ┼，彻底区别于详细版星尘）
                if (!moving)
                {
                    if (isCorner) { ch = '■'; hex = hot ? "#F09070" : "#C85A5A"; }
                    else if (isHorizontal && ringIndex % 8 == 4) { ch = '▪'; hex = hot ? "#C86452" : "#8A3A3A"; }
                    else { ch = isHorizontal ? '─' : '│'; hex = hot ? "#6A2824" : "#3E1616"; }
                }
                else
                {
                    int slot = ((ringIndex - dir * (phase % CalmPeriod)) % CalmPeriod + CalmPeriod) % CalmPeriod;
                    if (slot == 0) { ch = '■'; hex = hot ? "#FF9A72" : "#D86868"; }
                    else if (slot == 1) { ch = '▪'; hex = hot ? "#EB7058" : "#B24848"; }
                    else if (slot == 2) { ch = '▫'; hex = hot ? "#C45044" : "#863434"; }
                    else if (slot == 3) { ch = '·'; hex = hot ? "#923A34" : "#5E2424"; }
                    else if (slot == CalmPeriod - 1) { ch = '·'; hex = hot ? "#A6443C" : "#6E2C2C"; }
                    else
                    {
                        ch = isCorner ? '┼' : (isHorizontal ? '─' : '│');
                        hex = isCorner ? (hot ? "#B84C40" : "#702A2A") : (hot ? "#5E2420" : "#361313");
                    }
                }
            }
            else if (!moving)
            {
                // 首页简洁版常态 [666] 按钮：经典 ERA 水平双线方钉装饰框（╬ 锚角 + ═ · ▪ ═ ■ 全周平稳节奏，无尖锐斜杠）
                if (isCorner) { ch = '╬'; hex = focused ? "#FFD700" : (hot ? "#FF8484" : "#FF5A5A"); }
                else if (isHorizontal)
                {
                    int m = ringIndex % 8;
                    if (m == 0) { ch = '■'; hex = focused ? "#FFE266" : (hot ? "#FF7A7A" : "#E84848"); }
                    else if (m == 4) { ch = '▪'; hex = focused ? "#E8C048" : (hot ? "#F06060" : "#C83C3C"); }
                    else if (m is 2 or 6) { ch = '·'; hex = focused ? "#B89430" : (hot ? "#CC4848" : "#9E2E2E"); }
                    else { ch = '═'; hex = focused ? "#C8A438" : (hot ? "#E04C4C" : "#8C2424"); }
                }
                else
                {
                    ch = ringIndex % 2 == 0 ? '▪' : '║';
                    hex = ringIndex % 2 == 0 ? (focused ? "#E8C048" : (hot ? "#F06060" : "#CC3E3E"))
                        : (focused ? "#C8A438" : (hot ? "#E04C4C" : "#8C2424"));
                }
            }
            else
            {
                // 弹窗简洁版进入覆盖 [1] 按钮：重工警戒推进波（顺时针箭头领头 + ▓ ▒ ░ 尾迹）
                int slot = ((ringIndex - dir * (phase % BoldPeriod)) % BoldPeriod + BoldPeriod) % BoldPeriod;
                if (slot == 0) { ch = ArrowSolid(); hex = focused ? "#FFE866" : (hot ? "#FFA898" : "#FF6464"); }
                else if (slot == 1) { ch = '▓'; hex = focused ? "#FFD700" : (hot ? "#FF7878" : "#EA3E3E"); }
                else if (slot == 2) { ch = '▒'; hex = focused ? "#D8AE38" : (hot ? "#E84C4C" : "#C42E2E"); }
                else if (slot == 3) { ch = '░'; hex = focused ? "#9E7E28" : (hot ? "#B43232" : "#8A2222"); }
                else if (slot == 4) { ch = '·'; hex = focused ? "#745C1E" : (hot ? "#822424" : "#5E1616"); }
                else if (slot == BoldPeriod - 1) { ch = '░'; hex = focused ? "#A8882C" : (hot ? "#A82E2E" : "#7E1C1C"); }
                else
                {
                    ch = isCorner ? '╬' : (isHorizontal ? '═' : '║');
                    hex = isCorner
                        ? (focused ? "#D8B440" : (hot ? "#E04848" : "#A42C2C"))
                        : (focused ? "#786220" : (hot ? "#7A2222" : "#4E1414"));
                }
            }

            var ft = GetGlyph(ch, hex, typeface, dpi, fontKey);
            double gx = x + (CellSize - ft.Width) * 0.5;
            double gy = y + (CellSize - ft.Height) * 0.5;
            dc.DrawText(ft, new Point(gx, gy));
        }

        int idx = 0;
        // 1) 顶边：左 → 右
        for (int c = 0; c < cols; c++, idx++)
            DrawCell(idx, 0, c * stepX, 0, true, c == 0 || c == cols - 1);

        // 2) 右边：上 → 下
        for (int r = 1; r <= sideRows; r++, idx++)
            DrawCell(idx, 1, w - CellSize, r * stepY, false, false);

        // 3) 底边：右 → 左
        for (int c = cols - 1; c >= 0; c--, idx++)
            DrawCell(idx, 2, c * stepX, h - CellSize, true, c == 0 || c == cols - 1);

        // 4) 左边：下 → 上
        for (int r = sideRows; r >= 1; r--, idx++)
            DrawCell(idx, 3, 0, r * stepY, false, false);
    }
}
