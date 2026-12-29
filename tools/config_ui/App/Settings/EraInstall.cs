using System.Diagnostics;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Win32;
using System.IO;

public partial class EraWindow
{
    void BuildEntryOptions(Action<string> select)
    {
        var p = RescueFormPalette();
        BuildPlainDialogBody(T("自动选择会优先复用试加载确认的宿主，无可用宿主且无冲突时使用 version.dll。手动选择自研入口可与第三方宿主共存，保留原宿主。已占用的位置不能覆盖。"), EraDialogTone.Confirm);
        var sec = Txt(T("■ 常用加载方式"), p.TitleCol, 12.5, true);
        sec.Margin = new Thickness(0, 8, 0, 4);
        DialogBody.Children.Add(sec);

        var extra = new StackPanel();
        const string title = "高级选项";
        var advanced = new Expander {
            Header = title, Content = extra, Foreground = Ink(p.PathCol),
            Margin = new Thickness(2, 8, 0, 0)
        };
        RadioButton? current = null;
        void Add(StackPanel panel, string entry, string label)
        {
            var option = new RadioButton {
                Content = label, GroupName = "InstallEntry",
                Margin = new Thickness(4, 3, 0, 3)
            };
            option.Checked += (_, _) => {
                // 折叠内容尚未接入可视树时，WPF 的同名单选组无法跨面板互斥。
                if (current != null && current != option) current.IsChecked = false;
                current = option;
                select(entry);
                advanced.Header = panel == extra ? T("{0} · 已选 {1}", title, label) : title;
            };
            panel.Children.Add(option);
            option.IsChecked = entry == "Auto";
        }
        Add(DialogBody, "Auto", T("自动选择（推荐）"));
        Add(DialogBody, "hid", T("自研 HID · hid.dll"));
        Add(DialogBody, "iphlpapi", T("自研 IPHLPAPI · iphlpapi.dll"));
        Add(extra, "version", T("自有 · version.dll"));
        Add(extra, "dinput8", T("自有 · dinput8.dll"));
        DialogBody.Children.Add(advanced);
    }

    async Task<PluginTools.InstallChoice?> ChooseEntryAsync()
    {
        var selected = new PluginTools.InstallChoice("Auto");
        bool accepted = await OpenDialogAsync(T("选择加载入口"), EraDialogTone.Confirm,
            () => BuildEntryOptions(entry => selected = new(entry)),
            true, T("下一步"), T("取消返回"), T("⟦ 安装方式 ⟧"));
        return accepted ? selected : null;
    }

    async Task<PluginTools.InstallChoice?> ChooseSkipTrialChoiceAsync(string bin, PluginTools.InstallChoice initial)
    {
        string[] freeSlots = await Task.Run(() => PluginTools.FreeCoexistProxies(bin));
        var options = new List<(string Label, PluginTools.InstallChoice Choice)>();
        foreach (string slot in freeSlots)
            options.Add((T("独立共存 · 自有 {0}.dll（推荐，保留现有第三方文件）", slot), new(slot)));
        options.Add((T("已有宿主 · plugins\\SR_Plugin\\SR_Engine.asi（常见 ASI 宿主）"), new("NestedAsi", "plugins")));
        options.Add((T("已有宿主 · plugins\\SR_Engine.asi（扁平 ASI 宿主）"), new("HostedAsi", "plugins")));
        options.Add((T("已有宿主 · scripts\\SR_Engine.asi"), new("HostedAsi", "scripts")));
        options.Add((T("已有宿主 · mods\\SR_Engine.dll"), new("HostedDll", "mods")));
        options.Add((T("已有宿主 · 根目录 SR_Engine.asi"), new("HostedRoot")));
        if (initial.Entry != "Auto")
            options.Add((T("按已选方案继续（{0}）", initial.Entry), initial));

        var picked = options[0].Choice;
        bool ok = await OpenDialogAsync(T("跳过试加载 · 直接选择安装方案"), EraDialogTone.Confirm, () => {
            var p = RescueFormPalette();
            BuildPlainDialogBody(T("你选择了跳过试加载探针流程，直接指定安装方案。\n如目录已有第三方 DLL（如 ReShade），优先选择空闲自有入口独立共存，保留现有文件原样不动。"), EraDialogTone.Confirm);
            var sec = Txt(T("■ 请选择安装方案"), p.TitleCol, 12.5, true);
            sec.Margin = new Thickness(0, 8, 0, 4);
            DialogBody.Children.Add(sec);
            for (int i = 0; i < options.Count; i++)
            {
                var (label, choice) = options[i];
                var rb = new RadioButton { Content = label, GroupName = "SkipTrialChoice", Margin = new Thickness(4, 3, 0, 3), IsChecked = i == 0 };
                rb.Checked += (_, _) => picked = choice;
                DialogBody.Children.Add(rb);
            }
        }, true, T("直接预演"), T("取消返回"), T("⟦ 跳过试加载 ⟧"));
        return ok ? picked : null;
    }

