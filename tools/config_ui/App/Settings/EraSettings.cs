using System.IO;
using System.Diagnostics;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Win32;

public partial class EraWindow
{
    bool settingsBusy => coordinator.IsWriteActive(WriteOperationKind.SettingsMaintenance);
    string? gameBin { get => session.GameBin; set => session.GameBin = value; }
    SavePlan? pendingSave;
    string? importSummary;
    bool pendingSaveIsCommentRewrite;

    static string SettingsHelpText => T("""
        游戏配置栏顶部点「简洁版」按组调节，点「详细版」逐项编辑。切换后仍留在设置终端，按 Esc 返回查看。保留草稿和撤销记录，自动记住选择。
        自动识别游戏目录，可点右上角「选择目录」更改。安装、卸载、修复或停用插件前请退出游戏；保存、导入或恢复配置支持游戏运行中当场热重载生效。按 [903] 保存修改，自动备份保留最近 5 次。
        「打开配置副本」选择保留插件相对路径、不含游戏程序的独立目录。配置保存、导入/导出/备份/恢复、环境诊断、前端预览、监测视图与 [666] 救援演练均可继续使用，结果仅写入副本，不影响真实游戏；安装/修复/卸载/停用需点「选择目录」切回真实游戏。
        右侧选项只切换模式，选好后点击左侧操作按钮执行。

        ━━ ◈ 插件整备 ━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━

          [安装插件/更新插件] 自动查找本地包或手动选包。首装再选加载入口。
          [一键修复]        补回缺失程序和配置。手动模式可指定后备包。
          [卸载/恢复]        核对待移除文件，保留备份、个人配置和其他插件。
          [停用/恢复引擎]    临时移出或恢复插件引擎，保留入口与个人数据。
          [下载插件]        用浏览器打开 GitHub Releases 页面。
          [环境诊断]        查看引擎、INI 来源及可能冲突的加载器，可导出诊断 TXT。
          [打开插件目录]    查看登记位置与运行状态。
          [遇到问题]        保留现场，按症状选择下一步。

        ━━ ◇ 游戏配置 INI ━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━

          [导入配置]        可选一份或多份 INI，也可选整个目录。预览并确认后，只备份和写入有改动的文件。
          [导出配置]        选择全部或单个 INI，按原字节复制到自选位置。
          [备份配置]        选择全部或单个 INI，保存至 SR_Plugin\Backups\INI。
          [恢复备份]        按时间查看备份，点「全部」或单个 INI 预览。确认后先备份再恢复。

        ━━ ✦ 日志与反馈 ━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━

          [打包日志]        自动保存 ZIP 到 Feedback，或手动选择位置。可能包含路径、配置和联机信息。
          [发送日志]        只打开 GitHub Issues 页面，不上传任何本地文件。

        ┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄┄
        提示：点底栏「预览前端」可在未装插件时临时查看完整界面；按 Esc 返回配置终端。
        """);

    void BindMode(Button action, Button first, Button second, Func<bool, Task> execute, string? automatic = null, Action<bool>? changed = null, bool readOnly = false)
    {
        bool primary = true;
        void Select(bool value)
        {
            primary = value;
            MarkChoice(first, primary);
            MarkChoice(second, !primary);
            changed?.Invoke(primary);
        }
        Select(true);
        first.Click += (_, _) => Select(true);
        second.Click += (_, _) => Select(false);
        action.Click += (_, _) => {
            if (readOnly) RunSettingsRead(() => execute(primary), primary ? automatic : null);
            else RunSettings(() => execute(primary), primary ? automatic : null);
        };
    }

    void BindScope(Button action, Button all, Button one, WrapPanel choices, bool backup)
    {
        string? selected = null;
        foreach (string file in Catalog.Load().Files.Values.Select(s => s.Name).OrderBy(n => n))
        {
            selected ??= file;
            var button = MakeBtn($"[{Path.GetFileNameWithoutExtension(file).Replace("SR_", "")}]", CText, () => {
                selected = file;
                foreach (Button item in choices.Children) MarkChoice(item, Equals(item.Tag, file));
            }, pad: new Thickness(4, 3, 4, 3));
            button.ToolTip = button.Tag = file;
            button.Margin = new Thickness(0, 1, 6, 1);
            MarkChoice(button, selected == file);
            choices.Children.Add(button);
        }
        BindMode(action, all, one, multiple => ExportConfigFiles(backup, multiple ? null : selected),
            changed: multiple => choices.Visibility = multiple ? Visibility.Collapsed : Visibility.Visible,
            readOnly: !backup);
    }

