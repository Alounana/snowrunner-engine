using System.Threading;

/// <summary>
/// 独占写事务类型：同一时刻仅允许一个写事务活跃，用于保护磁盘状态与目标上下文。
/// </summary>
internal enum WriteOperationKind
{
    None,
    SaveConfig,
    SettingsMaintenance,
    RescueWrite,
    RescueCautiousSwitch,
    RescueDisableMaskSwitch,
    RescueScenePreserve,
    TargetSwitch,
    EvidenceWrite
}

/// <summary>
/// 可取消只读查询域：同域新查询或离页时自动取消前序在途读取。
/// </summary>
internal enum ReadDomain
{
    Rescue,
    Evidence,
    Settings
}

/// <summary>
/// 独立运行态并发通道：与配置写事务解耦，但同通道防重复重入并支持优雅排空。
/// </summary>
internal enum RuntimeChannel
{
    LiveCapture,
    LiveReload,
    MonitorPoll,
    ExternalConfigSync
}

internal readonly record struct OperationOutcome<T>(
    bool Ran,
    bool Succeeded,
    bool Cancelled,
    bool Stale,
    T? Value,
    Exception? Error,
    string? BlockedReason = null)
{
    public static OperationOutcome<T> Blocked(string reason) =>
        new(false, false, false, false, default, null, reason);

    public static OperationOutcome<T> Completed(T value, bool stale = false) =>
        new(true, !stale, false, stale, value, null);

    public static OperationOutcome<T> CanceledResult() =>
        new(true, false, true, false, default, null);

    public static OperationOutcome<T> Failed(Exception error) =>
        new(true, false, false, false, default, error);
}

/// <summary>
/// 统一前端操作与并发协调器（零 WPF 依赖）。
/// 取代分散在窗体上的 10+ 布尔锁，集中提供：
/// 1) 独占写事务租约与单一窗体关闭门禁；
/// 2) 命名域可取消只读查询及离页代数隔离；
/// 3) 独立运行态通道（抓拍/重载/监测）与无轮询排空；
/// 4) 目标代次（Epoch）校验与统一异常收敛。
/// </summary>
internal sealed class OperationCoordinator : IDisposable
{
    readonly object gate = new();
    readonly CancellationTokenSource shutdownCts = new();
    readonly Dictionary<ReadDomain, ReadSlot> readSlots = new();
    readonly Dictionary<RuntimeChannel, ChannelSlot> channelSlots = new();
    readonly Action<Exception>? unhandledErrorSink;

    WriteOperationKind activeWrite = WriteOperationKind.None;
    TaskCompletionSource<bool>? writeDrainTcs;
    long epoch;
    bool stopped;

    sealed class ReadSlot
    {
        public CancellationTokenSource? ActiveCts;
        public int ScopeGeneration;
        public long ActiveTokenId;
    }

    sealed class ChannelSlot
    {
        public bool Active;
        public TaskCompletionSource<bool>? DrainTcs;
    }

    public OperationCoordinator(Action<Exception>? unhandledErrorSink = null)
    {
        this.unhandledErrorSink = unhandledErrorSink;
        foreach (ReadDomain domain in Enum.GetValues<ReadDomain>())
            readSlots[domain] = new ReadSlot();
        foreach (RuntimeChannel channel in Enum.GetValues<RuntimeChannel>())
            channelSlots[channel] = new ChannelSlot();
    }

    public event Action? StateChanged;

    public long Epoch
    {
        get { lock (gate) return epoch; }
    }

    public bool IsStopped
    {
        get { lock (gate) return stopped; }
    }

    public CancellationToken ShutdownToken => shutdownCts.Token;

    public WriteOperationKind ActiveWrite
    {
        get { lock (gate) return activeWrite; }
    }

    public bool HasActiveWrite => ActiveWrite != WriteOperationKind.None;

    /// <summary>
    /// 统一窗体关闭守卫：存在活跃写事务时阻止直接关闭，防止半写损坏磁盘状态。
    /// </summary>
    public bool CanCloseWindow => !HasActiveWrite;

    public bool IsWriteActive(WriteOperationKind kind) => ActiveWrite == kind;

    public bool IsReading(ReadDomain domain)
    {
        lock (gate) return readSlots[domain].ActiveCts != null;
    }

    public bool IsChannelActive(RuntimeChannel channel)
    {
        lock (gate) return channelSlots[channel].Active;
    }

