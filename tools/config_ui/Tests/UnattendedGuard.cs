using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

static class TestStepRecorder
{
    static readonly object Gate = new();
    static readonly List<string> History = new();

    public static string CurrentCase { get; private set; } = "unknown";
    public static string LastStep { get; private set; } = "init";
    public static string EvidenceDir { get; private set; } = "";
    public static WeakReference<Window?> ActiveWindow { get; private set; } = new(null);

    public static string Begin(string caseName, string? explicitEvidenceDir = null)
    {
        lock (Gate)
        {
            History.Clear();
            CurrentCase = caseName;
            LastStep = "start";
            string safe = string.Concat(caseName.Select(c => char.IsLetterOrDigit(c) || c is '-' or '_' ? c : '_'));
            string baseDir = explicitEvidenceDir
                ?? Environment.GetEnvironmentVariable("SR_TEST_EVIDENCE_DIR")
                ?? Path.Combine(ResolveRepoBuildDir(), ".verify", "evidence");
            EvidenceDir = Path.Combine(baseDir, $"{DateTime.Now:yyyyMMdd_HHmmss}_{safe}_{Guid.NewGuid().ToString("N")[..6]}");
            Directory.CreateDirectory(EvidenceDir);
            History.Add($"{DateTime.Now:HH:mm:ss.fff} [START] {caseName}");
            return EvidenceDir;
        }
    }

    public static void Step(string step)
    {
        lock (Gate)
        {
            LastStep = step;
            History.Add($"{DateTime.Now:HH:mm:ss.fff} {step}");
        }
    }

    public static void AttachWindow(Window? window) => ActiveWindow = new WeakReference<Window?>(window);

    public static string? TryCaptureWindowScreenshot(string fileName)
    {
        try
        {
            if (!ActiveWindow.TryGetTarget(out var win) || win == null) return null;
            if (!win.Dispatcher.CheckAccess()) return null;
            if (win.Content is not FrameworkElement root) return null;
            root.UpdateLayout();
            int w = Math.Max(1, (int)Math.Ceiling(root.ActualWidth));
            int h = Math.Max(1, (int)Math.Ceiling(root.ActualHeight));
            var image = new RenderTargetBitmap(w, h, 96, 96, PixelFormats.Pbgra32);
            image.Render(root);
            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(image));
            string path = Path.Combine(EvidenceDir, fileName);
            using var stream = File.Open(path, FileMode.Create, FileAccess.Write);
            encoder.Save(stream);
            return path;
        }
        catch
        {
            return null;
        }
    }

    public static string WriteReport(string fileName, string reason, Dictionary<string, object?>? extra = null)
    {
        lock (Gate)
        {
            if (string.IsNullOrEmpty(EvidenceDir))
                Begin(CurrentCase);
            Directory.CreateDirectory(EvidenceDir);
            var payload = new Dictionary<string, object?>
            {
                ["timestamp"] = DateTime.Now.ToString("O"),
                ["case_name"] = CurrentCase,
                ["last_step"] = LastStep,
                ["reason"] = reason,
                ["evidence_dir"] = EvidenceDir,
                ["steps"] = History.ToArray()
            };
            if (extra != null)
            {
                foreach (var kv in extra)
                    payload[kv.Key] = kv.Value;
            }
            string path = Path.Combine(EvidenceDir, fileName);
            File.WriteAllText(path, JsonSerializer.Serialize(payload, new JsonSerializerOptions { WriteIndented = true }), new UTF8Encoding(false));
            return path;
        }
    }

    public static string ResolveRepoBuildDir()
    {
        var dir = new DirectoryInfo(AppContext.BaseDirectory);
        while (dir != null)
        {
            if (File.Exists(Path.Combine(dir.FullName, "build.zig")))
                return Path.Combine(dir.FullName, "build");
            dir = dir.Parent;
        }
        return Path.Combine(Path.GetTempPath(), "sr-verify");
    }
}

sealed class FailFastDialogService : ISystemDialogService
{
    public string? PickFolder(Window? owner, string title) => Block("OpenFolderDialog", title);
    public OpenFilesResult? PickFiles(Window? owner, string title, string filter, bool multiselect)
    {
        Block("OpenFileDialog", title);
        return null;
    }
    public void ShowMessage(string message, string caption) => Block("MessageBox", $"{caption}: {message}");