    void ShowSettingsHelp()
    {
        if (settingsBusy) return;
        Report(T("操作说明"), SettingsHelpText);
        ShowSettingsDecor(SettingsDecorKind.Welcome, lockBanner: false);
        var (flavorText, flavorCol) = DefaultSettingsFlavor();
        SetSettingsFlavor(flavorText, flavorCol);
    }

    void InitSettings()
    {
        var doubleRail = string.Join("\n", Enumerable.Repeat("║", 90));
        var singleRail = string.Join("\n", Enumerable.Repeat("│", 90));
        SettingsRailL.Text = SettingsRailR.Text = doubleRail;
        SettingsRailMid.Text = singleRail;

        InitViewMode();
        InitDiagnosis();
        SettingsSwitch.Click += (_, _) => ToggleSettings();
        SettingsFrontendPreviewBtn.Click += (_, _) => ToggleFrontendPreview();
        SettingsHelpBtn.Click += (_, _) => ShowSettingsHelp();
        CopySettingsReportBtn.Click += (_, _) => CopySettingsReport();
        CopyLastSavedPathBtn.Click += (_, _) => CopyLastSavedPath();
        OpenLastSavedDirBtn.Click += (_, _) => OpenLastSavedLocation();
        SyncSettingsFrontendPreviewButton();
        SettingsReport.Text = SettingsHelpText;
        ShowSettingsDecor(SettingsDecorKind.Welcome, lockBanner: false);

        CopyBackups.Click += (_, _) => RunSettingsRead(ListCopyBackups);
        ChooseCopy.Click += (_, _) => RunSettings(ChooseCopyAsync);
        ChooseBin.Click += (_, _) => RunSettings(() => SelectGameAsync());
        BindMode(InstallPlugin, InstallPluginAuto, InstallPluginManual, InstallRelease, "安装插件", automatic=>repairAutomatic=automatic);
        RepairPlugin.Click += (_, _) => RunSettings(RepairRelease);
        RepairPlugin.ToolTip = T("仅补缺失文件，优先使用本地恢复包，自动使用发行终端，手动选择本地后备包");
        RemovePlugin.Click += (_, _) => RunSettings(()=>RemoveRelease());
        TogglePlugin.Click += (_, _) => RunSettings(()=>RemoveRelease(true));
        BindMode(PackLogs, PackLogsAuto, PackLogsManual, PackageLogs, T("打包日志"), readOnly: true);
        BindScope(ExportConfig, ExportConfigAll, ExportConfigOne, ExportConfigChoices, false);
        BindScope(BackupConfig, BackupConfigAll, BackupConfigOne, BackupConfigChoices, true);
        RestoreConfig.Click += (_, _) => RunSettingsRead(ShowBackups);
        BackToBackups.Click += (_, _) => RunSettingsRead(ShowBackups);
        BindMode(ImportConfig, ImportConfigFiles, ImportConfigFolder, PreviewConfig, readOnly: true);
        ApplyImport.Click += (_, _) => RunSettings(CommitConfig);
        OpenPlugin.Click += (_, _) => RunSettingsRead(async () => {
            var activeCopy = copy;
            if (await GetTargetRootAsync() is not string bin) return;
            var paths = await Task.Run(() => PluginTools.ResolveLayout(bin, activeCopy));
            Report(activeCopy != null ? T("独立副本插件目录（不影响真实游戏）") : T("插件目录"), paths.Summary);
            Process.Start(new ProcessStartInfo(Path.Combine(bin, paths.Data)) { UseShellExecute = true })?.Dispose();
        });
        ProblemHelp.Click += (_, _) => RunSettingsRead(ProblemGuide);
        CheckPlugins.Click += (_, _) => RunSettingsRead(async () => {
            var activeCopy = copy;
            if (await GetTargetRootAsync() is not string bin) return;
            StartSettingsBusyVisual(activeCopy != null ? T("正在扫描独立副本布局与 INI 状态…") : T("正在扫描 Bin、plugins、scripts 与 mods 兼容性…"));
            Report(activeCopy != null ? T("正在检查独立副本…") : T("正在检查插件…"), bin);
            var snapshot = await Task.Run(() => PluginTools.InspectAndRecord(bin, activeCopy));
            string result = snapshot.Detail;
            StopSettingsBusyVisual();
            ShowDiagnosis(snapshot);
            bool hasNotice = result.Contains(T("冲突 ·")) || result.Contains(T("安装受阻 ·")) ||
                result.Contains(T("需核对 ·")) || result.Contains(T("未验证 ·"));
            ShowSettingsDecor(hasNotice ? SettingsDecorKind.CompatWarn : SettingsDecorKind.CompatClean, lockBanner: true);
            string scopeTag = activeCopy != null ? T("（独立副本 · 不关联真实游戏）") : "";
            ScrambleTo(SettingsStatus, (hasNotice ? T("兼容性检查 · 发现需核对项") : T("文件检查 · 未发现明显冲突")) + scopeTag, 520);
            ShowRowToast(CheckPlugins, hasNotice ? T("▲ 请核对报告") : T("◢ 文件已查"), hasNotice ? COrange : "#78D8D8");
            SetSettingsFlavor((hasNotice ? T("兼容性扫描完成 · 有待核对项，请看右侧报告") : T("兼容性扫描完成 · 未发现重复模块或明显冲突")) + scopeTag,
                hasNotice ? COrange : "#78D8D8");
        });
        DownloadPlugin.Click += (_, _) => OpenProject(PluginTools.Releases, isDownload: true);
        SendLogs.Click += (_, _) => OpenProject(PluginTools.Issues, isDownload: false);

        BindSettingsHover(ChooseBin, SettingsDecorKind.HoverBin, T("指定包含 SnowRunner.exe 的游戏 Sources\\Bin 目录"));
        BindSettingsHover(InstallPlugin, SettingsDecorKind.HoverInstall, T("安装或更新插件 · 仅使用本地发行包，未知宿主先核对加载位置"));
        BindSettingsHover(InstallPluginAuto, SettingsDecorKind.HoverInstall, T("安装模式：自动查找工具旁发行包（选好后点左侧主按钮）"));
        BindSettingsHover(InstallPluginManual, SettingsDecorKind.HoverInstall, T("安装模式：手动选择已解压的发行包目录（选好后点左侧主按钮）"));
        BindSettingsHover(RemovePlugin, SettingsDecorKind.HoverRemove, T("卸载预演 · 只读核对移出项与保留项，确认后执行或恢复卸载"));
        BindSettingsHover(DownloadPlugin, SettingsDecorKind.HoverDownload, T("下载插件 · 使用默认浏览器打开项目 GitHub Releases 页面"));
        BindSettingsHover(CheckPlugins, SettingsDecorKind.HoverCheck, T("兼容性检查 · 只读扫描重复模块与代理加载器"));
        BindSettingsHover(SimpleViewBtn, SettingsDecorKind.Welcome, T("简洁版 · 按功能组快速调节，保留草稿，按 Esc 返回配置终端查看"));
        BindSettingsHover(DetailedViewBtn, SettingsDecorKind.Welcome, T("详细版 · 高密度逐项查看和编辑完整参数，保留草稿，按 Esc 返回配置终端查看"));
        BindSettingsHover(ImportConfig, SettingsDecorKind.HoverImport, T("导入配置 · 预览差异后先备份再合流兼容值，保留原有注释"));
        BindSettingsHover(ImportConfigFiles, SettingsDecorKind.HoverImport, T("导入范围：按文件单选或 Ctrl 多选标准插件 INI"));
        BindSettingsHover(ImportConfigFolder, SettingsDecorKind.HoverImport, T("导入范围：从整个文件夹读取已有的插件 INI"));
        BindSettingsHover(ExportConfig, SettingsDecorKind.HoverExport, T("导出配置 · 按原字节无损复制当前游戏 INI 到自选目录"));
        BindSettingsHover(ExportConfigAll, SettingsDecorKind.HoverExport, T("导出范围：同时导出全部现有插件 INI"));
        BindSettingsHover(ExportConfigOne, SettingsDecorKind.HoverExport, T("导出范围：仅导出选中的单个模块 INI"));
        BindSettingsHover(BackupConfig, SettingsDecorKind.HoverBackup, T("备份配置 · 将游戏 INI 原字节留存到 SR_Plugin\\Backups\\INI"));
        BindSettingsHover(BackupConfigAll, SettingsDecorKind.HoverBackup, T("备份范围：同时备份全部现有插件 INI"));
        BindSettingsHover(BackupConfigOne, SettingsDecorKind.HoverBackup, T("备份范围：仅备份选中的单个模块 INI"));
        BindSettingsHover(RestoreConfig, SettingsDecorKind.HoverRestore, T("恢复备份 · 自动保留最近 5 次，手动备份不轮换，支持整组或单份恢复"));
        BindSettingsHover(PackLogs, SettingsDecorKind.HoverPackLogs, T("打包日志 · 本地生成诊断 ZIP，绝不自动上传"));
        BindSettingsHover(PackLogsAuto, SettingsDecorKind.HoverPackLogs, T("打包位置：自动保存到插件 Feedback 目录（选好后点左侧「打包日志」）"));
        BindSettingsHover(PackLogsManual, SettingsDecorKind.HoverPackLogs, T("打包位置：手动选择 ZIP 输出目录（选好后点左侧「打包日志」）"));
        BindSettingsHover(SendLogs, SettingsDecorKind.HoverSendLogs, T("发送日志 · 仅打开 GitHub Issues 页面，不自动上传文件"));
    }

