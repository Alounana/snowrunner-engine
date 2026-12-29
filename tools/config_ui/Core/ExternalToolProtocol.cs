using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Threading;

/// <summary>
/// 版本化外部工具回执信封（protocol = 1），替代脆性文本截串与退出码猜测。
/// </summary>
internal sealed record ExternalToolEnvelope(
    [property: JsonPropertyName("protocol")] int Protocol,
    [property: JsonPropertyName("tool")] string Tool,
    [property: JsonPropertyName("mode")] string Mode,
    [property: JsonPropertyName("status")] string Status,
    [property: JsonPropertyName("snapshot")] string Snapshot,
    [property: JsonPropertyName("digest")] string Digest,
    [property: JsonPropertyName("archive")] string ArchivePath,
    [property: JsonPropertyName("warnings")] string[] Warnings,
    [property: JsonPropertyName("error")] string Error);

/// <summary>
/// 外部工具执行的结构化结果：剥离机器协议帧后保留人类可读日志，并附带类型化信封。
/// </summary>
internal sealed record ExternalToolExecutionResult(
    string Output,
    ExternalToolEnvelope? Envelope,
    int ExitCode,
    bool Canceled,
    bool Partial,
    bool UsedStructuredProtocol);

/// <summary>
/// 救援反馈包预览的类型化结果，消除调用方对 stdout 尾行 64 位哈希的脆性文本切片。
/// </summary>
internal sealed record RescuePackagePreviewResult(
    string Summary,
    string Digest,
    string RawOutput,
    bool UsedStructuredProtocol);

/// <summary>
/// 日志收集的结构化结果，不再仅依赖退出码 2 或中文前缀判断是否部分缺失。
/// </summary>
internal sealed record CollectLogsResult(
    string Output,
    bool Partial,
    string? ArchivePath,
    string[] Warnings,
    bool UsedStructuredProtocol);

/// <summary>
/// SRConfig 与内嵌 PowerShell 工具脚本之间的结构化调用协议（v1）：
/// 1) 免临时 .ps1 落盘：通过 UTF-8 stdin 管道注入脚本块，参数走 JSON 环境变量，零杀软扫描锁；
/// 2) 结构化 JSON 帧：按单次调用 128-bit 随机 nonce 隔离协议帧，抗 PowerShell 警告/编码噪声；
/// 3) 协作式取消信号：优先触发 Local 命名事件让子进程执行 finally 清理，超时后再强杀进程树。
/// </summary>
internal static class ExternalToolProtocol
{
    internal const int CurrentVersion = 1;
    internal const string FrameTag = "SR_RESULT_V1";
    internal const int CooperativeCancelExitCode = 130;
    internal const int DefaultGracefulCancelMs = 1500;

    static readonly JsonSerializerOptions JsonOptions = new()
    {
        PropertyNameCaseInsensitive = true
    };

    internal static string CreateNonce() => Guid.NewGuid().ToString("N").ToUpperInvariant();

    internal static string CreateCancelEventName(string nonce) => $"Local\\SR_ToolCancel_{nonce}";

    internal static string FramePrefix(string nonce) => $"[{FrameTag}:{nonce}] ";

    internal static string ExtractEmbeddedPowerShell(string resourceName)
    {
        using var data = Assembly.GetExecutingAssembly().GetManifestResourceStream(resourceName)
            ?? throw new IOException(T("内置发行工具缺失。"));
        using var reader = new StreamReader(data, Encoding.UTF8);
        const string marker = "#PS_START#";
        string source = reader.ReadToEnd();
        int offset = source.IndexOf(marker, StringComparison.Ordinal);
        if (offset < 0) throw new IOException(T("发行工具入口无效。"));
        return source[(offset + marker.Length)..].Replace(
            "$ErrorActionPreference = 'Stop'",
            "[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)\n$ErrorActionPreference = 'Stop'");
    }

