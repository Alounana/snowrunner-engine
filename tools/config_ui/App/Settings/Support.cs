using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;

public partial class EraWindow
{
    string diagnosisSummary = "";

    void InitDiagnosis()
    {
        ExportDiagnosis.Click += (_, _) => RunSettingsRead(async () =>
        {
            var snapshot = new PluginTools.Diagnosis(
                string.IsNullOrEmpty(diagnosisSummary) ? Evidence.Text : diagnosisSummary,
                SettingsReport.Text);
            try
            {
                string? folder = PickFolder("选择诊断 TXT 保存位置（可能含本机路径）");
                if (folder is null) return;
                string path = await Task.Run(() => SaveDiagnosis(folder, snapshot, DateTime.Now));
                await ShowNoticeAsync("诊断记录已导出", path + "\n\n分享前请检查本机路径。", EraDialogTone.Confirm, "知道了", "⟦ 环境诊断 ⟧");
            }
            catch (Exception ex)
            {
                await ShowNoticeAsync("诊断记录导出失败", ex.Message + "\n\n请换一个可写文件夹重试。", EraDialogTone.Warning, "返回", "⟦ 环境诊断 ⟧");
            }
        });
    }

    static string SaveDiagnosis(string folder, PluginTools.Diagnosis snapshot, DateTime time)
    {
        string path = Path.Combine(folder, $"SRConfig_环境诊断_{time:yyyyMMdd_HHmmss_fff}.txt");
        using var file = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None);
        using var writer = new StreamWriter(file, new System.Text.UTF8Encoding(true));
        writer.WriteLine($"SRConfig 环境诊断 · 导出时间 {time:yyyy-MM-dd HH:mm:ss}");
        writer.WriteLine(snapshot.Summary);
        writer.WriteLine();
        writer.WriteLine(snapshot.Detail);
        return path;
    }

    void RenderDiagnosisEvidence(string summary)
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool tokyo = detailed && !sb && !ov;
        string keyCol = sb ? "#9CA2AC" : ov ? "#E8A0A0" : tokyo ? "#7AA2F7" : "#88B8C8";
        string okCol = tokyo ? "#73E2B8" : "#88E098";
        string warnCol = tokyo ? "#FAB387" : "#F5A848";
        string valCol = sb ? "#D4D8E0" : ov ? "#F0D4D4" : tokyo ? "#DCE6FF" : "#DBDBDB";

        diagnosisSummary = summary;
        Evidence.Text = summary;
        Evidence.Inlines.Clear();
        string[] lines = summary.Split('\n');
        for (int i = 0; i < lines.Length; i++)
        {
            if (i > 0) Evidence.Inlines.Add(new Run("\n"));
            string line = lines[i];
            int sep = line.IndexOf(" · ", StringComparison.Ordinal);
            if (sep > 0)
            {
                string head = line[..(sep + 3)];
                string tail = line[(sep + 3)..];
                bool isClean = tail.Contains("未发现") || tail.Contains("无冲突") || tail.Contains("无异常");
                bool isWarn = !isClean && (tail.Contains("未") || tail.Contains("缺") || tail.Contains("冲突") || tail.Contains("失败") || tail.Contains("异常"));
                bool isOk = isClean || (!isWarn && (tail.Contains("已安装") || tail.Contains("已映射") || tail.Contains("正常") || tail.Contains("发现事件") || tail.Contains("就绪")));
                Evidence.Inlines.Add(new Run(head) { Foreground = Ink(keyCol) });
                Evidence.Inlines.Add(new Run(tail)
                {
                    Foreground = Ink(isWarn ? warnCol : isOk ? okCol : valCol),
                    FontWeight = isWarn || isOk ? FontWeights.SemiBold : FontWeights.Normal
                });
            }
            else
            {
                Evidence.Inlines.Add(new Run(line) { Foreground = Ink(valCol) });
            }
        }
    }

    void ShowDiagnosis(PluginTools.Diagnosis snapshot)
    {
        Report("环境诊断 · 文件与运行状态", snapshot.Detail);
        RenderDiagnosisEvidence(snapshot.Summary);
        Diagnosis.Visibility = Visibility.Visible;
        SyncSettingsChrome();
    }

    void BuildProblemSymptomBody(ComboBox choices, TextBlock guidance)
    {
        var p = RescueFormPalette();
        DialogBody.Children.Clear();

        var lead = Txt("先记下时间，退出游戏后在下次启动前打包。疑似丢货、存档异常、反复崩溃或可能影响他人时停止复现，不移动未知 DLL。", p.WarnCol, 12.5, false, true);
        lead.LineHeight = 19;
        lead.Margin = new Thickness(0, 0, 0, 10);
        DialogBody.Children.Add(lead);

        var sec1 = Txt("■ 1. 选择最接近的症状", p.TitleCol, 12.5, true);
        sec1.Margin = new Thickness(0, 0, 0, 5);
        DialogBody.Children.Add(sec1);
        choices.Margin = new Thickness(0, 0, 0, 10);
        DialogBody.Children.Add(choices);

        var guideStack = new StackPanel();
        var sec2 = Txt("■ 2. 建议先做的步骤", p.GoodCol, 12.5, true);
        sec2.Margin = new Thickness(0, 0, 0, 4);
        guideStack.Children.Add(sec2);
        guidance.Foreground = Ink(p.LabelCol);
        guidance.FontSize = 13;
        guidance.LineHeight = 20;
        guideStack.Children.Add(guidance);
        DialogBody.Children.Add(new Border
        {
            Background = Ink(p.CardBg),
            BorderBrush = Ink(p.CardBd),
            BorderThickness = new Thickness(1),
            Padding = new Thickness(10, 8, 10, 8),
            Child = guideStack
        });
    }

    void BuildProblemRoundBody(string[] labels, TextBox[] boxes, CheckBox bind, CheckBox lost)
    {
        var p = RescueFormPalette();
        DialogBody.Children.Clear();

        var intro = Txt("可只填关键信息（任意填写至少一项即可提交，尝试/复现次数留空默认 0）；未定位游戏目录也可保存本地摘要。请勿填写账号或房间号。", p.MutedCol, 12.5, false, true);
        intro.LineHeight = 19;
        intro.Margin = new Thickness(0, 0, 0, 10);
        DialogBody.Children.Add(intro);

        var sec1 = Txt("■ 1. 核心现象（按需选填，至少填写一项）", p.TitleCol, 12.5, true);
        sec1.Margin = new Thickness(0, 0, 0, 6);
        DialogBody.Children.Add(sec1);
        DialogBody.Children.Add(MakeTwoColRow(
            MakeFormField(labels[0], boxes[0], p.LabelCol),
            MakeFormField(labels[1], boxes[1], p.LabelCol)));
        DialogBody.Children.Add(MakeTwoColRow(
            MakeFormField(labels[2], boxes[2], p.LabelCol),
            MakeFormField(labels[3], boxes[3], p.LabelCol)));

        var sec2 = Txt("■ 2. 环境与对照轮次（选填）", p.TitleCol, 12.5, true);
        sec2.Margin = new Thickness(0, 4, 0, 6);
        DialogBody.Children.Add(sec2);
        DialogBody.Children.Add(MakeTwoColRow(
            MakeFormField(labels[4], boxes[4], p.LabelCol),
            MakeFormField(labels[5], boxes[5], p.LabelCol)));
        DialogBody.Children.Add(MakeTwoColRow(
            MakeFormField(labels[6], boxes[6], p.LabelCol),
            MakeFormField(labels[7], boxes[7], p.LabelCol)));
        DialogBody.Children.Add(MakeTwoColRow(
            MakeFormField(labels[8], boxes[8], p.LabelCol),
            MakeFormField(labels[9], boxes[9], p.LabelCol)));
        DialogBody.Children.Add(MakeFormField(labels[10], boxes[10], p.LabelCol));

        var optStack = new StackPanel();
        bind.Margin = new Thickness(0, 0, 0, 4);
        optStack.Children.Add(bind);
        optStack.Children.Add(lost);
        DialogBody.Children.Add(new Border
        {
            Background = Ink(p.CardBg),
            BorderBrush = Ink(p.CardBd),
            BorderThickness = new Thickness(1),
            Padding = new Thickness(10, 6, 10, 6),
            Margin = new Thickness(0, 2, 0, 0),
            Child = optStack
        });
    }

    async Task ProblemGuide()
    {
        (string Title, string Action)[] cases = [
            ("[666] 紧急救援", "从任一终端顶部打开 [666]，先保存现场或仅检查。游戏运行中可直接切换或结束救援，当场生效；可随时预览本地反馈。"),
            ("首装失败", "截下完整错误和失败步骤。退出游戏，从完整解压包运行 SRConfig.exe --manage \"<Bin>\" Status。未完成首装可预演 --manage \"<Bin>\" RecoverInstall，回滚失败时保留两端文件。"),
            ("打不开、闪退或卡死", "记下时间和最后一步，进程结束后在下次启动前打包。缺少本局日志也可提交报错截图及上次正常条件。"),
            ("插件没效果", "运行游戏时点环境诊断。分别核对磁盘、实际映射、引擎响应，再说明哪个功能未生效。"),
            ("设置没变化", "记录改动和保存时间。核对登记 Config、默认覆盖，并在运行中点「立即重载配置」(Ctrl+F9) 或重启游戏复核。来源不明时停止写入。"),
            ("游玩中异常", "安全时在游戏前台按 Ctrl+F12，记下当地时间、地图、车辆和操作。退出后先打包，无法抓拍也可反馈。"),
            ("怀疑插件冲突", "先留包。仅在隔离存档固定场景，按作者说明一次停用一个候选，重启游戏核对其余模块，再恢复复测。共享宿主受影响则对照无效。每轮记录组合、次数和联机角色。仅共同启用时复现才支持组合线索。"),
            ("想恢复原版", "先打包，退出游戏后查看卸载预演。共享入口和个人资料保留，卸载不能撤销存档变化。")
        ];
        string next = cases[0].Action;
        bool selected = await OpenDialogAsync("先保留现场 · 选择症状", EraDialogTone.Warning, () => {
            var choices = new ComboBox { ItemsSource = cases.Select(c => c.Title), SelectedIndex = 0, FontSize = 13.5 };
            var guidance = Txt(next, "#E0E0E0", 13, false, true);
            choices.SelectionChanged += (_, _) => {
                if (choices.SelectedIndex >= 0) guidance.Text = next = cases[choices.SelectedIndex].Action;
            };
            BuildProblemSymptomBody(choices, guidance);
        }, true, "查看反馈步骤", "返回", "⟦ 反馈 ⟧");
        if (!selected) return;
        Report("遇到问题", next + "\n\n可只填写关键信息提交；未定位游戏目录也可生成本地文本摘要。打包前请检查隐私。");
        var activeCopy = copy;
        string? bin = EditingCopy ? activeCopy!.Root : gameBin;
        string observed = "";
        if (bin != null)
        {
            try { observed = PluginTools.LastAttempt(bin, PluginTools.ResolveLayout(bin, activeCopy)); }
            catch (Exception) { /* Text-only feedback remains available. */ }
        }
        string[] labels = ["异常时间（选填）", "操作（选填）", "预期表现（选填）", "实际表现（选填）", "场景 / 车辆（选填）",
            "配置或版本（选填）", "实际启用组合（选填）", "联机角色或单人（选填）", "尝试次数（留空默认 0）", "复现次数（留空默认 0）", "人工结论 / 抓拍编号（选填）"];
        var boxes = labels.Select(_ => new TextBox
        {
            MaxLength = 4000, FontSize = 13.5, Style = (Style)Resources["EraFormTextBox"]
        }).ToArray();
        boxes[8].Text = boxes[9].Text = "";
        var bind = new CheckBox { Content = observed.Length > 0 ? "确认对应最近观测局次  " + observed : "未绑定观测局次（可照常保存本地记录）", IsEnabled = observed.Length > 0 };
        var lost = new CheckBox { Content = "共享宿主失效或其他模块被连带停用" };
        while (true)
        {
            bool save = await OpenDialogAsync("记录问题或对照轮次", EraDialogTone.Confirm, () =>
                BuildProblemRoundBody(labels, boxes, bind, lost), true, "保存并比较", "返回", "⟦ 本地记录 ⟧");
            if (!save) return;
            var v = boxes.Select(t => t.Text.Trim()).ToArray();
            bool hasTries = v[8].Length > 0;
            bool hasHits = v[9].Length > 0;
            int tries = 0, hits = 0;
            if ((hasTries && !int.TryParse(v[8], out tries)) || (hasHits && !int.TryParse(v[9], out hits)) ||
                tries < 0 || hits < 0 || (hasTries && hits > tries) ||
                v.All(string.IsNullOrWhiteSpace))
            {
                await ShowNoticeAsync("请核对", "请至少填写一项关键信息。尝试与复现次数可留空（默认 0），填写时须为非负整数且复现次数不大于尝试次数。", EraDialogTone.Warning, "返回", "⟦ 反馈 ⟧");
                continue;
            }
            if (!hasTries && hits > 0) tries = hits;
            var round = new PluginTools.Round(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], tries, hits,
                lost.IsChecked == true, bind.IsChecked == true ? observed : "", v[10]);
            string plainSummary = string.Join("\n", labels.Zip(v, (label, text) => $"{label}：{text}").Where(line => !line.EndsWith("：", StringComparison.Ordinal)));
            if (bin == null)
            {
                string recordText = $"本地问题记录（未绑定游戏目录）\n记录时间：{DateTime.Now:yyyy-MM-dd HH:mm:ss}\n\n{plainSummary}\n\n{PluginTools.CompareRounds([round])}";
                Report("本地问题记录已整理（可点右上角「复制报告」粘贴反馈）", recordText);
                return;
            }
            try { Report(activeCopy != null ? "副本本地记录（不影响真实游戏）" : "本地记录 · 点打包日志生成反馈包", PluginTools.RecordRound(bin, round, activeCopy)); }
            catch (Exception e) {
                Report("未能写入目录 · 已整理为可复制摘要", e.Message + "\n\n" + plainSummary);
            }
            return;
        }
    }
}
