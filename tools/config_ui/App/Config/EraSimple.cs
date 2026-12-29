using System.Windows;
using System.Windows.Controls;

public partial class EraWindow
{
    // Captions only. The catalog owns the field type, options, default and range.
    static string SimpleName(Value v) => v.F.Key switch
    {
        "DriveTorque" => T("驱动扭矩倍率"),
        "EngineBrakeStrength" => T("发动机制动强度"),
        "AutoAwdEngageDelay" => T("自动四驱接通延迟"),
        "FuelMultiplier" => T("油耗倍率"),
        "DamageMultiplier" => T("碰撞伤害倍率"),
        "WaterDamageMultiplier" => T("进水伤害倍率"),
        "WaterPaddleThrust" => T("车轮划水推力"),
        "WinchReelMaxSpeed" => T("最高收绳速度"),
        "WinchStrengthScale" => T("最大拉力倍率"),
        "CraneLoadSpeedMult" => T("挂货吊臂速度"),
        "SuspensionStrengthScale" => T("悬挂强度"),
        "SuspensionDampingScale" => T("悬挂阻尼"),
        "WaterDrag" => T("车身水阻"),
        "WaterBuoyancy" => T("车身浮力"),
        "MudDrag" => T("车身泥阻"),
        "MudSupport" => T("泥地支撑"),
        "HydraulicForceScale" => T("液压力"),
        "WheelWaterScale" => T("车轮水阻"),
        "WheelWaterBuoyancy" => T("车轮浮力"),
        "WheelMudScale" => T("车轮泥阻"),
        "WheelMudSupport" => T("车轮泥地支撑"),
        "WheelWaterThrustScale" => T("车轮水中推力"),
        "WheelMudThrustScale" => T("车轮泥中推力"),
        "ContactFrictionScale" => T("接触摩擦"),
        "ContactBounceScale" => T("接触回弹"),
        "WheelImpulseScale" => T("车轮冲量"),
        "CargoUnpackAngle" => T("侧倾解包角度"),
        "EngineStallAngle" => T("侧翻熄火角度"),
        "CraneForceMult" => T("吊机力量"),
        "HighGearDownshiftDelay" => T("高挡降挡延迟"),
        "AutoAwdMudDepth" => T("泥深阈值"),
        "AutoAwdWaterDepth" => T("水深阈值"),
        "AutoAwdDisengageDelay" => T("退出四驱延迟"),
        "AutoAwdManualCooldown" => T("手动干预冷却"),
        "AutoShiftUpDelay" => T("升挡延迟"),
        "AutoShiftDownDelay" => T("降挡延迟"),
        "RetarderStrength" => T("缓速器强度"),
        "TowAssistThrottle" => T("拖行辅助油门"),
        "TowPullThrottle" => T("牵引油门"),
        "AirSteerRate" => T("空中转向速率"),
        "RoadLoadStrength" => T("空气阻力倍率"),
        "SuspSwayBar" => T("防倾杆强度"),
        "FrameTorsionDamping" => T("车架扭转阻尼"),
        "LevelAssistStrength" => T("调平强度"),
        "SteerHighMaxScale" => T("高速转向幅度"),
        "CornerLatGripAsphalt" => T("铺装路侧向抓地"),
        "CornerLatGripDirt" => T("土路侧向抓地"),
        "ScoutDriftRearGrip" => T("侦察车后轮抓地"),
        "MudBodyShallowSupport" => T("浅泥车身支撑"),
        "WaterEntryLift" => T("入水抬升"),
        "DriveOverspeed" => T("最高车速软限幅"),
        "PhysicsHz" => T("物理步频"),
        "SuspCompCurve" => T("压缩阻尼"),
        "SuspRebCurve" => T("回弹阻尼"),
        "SuspSpringCurve" => T("弹簧曲线"),
        "CoopDiagSummaryMs" => T("汇总间隔"),
        "CoopDiagMask" => T("联机范围"),
        "CoopDiagLevel" => T("诊断级别"),
        "AutoAwdDirtRoad" => T("土路"),
        "AutoAwdIce" => T("冰面"),
        "AutoAwdMud" => T("泥地"),
        "AutoAwdSlope" => T("坡道"),
        "AutoAwdSlip" => T("打滑"),
        "AutoAwdWater" => T("涉水"),
        "AutoShiftHandover" => T("换挡交接"),
        "AwdLoadFuel" => T("四驱负载油耗"),
        "DiffLockUnifyOpenFloor" => T("开放差速下限"),
        "FixOpenOverspeedDrag" => T("修正未锁差速时的拖拽"),
        "ScoutDrift" => T("侦察车漂移"),
        "SteerAngleLimit" => T("高速转向限角"),
        "SteerRateLimit" => T("高速转向限速"),
        "FrameDynamic" => T("动态车架"),
        "Skyhook" => T("天棚阻尼"),
        "LevelAssist" => T("车身调平"),
        "SuspForce" => T("悬挂力模式"),
        "SuspBumpStops" => T("行程限位"),
        "SuspDampingZones" => T("分区阻尼"),
        "SuspEnergyStop" => T("落地能量限制"),
        "SuspFastCompression" => T("快速压缩"),
        "SuspLoadCurve" => T("载荷曲线"),
        "SuspRepairSync" => T("维修同步"),
        "SuspSplitDamping" => T("分离阻尼"),
        "SuspStockReturn" => T("原厂行程回归"),
        "SuspTravelBrake" => T("行程制动"),
        "SuspZener" => T("黏弹阻尼"),
        "TerrainFlowFastCarry" => T("高速补速"),
        "TerrainFlowForward" => T("前进补速"),
        "TerrainFlowFrontOnly" => T("仅前轮"),
        "TerrainFlowLossOnly" => T("仅补损失"),
        "TerrainFlowRecovery" => T("速度恢复"),
        "TerrainSeamGuard" => T("地形接缝保护"),
        "StaticSurfFrictionFix" => T("静态摩擦"),
        "StaticSurfRestitutionFix" => T("静态回弹"),
        "WaterBodyRamp" => T("车身入水渐变"),
        "WaterCornerSampling" => T("车身四角采样"),
        "ImpactBodyRise" => T("抑制上冲"),
        "ImpactFrameRelease" => T("车架分离缓冲"),
        "ImpactRotation" => T("旋转缓冲"),
        "ImpactSideFriction" => T("侧擦摩擦"),
        "CoopAutoBuffer" => T("自动缓冲"),
        "CoopDiagAutoExport" => T("自动导出"),
        "CoopDiagKeepOnToggle" => T("临时停用时保留诊断"),
        "CoopFixMq1Spin" => T("空包风暴修正"),
        "CoopKeepUnreliableQueue" => T("保留非可靠队列"),
        "CoopNullSlot5bFix" => T("空槽保护"),
        "CoopPeerOob5cFix" => T("连接槽越界保护"),
        "CoopRemoteWheelSleep" => T("远车轮休眠"),
        "CoopReplFairQueue" => T("公平队列"),
        "CoopStrictTeleport" => T("严格传送判定"),
        "CoopTrailerStiffFix" => T("拖车刚度修正"),
        "EventLog" => T("事件日志"),
        "HotkeyBeep" => T("按键提示音"),
        "LogBootMiB" => T("启动容量"),
        "LogPhysicsMiB" => T("物理容量"),
        "LogTweaksMiB" => T("车辆调整容量"),
        "LogCoopMiB" => T("联机容量"),
        "LogTraceMiB" => T("跟踪容量"),
        "LogConflictMiB" => T("冲突诊断容量"),
        "LogOffroadMiB" => T("越野概况容量"),
        "LogStepsMiB" => T("物理步容量"),
        "LogRutsMiB" => T("车辙容量"),
        "LogSoilMiB" => T("土壤容量"),
        "HistorySessions" => T("历史局数"),
        "IncidentDays" => T("现场保留期"),
        "PhysicsAutoCapture" => T("物理自动抓拍"),
        "AutoCaptureCount" => T("自动抓拍上限"),
        "ManualCaptureCount" => T("手动抓拍上限"),
        "CaptureCooldownSec" => T("同类抓拍冷却"),
        "HistoryLimitMiB" => T("历史容量"),
        "ManualSnapshotHotkey" => T("手动抓拍"),
        "ReloadHotkey" => T("重读配置"),
        "ToggleHotkey" => T("切换模块"),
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
            var hint = Txt($"{f.Key} · {f.DisplayHint ?? f.DisplayEffect}", sb ? "#747880" : "#999999", 12, wrap: true);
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
        foreach (var (zhLabel, n) in f.Options)
        {
            string label = f.OptionLabel(n, zhLabel);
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
            var edit = MakeBtn(custom ? T("[自定义 {0}]", NumberText(current)) : T("[自定义]"), sb ? "#828890" : (ov ? "#C87878" : CText), null);
            edit.Tag = v;
            edit.FontSize = 13;
            edit.Margin = new Thickness(0, 1, 6, 1);
            MarkChoice(edit, !locked && custom);
            DescribeButton(edit, row, v, T("自定义"), current);
            edit.Click += (_, _) => { if (CanInvoke(edit)) EditNumber(row, v, edit); };
            line.Children.Add(edit);
        }
        if (!locked && WaitingForGroup(row, v)) line.Children.Add(Txt(T(" 待启用"), COrange, 12));
        if (!locked && v.OutOfRange) line.Children.Add(Txt(T(" ⚠超范围"), COrange, 11.5));
        if (sb) line.Children.Add(Txt(T(" ⟦待⟧"), "#7E848E", 12));
        else if (ov) line.Children.Add(Txt(T(" ⟦救援中·可改INI⟧"), "#E89888", 11.5));
        panel.Children.Add(line);
    }
}