    void SyncSettingsFrontendPreviewButton()
    {
        bool tokyo = DetailTokyoFrame;
        if (!pluginDetected)
        {
            SettingsFrontendPreviewBtn.Content = previewUnlock ? T("⟨○ 恢复未识别态⟩") : T("⟨▸ 预览前端⟩");
            SettingsFrontendPreviewBtn.Foreground = Ink(previewUnlock ? (OverrideLocked ? "#D89898" : "#B0B6C0") : "#FFE66D");
            SettingsFrontendPreviewBtn.ToolTip = previewUnlock
                ? T("关闭临时预览，回到未识别到插件的灰色待启动锁定态")
                : T("未安装插件时临时解锁配置终端，方便直接查看完整前端样式与交互（不写盘）");
        }
        else
        {
            SettingsFrontendPreviewBtn.Content = previewStandby ? T("⟨▸ 恢复正常态⟩") : T("⟨○ 预览未识别态⟩");
            SettingsFrontendPreviewBtn.Foreground = Ink(previewStandby ? "#88DC98" : (OverrideLocked ? "#C88888" : (tokyo ? "#8FA0CC" : "#9CA2AC")));
            SettingsFrontendPreviewBtn.ToolTip = previewStandby
                ? T("退出未识别待启动预览，回到正常的配置终端样式")
                : T("本机已识别插件：临时切入「未识别 · 待启动」灰色锁定态查看样式");
        }
    }

