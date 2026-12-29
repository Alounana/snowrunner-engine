using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

public partial class EraWindow
{
    static FontFamily PreferredWindowFontFamily() =>
        L10n.IsChinese
            ? new FontFamily("Sarasa Mono SC, 等距更纱黑体 SC, SimHei, Consolas, NSimSun")
            : new FontFamily("Cascadia Mono, Consolas, Segoe UI, Sarasa Mono SC, SimHei");

    void InitLanguageControls()
    {
        ApplyLanguageFont();
        LanguageSwitch.Click += (_, _) =>
        {
            if (settingsBusy || ActiveScope != null) return;
            DismissInlineEditor(commit: true, refresh: false);
            L10n.TogglePrimaryLanguage(persist: true);
        };
        LanguageAutoBtn.Click += (_, _) => { if (!settingsBusy) L10n.SetPreference(L10n.AutoCode, persist: true); };
        LanguageZhBtn.Click += (_, _) => { if (!settingsBusy) L10n.SetPreference(L10n.ZhCode, persist: true); };
        LanguageEnBtn.Click += (_, _) => { if (!settingsBusy) L10n.SetPreference(L10n.EnCode, persist: true); };
        ReloadLangPacksBtn.Click += (_, _) =>
        {
            if (settingsBusy) return;
            L10n.ReloadExternalPacks();
            SyncLanguageButtons();
            int ext = L10n.AvailableLanguages.Count(x => x.IsExternal);
            string msg = ext > 0
                ? T("已扫描外部语言包：共发现 {0} 个扩展语言。", ext)
                : T("未发现外部语言包。可将 *.json 放入程序同目录或用户数据目录的 lang 文件夹后重试。");
            Report(T("外部语言包扫描"), msg);
            SetSettingsFlavor(msg, ext > 0 ? CGreen : CBlue);
        };
        RewriteIniLangBtn.Click += (_, _) => RunSettings(PreviewRewriteIniCommentsAsync);

        L10n.LanguageChanged += OnLanguageChanged;
        Closed += (_, _) => L10n.LanguageChanged -= OnLanguageChanged;
        SyncLanguageButtons();
    }

    void OnLanguageChanged()
    {
        if (stopped) return;
        if (!Dispatcher.CheckAccess())
        {
            Dispatcher.BeginInvoke(ApplyLanguageRefresh);
            return;
        }
        ApplyLanguageRefresh();
    }

    void ApplyLanguageFont()
    {
        var preferred = PreferredWindowFontFamily();
        if (!string.Equals(FontFamily?.Source, preferred.Source, StringComparison.Ordinal))
            FontFamily = preferred;
        FontInfo.Text = T("◆ 字体: {0}", DetectActiveFont());
    }

    void SyncLanguageButtons()
    {
        string langTag = L10n.IsChinese ? "中文"
            : string.Equals(L10n.CurrentLanguage, L10n.EnCode, StringComparison.OrdinalIgnoreCase) ? "EN"
            : L10n.CurrentLanguage.ToUpperInvariant();
        LanguageSwitch.Content = T("[语言:{0}]", langTag);
        LanguageSwitch.ToolTip = T("当前界面语言：{0}（点击快速切换中文 / English；可在设置终端选择跟随系统或外部语言包）",
            L10n.DisplayNameFor(L10n.CurrentLanguage));

        string pref = L10n.Preference;
        MarkChoice(LanguageAutoBtn, string.Equals(pref, L10n.AutoCode, StringComparison.OrdinalIgnoreCase));
        MarkChoice(LanguageZhBtn, string.Equals(pref, L10n.ZhCode, StringComparison.OrdinalIgnoreCase));
        MarkChoice(LanguageEnBtn, string.Equals(pref, L10n.EnCode, StringComparison.OrdinalIgnoreCase));

        ExternalLangChoices.Children.Clear();
        var externals = L10n.AvailableLanguages.Where(x => x.IsExternal).ToArray();
        ExternalLangChoices.Visibility = externals.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
        foreach (var opt in externals)
        {
            var btn = MakeBtn($"[{opt.DisplayName}]", CText, () =>
            {
                if (!settingsBusy) L10n.SetPreference(opt.Code, persist: true);
            }, pad: new Thickness(5, 3, 5, 3));
            btn.Margin = new Thickness(0, 1, 6, 1);
            btn.ToolTip = T("外部语言包：{0}（INI 默认模板：{1}）", opt.Code, opt.IniLang.ToUpperInvariant());
            MarkChoice(btn, string.Equals(pref, opt.Code, StringComparison.OrdinalIgnoreCase));
            ExternalLangChoices.Children.Add(btn);
        }
    }