    async Task<PluginTools.InstallPlan?> ReviewInstallAsync(string bin, string package)
    {
        if (PluginTools.LoadTrial.Pending(bin))
        {
            if (!await ConfirmAsync(T("发现未完成的试加载"), T("请完全退出游戏。将按内容校验清理上轮探针与空专属目录，不沿用上轮结果。"),
                EraDialogTone.Confirm, T("清理并重新检查"), T("保留现场"), T("⟦ 试加载 ⟧"))) return null;
            try
            {
                await Task.Run(() => PluginTools.LoadTrial.Cleanup(bin));
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or System.Text.Json.JsonException)
            {
                if (!await ConfirmAsync(T("常规清理未通过 · 是否强制清理残件？"),
                    T("常规清理未能自动收口：{0}\n\n强制清理仅删除 .sr-trial.json、本套探针文件（SR_Probe_*）及空的专属目录，保留你的其他文件与非空目录。", ex.Message),
                    EraDialogTone.Danger, T("强制清理残件"), T("取消保留"), T("⟦ 试加载 ⟧"))) return null;
                string forced = await Task.Run(() => PluginTools.LoadTrial.ForceCleanup(bin));
                Report(T("试加载残件已清理"), forced);
            }
        }

        Task<PluginTools.InstallPlan> Preview(PluginTools.InstallChoice choice) =>
            Task.Run(() => PluginTools.PreviewInstall(bin, package, choice));

        var selected = await ChooseEntryAsync();
        if (selected == null) return null;
        if (!await Task.Run(() => PluginTools.NeedsHostChoice(bin))) return await Preview(selected);

        // An explicit proxy has its own engine path. Only reuse requires probing scan folders.
        if (selected.ManualProxy)
            return await Preview(selected);

        var inventory = await Task.Run(() => PluginTools.InstallInventory(bin, PluginLayout.Home));
        if (PluginTools.PowerOnly(inventory))
        {
            string[] freeSlots = await Task.Run(() => PluginTools.FreeCoexistProxies(bin));
            if (freeSlots.Length > 0)
            {
                string recommended = freeSlots[0];
                if (!await ConfirmAsync(T("检测到 powrprof.dll（独立共存推荐）"),
                    T("{0}\n\n检测到空闲自有入口：{1}。\n", PluginTools.PowerWarning, string.Join(" / ", freeSlots)) +
                    T("可保留现有 powrprof.dll 原件不动，改用空闲自有入口 {0}.dll 独立共存安装（支持 SRConfig 完整更新与撤回）。", recommended),
                    EraDialogTone.Confirm, T("使用 {0}.dll 共存", recommended), T("取消返回"), T("⟦ 独立共存 ⟧"))) return null;
                return await Preview(new(recommended));
            }
            if (await ChooseSkipTrialChoiceAsync(bin, selected) is { } manualPick)
                return await Preview(manualPick);
            return null;
        }

        var inspect = new PluginTools.InstallChoice("HostedRoot");
        var initial = await Preview(inspect);
        PluginTools.LoadTrial.EnvironmentKey(initial);
        bool skipTrial = false;
        bool proceedTrial = await OpenDialogAsync(T("检测到其他插件/DLL · 可选试加载或直接跳过"), EraDialogTone.Confirm, () => {
            var p = RescueFormPalette();
            BuildPlainDialogBody(
                T("{0}\n\n目录中已有第三方 DLL/插件。你可以：\n", bin) +
                T("• 推荐：运行一次试加载（在 Bin/plugins/scripts/mods 放空白探针，启动到主菜单后退出，自动识别现有宿主）；\n") +
                T("• 直接跳过：不启动游戏，直接手选独立共存入口或已有宿主目录进行预演。"), EraDialogTone.Confirm);
            var rbTrial = new RadioButton { Content = T("运行试加载（推荐 · 需启动并退出游戏一次）"), GroupName = "TrialOrSkip", Margin = new Thickness(4, 8, 0, 4), IsChecked = true };
            var rbSkip = new RadioButton { Content = T("跳过试加载，直接选择安装方案（无需启动游戏）"), GroupName = "TrialOrSkip", Margin = new Thickness(4, 2, 0, 4) };
            rbTrial.Checked += (_, _) => skipTrial = false;
            rbSkip.Checked += (_, _) => skipTrial = true;
            DialogBody.Children.Add(rbTrial);
            DialogBody.Children.Add(rbSkip);
        }, true, T("继续"), T("取消返回"), T("⟦ 试加载 / 跳过 ⟧"));
        if (!proceedTrial) return null;
        if (skipTrial)
        {
            var directChoice = await ChooseSkipTrialChoiceAsync(bin, selected);
            return directChoice == null ? null : await Preview(directChoice);
        }

        await Task.Run(() => PluginTools.LoadTrial.PrepareFolders(bin));
        var before = await Preview(inspect);
        if (initial.Manifest != before.Manifest) throw new IOException(T("发行包已变化，请重新预演"));
        using var trial = await Task.Run(() => new PluginTools.LoadTrial(bin));
        if (!await ConfirmAsync(T("请正常启动游戏"), trial.Summary +
            T("\n\n到达主菜单后保持游戏运行，切回这里核对加载位置。如果启动失败，请取消，退出游戏后重新检查。"),
            EraDialogTone.Confirm, T("已到主菜单"), T("取消并保留现场"), T("⟦ 试加载 ⟧"))) return null;
        await Task.Run(trial.Observe);
        if (!await ConfirmAsync(T("请从主菜单退出游戏"), trial.Observation + T("\n\n请完全退出游戏，再清理探针并核对现场。尚未安装引擎。"),
            EraDialogTone.Confirm, T("已退出游戏"), T("取消并保留现场"), T("⟦ 试加载 ⟧"))) return null;
        var choice = await Task.Run(trial.Finish);
        if (!string.IsNullOrEmpty(trial.ExitCodeNotice))
            LogOp(T("试加载"), trial.ExitCodeNotice, COrange);
        if (choice.Entry == "Auto")
        {
            var fallback = await Task.Run(() => PluginTools.ResolveTrialNoHitChoice(bin, selected));
            if (fallback.ManualProxy && selected.Entry == "Auto")
            {
                string[] freeSlots = await Task.Run(() => PluginTools.FreeCoexistProxies(bin));
                if (!await ConfirmAsync(T("未观察到已加载的探针（独立共存推荐）"),
                    T("现有目录中的第三方文件未加载本套探针（常见于 ReShade 等非 ASI 代理）。\n") +
                    T("检测到空闲自有入口：{0}。\n", string.Join(" / ", freeSlots)) +
                    T("可保留现有文件不动，改用空闲自有入口 {0}.dll 独立共存预演。", fallback.Entry),
                    EraDialogTone.Confirm, T("使用 {0}.dll 共存", fallback.Entry), T("手动选其他方案"), T("⟦ 独立共存 ⟧")))
                {
                    var manual = await ChooseSkipTrialChoiceAsync(bin, selected);
                    if (manual == null) return null;
                    choice = manual;
                }
                else choice = fallback;
            }
            else
            {
                if (!await ConfirmAsync(T("未观察到已加载的探针"), T("请核实没有其他可用宿主。确认后将按所选方式预演，或返回手动指定方案。"),
                    EraDialogTone.Confirm, T("按原选方案继续"), T("手动选其他方案"), T("⟦ 试加载 ⟧")))
                {
                    var manual = await ChooseSkipTrialChoiceAsync(bin, selected);
                    if (manual == null) return null;
                    choice = manual;
                }
                else choice = selected;
            }
        }
        else if (selected.Entry != "Auto")
        {
            if (!await ConfirmAsync(T("已有可用宿主"),
                T("试加载确认了已有宿主，推荐复用已有宿主以减少冲突。是否改用已有宿主？\n引擎位置 · {0}", choice.Engine),
                EraDialogTone.Confirm, T("复用并预演"), T("取消安装"), T("⟦ 加载入口 ⟧"))) return null;
        }
        var plan = await Preview(choice);
        if (before.Manifest != plan.Manifest)
            throw new IOException(T("试加载期间发行包已变化，请重新检查"));
        if (PluginTools.LoadTrial.EnvironmentKey(before) != PluginTools.LoadTrial.EnvironmentKey(plan))
        {
            if (!await ConfirmAsync(T("试加载期间目录文件有轻微变动"),
                T("检测到游戏启动退出后目录环境摘要有变化（常见于游戏日志、缓存或第三方配置文件更新）。\n\n已保留本轮试加载观察到的宿主结论，是否继续按当前预演安装？"),
                EraDialogTone.Warning, T("继续预演安装"), T("取消重新检查"), T("⟦ 环境变动提示 ⟧")))
                return null;
        }
        return plan;
    }

