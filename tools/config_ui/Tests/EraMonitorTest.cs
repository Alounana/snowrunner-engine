using System.Windows;
using System.Windows.Controls;

public partial class EraWindow
{
    void TestMonitorHistory(FrameworkElement root, string stem)
    {
        void Check(bool pass, string name)
        {
            if (!pass) throw new InvalidOperationException("运行记录 · " + name);
        }
        int Count() => monitorEntries.Children.Count;
        ResetMonitorHistory();
        ObserveChange(new("未启动","等待游戏","保持终端开启即可监测。"));
        ObserveChange(new("等待窗口","响应待确认","",true,Session:"one"));
        var normal = new PluginTools.Observation("运行中","心跳正常","",true,true,Session:"one");
        ObserveChange(normal);
        int count = Count();
        ObserveChange(normal with {});
        Check(Count() == count, "同状态去重");
        var stall = normal with { Game="疑似卡死", Stalled=true, Notice="窗口已连续 120 秒未响应。插件仍有近期心跳。" };
        ObserveChange(stall);
        ObserveChange(stall with { Notice=stall.Notice.Replace("120","122") });
        Check(Count() == count + 1 && lastNotice!.Text.Contains("122"), "连续时长更新");
        ObserveChange(normal);
        ObserveChange(normal with { Session="two" });
        Check(Count() == count + 3, "恢复和新会话");
        incident = new("已退出","已停止","退出码 0x00000011（17）\n未确认同局致命异常。",Alert:true,Archive:"fixture",Session:"two");
        ObserveChange(incident);
        drawMonitor!();
        UpdateLayout();
        var page = (Grid)MonitorPanel.Content;
        var left = (StackPanel)page.Children[0];
        var capBtn = RowButtons(left).Single(b => ReferenceEquals(b.Style, Resources["CaptureBtn"]) && (b.Content?.ToString()?.Contains("抓拍") ?? false));
        Check(capBtn.IsEnabled, "未运行游戏时监测页抓拍按钮仍可点击");
        Check(!RowButtons(left).Any(b => b.Content?.ToString()?.Contains("重载") ?? false), "运行监测页不显示立即重载配置按钮");
        Check(RowButtons(left).Any(b=>Equals(b.Content,"[日志占用与异常现场]")) &&
            RowButtons(left).Any(b=>Equals(b.Content,"[生成本局反馈包]") && b.IsVisible) &&
            RowButtons((FrameworkElement)page.Children[1]).Any(b=>Equals(b.Content,"⟨复制⟩")) &&
            RowButtons((FrameworkElement)page.Children[1]).Any(b=>Equals(b.Content,"⟨导出⟩")), "操作区位置");
        // 校验 MAGI 八态分类覆盖（离线 / 握手 / 正常 / 加载 / 仅游戏卡死 / 双端全卡死 / 插件失联 / 闪退与初始化中止）
        Check(ClassifyMonitorState(new("未启动","等待游戏","")) == MagiState.Offline, "MAGI 离线");
        Check(ClassifyMonitorState(new("等待窗口","响应待确认","",true)) == MagiState.Handshake, "MAGI 握手");
        Check(ClassifyMonitorState(normal) == MagiState.Normal, "MAGI 正常");
        Check(ClassifyMonitorState(normal with { Game="可能正在加载" }) == MagiState.Loading, "MAGI 加载");
        Check(ClassifyMonitorState(stall) == MagiState.Stalled, "MAGI 单卡死");
        Check(ClassifyMonitorState(stall with { Pulse=false, Engine="已响应 · 心跳待确认" }) == MagiState.BothStalled, "MAGI 双卡死");
        Check(ClassifyMonitorState(normal with { Pulse=false, Engine="已响应 · 心跳待确认" }) == MagiState.EngineLost, "MAGI 插件失联");
        Check(ClassifyMonitorState(incident) == MagiState.Crash &&
            ClassifyMonitorState(normal with { Pulse=false, Engine="初始化中止" }) == MagiState.Crash, "MAGI 闪退与中止");
        // 校验四态（简洁版 / 详细版 / 未识别版交互扫灰 / 紧急覆盖版护盾与冲击波）
        var magi = activeMagi!;
        Check(magi.CurrentMode == (detailed ? MagiMode.Detailed : MagiMode.Simple), "MAGI 常态模式");
        // 未识别版：灰尘粒子生成、鼠标扫清、轻点吹散与超时复原
        magi.Apply(normal, MagiMode.Standby, MagiPerf.Full);
        magi.Tick(0.016);
        Check(magi.CurrentMode == MagiMode.Standby && magi.DustTotalCount > 200 && magi.DustSettledCount == magi.DustTotalCount, "未识别态初始满灰");
        magi.SimulateDustPuff(new Point(220, 120));
        magi.Tick(0.033);
        Check(magi.DustSettledCount < magi.DustTotalCount, "未识别态点击吹散灰尘");
        for (int s = 0; s < 320; s++) magi.Tick(0.033); // ~10.5s：所有被吹飞灰尘应自动飘落复原
        Check(magi.DustSettledCount == magi.DustTotalCount, "未识别态灰尘自动复原");
        // 紧急覆盖版：待命护盾 / 满盾 / 单模块撤盾 / 双端撤盾留 LINK / 完全中断触发中心冲击波
        magi.Apply(new("未启动", "等待游戏", ""), MagiMode.Override, MagiPerf.Full);
        Check(magi.OverrideShieldTarget(0) > 0.4 && magi.OverrideShieldTarget(1) > 0.4 && magi.OverrideShieldTarget(2) > 0.4, "覆盖待命三盾就位");
        magi.Apply(normal, MagiMode.Override, MagiPerf.Full);
        Check(magi.OverrideShieldTarget(0) == 1.0 && magi.OverrideShieldTarget(1) == 1.0 && magi.OverrideShieldTarget(2) == 1.0, "覆盖正常三盾全开");
        for (int s = 0; s < 25; s++) magi.Tick(0.033);
        Check(magi.OverrideParticleCount > 0, "覆盖态生成外向来袭粒子");
        magi.Apply(stall, MagiMode.Override, MagiPerf.Full);
        Check(magi.OverrideShieldTarget(0) == 0.0 && magi.OverrideShieldTarget(1) == 1.0 && magi.OverrideShieldTarget(2) == 1.0, "覆盖仅游戏中断撤盾");
        magi.Apply(normal with { Pulse = false, Engine = "已响应 · 心跳待确认" }, MagiMode.Override, MagiPerf.Full);
        Check(magi.OverrideShieldTarget(0) == 1.0 && magi.OverrideShieldTarget(1) == 0.0 && magi.OverrideShieldTarget(2) == 1.0, "覆盖仅插件中断撤盾");
        magi.Apply(stall with { Pulse = false, Engine = "已响应 · 心跳待确认" }, MagiMode.Override, MagiPerf.Full);
        Check(magi.OverrideShieldTarget(0) == 0.0 && magi.OverrideShieldTarget(1) == 0.0 && magi.OverrideShieldTarget(2) > 0.4, "覆盖双端卡死留耦合残盾");
        magi.Apply(incident, MagiMode.Override, MagiPerf.Full);
        Check(magi.OverrideShieldTarget(0) == 0.0 && magi.OverrideShieldTarget(1) == 0.0 && magi.OverrideShieldTarget(2) == 0.0 && magi.OverrideShockwaveCount >= 2, "覆盖完全中断触发中心冲击波");
        // 还原回当前窗口真实模式继续截图与后续记录检查
        drawMonitor!();
        UpdateLayout();
        CaptureElement(root, stem+"-monitor-history.png");
        SetMonitorPage(false);
        count = Count();
        ObserveChange(normal with { Session="three" });
        OpenMonitor();
        UpdateLayout();
        Check(Count() == count+1 && monitorHistory.IsVisible, "后台追加与重新进入");
        RescueSwitch.Focus();
        RescueSwitch.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        Check(Monitoring && RedOverlay.IsVisible && RedSection2Title.Text.Contains(StandardRescue.Policy), "监测页救援");
        CloseRedModal();
        Check(Monitoring && RescueSwitch.IsKeyboardFocused, "监测页焦点返回");
        for(int i=0;i<520;i++) RecordMonitor("状态", $"记录 {i}", CBlue);
        UpdateLayout();
        Check(Count()==MonitorHistoryLimit && monitorHistory.ScrollableHeight>0 &&
            monitorHistory.ScrollableHeight-monitorHistory.VerticalOffset<1, "容量与跟随");
        monitorHistory.ScrollToVerticalOffset(180);
        UpdateLayout();
        double offset = monitorHistory.VerticalOffset;
        RecordMonitor("状态","回看时新增",CBlue);
        UpdateLayout();
        Check(!followMonitor && monitorHistory.VerticalOffset<offset, "回看不抢滚动");
        monitorHistory.ScrollToEnd();
        UpdateLayout();
        RecordMonitor("状态","恢复跟随",CBlue);
        UpdateLayout();
        Check(followMonitor && monitorHistory.ScrollableHeight-monitorHistory.VerticalOffset<1, "回到底部恢复跟随");
        ResetMonitorHistory();
        drawMonitor!();
        Check(Count()==1 && incident==null, "切换目标清理");
    }
}