    static string? Block(string kind, string title)
    {
        string? shot = TestStepRecorder.TryCaptureWindowScreenshot("dialog_blocked.png");
        string report = TestStepRecorder.WriteReport("dialog_blocked.json", "unexpected_system_dialog", new()
        {
            ["dialog_kind"] = kind,
            ["dialog_title"] = title,
            ["screenshot"] = shot
        });
        Console.Error.WriteLine($"[GUARD][DIALOG] case={TestStepRecorder.CurrentCase} step={TestStepRecorder.LastStep} kind={kind} title={title} evidence={report}");
        throw new UnexpectedSystemDialogException(kind, title, TestStepRecorder.LastStep, report);
    }
}

sealed class NativeDialogCbtGuard : IDisposable
{
    delegate IntPtr HookProc(int nCode, IntPtr wParam, IntPtr lParam);
    delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);

    const int WH_CBT = 5;
    const int HCBT_CREATEWND = 3;
    const int HCBT_ACTIVATE = 5;
    const uint WM_CLOSE = 0x0010;
    const uint WM_COMMAND = 0x0111;
    const int IDCANCEL = 2;

    [DllImport("kernel32.dll")]
    static extern uint GetCurrentThreadId();

    [DllImport("user32.dll", SetLastError = true)]
    static extern IntPtr SetWindowsHookExW(int idHook, HookProc lpfn, IntPtr hMod, uint dwThreadId);

    [DllImport("user32.dll")]
    static extern bool UnhookWindowsHookEx(IntPtr hhk);

    [DllImport("user32.dll")]
    static extern IntPtr CallNextHookEx(IntPtr hhk, int nCode, IntPtr wParam, IntPtr lParam);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern int GetClassNameW(IntPtr hWnd, StringBuilder lpClassName, int nMaxCount);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern int GetWindowTextW(IntPtr hWnd, StringBuilder lpString, int nMaxCount);

    [DllImport("user32.dll")]
    static extern bool PostMessageW(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);

    [DllImport("user32.dll")]
    static extern bool EnumThreadWindows(uint dwThreadId, EnumWindowsProc lpfn, IntPtr lParam);

    readonly HookProc _proc;
    IntPtr _hook;
    readonly uint _threadId;
    bool _disposed;

    public UnexpectedSystemDialogException? Intercepted { get; private set; }

    public NativeDialogCbtGuard()
    {
        _threadId = GetCurrentThreadId();
        _proc = OnCbt;
        _hook = SetWindowsHookExW(WH_CBT, _proc, IntPtr.Zero, _threadId);
    }

    IntPtr OnCbt(int nCode, IntPtr wParam, IntPtr lParam)
    {
        if (nCode is HCBT_CREATEWND or HCBT_ACTIVATE && wParam != IntPtr.Zero)
        {
            var clsBuf = new StringBuilder(128);
            GetClassNameW(wParam, clsBuf, clsBuf.Capacity);
            string cls = clsBuf.ToString();
            if (string.Equals(cls, "#32770", StringComparison.Ordinal))
            {
                var titleBuf = new StringBuilder(256);
                GetWindowTextW(wParam, titleBuf, titleBuf.Capacity);
                string title = titleBuf.ToString();
                if (Intercepted == null)
                {
                    string? shot = TestStepRecorder.TryCaptureWindowScreenshot("cbt_intercept.png");
                    string report = TestStepRecorder.WriteReport("cbt_intercept.json", "native_modal_dialog_intercepted", new()
                    {
                        ["window_class"] = cls,
                        ["window_title"] = title,
                        ["screenshot"] = shot
                    });
                    Intercepted = new UnexpectedSystemDialogException($"Win32:{cls}", title, TestStepRecorder.LastStep, report);
                    Console.Error.WriteLine($"[GUARD][CBT] case={TestStepRecorder.CurrentCase} step={TestStepRecorder.LastStep} class={cls} title={title} evidence={report}");
                }
                PostMessageW(wParam, WM_COMMAND, (IntPtr)IDCANCEL, IntPtr.Zero);
                PostMessageW(wParam, WM_CLOSE, IntPtr.Zero, IntPtr.Zero);
            }
        }
        return CallNextHookEx(_hook, nCode, wParam, lParam);
    }

    public static void CloseThreadNativeDialogs(uint threadId)
    {
        EnumThreadWindows(threadId, (hWnd, _) =>
        {
            var clsBuf = new StringBuilder(128);
            GetClassNameW(hWnd, clsBuf, clsBuf.Capacity);
            if (string.Equals(clsBuf.ToString(), "#32770", StringComparison.Ordinal))
            {
                PostMessageW(hWnd, WM_COMMAND, (IntPtr)IDCANCEL, IntPtr.Zero);
                PostMessageW(hWnd, WM_CLOSE, IntPtr.Zero, IntPtr.Zero);
            }
            return true;
        }, IntPtr.Zero);
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        if (_hook != IntPtr.Zero)
        {
            UnhookWindowsHookEx(_hook);
            _hook = IntPtr.Zero;
        }
    }
}

