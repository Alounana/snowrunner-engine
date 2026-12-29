using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Media;

public partial class EraWindow
{
    readonly List<string> history = [];
    int historyIndex = -1;
    string historyDraft = "";
    void ClearCmd(bool refresh = true)
    {
        if (searchDebounceTimer?.IsEnabled == true)
        {
            searchDebounceTimer.Stop();
            TrackPlace();
        }
        imeComposing = false;
        cmdUserTyping = false;
        suppressFilter = true;
        CmdInput.Clear();
        suppressFilter = false;
        historyIndex = -1;
        if (refresh) Refresh();
    }

    void OnCmdKeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Enter) { RunCommand(); e.Handled = true; }
        else if (e.Key == Key.Up && history.Count > 0)
        {
            if (historyIndex == -1) { historyDraft = CmdInput.Text; historyIndex = history.Count - 1; }
            else if (historyIndex > 0) historyIndex--;
            suppressFilter = true;
            CmdInput.Text = history[historyIndex];
            CmdInput.CaretIndex = CmdInput.Text.Length;
            suppressFilter = false;
            e.Handled = true;
        }
        else if (e.Key == Key.Down && historyIndex != -1)
        {
            suppressFilter = true;
            if (historyIndex < history.Count - 1) { historyIndex++; CmdInput.Text = history[historyIndex]; }
            else { historyIndex = -1; CmdInput.Text = historyDraft; }
            CmdInput.CaretIndex = CmdInput.Text.Length;
            suppressFilter = false;
            e.Handled = true;
        }
        else if (e.Key is Key.Back or Key.Delete or Key.ImeProcessed ||
                 (Keyboard.Modifiers is ModifierKeys.None or ModifierKeys.Shift && e.Key is >= Key.A and <= Key.Z or >= Key.D0 and <= Key.D9 or Key.Space))
        {
            cmdUserTyping = true;
        }
    }

    bool IsRegisteredNumericCommand(string[] parts)
    {
        if (parts.Length is not (1 or 2) || !parts[0].All(char.IsDigit) || !int.TryParse(parts[0], out int id))
            return false;
        if (parts.Length == 1)
        {
            if (id is 0 or (>= 10 and <= 12) or (>= 20 and <= 22) or (>= 25 and <= 38)
                or (>= 100 and <= 111) or 666 or (>= 900 and <= 904) or 999)
                return true;
            return rows.Any(r => r.Id == id);
        }
        if (id == 23) return parts[1].All(char.IsDigit) && int.TryParse(parts[1], out int lvl) && lvl is >= 0 and <= 3;
        if (id == 28) return parts[1].All(char.IsDigit) && int.TryParse(parts[1], out _);
        if (id is >= 29 and <= 38) return parts[1].All(char.IsDigit);
        return rows.Any(r => r.Id == id) && (parts[1].All(char.IsDigit) || IniEntry.Number(parts[1], out _));
    }

    bool IsCommandText(string raw)
    {
        var t = raw.Trim();
        if (t.Length == 0) return false;
        var lower = t.ToLowerInvariant();
        if (lower is "diff" or "undo" or "reset" or "clear" or "exit" or "quit" or "help" or "?" or "home" or "reload" or "f9" or "ctrl+f9")
            return true;
        var parts = t.Split(' ', StringSplitOptions.RemoveEmptyEntries);
        return IsRegisteredNumericCommand(parts);
    }

    void RunCommand()
    {
        if (ActiveScope != null) return;
        DismissInlineEditor(commit: true, refresh: false);
        searchDebounceTimer?.Stop();
        imeComposing = false;
        var raw = CmdInput.Text.Trim();
        if (raw.Length == 0) return;
        if (history.Count == 0 || history[^1] != raw)
        {
            history.Add(raw);
            if (history.Count > 24) history.RemoveAt(0);
        }
        historyIndex = -1;
        historyDraft = "";

        var lower = raw.ToLowerInvariant();
        if (lower == "904") { ClearCmd(); DoDefaults(); return; }
        if (lower == "903") { ClearCmd(); SaveLive(); return; }
        if (lower is "diff" or "900") { ClearCmd(); OpenDiff(); return; }
        if (lower is "undo" or "901") { ClearCmd(refresh: !draft.CanUndo); DoUndo(); return; }
        if (lower is "reset" or "902") { ClearCmd(refresh: CountTotalChanges() == 0 && !draft.CanUndo); DoReset(); return; }
        if (lower is "clear") { ClearDetailFilters(); selectedGroup = null; ClearCommonFilters(); ClearCmd(); LogOp(T("筛选"), T("已清空筛选条件"), CBlue); return; }
        if (lower is "exit" or "quit" or "999") { Close(); return; }
        if (lower is "home" or "000" or "0") { ListScroll.ScrollToTop(); navIndex = 0; ClearCommonFilters(); ClearCmd(); LogOp(T("切页"), T("进入 [000] 主界面"), CBlue); return; }
        if (lower is "reload" or "f9" or "ctrl+f9") { ClearCmd(); RequestReload(); return; }
        if (lower is "help" or "?")
        {
            string helpBody = T(
                "【功能开关与搜索】\n" +
                "· 输入功能编号（如 01、200）：直接打开或关闭该功能\n" +
                "· 输入「编号 档位」（如 01 3）：直接切换快捷调节档位\n" +
                "· 输入中文或英文关键词：实时模糊与近义搜索（如 无敌、避震、魔改、自动降档）\n\n" +
                "【主控与模块】\n" +
                "· 000 / home：回到主界面\n" +
                "· 10 / 11 / 12：开关物理 / 驾驶与越野 / 联机模块总开关\n" +
                "· 25 / reload：立即重载游戏配置（等同游戏内 Ctrl+F9）\n" +
                "· 26：立即抓拍黑匣子快照  ·  27：打开运行监测  ·  666：紧急救援\n\n" +
                "【页面直达】\n" +
                "· 100：全部配置  ·  101~107：7 个常规功能大类\n" +
                "· 108：特殊情况下可以开启（含魔改软胎防倒溜）\n" +
                "· 109：模块与快捷键  ·  110：黑匣子与日志  ·  111：演出设置\n\n" +
                "【编辑与快捷操作】\n" +
                "· 900 / diff：查看待保存改动  ·  901 / undo：撤销一步（Ctrl+Z）\n" +
                "· 902 / reset：放弃未保存修改  ·  903：保存配置  ·  904：恢复默认配置\n" +
                "· clear：清空筛选条件  ·  999 / exit：退出配置终端\n" +
                "· 快捷键：Ctrl+F 聚焦搜索 · ↑↓ 历史指令 · Esc 清空或返回");
            ClearCmd(refresh: lastNavWasSearching);
            LogOp(T("帮助"), T("已打开终端指令帮助（01 开关 · 01 3 切档 · 100~111 切页 · 666 救援）"), CBlue, T("按 0 / Enter / Esc 关闭帮助弹窗"));
            ShowCmdEcho(T("[帮助] 已打开终端指令帮助（按 0 / Enter / Esc 关闭）"), CBlue);
            _ = ShowNoticeAsync(T("终端指令帮助"), helpBody, EraDialogTone.Restore, T("关闭帮助"), "⟦ HELP ⟧");
            return;
        }

        var parts = raw.Split(' ', StringSplitOptions.RemoveEmptyEntries);
        if (IsRegisteredNumericCommand(parts) && int.TryParse(parts[0], out int id))
        {
            if (id is >= 29 and <= 38)
            {
                navIndex = RecorderNavIndex;
                ClearCommonFilters();
                RecorderCommand(id, parts.Length == 2 ? parts[1] : null);
                ClearCmd();
                return;
            }
            if (id == 28)
            {
                navIndex = RecorderNavIndex;
                ClearCommonFilters();
                ListScroll.ScrollToTop();
                if (parts.Length == 2 && int.TryParse(parts[1], out int mib)) SetHistoryLimit(mib, null);
                else LogOp(T("黑匣子"), T("输入 28 加空格和容量，例如 28 256，单位 MiB。"), CBlue);
                ClearCmd();
                return;
            }
            if (parts.Length == 1 && id == 27) { ClearCmd(); OpenMonitor(); return; }
            if (parts.Length == 1 && id == 26) { navIndex = 0; ListScroll.ScrollToTop(); ClearCmd(); RequestCapture(); return; }
            if (parts.Length == 1 && id == 25) { ClearCmd(); RequestReload(); return; }
            if (parts.Length == 1 && id == 111) { OpenEffects(); return; }
            if (parts.Length == 1 && id == 110) { navIndex = RecorderNavIndex; ClearCommonFilters(); ListScroll.ScrollToTop(); ClearCmd(); return; }
            if (parts.Length == 1 && id == 666) { ClearCmd(); OpenRedModal(); return; }
            if (parts.Length == 1 && id is >= 100 and <= 109)
            {
                ListScroll.ScrollToTop();
                selectedGroup = null;
                navIndex = id - 99;
                ClearCommonFilters();
                LogOp(T("切页"), T("进入 [{0}] {1}", id, configPageNames[navIndex - 1]), CBlue);
                ClearCmd();
                return;
            }
            if (parts.Length == 1 && id is >= 10 and <= 12) { ToggleModule(id); ClearCmd(); return; }
            if (parts.Length == 1 && id == 20) { ToggleBb(20); ClearCmd(); return; }
            if (parts.Length == 1 && id == 21) { ToggleBb(21); ClearCmd(); return; }
            if (parts.Length == 1 && id == 22) { ToggleBb(22); ClearCmd(); return; }
            if (id == 23 && parts.Length == 2 && int.TryParse(parts[1], out int lvl) && lvl is >= 0 and <= 3)
            {
                SetDiagLevel(lvl); ClearCmd(); return;
            }
            if (rows.FirstOrDefault(r => r.Id == id) is { } row)
            {
                if (ConfigLocked)
                {
                    ClearCmd();
                    DenyEdit(null, $"[{row.Id:00}] {row.Title}");
                    return;
                }
                ClearCommonFilters();
                ClearDetailFilters();
                if (selectedGroup != row) selectedGroup = null;
                if (navIndex == 0 || navIndex > 1 && navIndex != row.Page + 2) navIndex = row.Page + 2;
                if (parts.Length == 1) ApplyChoice(row);
                else if (row.Quick is { } q)
                {
                    if (parts[1].All(char.IsDigit) && int.TryParse(parts[1], out int n) && n >= 1 && n <= q.F.Options.Count)
                        ApplyChoice(row, q.F.Options.Values.ElementAt(n - 1));
                    else if (IniEntry.Number(parts[1], out decimal rawVal) && q.F.CanWriteRaw(rawVal))
                        ApplyChoice(row, rawVal);
                    else
                    {
                        LogOp(T("错误"), T("该项数值或档位无效，请输入有效数字或点选可用选项。"), CRed);
                        ShowCmdEcho(T("[错误] [{0:00}] {1} 数值或档位无效。", row.Id, row.Title), CRed, shake: true);
                    }
                }
                else
                {
                    LogOp(T("错误"), T("该项不支持快捷数值，请直接输入编号切换开关。"), CRed);
                    ShowCmdEcho(T("[错误] [{0:00}] {1} 不支持快捷档位。", row.Id, row.Title), CRed, shake: true);
                }
                ClearCmd();
                return;
            }
        }

        if (navIndex == 0) navIndex = 1;
        ClearCommonFilters();
        ListScroll.ScrollToTop();
        LogOp(T("筛选"), T("按关键词「{0}」筛选参数", raw), CBlue, T("按 Esc 清空并返回"));
        Refresh();
    }
}
