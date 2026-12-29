using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Animation;
using System.Windows.Threading;

public partial class EraWindow
{
    public enum TransitionKind
    {
        StandbyToNormal,
        NormalToStandby,
        NormalToOverride,
        OverrideToNormal,
        SimpleToDetailed,
        DetailedToSimple
    }

    sealed record BannerSpec(
        string BandBg,
        string AccentCol,
        string AccentDimCol,
        string TextCol,
        string SubTextCol,
        string CnLine1,
        string CnLine2,
        string EnLine1,
        string EnLine2,
        string TagText);

    DispatcherTimer? bannerHideTimer;
    int bannerToken;
    bool startupProbeDone;
    ConfigLockMode lastAnnouncedMode = ConfigLockMode.None;

    static BannerSpec SpecFor(TransitionKind kind) => kind switch
    {
        // 目标界面：正常态（绿）
        TransitionKind.StandbyToNormal => new(
            "#E605110A", "#6CE094", "#2B6A42", "#F0FFF4", "#8CE6AA",
            T("终端"), T("就绪"), "SYSTEM ONLINE", "NORMAL MODE", "MODE SHIFT ▸ NORMAL"),

        // 目标界面：未识别待启动态（灰）
        TransitionKind.NormalToStandby => new(
            "#E80D0F12", "#A4AAB6", "#4A4F5A", "#ECEFF4", "#A8B0BC",
            T("尚未"), T("识别"), "PLUGIN MISSING", "STANDBY LOCKED", "MODE SHIFT ▸ STANDBY"),

        // 目标界面：覆盖模式（红）
        TransitionKind.NormalToOverride => new(
            "#EA180404", "#FF5454", "#7C2020", "#FFF0F0", "#FF9292",
            T("紧急"), T("覆盖"), "EMERGENCY OVERRIDE", "DEFAULTS LOCKED", "MODE SHIFT ▸ OVERRIDE"),

        // 目标界面：未覆盖 / 正常态（绿）
        TransitionKind.OverrideToNormal => new(
            "#E605110A", "#6CE094", "#2B6A42", "#F0FFF4", "#8CE6AA",
            T("覆盖"), T("解除"), "OVERRIDE RELEASED", "NORMAL MODE", "MODE SHIFT ▸ NORMAL"),

        // 目标界面：详细界面（方案 2 · 东京晴夜柔亮蓝）
        TransitionKind.SimpleToDetailed => new(
            "#EA0D111C", "#7DCFFF", "#3B4C73", "#E6EEFF", "#CBA6F7",
            T("详细"), T("终端"), "TOKYO BREEZE · FULL PARAMS", "ALL KEYS READY", "VIEW SHIFT ▸ DETAILED"),

        // 目标界面：简单界面（正常绿）
        _ => new(
            "#E605110A", "#6CE094", "#2B6A42", "#F0FFF4", "#8CE6AA",
            T("简洁"), T("模式"), "SIMPLE VIEW", "QUICK CONTROLS", "VIEW SHIFT ▸ SIMPLE")
    };

    void ApplyBannerVisual(TransitionKind kind)
    {
        var s = SpecFor(kind);
        var accent = Ink(s.AccentCol);
        var dim = Ink(s.AccentDimCol);

        BannerBand.Background = Ink(s.BandBg);
        BannerTopEdge.Background = BannerBotEdge.Background = accent;
        BannerTopRule.Foreground = BannerBotRule.Foreground = dim;

        BannerEmblemOuter.Stroke = accent;
        BannerEmblemInner.Stroke = dim;
        BannerEmblemPattern.Stroke = accent;
        BannerEmblemCorner.Fill = accent;
        BannerEmblemNotch.Fill = dim;
        BannerEmblemBar.Fill = accent;
        BannerEmblemTop.Foreground = Ink(s.TextCol);
        BannerEmblemLineL.Stroke = BannerEmblemLineR.Stroke = dim;
        BannerEmblemDiamond.Fill = accent;
        BannerEmblemBottom.Foreground = Ink(s.SubTextCol);

        BannerBracketTL.Stroke = BannerBracketTR.Stroke =
            BannerBracketBL.Stroke = BannerBracketBR.Stroke = accent;

        BannerCn1.Text = BannerCn1Shadow.Text = s.CnLine1;
        BannerCn2.Text = BannerCn2Shadow.Text = s.CnLine2;
        BannerCn1.Foreground = BannerCn2.Foreground = Ink(s.TextCol);

        BannerEn1.Text = s.EnLine1;
        BannerEn2.Text = s.EnLine2;
        BannerEn1.Foreground = Ink(s.TextCol);
        BannerEn2.Foreground = Ink(s.SubTextCol);
        BannerTagText.Text = s.TagText;
        BannerTagText.Foreground = accent;
    }

    void StopTransitionBanner()
    {
        bannerToken++;
        bannerHideTimer?.Stop();
        bannerHideTimer = null;
        TransitionOverlay.BeginAnimation(OpacityProperty, null);
        BannerBandScale.BeginAnimation(ScaleTransform.ScaleYProperty, null);
        BannerMainSlide.BeginAnimation(TranslateTransform.XProperty, null);
        BannerEmblemSlide.BeginAnimation(TranslateTransform.XProperty, null);
        BannerDriftX.BeginAnimation(TranslateTransform.XProperty, null);
        TransitionOverlay.Opacity = 1;
        BannerBandScale.ScaleY = 1;
        BannerMainSlide.X = 0;
        BannerEmblemSlide.X = 0;
        BannerDriftX.X = 0;
        TransitionOverlay.Visibility = Visibility.Collapsed;
    }

