using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;

public partial class EraWindow
{
    // 新增项一律追加在末尾，保持既有 effects.json 的枚举序号向后兼容
    enum StageEffect { Scan, Boot, Breath, Signal, Rail, Banner, Cipher, Typing, Counter, Sweep, Toast, Shake, Reveal, Flash, Log, RedFrame, Transition }

    static (StageEffect Id, string Caption, string Hint)[] effects =>
    [
        (StageEffect.Scan, T("屏幕扫描线"), T("模拟终端屏幕上的细横线")),
        (StageEffect.Boot, T("启动自检"), T("下次打开时播放启动文字")),
        (StageEffect.Breath, T("就绪呼吸灯"), T("顶部绿色状态灯明暗变化")),
        (StageEffect.Signal, T("状态波形"), T("抓拍和覆盖时播放波形，关闭仍显示状态")),
        (StageEffect.Rail, T("警戒边框"), T("覆盖时外框红色呼吸")),
        (StageEffect.Banner, T("警戒跑马灯"), T("滚动显示覆盖提示")),
        (StageEffect.RedFrame, T("大红按钮滚动框"), T("确认窗内按钮与外圈反向流动框（进入红/解除绿与镜像变速），关闭保留静态框")),
        (StageEffect.Transition, T("模式切换横幅"), T("未识别、正常、覆盖或视图模式切换时播放全宽转场横幅")),
        (StageEffect.Cipher, T("字符解码"), T("标题和按钮从随机字符变成正文")),
        (StageEffect.Typing, T("逐字显示"), T("右侧焦点说明逐字出现")),
        (StageEffect.Counter, T("计数跳动"), T("模块数与改动数更新时跳动")),
        (StageEffect.Sweep, T("扫屏"), T("撤销、恢复默认、抓拍与切换覆盖时的扫描光带")),
        (StageEffect.Toast, T("数值浮字"), T("在操作行附近浮现改动")),
        (StageEffect.Shake, T("错误抖动"), T("输入错误或操作被拦截时抖动")),
        (StageEffect.Reveal, T("逐行入场"), T("翻页和打开改动列表时依次显示")),
        (StageEffect.Flash, T("联动闪光"), T("受开关影响的项目短暂亮起")),
        (StageEffect.Log, T("记录高亮"), T("新记录标签闪光与箭头"))
    ];

    readonly HashSet<StageEffect> mutedEffects = [];
    record EffectPreferences(TheaterPreset Mode, StageEffect[] Muted);

    bool EnabledFor(StageEffect effect) => theater switch
    {
        TheaterPreset.Full => true,
        TheaterPreset.Calm => effect is not (StageEffect.Scan or StageEffect.Boot),
        TheaterPreset.Custom => !mutedEffects.Contains(effect),
        _ => false
    };
    bool allowTheaterInTest;
    bool Play(StageEffect effect) => (host.EnableTheaterByDefault || allowTheaterInTest) && !theaterDisposed && EnabledFor(effect);
    static string ModeName(TheaterPreset mode) => mode switch
    {
        TheaterPreset.Full => T("全开"), TheaterPreset.Calm => T("克制"),
        TheaterPreset.Custom => T("自定义"), _ => T("关")
    };

    void LoadEffects()
    {
        if (!host.EnablePreferencePersistence) return;
        try
        {
            if (host.ResolvePreferenceToRead(UserDataStore.EffectsFile, includeLegacy: true) is not string path) return;
            using var stream = FileAccessBoundary.OpenReadShared(path);
            var prefs = JsonSerializer.Deserialize<EffectPreferences>(stream);
            if (prefs?.Muted == null || !Enum.IsDefined(prefs.Mode)) return;
            theater = prefs.Mode;
            mutedEffects.UnionWith(prefs.Muted);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException)
        {
            TheaterBtn.ToolTip = T("读取演出偏好失败，已使用默认模式。");
        }
    }

    void SetEffects(TheaterPreset mode)
    {
        theater = mode;
        ApplyTheaterPreset();
        if (navIndex == EffectsNavIndex && lastView == null) RenderEffects();
        ShowCmdEcho(T("[演出] {0}", ModeName(mode)), CGold);
        if (!host.EnablePreferencePersistence) return;
        try
        {
            host.SaveNamedPreference(UserDataStore.EffectsFile,
                JsonSerializer.SerializeToUtf8Bytes(new EffectPreferences(theater, [.. mutedEffects])));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            ShowCmdEcho(T("演出设置仅本次生效 · ") + ex.Message, COrange);
        }
    }

    void OpenEffects()
    {
        navIndex = EffectsNavIndex;
        ClearCommonFilters();
        ListScroll.ScrollToTop();
        ClearCmd();
    }

    void RenderEffects()
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool geek = DetailGeekTheme;
        string cardBgCol = sb ? "#14161A" : ov ? "#1E0808" : geek ? "#131929" : "#0B0B0B";
        string cardHoverCol = sb ? "#1D2028" : ov ? "#2B0C0C" : geek ? "#1B253E" : "#181610";
        string cardBdCol = sb ? "#343840" : ov ? "#521A1A" : geek ? "#232F4C" : "#222222";
        string secCol = sb ? "#9CA2AC" : ov ? "#F08888" : geek ? "#7AA2F7" : "#BBBBBB";
        string ruleCol = sb ? "#3E424A" : ov ? "#5C1C1C" : geek ? "#27324F" : "#3A3A3A";
        string capCol = sb ? "#C4C8D0" : ov ? "#ECD0D0" : geek ? "#DCE6FF" : CText;
        string hintCol = sb ? "#8A909A" : ov ? "#B88888" : geek ? "#8FA0CC" : "#A6A6A6";
        string onFg = sb ? "#98D8B0" : ov ? "#9CE0B0" : geek ? "#73E2B8" : CGreen;
        string offFg = sb ? "#7A808A" : ov ? "#B07878" : geek ? "#FAB387" : "#999999";
        string onBg = sb ? "#182820" : ov ? "#162A1E" : geek ? "#122B29" : "#102216";
        string offBg = sb ? "#1C1F26" : ov ? "#2A1010" : geek ? "#261B26" : "#1A1A1A";