    async Task InstallRelease(bool automatic)
    {
        if (gameBin != null && !EditingCopy)
        {
            string maintenance = PluginTools.PrimaryMaintenance(gameBin);
            if (maintenance is "RecoverUninstall" or "Restore" || (!pluginDetected && maintenance == "RepairPrograms"))
            {
                string maintLabel = maintenance switch
                {
                    "RecoverUninstall" => T("恢复上次未完成的卸载"),
                    "Restore" => T("恢复已停用的引擎"),
                    _ => T("一键修复缺失组件")
                };
                bool runMaint = false;
                bool ok = await OpenDialogAsync(T("检测到已有维护状态 · 选择操作"), EraDialogTone.Confirm, () => {
                    BuildPlainDialogBody(T("当前目录处于「{0}」建议状态。你可以直接执行建议维护，也可以继续按所选发行包执行安装/更新。", maintLabel), EraDialogTone.Confirm);
                    var rbMaint = new RadioButton { Content = T("执行建议维护：{0}", maintLabel), GroupName = "InstallVsMaint", Margin = new Thickness(4, 8, 0, 4), IsChecked = true };
                    var rbInstall = new RadioButton { Content = T("继续走安装 / 更新流程（不转去维护）"), GroupName = "InstallVsMaint", Margin = new Thickness(4, 2, 0, 4) };
                    rbMaint.Checked += (_, _) => runMaint = true;
                    rbInstall.Checked += (_, _) => runMaint = false;
                    runMaint = true;
                    DialogBody.Children.Add(rbMaint);
                    DialogBody.Children.Add(rbInstall);
                }, true, T("继续"), T("取消返回"), T("⟦ 操作选择 ⟧"));
                if (!ok) return;
                if (runMaint)
                {
                    switch (maintenance)
                    {
                        case "RecoverUninstall": await RemoveRelease(); return;
                        case "Restore": await RemoveRelease(true); return;
                        case "RepairPrograms": await RepairRelease(); return;
                    }
                }
            }
        }
        if (!await AllowDiscardAsync()) return;
        if (await GetRealGameBinAsync(T("安装/更新插件")) is not string bin) return;
        string action=PluginTools.ProgramAction(bin,false);
        if (action=="Install" && OverrideLocked) throw new IOException(T("请先解除 [666] 覆盖锁定。"));
        if (action=="RecoverUpdate") { await ManagePrograms(bin,"",action); return; }
        string? package = automatic ? PluginTools.FindRelease(AppContext.BaseDirectory)
            : PickFolder(T("选择已完整解压的可信发行包（含 RELEASE_MANIFEST.json）"));
        if (package == null) return;
        if (action!="Install") { await ManagePrograms(bin,package,action); return; }
        var plan = await ReviewInstallAsync(bin, package);
        if (plan == null) return;
        Report(T("安装预演"), plan.Preview);
        ShowSettingsDecor(SettingsDecorKind.HoverInstall, lockBanner: true, pillText: T("⟦ 安装预演 ⟧"), pillColor: CGold);
        string actions = string.Join("\n", plan.Preview.Split('\n').Where(l =>
            l.StartsWith("[PACKAGE]") || l.StartsWith("[MODE]") || l.StartsWith("[ENTRY]") || l.StartsWith("[PLAN]") ||
            l.StartsWith("[KEEP]") || l.Contains("[WARN]") || l.Contains("[INI ")));
        if (!await ConfirmAsync(T("安装插件"), T("发行包 {0}\n{1}\n\n目标目录\n{2}\n\n", plan.Build, package, bin) +
            actions + T("\n\n请核对发行包来源和加载方式。确认执行安装？"),
            EraDialogTone.Confirm, T("确认安装"), T("取消返回"), T("⟦ 安装预演 ⟧")))
        {
            Report(T("已取消安装 · 探针已清理"), plan.Preview);
            ShowSettingsDecor(SettingsDecorKind.InstallCancel, lockBanner: true);
            ShowRowToast(InstallPlugin, T("已取消安装"), "#9A9A9A");
            SetSettingsFlavor(T("已取消安装 · 探针已清理，未安装引擎"));
            return;
        }
        StartSettingsBusyVisual(T("正在安装组件，请勿启动游戏…"));
        Report(T("正在安装，请勿启动游戏…"), bin);
        string installed = await Task.Run(() => PluginTools.Install(plan));
        StopSettingsBusyVisual();
        RefreshPluginStatusFromBin(bin);
        SyncSettingsChrome();
        Report(T("安装完成 · 感谢安装"), installed);
        ShowSettingsDecor(SettingsDecorKind.InstallDone, T("发行包 {0} 已安装。请重启游戏核对加载情况。", plan.Build), lockBanner: true);
        ScrambleTo(SettingsStatus, T("安装完成 · 感谢安装"), 580);
        PlayScreenSweep("green");
        ShowRowToast(InstallPlugin, T("✦ 感谢安装"), CGreen);
        SetSettingsFlavor(T("感谢安装 {0} · 组件已就位，祝游玩顺利", plan.Build), CGreen);
        LogOp(T("安装"), T("发行包 {0} 已安装", plan.Build), CGreen, installed);
    }