sealed class ScopedAction : IDisposable
{
    readonly Action _onDispose;
    bool _done;
    public ScopedAction(Action onDispose) => _onDispose = onDispose;
    public void Dispose()
    {
        if (_done) return;
        _done = true;
        _onDispose();
    }
}

static class UnattendedGuard
{
    [DllImport("kernel32.dll")]
    static extern uint GetCurrentThreadId();

    static readonly object StaGate = new();
    static Dispatcher? SharedStaDispatcher;
    static uint SharedStaThreadId;
    static Thread? SharedStaThread;

    static (Dispatcher Dispatcher, uint ThreadId) EnsureSharedSta()
    {
        lock (StaGate)
        {
            if (SharedStaDispatcher != null && SharedStaThread is { IsAlive: true } &&
                !SharedStaDispatcher.HasShutdownStarted && !SharedStaDispatcher.HasShutdownFinished)
                return (SharedStaDispatcher, SharedStaThreadId);

            using var ready = new ManualResetEventSlim(false);
            Exception? initError = null;
            Thread? thread = null;
            thread = new Thread(() =>
            {
                try
                {
                    SharedStaThreadId = GetCurrentThreadId();
                    SharedStaDispatcher = Dispatcher.CurrentDispatcher;
                    SharedStaThread = thread;
                    if (Application.Current == null)
                        _ = new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
                }
                catch (Exception ex)
                {
                    initError = ex;
                }
                finally
                {
                    ready.Set();
                }
                if (initError != null) return;
                try
                {
                    // Re-enter Dispatcher.Run after Dispatcher.ExitAllFrames() unwinds a timed-out
                    // test so subsequent WPF tests never deadlock on a stopped shared STA thread.
                    while (!Dispatcher.CurrentDispatcher.HasShutdownStarted &&
                           !Dispatcher.CurrentDispatcher.HasShutdownFinished)
                    {
                        Dispatcher.Run();
                    }
                }
                finally
                {
                    lock (StaGate)
                    {
                        if (ReferenceEquals(SharedStaThread, thread))
                        {
                            SharedStaDispatcher = null;
                            SharedStaThreadId = 0;
                            SharedStaThread = null;
                        }
                    }
                }
            })
            {
                IsBackground = true,
                Name = "SRConfig-WPF-Test-STA"
            };
            thread.SetApartmentState(ApartmentState.STA);
            thread.Start();
            ready.Wait();
            if (initError != null)
                System.Runtime.ExceptionServices.ExceptionDispatchInfo.Capture(initError).Throw();
            return (SharedStaDispatcher!, SharedStaThreadId);
        }
    }

    public static IDisposable UseDialogService(ISystemDialogService service)
    {
        var prev = SystemDialogs.Current;
        SystemDialogs.Current = service;
        return new ScopedAction(() => SystemDialogs.Current = prev);
    }

    public static void RunWpf(string caseName, TimeSpan timeout, Action<EraWindow> body, bool hardExitOnTimeout = false)
        => RunWpfAsync(caseName, timeout, win => { body(win); return Task.CompletedTask; }, hardExitOnTimeout);

    public static void RunWpfAsync(string caseName, TimeSpan timeout, Func<EraWindow, Task> body, bool hardExitOnTimeout = false)
    {
        // Always execute WPF windows on a single dedicated long-lived STA thread so
        // Application.Current maintains strict thread affinity across consecutive MSTest runs.
        if (SharedStaDispatcher != null && SharedStaDispatcher.CheckAccess())
        {
            RunWpfOnCurrentSta(caseName, timeout, body, hardExitOnTimeout);
            return;
        }

        var (dispatcher, _) = EnsureSharedSta();
        Exception? inner = null;
        dispatcher.Invoke(() =>
        {
            try { RunWpfOnCurrentSta(caseName, timeout, body, hardExitOnTimeout); }
            catch (Exception ex) { inner = ex; }
        });
        if (inner != null)
            System.Runtime.ExceptionServices.ExceptionDispatchInfo.Capture(inner).Throw();
    }