    public bool IsRescueBusy
    {
        get
        {
            lock (gate)
            {
                return readSlots[ReadDomain.Rescue].ActiveCts != null ||
                    activeWrite is WriteOperationKind.RescueWrite
                        or WriteOperationKind.RescueCautiousSwitch
                        or WriteOperationKind.RescueDisableMaskSwitch
                        or WriteOperationKind.RescueScenePreserve;
            }
        }
    }

    public bool IsCurrent(long capturedEpoch)
    {
        lock (gate) return !stopped && epoch == capturedEpoch;
    }

    public long AdvanceEpoch()
    {
        long next;
        lock (gate)
        {
            epoch++;
            next = epoch;
        }
        NotifyStateChanged();
        return next;
    }

    public int CurrentScopeGeneration(ReadDomain domain)
    {
        lock (gate) return readSlots[domain].ScopeGeneration;
    }

    /// <summary>
    /// 离页或重新进入读取域：递增域代数并取消当前在途读取，使旧回调彻底隔离。
    /// </summary>
    public int InvalidateReadDomain(ReadDomain domain)
    {
        CancellationTokenSource? toCancel;
        int gen;
        lock (gate)
        {
            var slot = readSlots[domain];
            slot.ScopeGeneration++;
            gen = slot.ScopeGeneration;
            toCancel = slot.ActiveCts;
            slot.ActiveCts = null;
        }
        CancelQuietly(toCancel);
        NotifyStateChanged();
        return gen;
    }

    public void CancelRead(ReadDomain domain)
    {
        CancellationTokenSource? toCancel;
        lock (gate)
        {
            var slot = readSlots[domain];
            toCancel = slot.ActiveCts;
        }
        CancelQuietly(toCancel);
    }

    public bool TryBeginWrite(WriteOperationKind kind, out WriteLease? lease, bool allowIfReadingRescue = false)
    {
        if (kind == WriteOperationKind.None)
            throw new ArgumentException("Write operation kind must not be None.", nameof(kind));
        CancellationTokenSource? toCancel = null;
        lock (gate)
        {
            if (stopped || activeWrite != WriteOperationKind.None)
            {
                lease = null;
                return false;
            }
            if (kind is WriteOperationKind.RescueWrite
                    or WriteOperationKind.RescueCautiousSwitch
                    or WriteOperationKind.RescueDisableMaskSwitch
                    or WriteOperationKind.RescueScenePreserve &&
                readSlots[ReadDomain.Rescue].ActiveCts != null)
            {
                var slot = readSlots[ReadDomain.Rescue];
                slot.ScopeGeneration++;
                toCancel = slot.ActiveCts;
                slot.ActiveCts = null;
            }
            activeWrite = kind;
            writeDrainTcs = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
            lease = new WriteLease(this, kind, epoch);
        }
        CancelQuietly(toCancel);
        NotifyStateChanged();
        return true;
    }

    public bool TryBeginRead(ReadDomain domain, out ReadLease? lease, bool rejectIfWriteActive = true, bool cancelPrevious = true)
    {
        CancellationTokenSource? toCancel = null;
        lock (gate)
        {
            if (stopped)
            {
                lease = null;
                return false;
            }
            if (rejectIfWriteActive && activeWrite != WriteOperationKind.None)
            {
                lease = null;
                return false;
            }
            var slot = readSlots[domain];
            if (slot.ActiveCts != null)
            {
                if (!cancelPrevious)
                {
                    lease = null;
                    return false;
                }
                slot.ScopeGeneration++;
                toCancel = slot.ActiveCts;
                slot.ActiveCts = null;
            }
            var linked = CancellationTokenSource.CreateLinkedTokenSource(shutdownCts.Token);
            slot.ActiveCts = linked;
            long id = ++slot.ActiveTokenId;
            lease = new ReadLease(this, domain, linked, id, slot.ScopeGeneration, epoch);
        }
        CancelQuietly(toCancel);
        NotifyStateChanged();
        return true;
    }

    public bool TryBeginChannel(RuntimeChannel channel, out ChannelLease? lease)
    {
        lock (gate)
        {
            if (stopped)
            {
                lease = null;
                return false;
            }
            var slot = channelSlots[channel];
            if (slot.Active)
            {
                lease = null;
                return false;
            }
            slot.Active = true;
            slot.DrainTcs = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
            lease = new ChannelLease(this, channel, epoch);
        }
        NotifyStateChanged();
        return true;
    }

    /// <summary>
    /// 无轮询等待当前活跃独占写事务结束（若无活跃写事务则立即返回）。
    /// </summary>
    public Task WaitForActiveWriteAsync(CancellationToken ct = default)
    {
        Task? waitTask;
        lock (gate)
        {
            if (activeWrite == WriteOperationKind.None || writeDrainTcs == null) return Task.CompletedTask;
            waitTask = writeDrainTcs.Task;
        }
        return ct.CanBeCanceled ? waitTask.WaitAsync(ct) : waitTask;
    }

