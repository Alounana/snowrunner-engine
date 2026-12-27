using System.Windows;
using System.Windows.Controls;

public partial class EraWindow
{
    // Captions only. The catalog owns the field type, options, default and range.
    static string SimpleName(Value v) => v.F.Key switch
    {
        "SuspensionStrengthScale" => "悬挂强度",
        "SuspensionDampingScale" => "悬挂阻尼",
        "WaterDrag" => "车身水阻",
        "WaterBuoyancy" => "车身浮力",
        "MudDrag" => "车身泥阻",
        "MudSupport" => "泥地支撑",
        "HydraulicForceScale" => "液压力",
        "WheelWaterScale" => "车轮水阻",
        "WheelWaterBuoyancy" => "车轮浮力",
        "WheelMudScale" => "车轮泥阻",
        "WheelMudSupport" => "车轮泥地支撑",
        "WheelWaterThrustScale" => "车轮水中推力",
        "WheelMudThrustScale" => "车轮泥中推力",
        "ContactFrictionScale" => "接触摩擦",
        "ContactBounceScale" => "接触回弹",
        "WheelImpulseScale" => "车轮冲量",
        "CargoUnpackAngle" => "货物散落角",
        "EngineStallAngle" => "发动机熄火角",
        "CraneForceMult" => "吊机力量",
        "HighGearDownshiftDelay" => "高挡降挡延迟",
        "AutoAwdMudDepth" => "泥深阈值",
        "AutoAwdWaterDepth" => "水深阈值",
        "AutoAwdDisengageDelay" => "退出四驱延迟",
        "AutoAwdManualCooldown" => "手动干预冷却",
        "AutoShiftUpDelay" => "升挡延迟",
        "AutoShiftDownDelay" => "降挡延迟",
        "RetarderStrength" => "缓速器强度",
        "TowAssistThrottle" => "拖行辅助油门",
        "TowPullThrottle" => "牵引油门",
        "AirSteerRate" => "空中转向速率",
        "RoadLoadStrength" => "行驶阻力",
        "SuspSwayBar" => "防倾杆强度",
        "FrameTorsionDamping" => "车架扭转阻尼",
        "LevelAssistStrength" => "调平强度",
        "SteerHighMaxScale" => "高速转向幅度",
        "CornerLatGripAsphalt" => "铺装路侧向抓地",
        "CornerLatGripDirt" => "土路侧向抓地",
        "ScoutDriftRearGrip" => "侦察车后轮抓地",
        "MudBodyShallowSupport" => "浅泥车身支撑",
        "WaterEntryLift" => "入水抬升",
        "DriveOverspeed" => "最高车速软限幅",
        "PhysicsHz" => "物理步频",
        "SuspCompCurve" => "压缩阻尼",
        "SuspRebCurve" => "回弹阻尼",
        "SuspSpringCurve" => "弹簧曲线",
        "CoopDiagSummaryMs" => "汇总间隔",
        "CoopDiagMask" => "联机范围",
        "CoopDiagLevel" => "诊断级别",
        "AutoAwdDirtRoad" => "土路",
        "AutoAwdIce" => "冰面",
        "AutoAwdMud" => "泥地",
        "AutoAwdSlope" => "坡道",
        "AutoAwdSlip" => "打滑",
        "AutoAwdWater" => "涉水",
        "AutoShiftHandover" => "换挡交接",
        "AwdLoadFuel" => "四驱负载油耗",
        "DiffLockUnifyOpenFloor" => "开放差速下限",
        "FixOpenOverspeedDrag" => "修正未锁差速时的拖拽",
        "ScoutDrift" => "侦察车漂移",
        "SteerAngleLimit" => "转向限角",
        "SteerRateLimit" => "转向限速",
        "FrameDynamic" => "动态车架",
        "Skyhook" => "天棚阻尼",
        "LevelAssist" => "车身调平",
        "SuspForce" => "悬挂力模式",
        "SuspBumpStops" => "行程限位",
        "SuspDampingZones" => "分区阻尼",
        "SuspEnergyStop" => "落地能量限制",
        "SuspFastCompression" => "快速压缩",
        "SuspLoadCurve" => "载荷曲线",
        "SuspRepairSync" => "维修同步",
        "SuspSplitDamping" => "分离阻尼",
        "SuspStockReturn" => "原厂行程回归",
        "SuspTravelBrake" => "行程制动",
        "SuspZener" => "黏弹阻尼",
        "TerrainFlowFastCarry" => "高速补速",
        "TerrainFlowForward" => "前进补速",
        "TerrainFlowFrontOnly" => "仅前轮",
        "TerrainFlowLossOnly" => "仅补损失",
        "TerrainFlowRecovery" => "速度恢复",
        "TerrainSeamGuard" => "地形接缝保护",
        "StaticSurfFrictionFix" => "静态摩擦",
        "StaticSurfRestitutionFix" => "静态回弹",
        "WaterBodyRamp" => "车身入水渐变",
        "WaterCornerSampling" => "车身四角采样",
        "ImpactBodyRise" => "抑制上冲",
        "ImpactFrameRelease" => "车架分离缓冲",
        "ImpactRotation" => "旋转缓冲",
        "ImpactSideFriction" => "侧擦摩擦",
        "CoopAutoBuffer" => "自动缓冲",
        "CoopDiagAutoExport" => "自动导出",
        "CoopDiagKeepOnToggle" => "临时停用时保留诊断",
        "CoopFixMq1Spin" => "空包风暴修正",
        "CoopKeepUnreliableQueue" => "保留非可靠队列",
        "CoopNullSlot5bFix" => "空槽保护",
        "CoopPeerOob5cFix" => "连接槽越界保护",
        "CoopRemoteWheelSleep" => "远车轮休眠",
        "CoopReplFairQueue" => "公平队列",
        "CoopStrictTeleport" => "严格传送判定",
        "CoopTrailerStiffFix" => "拖车刚度修正",
        "EventLog" => "事件日志",
        "HotkeyBeep" => "按键提示音",
        "LogBootMiB" => "启动容量",
        "LogPhysicsMiB" => "物理容量",
        "LogTweaksMiB" => "车辆调整容量",
        "LogCoopMiB" => "联机容量",
        "LogTraceMiB" => "跟踪容量",
        "LogConflictMiB" => "冲突诊断容量",
        "LogOffroadMiB" => "越野概况容量",
        "LogStepsMiB" => "物理步容量",
        "LogRutsMiB" => "车辙容量",
        "LogSoilMiB" => "土壤容量",
        "HistorySessions" => "历史局数",
        "IncidentDays" => "现场保留期",
        "PhysicsAutoCapture" => "物理自动抓拍",
        "AutoCaptureCount" => "自动抓拍上限",
        "ManualCaptureCount" => "手动抓拍上限",
        "CaptureCooldownSec" => "同类抓拍冷却",
        "HistoryLimitMiB" => "历史容量",
        "ManualSnapshotHotkey" => "手动抓拍",
        "ReloadHotkey" => "重读配置",
        "ToggleHotkey" => "切换模块",
        _ => v.F.Key
    };