    void ToggleFrontendPreview()
    {
        if (settingsBusy) return;
        if (!pluginDetected)
        {
            previewUnlock = !previewUnlock;
            SyncSettingsFrontendPreviewButton();
            LogOp(previewUnlock ? T("预览") : T("待启动"),
                previewUnlock ? T("已开启前端预览（未装插件 · 仅展示样式与内存草稿）") : T("已退出前端预览，恢复灰色未识别锁定态"),
                previewUnlock ? "#78CECE" : "#9CA2AC");
        }
        else
        {
            previewStandby = !previewStandby;
            SyncSettingsFrontendPreviewButton();
            LogOp(previewStandby ? T("预览") : T("恢复"),
                previewStandby ? T("已切入未识别待启动灰色锁定态预览") : T("已恢复正常已识别态"),
                previewStandby ? "#9CA2AC" : CGreen);
        }
        ApplyTheme();
        NotifyLockModeTransition();
    }

    void ToggleSettings()
    {
        CloseTerminalNav();
        if (settingsBusy || ActiveScope != null) return;
        DismissInlineEditor(commit: true, refresh: false);
        if (Monitoring) SetMonitorPage(false);
        bool show = SettingsPanel.Visibility != Visibility.Visible;
        SettingsPanel.Visibility = SettingsFooterBar.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
        ConfigPanel.Visibility = FooterBar.Visibility = show ? Visibility.Collapsed : Visibility.Visible;
        TrackPlace();
        TerminalTitle.Text = show ? T("SNOWRUNNER 设置终端") : (EditingCopy ? T("SNOWRUNNER 配置副本") : T("SNOWRUNNER 配置终端"));
        SyncSource();
        ApplyTheme();
        SyncSettingsFrontendPreviewButton();
        if (show)
        {
            SyncSettingsChrome();
            SyncSettingsLastSavedBar();
            if (!settingsDecorLocked ||
                (!settingsBusy && currentSettingsDecor == SettingsDecorKind.Busy) ||
                (currentSettingsDecor == SettingsDecorKind.OverrideBlocked && !OverrideLocked))
            {
                ShowSettingsDecor(SettingsDecorKind.Welcome, lockBanner: false);
                var (flavorText, flavorCol) = DefaultSettingsFlavor();
                SetSettingsFlavor(flavorText, flavorCol);
            }
            suppressSettingsHover = true;
            ChooseBin.Focus();
            suppressSettingsHover = false;
            if (gameBin == null && !EditingCopy && host.EnableLiveDiskWorkflow && !settingsDecorLocked)
                RunSettingsRead(DetectGame, "游戏目录");
        }
        else
        {
            coordinator.InvalidateReadDomain(ReadDomain.Settings);
            StopSettingsBusyVisual(resetBusyDecor: true);
            Refresh();
            CmdInput.Focus();
        }
    }