    bool repairAutomatic=true;
    async Task RepairRelease()
    {
        if (!await AllowDiscardAsync() || await GetRealGameBinAsync(T("一键修复")) is not string bin) return;
        string action=PluginTools.ProgramAction(bin,true);
        string? package=action=="RecoverUpdate" || repairAutomatic ? "" :
            PickFolder(T("选择用作修复后备的本地发行包"));
        if (package!=null) await ManagePrograms(bin,package,action);
    }

    void BuildHostChoiceBody(string message, ComboBox choices)
    {
        var p = RescueFormPalette();
        BuildPlainDialogBody(message + T("\n仅在已知扫描范围时选择。不确定请取消，核对宿主说明。"), EraDialogTone.Confirm);
        var sec = Txt(T("■ 选择引擎放置位置（由已有宿主加载）"), p.TitleCol, 12.5, true);
        sec.Margin = new Thickness(0, 8, 0, 5);
        DialogBody.Children.Add(sec);
        choices.Margin = new Thickness(0, 0, 0, 4);
        DialogBody.Children.Add(choices);
    }

    void BuildModifiedFilesBody(string report, string[] modified, HashSet<string> updates)
    {
        var p = RescueFormPalette();
        BuildPlainDialogBody(report + T("\n\n默认保留我的版本，继续更新兼容组件。勾选后将备份原件并在原位置替换，重启游戏后加载新版。"), EraDialogTone.Confirm);
        var list = new StackPanel();
        var sec = Txt(T("■ 发现 {0} 项本地改动文件（按需勾选替换）", modified.Length), p.TitleCol, 12.5, true);
        sec.Margin = new Thickness(0, 0, 0, 6);
        list.Children.Add(sec);
        foreach (var name in modified)
        {
            var box = new CheckBox { Content = T("备份并更新 ") + name, Margin = new Thickness(0, 2, 0, 2) };
            box.Checked += (_, _) => updates.Add(name);
            box.Unchecked += (_, _) => updates.Remove(name);
            list.Children.Add(box);
        }
        DialogBody.Children.Add(new Border
        {
            Background = Ink(p.CardBg),
            BorderBrush = Ink(p.CardBd),
            BorderThickness = new Thickness(1),
            Padding = new Thickness(10, 8, 10, 8),
            Margin = new Thickness(0, 8, 0, 0),
            Child = list
        });
    }