    internal static ExternalToolExecutionResult ParseOutput(
        string rawStdout,
        string rawStderr,
        string nonce,
        int exitCode)
    {
        string prefix = FramePrefix(nonce);
        ExternalToolEnvelope? envelope = null;
        var visibleLines = new List<string>();

        using (var reader = new StringReader(rawStdout ?? ""))
        {
            string? line;
            while ((line = reader.ReadLine()) != null)
            {
                if (line.StartsWith(prefix, StringComparison.Ordinal))
                {
                    string json = line[prefix.Length..].Trim();
                    if (TryParseEnvelope(json, out var parsed))
                    {
                        envelope = parsed;
                        continue;
                    }
                }
                visibleLines.Add(line);
            }
        }

        string stdoutText = string.Join("\n", visibleLines);
        string stderrText = (rawStderr ?? "").Trim();
        string combined = stderrText.Length == 0
            ? stdoutText.Trim()
            : (stdoutText.Trim().Length == 0 ? stderrText : stdoutText.Trim() + "\n" + stderrText);

        bool structured = envelope != null;
        bool canceled = structured
            ? string.Equals(envelope!.Status, "canceled", StringComparison.OrdinalIgnoreCase)
            : exitCode == CooperativeCancelExitCode;
        bool partial = structured
            ? string.Equals(envelope!.Status, "partial", StringComparison.OrdinalIgnoreCase)
            : exitCode == 2;

        return new ExternalToolExecutionResult(
            Output: combined,
            Envelope: envelope,
            ExitCode: exitCode,
            Canceled: canceled,
            Partial: partial,
            UsedStructuredProtocol: structured);
    }

    internal static bool TryParseEnvelope(string json, out ExternalToolEnvelope? envelope)
    {
        envelope = null;
        if (string.IsNullOrWhiteSpace(json)) return false;
        try
        {
            using var doc = JsonDocument.Parse(json);
            var root = doc.RootElement;
            if (root.ValueKind != JsonValueKind.Object) return false;
            if (!root.TryGetProperty("protocol", out var protoProp) || protoProp.GetInt32() != CurrentVersion)
                return false;

            string GetStr(string name) =>
                root.TryGetProperty(name, out var prop) && prop.ValueKind == JsonValueKind.String
                    ? prop.GetString() ?? ""
                    : "";

            string[] warnings = [];
            if (root.TryGetProperty("warnings", out var warnProp) && warnProp.ValueKind == JsonValueKind.Array)
            {
                warnings = warnProp.EnumerateArray()
                    .Where(e => e.ValueKind == JsonValueKind.String)
                    .Select(e => e.GetString() ?? "")
                    .Where(s => s.Length > 0)
                    .ToArray();
            }

            envelope = new ExternalToolEnvelope(
                Protocol: CurrentVersion,
                Tool: GetStr("tool"),
                Mode: GetStr("mode"),
                Status: GetStr("status"),
                Snapshot: GetStr("snapshot"),
                Digest: GetStr("digest"),
                ArchivePath: GetStr("archive"),
                Warnings: warnings,
                Error: GetStr("error"));
            return true;
        }
        catch (Exception ex) when (ex is JsonException or FormatException or InvalidOperationException)
        {
            return false;
        }
    }

    internal static bool IsHex64(string? token) =>
        token is { Length: 64 } && token.All(Uri.IsHexDigit);