    void CopySettingsReport()
    {
        string text = SettingsReport.Text;
        if (string.IsNullOrEmpty(text)) return;
        try
        {
            Clipboard.SetText(text);
            ShowRowToast(CopySettingsReportBtn, T("✦ 已复制报告"), DetailTokyoFrame ? "#73E2B8" : CGreen);
            SetSettingsFlavor(T("已复制右侧报告内容到剪贴板"), DetailTokyoFrame ? "#73E2B8" : CGreen);
        }
        catch (System.Runtime.InteropServices.ExternalException)
        {
            SetSettingsFlavor(T("剪贴板忙，可在右侧文本框内按 Ctrl+A / Ctrl+C 手动复制"), COrange);
        }
    }

    void Report(string title, string body)
    {
        BackupScroll.Visibility = BackToBackups.Visibility = Visibility.Collapsed;
        Diagnosis.Visibility = Visibility.Collapsed;
        SettingsReport.Visibility = Visibility.Visible;
        CopySettingsReportBtn.Visibility = Visibility.Visible;
        BackupRows.Children.Clear();
        pendingSave = null;
        importSummary = null;
        pendingSaveIsCommentRewrite = false;
        ApplyImport.Visibility = Visibility.Collapsed;
        SettingsStatus.Text = title;
        SettingsReport.Text = body;
        SettingsReport.ScrollToHome();
    }

    void RunSettingsRead(Func<Task> action, string? automatic = null) =>
        coordinator.FireAndForget(() => RunSettingsReadAsync(action, automatic));

    async Task RunSettingsReadAsync(Func<Task> action, string? automatic = null)
    {
        if (!SettingsPanel.IsVisible) return;
        if (!coordinator.TryBeginRead(ReadDomain.Settings, out var lease, rejectIfWriteActive: false) || lease == null) return;
        using (lease)
        {
            try { await action(); }
            catch (OperationCanceledException) { }
            catch (Exception ex)
            {
                if (!lease.IsCurrent) return;
                StopSettingsBusyVisual();
                string hint = automatic switch
                {
                    null => T("操作未完成"),
                    "游戏目录" => T("自动识别失败，请手动选择游戏目录"),
                    _ => T("{0}自动运行失败，请核对报错，选「手动」后再点「{1}」选择位置", automatic, automatic)
                };
                if (automatic == "游戏目录")
                {
                    BinLabel.Text = hint;
                    UpdateBinBadge("○ ", COrange, T("未定位  "), COrange);
                }
                Report(hint, ex.Message);
                ShowSettingsDecor(SettingsDecorKind.Error, hint, lockBanner: true);
                SetSettingsFlavor(hint, CRed);
            }
            finally
            {
                if (lease.IsCurrent && !stopped)
                {
                    StopSettingsBusyVisual(resetBusyDecor: true);
                    SyncSource();
                }
            }
        }
    }