    async Task ManagePrograms(string bin,string package,string action)
    {
        string hosted="";
        string[] selected=[];
        Task<PluginTools.ProgramPlan> Preview() =>
            Task.Run(()=>PluginTools.UpdatePrograms(bin,package,action,null,selected,hosted));
        PluginTools.ProgramPlan preview;
        try { preview=await Preview(); }
        catch (PluginTools.HostSelection e) {
            string parent=Path.GetDirectoryName(e.Home) ?? "";
            var choices=new ComboBox { FontSize = 13.5 };
            foreach (string dir in new[]{e.Home,parent}) {
                choices.Items.Add(Path.Combine(dir,"SR_Engine.asi"));
                if (parent!="") choices.Items.Add(Path.Combine(dir,"SR_Engine.dll"));
            }
            if (!await OpenDialogAsync(T("确认已有宿主"),EraDialogTone.Confirm,()=>
                BuildHostChoiceBody(e.Message, choices),true,T("预演"),T("取消返回"),T("⟦ 宿主 ⟧")) || choices.SelectedItem is not string path) return;
            hosted=path;
            preview=await Preview();
        }
        if (preview.Modified is {Length:>0} modified) {
            var updates=new HashSet<string>();
            if (!await OpenDialogAsync(T("逐项核对改版"),EraDialogTone.Confirm,()=>
                BuildModifiedFilesBody(preview.Report, modified, updates),true,T("核对最终变更"),T("取消返回"),T("⟦ 更新 ⟧"))) return;
            if ((await Preview()).Token!=preview.Token) throw new IOException(T("文件已变化，请重新核对"));
            selected=updates.ToArray();
            preview=await Preview();
        }
        Report(T("程序变更预演"),preview.Report);
        if (!preview.Changed || !await ConfirmAsync(preview.Summary==""?T("恢复中断的更新"):preview.Summary,
            preview.Report+(preview.ReplaceSelf ? T("\n确认后关闭此窗口，由包内终端接手。") : ""),
            EraDialogTone.Confirm,T("确认执行"),T("取消返回"),T("⟦ 程序变更 ⟧"))) return;
        if (preview.ReplaceSelf) {
            try {
                string helper=Path.Combine(package,"SRConfig.exe");
                using var pin=FileAccessBoundary.OpenPinnedForCommit(helper);
                if (PluginTools.Digest(helper)!=preview.HelperHash) throw new IOException(T("包内终端变化，请重新预演"));
                var info=new ProcessStartInfo(helper) { UseShellExecute=false,WorkingDirectory=package };
                foreach (var arg in new[]{"--finish-update",bin,preview.Token,Environment.ProcessId.ToString(),hosted}.Concat(selected))
                    info.ArgumentList.Add(arg);
                using var process=Process.Start(info) ?? throw new IOException(T("无法启动包内终端"));
            } catch (Exception ex) {
                string detail = T("阶段：启动包内交接终端\n原因：{0}", ex.Message);
                Report(T("程序变更未完成"), detail);
                LogOp(T("更新失败"), T("启动包内交接终端失败 · ") + ex.Message, CRed, detail);
                ShowSettingsDecor(SettingsDecorKind.Error, T("程序变更未完成"), lockBanner: true);
                SetSettingsFlavor(T("程序变更未完成 · ") + ex.Message, CRed);
                if (!stopped)
                    await ShowNoticeAsync(T("程序变更未完成"), detail, EraDialogTone.Danger, T("我知道了"), T("⟦ 更新失败 ⟧"));
                return;
            }
            BeginHandoffClose();
            return;
        }
        bool wasReinstall = string.Equals(preview.Summary, T("重新安装"), StringComparison.Ordinal);
        StartSettingsBusyVisual(wasReinstall ? T("正在重新安装插件组件，请勿启动游戏…") : T("正在提交程序变更，请勿启动游戏…"));
        PluginTools.ProgramPlan result;
        try {
            result=await Task.Run(()=>PluginTools.UpdatePrograms(bin,package,action,preview.Token,selected,hosted));
        } catch (Exception ex) {
            StopSettingsBusyVisual();
            string detail = T("阶段：提交程序变更\n原因：{0}", ex.Message);
            Report(T("程序变更未完成"), detail);
            LogOp(T("更新失败"), T("提交程序变更失败 · ") + ex.Message, CRed, detail);
            ShowSettingsDecor(SettingsDecorKind.Error, T("程序变更未完成"), lockBanner: true);
            SetSettingsFlavor(T("程序变更未完成 · ") + ex.Message, CRed);
            if (!stopped)
                await ShowNoticeAsync(T("程序变更未完成"), detail, EraDialogTone.Danger, T("我知道了"), T("⟦ 更新失败 ⟧"));
            return;
        }
        StopSettingsBusyVisual();
        RefreshPluginStatusFromBin(bin);
        SyncSettingsChrome();
        Report(T("程序变更结果"),result.Report);
        string firstLine = result.Report.Split('\n', StringSplitOptions.RemoveEmptyEntries).FirstOrDefault() ?? T("程序变更已完成");
        if (result.Partial)
        {
            ShowSettingsDecor(SettingsDecorKind.CompatWarn, firstLine, lockBanner: true, pillText: T("▲ 部分完成 ▲"), pillColor: COrange);
            ScrambleTo(SettingsStatus, T("程序变更 · 部分完成"), 520);
            ShowRowToast(action == "RepairPrograms" ? RepairPlugin : InstallPlugin, T("▲ 部分完成"), COrange);
        }
        else if (wasReinstall)
        {
            ShowSettingsDecor(SettingsDecorKind.InstallDone, T("已完成重新安装，请重启游戏核对加载情况。"), lockBanner: true, pillText: T("◢ 已重装 ◣"), pillColor: CGreen);
            ScrambleTo(SettingsStatus, T("重新安装完成"), 540);
            PlayScreenSweep("green");
            ShowRowToast(InstallPlugin, T("✦ 重装完成"), CGreen);
        }
        else
        {
            string donePill = action == "RepairPrograms" ? T("◢ 已修复 ◣")
                : action == "RecoverUpdate" ? T("◢ 已恢复 ◣")
                : T("◢ 已更新 ◣");
            ShowSettingsDecor(SettingsDecorKind.InstallDone, firstLine, lockBanner: true, pillText: donePill, pillColor: CGreen);
            ScrambleTo(SettingsStatus, firstLine, 540);
            PlayScreenSweep("green");
            ShowRowToast(action == "RepairPrograms" ? RepairPlugin : InstallPlugin, T("✦ 已完成"), CGreen);
        }
        LogOp(result.Partial ? T("部分更新") : wasReinstall ? T("重新安装") : T("程序更新"), firstLine, result.Partial ? COrange : CGreen, result.Report);
        SetSettingsFlavor(firstLine, result.Partial ? COrange : CGreen);
    }