    /// <summary>
    /// 通过 UTF-8 stdin 管道运行 PowerShell 脚本块（零临时 .ps1 落盘），
    /// 自动绑定随机 nonce 结构化回执帧与协作式取消事件。
    /// </summary>
    internal static async Task<ExternalToolExecutionResult> RunPowerShellScriptAsync(
        string script,
        IReadOnlyDictionary<string, object?> parameters,
        IReadOnlyDictionary<string, string?>? extraEnvironment = null,
        CancellationToken cancel = default,
        int gracefulCancelMs = DefaultGracefulCancelMs)
    {
        cancel.ThrowIfCancellationRequested();

        string system = Environment.SystemDirectory;
        string psDir = Path.Combine(system, "WindowsPowerShell", "v1.0");
        string nonce = CreateNonce();
        string tempDir = UserDataStore.ResolveWritableTempDir();

        EventWaitHandle? cancelEvent = null;
        string? cancelEventName = null;
        if (cancel.CanBeCanceled)
        {
            cancelEventName = CreateCancelEventName(nonce);
            cancelEvent = new EventWaitHandle(false, EventResetMode.ManualReset, cancelEventName);
        }

        try
        {
            var info = new ProcessStartInfo(Path.Combine(psDir, "powershell.exe"))
            {
                WorkingDirectory = system,
                UseShellExecute = false,
                CreateNoWindow = true,
                RedirectStandardInput = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                StandardInputEncoding = new UTF8Encoding(false),
                StandardOutputEncoding = Encoding.UTF8,
                StandardErrorEncoding = Encoding.UTF8
            };
            info.Environment["PSModulePath"] = Path.Combine(psDir, "Modules");
            info.Environment["TEMP"] = info.Environment["TMP"] = tempDir;
            info.Environment["SR_RESULT_NONCE"] = nonce;
            info.Environment["SR_TOOL_ARGS_JSON"] = JsonSerializer.Serialize(parameters, JsonOptions);
            info.Environment.Remove("SR_COLLECT_BAT");
            if (cancelEventName != null)
                info.Environment["SR_CANCEL_EVENT"] = cancelEventName;
            else
                info.Environment.Remove("SR_CANCEL_EVENT");

            if (extraEnvironment != null)
            {
                foreach (var (key, value) in extraEnvironment)
                {
                    if (value == null) info.Environment.Remove(key);
                    else info.Environment[key] = value;
                }
            }

            const string bootstrap =
                "[Console]::InputEncoding=[Text.UTF8Encoding]::new($false); " +
                "[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false); " +
                "$ErrorActionPreference='Stop'; " +
                "$srArgsObj=$env:SR_TOOL_ARGS_JSON | ConvertFrom-Json; " +
                "$srSplat=@{}; " +
                "foreach($srProp in $srArgsObj.PSObject.Properties){ " +
                "if($srProp.Value -is [bool]){ if($srProp.Value){ $srSplat[$srProp.Name]=$true } } " +
                "elseif($null -ne $srProp.Value){ $srSplat[$srProp.Name]=$srProp.Value } }; " +
                "& ([scriptblock]::Create([Console]::In.ReadToEnd())) @srSplat";

            foreach (string arg in new[] { "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-Command", bootstrap })
                info.ArgumentList.Add(arg);

            cancel.ThrowIfCancellationRequested();
            using var process = Process.Start(info)
                ?? throw new IOException(T("无法启动 PowerShell，请检查系统组件和执行权限。"));

            Task<string> stdoutTask = process.StandardOutput.ReadToEndAsync();
            Task<string> stderrTask = process.StandardError.ReadToEndAsync();

            try
            {
                using var input = process.StandardInput;
                await input.WriteAsync(script).ConfigureAwait(false);
            }
            catch (IOException) when (process.HasExited || cancel.IsCancellationRequested)
            {
                // Subprocess exited or was canceled before reading full stdin.
            }

            using var cancelRegistration = cancel.Register(() =>
            {
                try { cancelEvent?.Set(); }
                catch (ObjectDisposedException) { }
            });

            if (cancel.CanBeCanceled)
            {
                Task exitTask = process.WaitForExitAsync();
                Task cancelSignal = WaitForCancellationAsync(cancel);
                Task completed = await Task.WhenAny(exitTask, cancelSignal).ConfigureAwait(false);
                if (completed != exitTask)
                {
                    // Allow cooperative cleanup window before forced termination.
                    try { cancelEvent?.Set(); }
                    catch (ObjectDisposedException) { }

                    Task graceDelay = Task.Delay(Math.Max(100, gracefulCancelMs));
                    if (await Task.WhenAny(exitTask, graceDelay).ConfigureAwait(false) != exitTask)
                    {
                        TryKillProcessTree(process);
                        try { await exitTask.WaitAsync(TimeSpan.FromSeconds(2)).ConfigureAwait(false); }
                        catch { }
                    }
                    throw new OperationCanceledException(cancel);
                }
            }
            else
            {
                await process.WaitForExitAsync().ConfigureAwait(false);
            }

            string rawStdout = await stdoutTask.ConfigureAwait(false);
            string rawStderr = await stderrTask.ConfigureAwait(false);
            var parsed = ParseOutput(rawStdout, rawStderr, nonce, process.ExitCode);
            if (cancel.IsCancellationRequested || parsed.Canceled)
                throw new OperationCanceledException(cancel);
            return parsed;
        }
        finally
        {
            cancelEvent?.Dispose();
        }
    }

    static Task WaitForCancellationAsync(CancellationToken ct)
    {
        var tcs = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        ct.Register(() => tcs.TrySetResult(true));
        return tcs.Task;
    }

    static void TryKillProcessTree(Process process)
    {
        try
        {
            if (!process.HasExited) process.Kill(entireProcessTree: true);
        }
        catch (Exception ex) when (ex is InvalidOperationException or System.ComponentModel.Win32Exception or NotSupportedException)
        {
            try { if (!process.HasExited) process.Kill(); }
            catch { }
        }
    }
}
