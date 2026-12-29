using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;

public partial class EraWindow
{
    void RescueResult(string message)
    {
        RedReport.Text = message;
        RedReport.Visibility = Visibility.Visible;
        RedReport.ScrollToHome();
        RedReport.Focus();
        RedReport.BringIntoView();
    }

    (string CardBg, string CardBd, string TitleCol, string LabelCol, string MutedCol, string WarnCol, string PathCol, string GoodCol) RescueFormPalette()
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool tokyo = DetailTokyoFrame;
        return (
            CardBg: sb ? "#161920" : ov ? "#1C0808" : tokyo ? "#131929" : "#100E08",
            CardBd: sb ? "#383D47" : ov ? "#5C2222" : tokyo ? "#253354" : "#3E341A",
            TitleCol: sb ? "#D4D8E0" : ov ? "#FFD780" : tokyo ? "#7DCFFF" : CGold,
            LabelCol: sb ? "#C4C8D0" : ov ? "#ECD0D0" : tokyo ? "#C4D0F2" : "#DCDCDC",
            MutedCol: sb ? "#8E949E" : ov ? "#B88484" : tokyo ? "#8FA0CC" : "#9A9A9A",
            WarnCol: tokyo ? "#FAB387" : COrange,
            PathCol: sb ? "#B8BEC8" : ov ? "#F0C8C8" : tokyo ? "#7AA2F7" : "#A8D0F0",
            GoodCol: tokyo ? "#73E2B8" : "#88E098"
        );
    }

    StackPanel MakeFormField(string label, Control control, string labelCol)
    {
        AutomationProperties.SetName(control, label);
        var host = new StackPanel { Margin = new Thickness(0, 0, 0, 8) };
        var lbl = Txt(label, labelCol, 12.5, false, true);
        lbl.Margin = new Thickness(0, 0, 0, 3);
        host.Children.Add(lbl);
        host.Children.Add(control);
        return host;
    }

    static Grid MakeTwoColRow(UIElement left, UIElement right)
    {
        var g = new Grid();
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(12) });
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        Grid.SetColumn(left, 0);
        Grid.SetColumn(right, 2);
        g.Children.Add(left);
        g.Children.Add(right);
        return g;
    }

    void BuildVisitRescueBody(string observation, string table, string[] historyLines,
        ComboBox target, CheckBox bind, ComboBox symptom, ComboBox answer, ComboBox role,
        TextBox scene, TextBox tries, TextBox hits, TextBox note)
    {
        var p = RescueFormPalette();
        DialogBody.Children.Clear();

        var summaryStack = new StackPanel();
        var obsTxt = Txt(observation, p.LabelCol, 12.5, false, true);
        obsTxt.LineHeight = 19;
        summaryStack.Children.Add(obsTxt);
        var tipTxt = Txt(T("▸ 同轮同局次同症状再次保存即更正，保留历史；暂停后可继续。"), p.MutedCol, 12, false, true);
        tipTxt.Margin = new Thickness(0, 4, 0, 0);
        summaryStack.Children.Add(tipTxt);

        string historyBlock = string.Join("\n", ((string[])[table, .. historyLines]).Where(s => !string.IsNullOrWhiteSpace(s)));
        if (historyBlock.Length > 0)
        {
            summaryStack.Children.Add(new TextBlock
            {
                Text = new string('┄', 84),
                Foreground = Ink(p.CardBd),
                FontSize = 10,
                Margin = new Thickness(0, 6, 0, 4),
                ClipToBounds = true
            });
            var histTxt = Txt(historyBlock, p.PathCol, 12, false, true);
            histTxt.LineHeight = 18;
            summaryStack.Children.Add(histTxt);
        }
        DialogBody.Children.Add(new Border
        {
            Background = Ink(p.CardBg),
            BorderBrush = Ink(p.CardBd),
            BorderThickness = new Thickness(1),
            Padding = new Thickness(10, 8, 10, 8),
            Margin = new Thickness(0, 0, 0, 10),
            Child = summaryStack
        });

        var sec1 = Txt(T("■ 1. 回访对象与局次绑定"), p.TitleCol, 12.5, true);
        sec1.Margin = new Thickness(0, 0, 0, 6);
        DialogBody.Children.Add(sec1);
        DialogBody.Children.Add(MakeFormField(T("回访对象（更正保留原局次及回执）"), target, p.LabelCol));
        bind.Margin = new Thickness(0, 0, 0, 10);
        DialogBody.Children.Add(bind);

        var sec2 = Txt(T("■ 2. 本轮现象与体验判断"), p.TitleCol, 12.5, true);
        sec2.Margin = new Thickness(0, 0, 0, 6);
        DialogBody.Children.Add(sec2);
        DialogBody.Children.Add(MakeTwoColRow(
            MakeFormField(T("症状"), symptom, p.LabelCol),
            MakeFormField(T("体验"), answer, p.LabelCol)));
        DialogBody.Children.Add(MakeTwoColRow(
            MakeFormField(T("角色"), role, p.LabelCol),
            MakeFormField(T("场景 / 车辆（选填）"), scene, p.LabelCol)));
        DialogBody.Children.Add(MakeTwoColRow(
            MakeFormField(T("尝试次数"), tries, p.LabelCol),
            MakeFormField(T("复现次数"), hits, p.LabelCol)));
        DialogBody.Children.Add(MakeFormField(T("剩余问题或备注（选填，勿填私人信息）"), note, p.LabelCol));
    }

    void BuildExportRescueOptionsBody(ComboBox id, CheckBox notes, CheckBox logs, TextBox? outDirBox = null, CheckBox? previewFirst = null)
    {
        var p = RescueFormPalette();
        DialogBody.Children.Clear();

        var intro = Txt(T("核对救援编号与输出目录后即可直接生成本地 ZIP（不自动上传）；如需先核对文件清单可勾选下方预览选项。"), p.LabelCol, 13, false, true);
        intro.LineHeight = 20;
        intro.Margin = new Thickness(0, 0, 0, 10);
        DialogBody.Children.Add(intro);

        var idHdr = Txt(T("■ 1. 选择或填写救援编号"), p.TitleCol, 12.5, true);
        idHdr.Margin = new Thickness(0, 0, 0, 5);
        DialogBody.Children.Add(idHdr);
        id.Margin = new Thickness(0, 0, 0, 10);
        DialogBody.Children.Add(id);

        if (outDirBox != null)
        {
            var dirHdr = Txt(T("■ 2. 本地 ZIP 保存目录"), p.TitleCol, 12.5, true);
            dirHdr.Margin = new Thickness(0, 0, 0, 5);
            DialogBody.Children.Add(dirHdr);
            var dirDock = new DockPanel { Margin = new Thickness(0, 0, 0, 10) };
            var browseBtn = MakeBtn(T("[更改目录]"), p.TitleCol, () => {
                if (PickFolder(T("选择本地 ZIP 保存目录（游戏目录外或登记 Feedback）")) is string picked)
                    outDirBox.Text = picked;
            }, p.CardBg, new Thickness(8, 4, 8, 4));
            browseBtn.Margin = new Thickness(8, 0, 0, 0);
            DockPanel.SetDock(browseBtn, Dock.Right);
            dirDock.Children.Add(browseBtn);
            dirDock.Children.Add(outDirBox);
            DialogBody.Children.Add(dirDock);
        }

        var optStack = new StackPanel();
        var optHdr = Txt(outDirBox != null ? T("■ 3. 本地导出内容选项") : T("■ 2. 本地导出内容选项"), p.TitleCol, 12.5, true);
        optHdr.Margin = new Thickness(0, 0, 0, 6);
        optStack.Children.Add(optHdr);
        notes.Margin = new Thickness(0, 0, 0, 4);
        logs.Margin = new Thickness(0, 0, 0, 4);
        optStack.Children.Add(notes);
        optStack.Children.Add(logs);
        if (previewFirst != null)
        {
            previewFirst.Margin = new Thickness(0, 0, 0, 4);
            optStack.Children.Add(previewFirst);
        }
        var priv = Txt(T("⚠ 勾选原始日志或备注后，分享 ZIP 前请先检查其中的本机路径、联机或手写备注信息。"), p.WarnCol, 12, false, true);
        priv.Margin = new Thickness(2, 4, 0, 0);
        optStack.Children.Add(priv);

        DialogBody.Children.Add(new Border
        {
            Background = Ink(p.CardBg),
            BorderBrush = Ink(p.CardBd),
            BorderThickness = new Thickness(1),
            Padding = new Thickness(10, 8, 10, 8),
            Child = optStack
        });
    }

    void BuildRescueZipPreviewBody(string manifestText)
    {
        var p = RescueFormPalette();
        DialogBody.Children.Clear();

        var headerLines = new List<string>();
        var fileLines = new List<string>();
        var warnLines = new List<string>();
        foreach (string raw in manifestText.Replace("\r\n", "\n").Split('\n'))
        {
            string line = raw.TrimEnd();
            if (line.Length == 0) continue;
            string trim = line.TrimStart();
            if (trim.Contains("⚠") || trim.Contains("[WARN]") || trim.Contains(T("未包含")) ||
                trim.Contains(T("缺少")) || trim.Contains(T("缺证")) || trim.Contains(T("隐私")) || trim.Contains(T("敏感")))
                warnLines.Add(line);
            else if (trim.StartsWith("+ ") || trim.StartsWith("- ") || trim.StartsWith("• ") ||
                     trim.EndsWith(".ini", StringComparison.OrdinalIgnoreCase) ||
                     trim.EndsWith(".log", StringComparison.OrdinalIgnoreCase) ||
                     trim.EndsWith(".json", StringComparison.OrdinalIgnoreCase) ||
                     trim.EndsWith(".jsonl", StringComparison.OrdinalIgnoreCase) ||
                     trim.EndsWith(".txt", StringComparison.OrdinalIgnoreCase) ||
                     trim.EndsWith(".csv", StringComparison.OrdinalIgnoreCase) ||
                     trim.Contains("\\") || trim.Contains("/"))
                fileLines.Add(line);
            else
                headerLines.Add(line);
        }

        if (headerLines.Count > 0)
        {
            var hdrBox = new StackPanel();
            hdrBox.Children.Add(Txt(T("■ 反馈包摘要"), p.TitleCol, 12.5, true));
            foreach (string l in headerLines)
            {
                var t = Txt(l, p.LabelCol, 12.5, false, true);
                t.LineHeight = 19;
                t.Margin = new Thickness(0, 2, 0, 0);
                hdrBox.Children.Add(t);
            }
            DialogBody.Children.Add(new Border
            {
                Background = Ink(p.CardBg),
                BorderBrush = Ink(p.CardBd),
                BorderThickness = new Thickness(1),
                Padding = new Thickness(10, 7, 10, 7),
                Margin = new Thickness(0, 0, 0, 8),
                Child = hdrBox
            });
        }

        if (fileLines.Count > 0)
        {
            var filesBox = new StackPanel();
            filesBox.Children.Add(Txt(T("■ 拟写入文件清单（{0} 项）", fileLines.Count), p.GoodCol, 12.5, true));
            foreach (string l in fileLines)
            {
                bool isPath = l.Contains(":\\") || l.StartsWith("\\\\");
                var t = Txt("▸ " + l.TrimStart(), isPath ? p.PathCol : p.LabelCol, 12, false, true);
                t.LineHeight = 18;
                t.Margin = new Thickness(2, 2, 0, 0);
                filesBox.Children.Add(t);
            }
            DialogBody.Children.Add(new Border
            {
                Background = Ink(p.CardBg),
                BorderBrush = Ink(p.CardBd),
                BorderThickness = new Thickness(1),
                Padding = new Thickness(10, 7, 10, 7),
                Margin = new Thickness(0, 0, 0, 8),
                Child = filesBox
            });
        }

        if (warnLines.Count > 0)
        {
            var warnBox = new StackPanel();
            warnBox.Children.Add(Txt(T("▲ 隐私与缺项提醒"), p.WarnCol, 12.5, true));
            foreach (string l in warnLines)
            {
                var t = Txt("▸ " + l.TrimStart(), p.WarnCol, 12, false, true);
                t.LineHeight = 18;
                t.Margin = new Thickness(2, 2, 0, 0);
                warnBox.Children.Add(t);
            }
            DialogBody.Children.Add(new Border
            {
                Background = Ink(DetailTokyoFrame ? "#231A26" : "#201006"),
                BorderBrush = Ink(DetailTokyoFrame ? "#8E6454" : "#7A4818"),
                BorderThickness = new Thickness(1),
                Padding = new Thickness(10, 7, 10, 7),
                Child = warnBox
            });
        }
    }

    void VisitRescue() => coordinator.FireAndForget(VisitRescueAsync);

    async Task VisitRescueAsync()
    {
        if (coordinator.HasActiveWrite || !host.EnableLiveDiskWorkflow || requesting || !Live || draft.Version == null)
        {
            RescueResult(T("请在可用目录完成救援安排。可直接生成本地反馈。"));
            return;
        }
        long capturedEpoch = coordinator.Epoch;
        var activeCopy = copy;
        try
        {
            string bin = draft.Version.DirectoryPath;
            var q = await RescueWork(T("读取本轮回执与回访历史"), false,
                ct => Task.Run(() => PluginTools.InterviewFor(bin, ct, activeCopy), ct));
            if (!coordinator.IsCurrent(capturedEpoch)) return;
            ComboBox Choice(string[] values) => new() { ItemsSource = values, FontSize = 13.5 };
            TextBox Field(int limit, string text = "") => new() {
                MaxLength = limit, Text = text, FontSize = 13.5,
                Style = (Style)Resources["EraFormTextBox"]
            };
            var symptom = Choice(PluginTools.Symptoms);
            symptom.SelectedIndex = 0;
            var answer = Choice(PluginTools.Answers);
            answer.SelectedIndex = 0;
            var role = Choice(PluginTools.Roles);
            role.SelectedIndex = 3;
            var scene = Field(500);
            var note = Field(4000);
            var tries = Field(9, "");
            var hits = Field(9, "");
            var bind = new CheckBox { Content = T("确认对应局次 ") + q.Session, IsEnabled = q.Session != "" };
            var prior = q.History.GroupBy(v => (v.Attempt, v.Result.Session, v.Result.Action)).Select(g => g.Last()).ToArray();
            var target = Choice([T("新增本轮体验"), .. prior.Select(v => T("更正第 {0} 轮 {1} {2} · #{3}", v.Number, v.Result.Session, v.Result.Action, v.Revision))]);
            target.SelectedIndex = 0;
            target.SelectionChanged += (_, _) => {
                var old = target.SelectedIndex > 0 ? prior[target.SelectedIndex - 1].Result : null;
                bind.IsChecked = false;
                bind.IsEnabled = q.Session != "";
                bind.Visibility = Visibility.Visible;
                symptom.IsEnabled = true;
                symptom.SelectedItem = old?.Action ?? PluginTools.Symptoms[0];
                answer.SelectedItem = old?.Conclusion ?? PluginTools.Answers[0];
                role.SelectedItem = old?.Role ?? T("未知");
                scene.Text = old?.Scene ?? "";
                note.Text = old?.Actual ?? "";
                tries.Text = old != null ? old.Attempts.ToString() : "";
                hits.Text = old != null ? old.Reproduced.ToString() : "";
            };
            string[] historyLines = q.History.Select(v => T("第 {0} 轮 · {1} {2} {3}", v.Number, v.Result.Action, v.Result.Scene, v.Result.Actual)).ToArray();
            bool save = await OpenDialogAsync(T("第 {0} 轮 · {1}", q.Item.Round, q.Item.Policy), EraDialogTone.Confirm, () =>
                BuildVisitRescueBody(q.Observation, q.Table, historyLines, target, bind, symptom, answer, role, scene, tries, hits, note),
                true, T("保存并比较"), T("暂停"), T("⟦ 仅记录，不切换模式 ⟧"));
            if (!save || !coordinator.IsCurrent(capturedEpoch)) return;
            string tRaw = tries.Text.Trim(), hRaw = hits.Text.Trim();
            int t = 0, h = 0;
            if ((tRaw.Length > 0 && !int.TryParse(tRaw, out t)) || (hRaw.Length > 0 && !int.TryParse(hRaw, out h)))
                throw new FormatException(T("尝试与复现次数可留空（默认 0），填写时请输入整数。"));
            if (tRaw.Length == 0 && h > 0) t = h;
            string action = symptom.Text, conclusion = answer.Text, where = scene.Text, who = role.Text, text = note.Text;
            bool attach = bind.IsChecked == true;
            var previous = target.SelectedIndex > 0 ? prior[target.SelectedIndex - 1] : null;
            RescueResult(await RescueWork(T("核对并保存回访"), true, _ => Task.Run(() =>
                PluginTools.SaveVisit(bin, q, action, conclusion, where, who, t, h, text, attach, previous, activeCopy))));
        }
        catch (OperationCanceledException) { if (!stopped) RescueResult(T("已取消读取回访。")); }
        catch (Exception e) { if (!stopped) RescueResult(T("回访未保存 · ") + e.Message); }
    }

    void ExportRescue() => coordinator.FireAndForget(ExportRescueAsync);

    async Task ExportRescueAsync()
    {
        if (coordinator.HasActiveWrite || requesting || !host.EnableLiveDiskWorkflow) return;
        long capturedEpoch = coordinator.Epoch;
        try
        {
            string? bin = gameBin ?? (EditingCopy ? null : draft.Version?.DirectoryPath);
            if (bin == null)
            {
                string? picked = PickFolder(T("选择游戏根目录或 Sources\\Bin（仅读取登记信息）"));
                if (picked != null) bin = PluginTools.ResolveUserSelectedBin(picked);
            }
            if (bin == null || !coordinator.IsCurrent(capturedEpoch)) return;
            var id = new ComboBox { IsEditable = true, MinWidth = 260, FontSize = 13.5 };
            AutomationProperties.SetName(id, T("救援编号"));
            try
            {
                var cases = await RescueWork(T("读取可用救援编号"), false, ct => Task.Run(() => PluginTools.FeedbackCases(bin, ct), ct));
                if (!coordinator.IsCurrent(capturedEpoch)) return;
                id.ItemsSource = cases.Select(x => x.ToString("N")).ToArray();
                var current = cases.Contains(sceneId) ? sceneId : rescueState?.Last?.Case.Id ?? Guid.Empty;
                id.Text = (cases.Contains(current) ? current : cases.Length == 1 ? cases[0] : Guid.Empty).ToString("N");
            }
            catch (OperationCanceledException) { if (!stopped) RescueResult(T("已取消读取编号。")); return; }
            catch (Exception) { if (!coordinator.IsCurrent(capturedEpoch)) return; id.Text = Guid.Empty.ToString("N"); }

            string defaultOut = "";
            try { defaultOut = System.IO.Path.Combine(bin, PluginTools.ResolveLayout(bin).Feedback); }
            catch (Exception) { }
            var outDirBox = new TextBox
            {
                Text = defaultOut,
                FontSize = 12.5,
                Style = (Style)Resources["EraFormTextBox"]
            };
            CheckBox Option(string label) => new() { Content = label };
            var notes = Option(T("包含手写场景和备注（含更正前内容）"));
            var logs = Option(T("包含原始日志（可能有路径、联机信息）"));
            var previewFirst = Option(T("保存前先弹清单预览确认（默认直接一步生成本地 ZIP）"));
            if (!await OpenDialogAsync(T("本地反馈 · 不上传"), EraDialogTone.Warning, () =>
                BuildExportRescueOptionsBody(id, notes, logs, outDirBox, previewFirst), true, T("生成本地 ZIP"), T("返回"), T("⟦ 导出反馈 ⟧"))) return;
            if (!coordinator.IsCurrent(capturedEpoch)) return;
            if (!Guid.TryParse(id.Text, out var key)) { RescueResult(T("救援编号格式错误")); return; }
            string? output = string.IsNullOrWhiteSpace(outDirBox.Text)
                ? PickFolder(T("选择本地 ZIP 保存目录（游戏目录外或登记 Feedback）"))
                : outDirBox.Text.Trim();
            if (string.IsNullOrWhiteSpace(output) || !coordinator.IsCurrent(capturedEpoch)) return;
            System.IO.Directory.CreateDirectory(output);

            bool withNotes = notes.IsChecked == true, withLogs = logs.IsChecked == true;
            RescueResult(T("正在核对反馈清单…"));
            var preview = await RescueWork(T("预览反馈清单"), false, ct => PluginTools.PreviewRescuePackage(bin, output, key, withNotes, withLogs, cancel: ct));
            if (!coordinator.IsCurrent(capturedEpoch) || !RedOverlay.IsVisible) return;
            if (previewFirst.IsChecked == true)
            {
                if (!await OpenDialogAsync(T("确认生成本地 ZIP"), EraDialogTone.Warning, () =>
                    BuildRescueZipPreviewBody(preview.Summary), true, T("保存"), T("取消"), T("⟦ 清单核对 ⟧")))
                {
                    if (!stopped) RescueResult(T("已取消，未生成反馈包。"));
                    return;
                }
            }
            if (coordinator.IsCurrent(capturedEpoch))
            {
                var result = await RescueWork(T("核对清单并写入 ZIP"), true, _ => PluginTools.CreateRescuePackage(bin, output, key, withNotes, withLogs, preview.Digest));
                if (!stopped)
                {
                    RescueResult(result);
                    string savedZip = ExtractSavedZipPath(result, output);
                    RecordLocalSave(T("救援反馈"), T("紧急救援反馈包已生成至本机（未上传）"), savedZip, CGreen);
                }
            }
        }
        catch (OperationCanceledException) { if (!stopped) RescueResult(T("已取消预览，未生成反馈包。")); }
        catch (Exception e) { if (!stopped) RescueResult(T("反馈未完成 · ") + e.Message); }
    }
}
