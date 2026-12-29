using System.Globalization;
using System.Windows.Input;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

public partial class EraWindow
{
    static string NumberText(decimal n) => n.ToString("G29", CultureInfo.InvariantCulture);

    static string LimitsText(Field f) => f.Kind == "bool" ? T("0 关 / 1 开") :
        f.Unit == "枚举" ? string.Join(" / ", f.Options.Select(x => $"{x.Value} {f.OptionLabel(x.Value, x.Key)}")) :
        f.Allowed.Length > 0 ? string.Join(" / ", f.Allowed) :
        (f.Kind.EndsWith("_zero_or") ? T("0 或 ") : "") + $"{f.Min} ～ {f.Max}" +
        (f.Kind == "int_lt" ? T("（不含上限）") : "") + (f.RateFloor > 0 ? T(" 非零至少 {0}", f.RateFloor) : "");

    static string ReloadExplain(string reload) => reload switch
    {
        "热读" => T("保存后当场生效"),
        "重挂" => T("保存后当场生效"),
        "重启" => T("需重启游戏生效"),
        "启停" => T("保存后当场生效"),
        "登记" => T("需重启游戏生效"),
        "派生" => T("保存后当场生效"),
        _ => reload
    };

    static string ReloadColor(string reload) => reload switch
    {
        "热读" => "#6CC47E",
        "重挂" => "#68B8DC",
        "派生" => "#78C8BE",
        "启停" => "#DFC058",
        "登记" => "#989EE8",
        "重启" => "#E89248",
        _ => "#A8A8A8"
    };

    static string UnitSuffix(Field f) =>
        string.IsNullOrWhiteSpace(f.Unit) || f.Unit is "开关" or "无" or "-" or "系数" or "档位" or "级别"
            ? ""
            : " " + f.DisplayUnit;

    string DetailsFor(Value v, string? caption = null, decimal? target = null, string? summaryOverride = null, bool includeConflict = true)
    {
        var f = v.F;
        string summary = summaryOverride ?? f.DisplayHint ?? f.DisplayEffect;
        var lines = new List<string>();
        if (IsSpecialModHighlight(f)) lines.Add(SpecialModHighlightNote);
        if (IsHighHzNormalizationBase(f)) lines.Add(HighHzNormalizationNote);
        if (!string.IsNullOrWhiteSpace(summary)) lines.Add(summary);
        if (includeConflict && PossibleConflictNote(v) is { } conflict) lines.Add(conflict);

        if (caption != null)
        {
            if (Is(caption, "未识别锁定"))
                lines.Add(T("状态：未识别到插件，暂不可修改"));
            else if (Is(caption, "覆盖锁定"))
                lines.Add(T("状态：已由 [666] 锁定（{0}）", f.Label(LockedValue(f))));
            else if (f.Kind == "bool" && target.HasValue)
                lines.Add(T("操作：{0}（目标：{1}）", caption, f.Label(target.Value)));
            else if (target.HasValue)
                lines.Add(T("目标：{0}  {1}{2}", caption, NumberText(target.Value), UnitSuffix(f)));
            else
                lines.Add(T("操作：{0}", caption));
        }

        if (OverrideLocked)
        {
            string effText = f.Kind == "bool" ? f.Label(LockedValue(f)) : $"{NumberText(LockedValue(f))}{UnitSuffix(f)}";
            string origText = f.Kind == "bool" ? f.Label(v.Current) : $"{NumberText(v.Current)}{UnitSuffix(f)}";
            lines.Add(T("救援生效：{0}  │  个人 INI：{1}（可直接编辑保存，解除救援后生效）", effText, origText));
        }
        else if (f.Kind == "bool")
        {
            string curLabel = f.Label(v.Current);
            string diff = v.Changed ? T("（原 {0}，{1}）", f.Label(v.Opening), (Live ? T("未保存") : T("预览"))) : "";
            lines.Add(T("当前：{0}{1}  │  默认：{2}", curLabel, diff, f.Label(f.Default)));
        }
        else
        {
            string unit = UnitSuffix(f);
            string diff = v.Changed ? T("（原 {0}，{1}）", NumberText(v.Opening), (Live ? T("未保存") : T("预览"))) : "";
            string curTail = (unit.Length > 0 ? unit.TrimStart() + " " : "") + (diff.Length > 0 ? diff + " " : "");
            lines.Add(T("当前 {0} {1}│  默认 {2}{3}", NumberText(v.Current), curTail, NumberText(f.Default), unit));
        }

        if (f.Kind == "bool")
            lines.Add(T("生效时机：{0}", ReloadExplain(f.Reload)));
        else
        {
            string unitTag = string.IsNullOrWhiteSpace(f.Unit) || f.Unit is "无" or "-" ? "" : T("（{0}）", f.DisplayUnit);
            lines.Add(T("范围：{0}{1}  │  {2}", LimitsText(f), unitTag, ReloadExplain(f.Reload)));
        }

        return string.Join("\n", lines);
    }