    async Task RemoveRelease(bool toggle=false)
    {
        if (!await AllowDiscardAsync() || await GetRealGameBinAsync(toggle ? T("停用/恢复引擎") : T("卸载/恢复")) is not string bin) return;
        string action=PluginTools.ManagementAction(bin,toggle);
        string title=action switch { "Withdraw"=>T("停用"), "Restore"=>T("恢复引擎"), "RecoverUninstall"=>T("恢复卸载"), _=>T("卸载") };
        string Run(string? token)=>action is "Withdraw" or "Restore"
            ? PluginTools.ToggleEngine(bin,action=="Restore",token)
            : PluginTools.Manage(bin,false,action=="RecoverUninstall",token);
        string preview=await Task.Run(()=>Run(null));
        Report(title+T("预演"),preview);
        if (preview.Contains(T("\n无可操作文件\n"))) return;
        string snapshot=preview.Split("[SNAPSHOT] ")[^1];
        string self=Environment.ProcessPath!;
        bool handoff=action=="Uninstall" && self.StartsWith(Path.TrimEndingDirectorySeparator(bin)+"\\",StringComparison.OrdinalIgnoreCase);
        if (!await ConfirmAsync(title,preview+(handoff?T("\n将关闭窗口，在临时目录保留一份可用于恢复的独立终端。"):""),
            EraDialogTone.Confirm,T("确认")+title,T("取消返回"),T("⟦ 保留个人数据 ⟧")))
        {
            ShowSettingsDecor(SettingsDecorKind.RemoveCancel, lockBanner: true);
            SetSettingsFlavor(T("已取消{0}，游戏目录未做任何改动", title), CGreen);
            return;
        }
        if (handoff) {
            string dir=Directory.CreateTempSubdirectory("SR-Recovery-").FullName;
            string helper=Path.Combine(dir,Path.GetFileName(self));
            if (PluginTools.SingleFile)
            {
                using var source=FileAccessBoundary.OpenPinnedForCommit(self);
                File.Copy(self,helper,false);
                using var pin=FileAccessBoundary.OpenPinnedForCommit(helper);
                if (PluginTools.Digest(helper)!=PluginTools.Digest(self)) throw new IOException(T("临时终端校验失败"));
            }
            else
            {
                string appDir = Path.GetDirectoryName(self)!;
                string stem = Path.GetFileNameWithoutExtension(self);
                foreach (string file in Directory.EnumerateFiles(appDir, "*", SearchOption.TopDirectoryOnly))
                {
                    string name = Path.GetFileName(file);
                    if (name.StartsWith(stem, StringComparison.OrdinalIgnoreCase) ||
                        name.EndsWith(".deps.json", StringComparison.OrdinalIgnoreCase) ||
                        name.EndsWith(".runtimeconfig.json", StringComparison.OrdinalIgnoreCase) ||
                        name.EndsWith(".dll", StringComparison.OrdinalIgnoreCase))
                    {
                        if (name.Equals("winmm.dll", StringComparison.OrdinalIgnoreCase) ||
                            name.Equals("version.dll", StringComparison.OrdinalIgnoreCase) ||
                            name.Equals("dinput8.dll", StringComparison.OrdinalIgnoreCase) ||
                            name.Equals("hid.dll", StringComparison.OrdinalIgnoreCase) ||
                            name.Equals("iphlpapi.dll", StringComparison.OrdinalIgnoreCase))
                            continue;
                        File.Copy(file, Path.Combine(dir, name), overwrite: true);
                    }
                }
                if (!File.Exists(helper)) throw new IOException(T("无法复制临时终端进行自卸载"));
            }
            var info=new ProcessStartInfo(helper){UseShellExecute=false,WorkingDirectory=dir};
            foreach (string arg in new[]{"--finish-uninstall",bin,snapshot,Environment.ProcessId.ToString()})
                info.ArgumentList.Add(arg);
            using var process=Process.Start(info) ?? throw new IOException(T("无法启动临时终端"));
            BeginHandoffClose();
            return;
        }
        StartSettingsBusyVisual(T("正在执行{0}，请勿启动游戏…", title));
        Report(T("正在{0}，请勿启动游戏…", title), bin);
        string result=await Task.Run(()=>Run(snapshot));
        StopSettingsBusyVisual();
        RefreshPluginStatusFromBin(bin);
        SyncSettingsChrome();
        Report(title+T("结果"),result);
        string summaryLine = result.Split('\n', StringSplitOptions.RemoveEmptyEntries).FirstOrDefault() ?? (title + T("已完成"));
        bool restored = action is "Restore" or "RecoverUninstall";
        if (restored)
        {
            ShowSettingsDecor(SettingsDecorKind.InstallDone, summaryLine, lockBanner: true, pillText: T("◢ 已恢复 ◣"), pillColor: CGreen);
            PlayScreenSweep("green");
        }
        else
        {
            ShowSettingsDecor(SettingsDecorKind.RemoveDone, summaryLine, lockBanner: true,
                pillText: action == "Withdraw" ? T("◇ 已停用 ◇") : T("◇ 已卸载 ◇"), pillColor: "#C4A8E0");
        }
        ScrambleTo(SettingsStatus, title + T("完成"), 520);
        ShowRowToast(toggle ? TogglePlugin : RemovePlugin, title + T("完成"), restored ? CGreen : "#C4A8E0");
        SetSettingsFlavor(summaryLine, restored ? CGreen : "#C4A8E0");
        LogOp(title, summaryLine, CGreen, result);
    }
}