    // Some children (e.g. FrameDynamic) share the section but do not require its switch.
    static bool WaitingForGroup(Row row, Value v) => !row.On && v.F.When.Any(clause =>
        clause is [{ Op: "=", Value: 1 } term] && term.Key == row.Switch.F.Key);

    static string ChildLabel(Value v) => SimpleName(v) == v.F.Key ? v.F.Key : $"{SimpleName(v)} · {v.F.Key}";

    void ChangeChild(Row row, Value value, decimal target)
    {
        if (ConfigLocked) { DenyEdit(null, SimpleName(value)); return; }
        if (ActiveScope != null || !value.Available || !value.F.CanWriteRaw(target)) return;
        activeRow = row;
        draft.Set(value, target, value.CanAppend);
        LogOp(value.F.Kind == "bool" ? "开关" : "档位",
            $"{row.Title} · {SimpleName(value)} → {value.F.Label(target)}", value.OutOfRange ? COrange : CGold);
        Refresh();
        ShowInfo(row, value);
    }

    void AddChildOptions(DockPanel panel, Row row, Value v)
    {
        bool sb = StandbyLocked;
        bool ov = OverrideLocked;
        bool locked = ConfigLocked;
        decimal current = locked ? LockedValue(v.F) : v.Current;
        var f = v.F;
        if (IsExpanded(row))
        {
            var hint = Txt($"{f.Key} · {f.Hint ?? f.Effect}", sb ? "#747880" : "#999999", 12, wrap: true);
            DockPanel.SetDock(hint, Dock.Bottom);
            panel.Children.Add(hint);
        }
        var line = new WrapPanel { VerticalAlignment = VerticalAlignment.Center };
        if (PossibleConflictInline(v) is { } childConflict)
        {
            var titleStack = new StackPanel { VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 8, 0) };
            var lbl = Txt($"└ {SimpleName(v)}", sb ? "#828890" : (v.Changed && !locked ? CGold : CText), 13);
            lbl.LineHeight = 17;
            lbl.LineStackingStrategy = LineStackingStrategy.BlockLineHeight;
            titleStack.Children.Add(lbl);

            var conflictSub = Txt("  " + childConflict, sb ? "#8E8468" : (ov ? "#B88460" : "#E8C060"), 9.5);
            conflictSub.LineHeight = 9.5;
            conflictSub.LineStackingStrategy = LineStackingStrategy.BlockLineHeight;
            conflictSub.TextTrimming = TextTrimming.CharacterEllipsis;
            conflictSub.Margin = new Thickness(0, 1, 0, 0);
            conflictSub.ToolTip = PossibleConflictNote(v);
            titleStack.Children.Add(conflictSub);
            line.Children.Add(titleStack);
        }
        else
        {
            line.Children.Add(Txt($"└ {SimpleName(v)}  ", sb ? "#828890" : (v.Changed && !locked ? CGold : CText), 13));
        }
        foreach (var (label, n) in f.Options)
        {
            var b = MakeBtn($"[{label}]", sb ? "#828890" : (ov ? "#C87878" : CText), () => ChangeChild(row, v, n));
            b.Tag = n;
            b.FontSize = 13;
            b.Margin = new Thickness(0, 1, 6, 1);
            MarkChoice(b, !locked && current == n);
            if (locked && current == n) b.Background = Ink(sb ? "#22252B" : "#2E0E0E");
            DescribeButton(b, row, v, label, n);
            line.Children.Add(b);
        }
        if (f.Allowed.Length == 0 && f.Unit != "枚举")
        {
            bool custom = !f.Options.ContainsValue(current);
            var edit = MakeBtn(custom ? $"[自定义 {NumberText(current)}]" : "[自定义]", sb ? "#828890" : (ov ? "#C87878" : CText), null);
            edit.Tag = v;
            edit.FontSize = 13;
            edit.Margin = new Thickness(0, 1, 6, 1);
            MarkChoice(edit, !locked && custom);
            DescribeButton(edit, row, v, "自定义", current);
            edit.Click += (_, _) => { if (CanInvoke(edit)) EditNumber(row, v, edit); };
            line.Children.Add(edit);
        }
        if (!locked && WaitingForGroup(row, v)) line.Children.Add(Txt(" 待启用", COrange, 12));
        if (!locked && v.OutOfRange) line.Children.Add(Txt(" ⚠超范围", COrange, 11.5));
        if (sb) line.Children.Add(Txt(" ⟦待⟧", "#7E848E", 12));
        else if (ov) line.Children.Add(Txt(" ⟦救援中·可改INI⟧", "#E89888", 11.5));
        panel.Children.Add(line);
    }
}