    void DescribeButton(Button button, Row row, Value v, string caption, decimal? target = null)
    {
        string? effectiveCaption = StandbyLocked ? T("未识别锁定") : caption;
        decimal? effectiveTarget = StandbyLocked ? LockedValue(v.F) : target;
        var tooltipBody = DetailsFor(v, effectiveCaption, effectiveTarget, includeConflict: true);
        var focusBody = DetailsFor(v, effectiveCaption, effectiveTarget, includeConflict: false);
        button.ToolTip = $"{row.Title}  /  {ChildLabel(v)}\n{tooltipBody}";
        ToolTipService.SetInitialShowDelay(button, 180);
        ToolTipService.SetShowOnDisabled(button, true);
        button.MouseEnter += (_, _) => ShowInfo(row, v, focusBody);
        button.GotKeyboardFocus += (_, _) => ShowInfo(row, v, focusBody);
    }

    void DescribeSwitch(Button button, Row row, Value v) =>
        DescribeButton(button, row, v, v.Current == 1 ? T("点击关闭") : T("点击开启"), 1 - v.Current);

    void ShowInfo(Row row, Value v, string? body = null)
    {
        activeRow = row;
        var f = v.F;
        if (!detailed && f.Key == "CoopDiagMask")
        {
            SetInfo(T("联机范围"), T("联机诊断记录"), T("开会记录全部联机诊断类别，关会停止记录这些类别。联机功能不受影响。要单独选择记录类别，请切到详细版。"), v.Lock);
            return;
        }
        var warns = new List<string>();
        if (!string.IsNullOrWhiteSpace(f.DisplaySaveWarning))
            warns.Add(f.DisplaySaveWarning.Trim());
        if (v.Lock != null)
            warns.Add(T("当前只读：") + v.Lock);
        else if (v.Warning != null)
            warns.Add("⚠ " + v.Warning);
        if (v.OutOfRange && v.F.RangeWarning(v.Current) is string rangeWarn &&
            (v.Warning == null || !v.Warning.Contains(rangeWarn, StringComparison.Ordinal)))
            warns.Add("⚠ " + rangeWarn);

        bool parentMentioned = false;
        if (!ConfigLocked && WaitingForGroup(row, v))
        {
            warns.Add(T("本组「{0}」当前关闭：此处设置会保留，开启本组开关后才会生效。", row.Title));
            parentMentioned = true;
        }
        if (row.Switch.F.Parent is not ("" or "-") && draft.Values.TryGetValue((v.Schema.Section, row.Switch.F.Parent), out var parent)
            && parent.Current == 0 && !(parentMentioned && parent.Title == row.Title))
            warns.Add(T("上级「{0}」当前关闭，需先开启上级后本项才会生效。", parent.Title));

        if (StandardRescue.Terrain(row.Switch.F.Key))
            warns.Add(OverrideLocked ? RescueStatus : LocalGateBlocked
                ? T("联机监测已关闭，地形功能暂停。") : StandardRescue.Risk);
        if (HighHzNormalizationOffWarning(row.Switch.F) is { } hzOffWarn)
            warns.Add(hzOffWarn);
        if (PossibleConflictNote(v) is { } conflict)
            warns.Add(conflict);
        if (row.Switch.F.Key == "AutoAWD" && new[] { "AutoAwdDirtRoad", "AutoAwdMud", "AutoAwdIce",
            "AutoAwdWater", "AutoAwdSlip", "AutoAwdSlope" }.All(k => draft.Values[("SR_Tweaks", k)].Current == 0))
            warns.Add(T("尚未开启任何自动四驱触发路况，开启至少一项后才会自动介入。"));
        if (StandbyLocked)
            warns.Add(T("未识别到插件：当前仅可浏览，请前往右上角「设置终端」安装插件或指定游戏目录。"));
        else if (OverrideLocked)
            warns.Add(T("▲ [666] 救援模式进行中：仍可直接编辑并保存个人 INI，改动将于解除救援后生效。"));
        if (!string.IsNullOrEmpty(session.EngineNotice))
            warns.Add("ℹ " + session.EngineNotice);

        string displayBody = body ?? DetailsFor(v, includeConflict: false);
        if (v != row.Switch)
        {
            var extraLines = new List<string>();
            if (IsHighHzNormalizationBase(row.Switch.F) && !displayBody.Contains(HighHzNormalizationNote, StringComparison.Ordinal))
                extraLines.Add(HighHzNormalizationNote);
            if (!string.IsNullOrWhiteSpace(row.Switch.F.DisplayEffect) &&
                !displayBody.Contains(row.Switch.F.DisplayEffect, StringComparison.Ordinal))
                extraLines.Add(T("主开关「{0}」：{1}", row.Title, row.Switch.F.DisplayEffect));
            if (extraLines.Count > 0)
                displayBody = string.IsNullOrWhiteSpace(displayBody)
                    ? string.Join("\n", extraLines)
                    : displayBody + "\n" + string.Join("\n", extraLines);
        }

        string meta = $"{v.Schema.Name} · {ChildLabel(v)}";
        SetInfo($"[{row.Id:00}] {row.Title}", meta, displayBody, warns.Count > 0 ? string.Join("\n", warns) : null);
    }
}