    void RunSettings(Func<Task> action, string? automatic = null) =>
        coordinator.FireAndForget(() => RunSettingsAsync(action, automatic));

    async Task RunSettingsAsync(Func<Task> action, string? automatic = null)
    {
        if (!SettingsPanel.IsVisible || coordinator.HasActiveWrite) return;
        if (!coordinator.TryBeginWrite(WriteOperationKind.SettingsMaintenance, out var lease) || lease == null) return;
        SettingsSwitch.IsEnabled = ChooseCopy.IsEnabled = ChooseBin.IsEnabled = SettingActions.IsEnabled = BackupScroll.IsEnabled =
            SimpleViewBtn.IsEnabled = DetailedViewBtn.IsEnabled = SettingsFrontendPreviewBtn.IsEnabled = SettingsHelpBtn.IsEnabled =
            SettingsBannerBtn.IsEnabled = false;
        using (lease)
        {
            try { await action(); }
            catch (PluginTools.InstallConflict ex)
            {
                StopSettingsBusyVisual();
                string title = T("安装已暂停 · 请核对现有插件");
                Report(title, ex.Message);
                ShowSettingsDecor(SettingsDecorKind.CompatWarn, title, lockBanner: true);
                SetSettingsFlavor(title, COrange);
                await ShowNoticeAsync(title, ex.Message, EraDialogTone.Warning, T("我知道了"), T("⟦ 冲突暂停 ⟧"));
            }
            catch (Exception ex)
            {
                StopSettingsBusyVisual();
                bool isOverrideLock = ex.Message.Contains("[666]");
                string hint = isOverrideLock ? T("已拦截 · [666] 救援设置只读")
                    : automatic switch
                    {
                        null => T("操作未完成"),
                        "游戏目录" => T("自动识别失败，请手动选择游戏目录"),
                        _ => T("{0}自动运行失败，请核对报错，选「手动」后再点「{1}」选择位置", automatic, automatic)
                    };
                if (!isOverrideLock && automatic == "游戏目录")
                {
                    BinLabel.Text = hint;
                    UpdateBinBadge("○ ", COrange, T("未定位  "), COrange);
                }
                string detail = isOverrideLock
                    ? ex.Message + T("\n\n当前处于紧急覆盖锁定态，可更新兼容程序，已拦截卸载与配置导入/恢复。请在顶部「666 救援」确认结束后再操作。")
                    : ex.Message + (automatic == "安装插件" ? T("\n\n请在「手动」中选择含 RELEASE_MANIFEST.json 的解压目录。") : "");
                Report(hint, detail);
                LogOp(isOverrideLock ? T("已拦截") : T("失败"), $"{hint} · {ex.Message}", isOverrideLock ? COrange : CRed, detail);
                ShowSettingsDecor(isOverrideLock ? SettingsDecorKind.OverrideBlocked : SettingsDecorKind.Error,
                    isOverrideLock ? null : hint, lockBanner: true);
                ShakeElement(SettingsDecorHost);
                SetSettingsFlavor(hint, CRed);
            }
            finally
            {
                StopSettingsBusyVisual(resetBusyDecor: true);
                if (!stopped)
                {
                    SettingsSwitch.IsEnabled = ChooseCopy.IsEnabled = ChooseBin.IsEnabled = SettingActions.IsEnabled = BackupScroll.IsEnabled =
                        SimpleViewBtn.IsEnabled = DetailedViewBtn.IsEnabled = SettingsFrontendPreviewBtn.IsEnabled = SettingsHelpBtn.IsEnabled =
                        SettingsBannerBtn.IsEnabled = true;
                    SyncSource();
                }
            }
        }
    }
}