    /// <summary>
    /// 无轮询等待指定运行态通道当前在途调用结束（用于替代 Task.Delay 轮询）。
    /// </summary>
    public Task DrainChannelAsync(RuntimeChannel channel, CancellationToken ct = default)
    {
        Task? waitTask;
        lock (gate)
        {
            var slot = channelSlots[channel];
            if (!slot.Active || slot.DrainTcs == null) return Task.CompletedTask;
            waitTask = slot.DrainTcs.Task;
        }
        return ct.CanBeCanceled ? waitTask.WaitAsync(ct) : waitTask;
    }

    public async Task<OperationOutcome<T>> RunWriteAsync<T>(
        WriteOperationKind kind,
        Func<CancellationToken, Task<T>> work,
        Action<Exception>? onError = null)
    {
        if (!TryBeginWrite(kind, out var lease))
            return OperationOutcome<T>.Blocked(L10n.T("当前有未完成的写入操作，请稍候。"));

        using (var activeLease = lease!)
        {
            try
            {
                T value = await work(ShutdownToken);
                return OperationOutcome<T>.Completed(value, stale: !IsCurrent(activeLease.Epoch));
            }
            catch (OperationCanceledException)
            {
                return OperationOutcome<T>.CanceledResult();
            }
            catch (Exception ex)
            {
                ReportError(ex, onError);
                return OperationOutcome<T>.Failed(ex);
            }
        }
    }

    public async Task<OperationOutcome<T>> RunReadAsync<T>(
        ReadDomain domain,
        Func<CancellationToken, Task<T>> work,
        bool rejectIfWriteActive = true,
        Action<Exception>? onError = null)
    {
        if (!TryBeginRead(domain, out var lease, rejectIfWriteActive))
            return OperationOutcome<T>.Blocked(L10n.T("请等待当前操作结束。"));

        using (var activeLease = lease!)
        {
            try
            {
                T value = await work(activeLease.Token);
                activeLease.Token.ThrowIfCancellationRequested();
                bool stale = !activeLease.IsScopeCurrent || !IsCurrent(activeLease.Epoch);
                if (stale) return OperationOutcome<T>.CanceledResult();
                return OperationOutcome<T>.Completed(value);
            }
            catch (OperationCanceledException)
            {
                return OperationOutcome<T>.CanceledResult();
            }
            catch (Exception ex)
            {
                ReportError(ex, onError);
                return OperationOutcome<T>.Failed(ex);
            }
        }
    }

    public async Task<OperationOutcome<T>> RunChannelAsync<T>(
        RuntimeChannel channel,
        Func<CancellationToken, Task<T>> work,
        Action<Exception>? onError = null)
    {
        if (!TryBeginChannel(channel, out var lease))
            return OperationOutcome<T>.Blocked(L10n.T("操作正在进行中。"));

        using (var activeLease = lease!)
        {
            try
            {
                T value = await work(ShutdownToken);
                return OperationOutcome<T>.Completed(value, stale: !IsCurrent(activeLease.Epoch));
            }
            catch (OperationCanceledException)
            {
                return OperationOutcome<T>.CanceledResult();
            }
            catch (Exception ex)
            {
                ReportError(ex, onError);
                return OperationOutcome<T>.Failed(ex);
            }
        }
    }

    /// <summary>
    /// 用于替代 WPF 按钮/事件中的裸 async void 或 _ = Task，确保异常集中收敛不逃逸。
    /// </summary>
    public void FireAndForget(Func<Task> action, Action<Exception>? onError = null)
    {
        _ = RunGuardedAsync(action, onError);
    }

    public async Task RunGuardedAsync(Func<Task> action, Action<Exception>? onError = null)
    {
        try
        {
            await action();
        }
        catch (OperationCanceledException)
        {
            // Expected cancellation during shutdown or scope change.
        }
        catch (Exception ex)
        {
            ReportError(ex, onError);
        }
    }

    public void Stop()
    {
        List<CancellationTokenSource> toCancel = [];
        lock (gate)
        {
            if (stopped) return;
            stopped = true;
            epoch++;
            foreach (var slot in readSlots.Values)
            {
                slot.ScopeGeneration++;
                if (slot.ActiveCts != null)
                {
                    toCancel.Add(slot.ActiveCts);
                    slot.ActiveCts = null;
                }
            }
        }
        foreach (var cts in toCancel)
            CancelQuietly(cts);
        CancelQuietly(shutdownCts);
        NotifyStateChanged();
    }