    void ApplyLanguageRefresh()
    {
        if (stopped) return;
        ApplyLanguageFont();
        SyncLanguageButtons();
        FitColumns();
        fieldSearchDocs.Clear();
        lastView = null;
        lastModeBadge = "";
        RescueSwitch.Content = StandardRescue.Entry;
        ViewModeSwitch.Content = detailed ? T("[视图:详细]") : T("[视图:简洁]");
        if (!session.Reading.Running && !session.Reading.Alert && Is(session.Reading.Game, "等待检测"))
            session.Reading = new PluginTools.Observation(T("等待检测"), T("待确认"), "");
        if (string.IsNullOrEmpty(session.CaptureStatus) ||
            session.CaptureStatus.Contains("Ctrl+F9"))
            session.CaptureStatus = WorkspaceSession.DefaultCaptureStatus;
        SyncSource();
        ApplyTheme();
        ApplyTheaterPreset();
        UpdateRescueLine();
        RebuildRescueLinks();
        UpdateHeaderAndNav(lastNavWasSearching);
        SyncSettingsChrome();
        SyncSettingsLastSavedBar();
        if (pendingSave == null && BackupScroll.Visibility != Visibility.Visible && Diagnosis.Visibility != Visibility.Visible)
            ShowSettingsHelp();
        if (Monitoring)
        {
            drawMonitor?.Invoke();
        }
        else if (!SettingsPanel.IsVisible)
        {
            Refresh();
        }
        if (TerminalNavOverlay.IsVisible) RenderTerminalNav();
        if (RedOverlay.IsVisible) RefreshRescue();
        LogOp(T("语言"), T("界面语言已切换为 {0}", L10n.DisplayNameFor(L10n.CurrentLanguage)), CBlue);
    }

    async Task PreviewRewriteIniCommentsAsync()
    {
        var activeCopy = copy;
        if (await GetTargetRootAsync() is not string bin) return;
        string targetLang = L10n.EffectiveIniLanguage;
        string langLabel = string.Equals(targetLang, L10n.ZhCode, StringComparison.OrdinalIgnoreCase)
            ? T("中文") : "English";

        if (!await AllowDiscardAsync()) return;
        StartSettingsBusyVisual(T("正在生成 {0} INI 注释转换预览…", langLabel));
        Report(T("正在比对现有 INI 与 {0} 注释模板…", langLabel), bin);
        var plan = await Task.Run(() => SavePlan.CreateCommentLanguageRewrite(draft, targetLang));
        StopSettingsBusyVisual();

        if (plan.Files.Length == 0)
        {
            Report(T("无需转换 · 现有 INI 注释已是目标语言"),
                T("当前目标目录中的 INI 文件已与 {0} 注释模板一致（或尚未生成配置文件）。", langLabel));
            ShowSettingsDecor(SettingsDecorKind.ImportSame, lockBanner: true);
            SetSettingsFlavor(T("现有 INI 注释已与 {0} 模板一致，无需写入", langLabel), CGreen);
            return;
        }

        string note = activeCopy != null
            ? T("◇ 目标为独立副本，写入仅影响当前副本，不影响真实游戏。\n\n")
            : "";
        if (OverrideLocked)
            note = T("▲ 当前处于 [666] 救援模式：个人 INI 改动将于解除救援后生效。\n\n") + note;

        string summaryText = T("以下 {0} 份 INI 将切换为 {1} 注释模板，所有个人参数值与自定义项均原样保留（写入前自动备份原文件）：\n\n{2}",
            plan.Files.Length, langLabel,
            string.Join("\n", plan.Files.Select(f => $"  • {f.Target}  ({f.Before.Length} B → {f.After.Length} B)")));

        pendingSave = plan;
        importSummary = T("将 {0} 份 INI 的注释切换为 {1}（完整保留全部个人参数）。", plan.Files.Length, langLabel);
        pendingSaveIsCommentRewrite = true;
        ApplyImport.Content = EditingCopy
            ? T("▪▫■ [备份并转换副本 INI 注释] ■▫▪")
            : T("▪▫■ [备份并转换游戏 INI 注释] ■▫▪");
        ApplyImport.Visibility = Visibility.Visible;
        Report(T("INI 注释语言转换预览 · 尚未写入"), note + summaryText);
        ShowSettingsDecor(SettingsDecorKind.ImportPreview,
            T("待转换 {0} 份 INI 为 {1} 注释；全部个人参数原样保留，确认后点底栏按钮执行。", plan.Files.Length, langLabel),
            lockBanner: true);
        SetSettingsFlavor(T("转换预览就绪：{0} 份 INI → {1} 注释（尚未写入磁盘）", plan.Files.Length, langLabel), CGold);
    }
}
