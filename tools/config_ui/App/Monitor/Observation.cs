using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

public partial class EraWindow
{
    readonly DispatcherTimer monitorTimer = new() { Interval = TimeSpan.FromSeconds(2) };
    bool monitorStarted;
    bool observing => coordinator.IsChannelActive(RuntimeChannel.MonitorPoll);
    bool stopped => coordinator.IsStopped;

    void StartMonitor()
    {
        if (monitorStarted || !host.EnableBackgroundMonitor) return;
        monitorStarted = true;
        monitorTimer.Tick += (_, _) => coordinator.FireAndForget(PollMonitorOnceAsync);
        monitorTimer.Start();
        coordinator.FireAndForget(PollMonitorOnceAsync);
    }

    async Task PollMonitorOnceAsync()
    {
        var outcome = await workspace.PollMonitorOnceAsync();
        if (!outcome.Executed || outcome.Stale || stopped || EditingCopy) return;
        ObserveChange(outcome.Previous, outcome.Observation);
        drawMonitor?.Invoke();
        UpdateRescueLine();
        if (outcome.Alert)
            LogOp("运行监测", "检测到异常退出，打开 [27] 查看现场", COrange, outcome.Observation.Notice);
    }
}