    public void Dispose()
    {
        Stop();
        shutdownCts.Dispose();
    }

    void ReleaseWrite(WriteOperationKind kind)
    {
        TaskCompletionSource<bool>? drain = null;
        bool changed = false;
        lock (gate)
        {
            if (activeWrite == kind)
            {
                activeWrite = WriteOperationKind.None;
                drain = writeDrainTcs;
                writeDrainTcs = null;
                changed = true;
            }
        }
        drain?.TrySetResult(true);
        if (changed) NotifyStateChanged();
    }

    void ReleaseRead(ReadDomain domain, long tokenId, CancellationTokenSource cts)
    {
        bool changed = false;
        lock (gate)
        {
            var slot = readSlots[domain];
            if (slot.ActiveTokenId == tokenId && ReferenceEquals(slot.ActiveCts, cts))
            {
                slot.ActiveCts = null;
                changed = true;
            }
        }
        cts.Dispose();
        if (changed) NotifyStateChanged();
    }

    void ReleaseChannel(RuntimeChannel channel)
    {
        TaskCompletionSource<bool>? drain = null;
        bool changed = false;
        lock (gate)
        {
            var slot = channelSlots[channel];
            if (slot.Active)
            {
                slot.Active = false;
                drain = slot.DrainTcs;
                slot.DrainTcs = null;
                changed = true;
            }
        }
        drain?.TrySetResult(true);
        if (changed) NotifyStateChanged();
    }

    void ReportError(Exception ex, Action<Exception>? localSink)
    {
        try { localSink?.Invoke(ex); }
        catch { /* Local UI error reporter failed; fall through to global sink. */ }
        try { unhandledErrorSink?.Invoke(ex); }
        catch { /* Global sink must never crash caller. */ }
    }

    void NotifyStateChanged()
    {
        try { StateChanged?.Invoke(); }
        catch { /* Observer failure must not corrupt coordinator state. */ }
    }

    static void CancelQuietly(CancellationTokenSource? cts)
    {
        if (cts == null) return;
        try { cts.Cancel(); }
        catch (ObjectDisposedException) { }
    }

    public sealed class WriteLease : IDisposable
    {
        readonly OperationCoordinator owner;
        int disposed;

        internal WriteLease(OperationCoordinator owner, WriteOperationKind kind, long epoch)
        {
            this.owner = owner;
            Kind = kind;
            Epoch = epoch;
        }

        public WriteOperationKind Kind { get; }
        public long Epoch { get; }
        public bool IsCurrent => owner.IsCurrent(Epoch);

        public void Dispose()
        {
            if (Interlocked.Exchange(ref disposed, 1) == 0)
                owner.ReleaseWrite(Kind);
        }
    }

    public sealed class ReadLease : IDisposable
    {
        readonly OperationCoordinator owner;
        readonly ReadDomain domain;
        readonly CancellationTokenSource cts;
        readonly long tokenId;
        readonly int scopeGeneration;
        int disposed;

        internal ReadLease(OperationCoordinator owner, ReadDomain domain, CancellationTokenSource cts,
            long tokenId, int scopeGeneration, long epoch)
        {
            this.owner = owner;
            this.domain = domain;
            this.cts = cts;
            this.tokenId = tokenId;
            this.scopeGeneration = scopeGeneration;
            Epoch = epoch;
        }

        public CancellationToken Token => cts.Token;
        public long Epoch { get; }
        public int ScopeGeneration => scopeGeneration;
        public bool IsScopeCurrent => !owner.IsStopped && owner.CurrentScopeGeneration(domain) == scopeGeneration;
        public bool IsCurrent => owner.IsCurrent(Epoch) && IsScopeCurrent;

        public void Cancel() => CancelQuietly(cts);

        public void Dispose()
        {
            if (Interlocked.Exchange(ref disposed, 1) == 0)
                owner.ReleaseRead(domain, tokenId, cts);
        }
    }

    public sealed class ChannelLease : IDisposable
    {
        readonly OperationCoordinator owner;
        readonly RuntimeChannel channel;
        int disposed;

        internal ChannelLease(OperationCoordinator owner, RuntimeChannel channel, long epoch)
        {
            this.owner = owner;
            this.channel = channel;
            Epoch = epoch;
        }

        public long Epoch { get; }
        public bool IsCurrent => owner.IsCurrent(Epoch);

        public void Dispose()
        {
            if (Interlocked.Exchange(ref disposed, 1) == 0)
                owner.ReleaseChannel(channel);
        }
    }
}