    static void RunWpfOnCurrentSta(string caseName, TimeSpan timeout, Func<EraWindow, Task> body, bool hardExitOnTimeout)
    {
        TestStepRecorder.Begin(caseName);
        TestStepRecorder.Step("ensure_wpf_app");
        if (Application.Current == null)
            _ = new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };

        uint staThreadId = GetCurrentThreadId();
        var sw = Stopwatch.StartNew();
        Exception? captured = null;
        bool timedOut = false;
        string timeoutStep = "";
        var frame = new DispatcherFrame();
        EraWindow? window = null;

        using var dialogScope = UseDialogService(new FailFastDialogService());
        using var cbt = new NativeDialogCbtGuard();
        using var watchdog = new Timer(_ =>
        {
            timedOut = true;
            timeoutStep = TestStepRecorder.LastStep;
            string report = TestStepRecorder.WriteReport("timeout_report.json", "test_timeout", new()
            {
                ["timeout_ms"] = (long)timeout.TotalMilliseconds,
                ["elapsed_ms"] = sw.ElapsedMilliseconds
            });
            Console.Error.WriteLine($"[GUARD][TIMEOUT] case={TestStepRecorder.CurrentCase} step={timeoutStep} elapsed_ms={sw.ElapsedMilliseconds} evidence={report}");
            NativeDialogCbtGuard.CloseThreadNativeDialogs(staThreadId);
            frame.Continue = false;
            try
            {
                window?.Dispatcher.BeginInvoke(() =>
                {
                    try { window?.Close(); } catch { }
                    frame.Continue = false;
                    Dispatcher.ExitAllFrames();
                });
            }
            catch { }
            if (hardExitOnTimeout)
            {
                Thread.Sleep(1500);
                Environment.Exit(124);
            }
        }, null, timeout, Timeout.InfiniteTimeSpan);

        try
        {
            TestStepRecorder.Step("create_era_window");
            window = new EraWindow(true)
            {
                ShowActivated = false,
                ShowInTaskbar = false,
                Left = -3000,
                WindowStartupLocation = WindowStartupLocation.Manual
            };
            TestStepRecorder.AttachWindow(window);

            window.Loaded += async (_, _) =>
            {
                try
                {
                    TestStepRecorder.Step("window_loaded");
                    await body(window);
                    if (!timedOut) TestStepRecorder.Step("body_completed");
                }
                catch (Exception ex)
                {
                    captured = ex;
                    TestStepRecorder.TryCaptureWindowScreenshot("failure.png");
                    TestStepRecorder.WriteReport("failure_report.json", "exception", new()
                    {
                        ["exception_type"] = ex.GetType().FullName,
                        ["message"] = ex.Message,
                        ["stack"] = ex.ToString()
                    });
                }
                finally
                {
                    try { window.Close(); } catch { }
                    frame.Continue = false;
                }
            };

            window.Closed += (_, _) => frame.Continue = false;
            window.Show();
            Dispatcher.PushFrame(frame);
            watchdog.Change(Timeout.InfiniteTimeSpan, Timeout.InfiniteTimeSpan);

            if (timedOut)
            {
                string reportPath = Path.Combine(TestStepRecorder.EvidenceDir, "timeout_report.json");
                throw new TimeoutException($"Test '{caseName}' timed out after {timeout.TotalSeconds:F1}s at step '{timeoutStep}'. Evidence: {reportPath}");
            }
            if (cbt.Intercepted != null && captured == null)
                throw cbt.Intercepted;
            if (captured != null)
                System.Runtime.ExceptionServices.ExceptionDispatchInfo.Capture(captured).Throw();
        }
        finally
        {
            TestStepRecorder.AttachWindow(null);
            try { if (window is { IsLoaded: true }) window.Close(); } catch { }
            // Drain pending UI cleanup frames so next STATestMethod starts clean.
            Dispatcher.CurrentDispatcher.Invoke(() => { }, DispatcherPriority.ContextIdle);
        }
    }
}