        StageContent.Children.Clear();
        SetInfo(T("[111] 演出设置"), T("本机界面偏好 · 自动保存"),
            T("点任意开关会自动切到「自定义」并保存本机偏好；切换其他预设后，再选「自定义」可找回上次组合。关闭演出不会影响必要的状态提示。"));

        var presetDock = new WrapPanel { VerticalAlignment = VerticalAlignment.Center };
        var presetLbl = Txt(T("■ 演出预设："), sb ? "#D4D8E0" : ov ? CGold : geek ? "#7DCFFF" : CGold, 13, true);
        presetLbl.Margin = new Thickness(0, 0, 8, 0);
        presetDock.Children.Add(presetLbl);
        foreach (var mode in Enum.GetValues<TheaterPreset>())
        {
            string modeDesc = mode switch
            {
                TheaterPreset.Full => T("开启全部文字演出、状态波形与操作反馈动画。"),
                TheaterPreset.Calm => T("保留操作反馈与状态提示，关闭屏幕扫描线与启动自检。"),
                TheaterPreset.Off => T("关闭全部动画与装饰性演出，仅保留静态文字与状态提示。"),
                _ => T("沿用你逐项勾选保存的个人演出组合。")
            };
            bool active = theater == mode;
            var button = MakeBtn($"[{ModeName(mode)}]",
                geek ? (active ? "#FAD975" : "#C4D0F2") : capCol,
                () => SetEffects(mode),
                pad: new Thickness(8, 3, 8, 3),
                hoverInfoTitle: T("演出预设 · {0}", ModeName(mode)),
                hoverMeta: T("本机界面偏好 · 即时生效"),
                hoverBody: modeDesc);
            button.Margin = new Thickness(0, 1, 6, 1);
            if (geek && active)
            {
                button.Style = (Style)Resources["DetailSwitchBtn"];
                button.Background = Ink("#1B2945");
                System.Windows.Automation.AutomationProperties.SetItemStatus(button, "已选");
            }
            else
            {
                MarkChoice(button, active);
            }
            presetDock.Children.Add(button);
        }
        StageContent.Children.Add(new Border
        {
            Background = Ink(cardBgCol),
            BorderBrush = Ink(cardBdCol),
            BorderThickness = new Thickness(1),
            Padding = new Thickness(10, 6, 10, 6),
            Margin = new Thickness(2, 4, 2, 8),
            Child = presetDock
        });

        foreach (var (id, caption, hint) in effects)
        {
            if (id is StageEffect.Scan or StageEffect.Cipher or StageEffect.Sweep)
                StageContent.Children.Add(SectionBar(id == StageEffect.Scan ? T("屏幕与状态") :
                    id == StageEffect.Cipher ? T("文字与数字") : T("操作反馈"), secCol, 6, ruleCol));
            var row = new DockPanel();
            var label = Txt(caption, capCol, 13.5, true);
            label.Width = 128;
            row.Children.Add(label);
            bool on = EnabledFor(id);
            string itemBody = T("{0}\n当前：{1}  │  生效：即时生效（保存在本机，不写入游戏 INI）", hint, (on ? "开启" : "关闭"));
            var toggle = MakeBtn(on ? T("[开]") : T("[关]"), on ? onFg : offFg, () => {
                if (theater != TheaterPreset.Custom)
                {
                    mutedEffects.Clear();
                    foreach (var item in effects)
                        if (!EnabledFor(item.Id)) mutedEffects.Add(item.Id);
                }
                if (on) mutedEffects.Add(id); else mutedEffects.Remove(id);
                SetEffects(TheaterPreset.Custom);
                RowButtons(StageContent).First(b => Equals(b.Tag, id)).Focus();
            }, on ? onBg : offBg, new Thickness(8, 2, 8, 2),
                hoverInfoTitle: T("演出项 · {0}", caption), hoverMeta: T("本机界面偏好 · 自动保存"), hoverBody: itemBody);
            toggle.Tag = id;
            toggle.Width = 58;
            toggle.HorizontalContentAlignment = HorizontalAlignment.Center;
            toggle.Margin = new Thickness(0, 0, 10, 0);
            System.Windows.Automation.AutomationProperties.SetName(toggle, caption);
            row.Children.Add(toggle);
            row.Children.Add(Txt(hint, hintCol, 12.5, wrap: true));

            var restBg = Ink(cardBgCol);
            var hoverBg = Ink(cardHoverCol);
            var card = new Border
            {
                Background = restBg,
                BorderBrush = Ink(cardBdCol),
                BorderThickness = new Thickness(0, 0, 0, 1),
                Padding = new Thickness(8, 4, 8, 4),
                Margin = new Thickness(2, 1, 2, 1),
                Child = row
            };
            card.MouseEnter += (_, _) => {
                card.Background = hoverBg;
                SetInfo(T("演出项 · {0}", caption), T("本机界面偏好 · 自动保存"), itemBody);
            };
            card.MouseLeave += (_, _) => card.Background = restBg;
            StageContent.Children.Add(card);
        }
    }
}
