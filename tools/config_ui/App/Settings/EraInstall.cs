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
        BuildPlainDialogBody("自动选择会优先复用试加载确认的宿主，无可用宿主且无冲突时使用 version.dll。手动选择自研入口可与第三方宿主共存，保留原宿主。已占用的位置不能覆盖。", EraDialogTone.Confirm);
        var sec = Txt("■ 常用加载方式", p.TitleCol, 12.5, true);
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
                advanced.Header = panel == extra ? $"{title} · 已选 {label}" : title;
            };
            panel.Children.Add(option);
            option.IsChecked = entry == "Auto";
        }
        Add(DialogBody, "Auto", "自动选择（推荐）");
        Add(DialogBody, "hid", "自研 HID · hid.dll");
        Add(DialogBody, "iphlpapi", "自研 IPHLPAPI · iphlpapi.dll");
        Add(extra, "version", "自有 · version.dll");
        Add(extra, "dinput8", "自有 · dinput8.dll");
        Add(extra, "Universal", "通用 · Ultimate ASI Loader（dinput8.dll）");
        extra.Children.Add(new Border
        {
            Background = Ink(DetailTokyoFrame ? "#231A26" : "#201006"),
            BorderBrush = Ink(DetailTokyoFrame ? "#8E6454" : "#7A4818"),
            BorderThickness = new Thickness(1),
            Padding = new Thickness(8, 5, 8, 5),
            Margin = new Thickness(4, 6, 0, 2),
            Child = Txt("⚠ 通用入口还可能加载其他 ASI、脚本和 update 覆盖。", p.WarnCol, 12, false, true)
        });
        DialogBody.Children.Add(advanced);
    }

    async Task<PluginTools.InstallChoice?> ChooseEntryAsync()
    {
        var selected = new PluginTools.InstallChoice("Auto");
        bool accepted = await OpenDialogAsync("选择加载入口", EraDialogTone.Confirm,
            () => BuildEntryOptions(entry => selected = new(entry)),
            true, "下一步", "取消返回", "⟦ 安装方式 ⟧");
        return accepted ? selected : null;
    }

    async Task<PluginTools.InstallPlan?> ReviewInstallAsync(string bin, string package)
    {
        if (PluginTools.LoadTrial.Pending(bin))
        {
            if (!await ConfirmAsync("发现未完成的试加载", "请完全退出游戏。只清理上轮登记、身份和内容均未变化的探针，不沿用上轮结果。",
                EraDialogTone.Confirm, "清理并重新检查", "保留现场", "⟦ 试加载 ⟧")) return null;
            await Task.Run(() => PluginTools.LoadTrial.Cleanup(bin));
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
                if (!await ConfirmAsync("检测到 powrprof.dll（独立共存推荐）",
                    $"{PluginTools.PowerWarning}\n\n检测到空闲自有入口：{string.Join(" / ", freeSlots)}。\n" +
                    $"可保留现有 powrprof.dll 原件不动，改用空闲自有入口 {recommended}.dll 独立共存安装（支持 SRConfig 完整更新与撤回）。",
                    EraDialogTone.Confirm, $"使用 {recommended}.dll 共存", "取消返回", "⟦ 独立共存 ⟧")) return null;
                return await Preview(new(recommended));
            }
            throw new IOException(PluginTools.PowerWarning);
        }

        var inspect = new PluginTools.InstallChoice("HostedRoot");
        var initial = await Preview(inspect);
        PluginTools.LoadTrial.EnvironmentKey(initial);
        if (!await ConfirmAsync("试加载 · 请先退出游戏",
            $"{bin}\n\n在 Bin、plugins、scripts 和 mods 及各自的 SR_Plugin 放入空白探针。退出后仅移除本轮新建且仍为空的专属目录。缺少的三个子目录会创建并保留。" +
            "不安装引擎，不修改已有插件。需要正常启动游戏一次，停在主菜单，无需进入存档。\n\n中途取消后，请退出游戏再点「安装插件」清理。",
            EraDialogTone.Confirm, "布置探针", "取消返回", "⟦ 试加载 ⟧")) return null;

        await Task.Run(() => PluginTools.LoadTrial.PrepareFolders(bin));
        var before = await Preview(inspect);
        if (initial.Manifest != before.Manifest) throw new IOException("发行包已变化，请重新预演");
        using var trial = await Task.Run(() => new PluginTools.LoadTrial(bin));
        if (!await ConfirmAsync("请正常启动游戏", trial.Summary +
            "\n\n到达主菜单后保持游戏运行，切回这里核对加载位置。如果启动失败，请取消，退出游戏后重新检查。",
            EraDialogTone.Confirm, "已到主菜单", "取消并保留现场", "⟦ 试加载 ⟧")) return null;
        await Task.Run(trial.Observe);
        if (!await ConfirmAsync("请从主菜单退出游戏", trial.Observation + "\n\n请完全退出游戏，再清理探针并核对现场。尚未安装引擎。",
            EraDialogTone.Confirm, "已退出游戏", "取消并保留现场", "⟦ 试加载 ⟧")) return null;
        var choice = await Task.Run(trial.Finish);
        if (choice.Entry == "Auto")
        {
            var fallback = await Task.Run(() => PluginTools.ResolveTrialNoHitChoice(bin, selected));
            if (fallback.ManualProxy && selected.Entry == "Auto")
            {
                string[] freeSlots = await Task.Run(() => PluginTools.FreeCoexistProxies(bin));
                if (!await ConfirmAsync("未观察到已加载的探针（独立共存推荐）",
                    $"现有目录中的第三方文件未加载本套探针（常见于 ReShade 等非 ASI 代理）。\n" +
                    $"检测到空闲自有入口：{string.Join(" / ", freeSlots)}。\n" +
                    $"可保留现有文件不动，改用空闲自有入口 {fallback.Entry}.dll 独立共存预演。",
                    EraDialogTone.Confirm, $"使用 {fallback.Entry}.dll 共存", "暂停安装", "⟦ 独立共存 ⟧")) return null;
                choice = fallback;
            }
            else
            {
                if (!await ConfirmAsync("未观察到已加载的探针", "请核实没有其他可用宿主。确认后将按所选方式预演。检测到占用或其他插件时仍会暂停。",
                    EraDialogTone.Confirm, "确认无宿主", "暂停安装", "⟦ 试加载 ⟧")) return null;
                choice = selected;
            }
        }
        else if (selected.Entry != "Auto")
        {
            if (!await ConfirmAsync("已有可用宿主",
                $"试加载确认了已有宿主，不能再安装通用加载器。是否改用已有宿主？\n引擎位置 · {choice.Engine}",
                EraDialogTone.Confirm, "复用并预演", "取消安装", "⟦ 加载入口 ⟧")) return null;
        }
        var plan = await Preview(choice);
        if (PluginTools.LoadTrial.EnvironmentKey(before) != PluginTools.LoadTrial.EnvironmentKey(plan))
            throw new IOException("试加载期间游戏、插件或发行包已变化，请重新检查");
        return plan;
    }

    async Task InstallRelease(bool automatic)
    {
        if (!pluginDetected && gameBin!=null && !EditingCopy) {
            switch (PluginTools.PrimaryMaintenance(gameBin)) {
                case "RecoverUninstall": await RemoveRelease(); return;
                case "Restore": await RemoveRelease(true); return;
                case "RepairPrograms": await RepairRelease(); return;
            }
        }
        if (!await AllowDiscardAsync()) return;
        if (await GetRealGameBinAsync("安装/更新插件") is not string bin) return;
        string action=PluginTools.ProgramAction(bin,false);
        if (action=="Install" && OverrideLocked) throw new IOException("请先解除 [666] 覆盖锁定。");
        if (action=="RecoverUpdate") { await ManagePrograms(bin,"",action); return; }
        string? package = automatic ? PluginTools.FindRelease(AppContext.BaseDirectory)
            : PickFolder("选择已完整解压的可信发行包（含 RELEASE_MANIFEST.json）");
        if (package == null) return;
        if (action!="Install") { await ManagePrograms(bin,package,action); return; }
        var plan = await ReviewInstallAsync(bin, package);
        if (plan == null) return;
        Report("安装预演", plan.Preview);
        ShowSettingsDecor(SettingsDecorKind.HoverInstall, lockBanner: true, pillText: "⟦ 安装预演 ⟧", pillColor: CGold);
        string actions = string.Join("\n", plan.Preview.Split('\n').Where(l =>
            l.StartsWith("[PACKAGE]") || l.StartsWith("[MODE]") || l.StartsWith("[ENTRY]") || l.StartsWith("[PLAN]") ||
            l.StartsWith("[KEEP]") || l.Contains("[WARN]") || l.Contains("[INI ")));
        if (!await ConfirmAsync("安装插件", $"发行包 {plan.Build}\n{package}\n\n目标目录\n{bin}\n\n" +
            actions + "\n\n请核对发行包来源和加载方式。确认执行安装？",
            EraDialogTone.Confirm, "确认安装", "取消返回", "⟦ 安装预演 ⟧"))
        {
            Report("已取消安装 · 探针已清理", plan.Preview);
            ShowSettingsDecor(SettingsDecorKind.InstallCancel, lockBanner: true);
            ShowRowToast(InstallPlugin, "已取消安装", "#9A9A9A");
            SetSettingsFlavor("已取消安装 · 探针已清理，未安装引擎");
            return;
        }
        StartSettingsBusyVisual("正在安装组件，请勿启动游戏…");
        Report("正在安装，请勿启动游戏…", bin);
        string installed = await Task.Run(() => PluginTools.Install(plan));
        StopSettingsBusyVisual();
        RefreshPluginStatusFromBin(bin);
        SyncSettingsChrome();
        Report("安装完成 · 感谢安装", installed);
        ShowSettingsDecor(SettingsDecorKind.InstallDone, $"发行包 {plan.Build} 已安装。请重启游戏核对加载情况。", lockBanner: true);
        ScrambleTo(SettingsStatus, "安装完成 · 感谢安装", 580);
        PlayScreenSweep("green");
        ShowRowToast(InstallPlugin, "✦ 感谢安装", CGreen);
        SetSettingsFlavor($"感谢安装 {plan.Build} · 组件已就位，祝游玩顺利", CGreen);
    }

    bool repairAutomatic=true;
    async Task RepairRelease()
    {
        if (!await AllowDiscardAsync() || await GetRealGameBinAsync("一键修复") is not string bin) return;
        string action=PluginTools.ProgramAction(bin,true);
        string? package=action=="RecoverUpdate" || repairAutomatic ? "" :
            PickFolder("选择用作修复后备的本地发行包");
        if (package!=null) await ManagePrograms(bin,package,action);
    }

    void BuildHostChoiceBody(string message, ComboBox choices)
    {
        var p = RescueFormPalette();
        BuildPlainDialogBody(message + "\n仅在已知扫描范围时选择。不确定请取消，核对宿主说明。", EraDialogTone.Confirm);
        var sec = Txt("■ 选择引擎放置位置（由已有宿主加载）", p.TitleCol, 12.5, true);
        sec.Margin = new Thickness(0, 8, 0, 5);
        DialogBody.Children.Add(sec);
        choices.Margin = new Thickness(0, 0, 0, 4);
        DialogBody.Children.Add(choices);
    }

    void BuildModifiedFilesBody(string report, string[] modified, HashSet<string> updates)
    {
        var p = RescueFormPalette();
        BuildPlainDialogBody(report + "\n\n默认保留我的版本，继续更新兼容组件。勾选后将备份原件并在原位置替换，重启游戏后加载新版。", EraDialogTone.Confirm);
        var list = new StackPanel();
        var sec = Txt($"■ 发现 {modified.Length} 项本地改动文件（按需勾选替换）", p.TitleCol, 12.5, true);
        sec.Margin = new Thickness(0, 0, 0, 6);
        list.Children.Add(sec);
        foreach (var name in modified)
        {
            var box = new CheckBox { Content = "备份并更新 " + name, Margin = new Thickness(0, 2, 0, 2) };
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
            if (!await OpenDialogAsync("确认已有宿主",EraDialogTone.Confirm,()=>
                BuildHostChoiceBody(e.Message, choices),true,"预演","取消返回","⟦ 宿主 ⟧") || choices.SelectedItem is not string path) return;
            hosted=path;
            preview=await Preview();
        }
        if (preview.Modified is {Length:>0} modified) {
            var updates=new HashSet<string>();
            if (!await OpenDialogAsync("逐项核对改版",EraDialogTone.Confirm,()=>
                BuildModifiedFilesBody(preview.Report, modified, updates),true,"核对最终变更","取消返回","⟦ 更新 ⟧")) return;
            if ((await Preview()).Token!=preview.Token) throw new IOException("文件已变化，请重新核对");
            selected=updates.ToArray();
            preview=await Preview();
        }
        Report("程序变更预演",preview.Report);
        if (!preview.Changed || !await ConfirmAsync(preview.Summary==""?"恢复中断的更新":preview.Summary,
            preview.Report+(preview.ReplaceSelf ? "\n确认后关闭此窗口，由包内终端接手。" : ""),
            EraDialogTone.Confirm,"确认执行","取消返回","⟦ 程序变更 ⟧")) return;
        if (preview.ReplaceSelf) {
            string helper=Path.Combine(package,"SRConfig.exe");
            using var pin=FileAccessBoundary.OpenPinnedForCommit(helper);
            if (PluginTools.Digest(helper)!=preview.HelperHash) throw new IOException("包内终端变化，请重新预演");
            var info=new ProcessStartInfo(helper) { UseShellExecute=false,WorkingDirectory=package };
            foreach (var arg in new[]{"--finish-update",bin,preview.Token,Environment.ProcessId.ToString(),hosted}.Concat(selected))
                info.ArgumentList.Add(arg);
            using var process=Process.Start(info) ?? throw new IOException("无法启动包内终端");
            Close();
            return;
        }
        var result=await Task.Run(()=>PluginTools.UpdatePrograms(bin,package,action,preview.Token,selected,hosted));
        RefreshPluginStatusFromBin(bin);
        Report("程序变更结果",result.Report);
    }

    async Task RemoveRelease(bool toggle=false)
    {
        if (!await AllowDiscardAsync() || await GetRealGameBinAsync(toggle ? "停用/恢复引擎" : "卸载/恢复") is not string bin) return;
        string action=PluginTools.ManagementAction(bin,toggle);
        string title=action switch { "Withdraw"=>"停用", "Restore"=>"恢复引擎", "RecoverUninstall"=>"恢复卸载", _=>"卸载" };
        string Run(string? token)=>action is "Withdraw" or "Restore"
            ? PluginTools.ToggleEngine(bin,action=="Restore",token)
            : PluginTools.Manage(bin,false,action=="RecoverUninstall",token);
        string preview=await Task.Run(()=>Run(null));
        Report(title+"预演",preview);
        if (preview.Contains("\n无可操作文件\n")) return;
        string snapshot=preview.Split("[SNAPSHOT] ")[^1];
        string self=Environment.ProcessPath!;
        bool handoff=action=="Uninstall" && self.StartsWith(Path.TrimEndingDirectorySeparator(bin)+"\\",StringComparison.OrdinalIgnoreCase);
        if (!await ConfirmAsync(title,preview+(handoff?"\n将关闭窗口，在临时目录保留一份可用于恢复的独立终端。":""),
            EraDialogTone.Confirm,"确认"+title,"取消返回","⟦ 保留个人数据 ⟧")) return;
        if (handoff) {
            if (!PluginTools.SingleFile) throw new IOException("请使用独立发行终端执行自卸载");
            string dir=Directory.CreateTempSubdirectory("SR-Recovery-").FullName;
            string helper=Path.Combine(dir,"SRConfig.exe");
            using var source=FileAccessBoundary.OpenPinnedForCommit(self);
            File.Copy(self,helper,false);
            using var pin=FileAccessBoundary.OpenPinnedForCommit(helper);
            if (PluginTools.Digest(helper)!=PluginTools.Digest(self)) throw new IOException("临时终端校验失败");
            var info=new ProcessStartInfo(helper){UseShellExecute=false,WorkingDirectory=dir};
            foreach (string arg in new[]{"--finish-uninstall",bin,snapshot,Environment.ProcessId.ToString()})
                info.ArgumentList.Add(arg);
            using var process=Process.Start(info) ?? throw new IOException("无法启动临时终端");
            Close();
            return;
        }
        string result=await Task.Run(()=>Run(snapshot));
        RefreshPluginStatusFromBin(bin);
        Report(title+"结果",result);
    }
}