    internal void PlayTransitionBanner(TransitionKind kind)
    {
        if (!Play(StageEffect.Transition)) return;
        StopTransitionBanner();
        ApplyBannerVisual(kind);

        int myToken = bannerToken;
        TransitionOverlay.Visibility = Visibility.Visible;

        // Phase 1 + Phase 4: 全宽横带利落张幕 → 停留 → 垂直合拢
        var scaleY = new DoubleAnimationUsingKeyFrames { Duration = TimeSpan.FromMilliseconds(1060) };
        scaleY.KeyFrames.Add(new DiscreteDoubleKeyFrame(0.05, KeyTime.FromTimeSpan(TimeSpan.Zero)));
        scaleY.KeyFrames.Add(new EasingDoubleKeyFrame(1.0, KeyTime.FromTimeSpan(TimeSpan.FromMilliseconds(130)),
            new CubicEase { EasingMode = EasingMode.EaseOut }));
        scaleY.KeyFrames.Add(new LinearDoubleKeyFrame(1.0, KeyTime.FromTimeSpan(TimeSpan.FromMilliseconds(880))));
        scaleY.KeyFrames.Add(new EasingDoubleKeyFrame(0.04, KeyTime.FromTimeSpan(TimeSpan.FromMilliseconds(1060)),
            new CubicEase { EasingMode = EasingMode.EaseIn }));
        BannerBandScale.BeginAnimation(ScaleTransform.ScaleYProperty, scaleY);

        var fade = new DoubleAnimationUsingKeyFrames { Duration = TimeSpan.FromMilliseconds(1060) };
        fade.KeyFrames.Add(new DiscreteDoubleKeyFrame(0.0, KeyTime.FromTimeSpan(TimeSpan.Zero)));
        fade.KeyFrames.Add(new LinearDoubleKeyFrame(1.0, KeyTime.FromTimeSpan(TimeSpan.FromMilliseconds(95))));
        fade.KeyFrames.Add(new LinearDoubleKeyFrame(1.0, KeyTime.FromTimeSpan(TimeSpan.FromMilliseconds(870))));
        fade.KeyFrames.Add(new LinearDoubleKeyFrame(0.0, KeyTime.FromTimeSpan(TimeSpan.FromMilliseconds(1060))));
        TransitionOverlay.BeginAnimation(OpacityProperty, fade);

        // Phase 2: 主标题块从左侧高速滑入急刹
        var mainSlide = new DoubleAnimation(-260, -10, TimeSpan.FromMilliseconds(330))
        {
            BeginTime = TimeSpan.FromMilliseconds(25),
            EasingFunction = new QuarticEase { EasingMode = EasingMode.EaseOut }
        };
        BannerMainSlide.BeginAnimation(TranslateTransform.XProperty, mainSlide);

        // 左侧战术纯字符徽标晚 70ms 同步冲入定格
        BannerEmblemSlide.X = -180;
        var emblemSlide = new DoubleAnimation(-180, -4, TimeSpan.FromMilliseconds(310))
        {
            BeginTime = TimeSpan.FromMilliseconds(90),
            EasingFunction = new QuarticEase { EasingMode = EasingMode.EaseOut }
        };
        BannerEmblemSlide.BeginAnimation(TranslateTransform.XProperty, emblemSlide);

        // Phase 3 + 4: 居中缓速右飘（经典明日方舟动势），尾段轻快右滑退场
        var drift = new DoubleAnimationUsingKeyFrames { Duration = TimeSpan.FromMilliseconds(1060) };
        drift.KeyFrames.Add(new DiscreteDoubleKeyFrame(0, KeyTime.FromTimeSpan(TimeSpan.Zero)));
        drift.KeyFrames.Add(new LinearDoubleKeyFrame(0, KeyTime.FromTimeSpan(TimeSpan.FromMilliseconds(340))));
        drift.KeyFrames.Add(new LinearDoubleKeyFrame(26, KeyTime.FromTimeSpan(TimeSpan.FromMilliseconds(880))));
        drift.KeyFrames.Add(new EasingDoubleKeyFrame(108, KeyTime.FromTimeSpan(TimeSpan.FromMilliseconds(1060)),
            new CubicEase { EasingMode = EasingMode.EaseIn }));
        BannerDriftX.BeginAnimation(TranslateTransform.XProperty, drift);

        bannerHideTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(1080) };
        bannerHideTimer.Tick += (_, _) => {
            if (myToken != bannerToken) return;
            StopTransitionBanner();
        };
        bannerHideTimer.Start();
    }

    internal void ShowBannerStaticForTest(TransitionKind kind)
    {
        StopTransitionBanner();
        ApplyBannerVisual(kind);
        TransitionOverlay.Visibility = Visibility.Visible;
    }

    void NotifyLockModeTransition()
    {
        var current = LockMode;
        if (!startupProbeDone)
        {
            lastAnnouncedMode = current;
            return;
        }
        if (current == lastAnnouncedMode) return;
        var prev = lastAnnouncedMode;
        lastAnnouncedMode = current;

        if (prev == ConfigLockMode.Standby && current == ConfigLockMode.None)
            PlayTransitionBanner(TransitionKind.StandbyToNormal);
        else if (current == ConfigLockMode.Standby)
            PlayTransitionBanner(TransitionKind.NormalToStandby);
        else if (current == ConfigLockMode.Override)
            PlayTransitionBanner(TransitionKind.NormalToOverride);
        else if (prev == ConfigLockMode.Override && current == ConfigLockMode.None)
            PlayTransitionBanner(TransitionKind.OverrideToNormal);
    }
}
