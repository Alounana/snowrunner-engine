using System.IO;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;

internal enum EngineIpcCallStatus
{
    Ok,
    Unavailable,
    AccessDenied,
    Timeout,
    ProtocolError
}

internal sealed record EngineIpcModule(
    string Name,
    int Status,
    bool Committed,
    bool Active,
    bool? WatchFile = null,
    bool? ReloadHotkey = null,
    bool? ToggleHotkey = null,
    bool? LogOn = null);

internal sealed record EngineIpcRescue(string Policy, string Attempt, uint DisableMask, int Flags, bool Claimed);

internal sealed record EngineIpcWarnings(
    bool DuplicateRejected,
    bool Incomplete,
    bool HistoryProtected,
    bool LogLimit,
    int IncidentDays);

internal sealed record EngineIpcLastReload(uint Seq, bool Ok, uint Reloaded, string FailedMod, uint Error);

internal sealed record EngineIpcLastCapture(uint Seq, bool Ok, uint Id, string Reason, string File);

internal sealed record EngineIpcResponse(
    int Version,
    bool Ok,
    string Cmd,
    uint Seq,
    string Error,
    string Session,
    int Pid,
    string Build,
    string EnginePath,
    string EngineIdentity,
    string Phase,
    long TickMs,
    long UptimeMs,
    long LastOkMs,
    uint ObservedCount,
    EngineIpcWarnings Warnings,
    EngineIpcModule[] Modules,
    EngineIpcRescue Rescue,
    EngineIpcLastReload LastReload,
    EngineIpcLastCapture LastCapture,
    uint Reloaded,
    string FailedMod,
    uint FailedError,
    uint CaptureId,
    string CaptureReason,
    string CaptureFile,
    bool RescueChanged,
    string RescueReason);

internal sealed record EngineIpcCallResult(
    EngineIpcCallStatus Status,
    EngineIpcResponse? Response,
    string Detail = "",
    long ElapsedMs = 0);

internal static class EngineIpcClient
{
    static readonly StringComparer Names = StringComparer.OrdinalIgnoreCase;
    const int MaxResponseChars = 16384;

    internal static string PipeShortName(int pid) => $"SR_Engine.IPC.v1.{pid:X8}";
    internal static string PipeFullPath(int pid) => $@"\\.\pipe\{PipeShortName(pid)}";

    internal static bool ProbeAvailable(int pid, string? pipeShortNameOverride = null)
    {
        if (pid <= 0 && string.IsNullOrEmpty(pipeShortNameOverride)) return false;
        string full = string.IsNullOrEmpty(pipeShortNameOverride)
            ? PipeFullPath(pid)
            : $@"\\.\pipe\{pipeShortNameOverride}";
        if (WaitNamedPipeW(full, 1u)) return true;
        int err = Marshal.GetLastWin32Error();
        // ERROR_ACCESS_DENIED (5) or ERROR_SEM_TIMEOUT (121) both mean the pipe exists.
        return err is 5 or 121;
    }

    internal static EngineIpcCallResult QueryStatus(int pid, int timeoutMs = 450, string? pipeShortNameOverride = null) =>
        Send(pid, "status", timeoutMs, pipeShortNameOverride);

    internal static EngineIpcCallResult Reload(int pid, int timeoutMs = 3000, string? pipeShortNameOverride = null) =>
        Send(pid, "reload", timeoutMs, pipeShortNameOverride);

    internal static EngineIpcCallResult Capture(int pid, int timeoutMs = 3000, string? pipeShortNameOverride = null) =>
        Send(pid, "capture", timeoutMs, pipeShortNameOverride);

    internal static EngineIpcCallResult RescueSync(int pid, int timeoutMs = 3000, string? pipeShortNameOverride = null) =>
        Send(pid, "rescue_sync", timeoutMs, pipeShortNameOverride);

    internal static bool MatchesProcessSession(
        EngineIpcResponse resp,
        string? expectedSession,
        int expectedPid)
    {
        if (resp.Pid != expectedPid) return false;
        if (!string.IsNullOrEmpty(expectedSession) && !string.Equals(resp.Session, expectedSession, StringComparison.Ordinal))
            return false;
        return true;
    }

    internal static bool MatchesSession(
        EngineIpcResponse resp,
        string? expectedSession,
        int expectedPid,
        string? expectedBuild,
        string? expectedEnginePath)
    {
        if (!MatchesProcessSession(resp, expectedSession, expectedPid)) return false;
        if (!string.IsNullOrEmpty(expectedBuild) && !Names.Equals(resp.Build, expectedBuild))
            return false;
        if (!string.IsNullOrEmpty(expectedEnginePath))
        {
            string actual = resp.EnginePath.Replace('/', '\\');
            string expected = expectedEnginePath.Replace('/', '\\');
            if (!Names.Equals(actual, expected)) return false;
        }
        return true;
    }

    internal static EngineIpcCallResult Send(int pid, string cmd, int timeoutMs = 1500, string? pipeShortNameOverride = null)
    {
        if (pid <= 0 && string.IsNullOrEmpty(pipeShortNameOverride))
            return new(EngineIpcCallStatus.Unavailable, null, "invalid pid");

        string shortName = string.IsNullOrEmpty(pipeShortNameOverride) ? PipeShortName(pid) : pipeShortNameOverride;
        string fullPath = $@"\\.\pipe\{shortName}";
        var sw = System.Diagnostics.Stopwatch.StartNew();

        if (!WaitNamedPipeW(fullPath, (uint)Math.Clamp(timeoutMs, 50, 3000)))
        {
            int err = Marshal.GetLastWin32Error();
            if (err == 5)
                return new(EngineIpcCallStatus.AccessDenied, null, "access_denied", sw.ElapsedMilliseconds);
            if (err == 2)
                return new(EngineIpcCallStatus.Unavailable, null, "pipe_not_found", sw.ElapsedMilliseconds);
            if (err == 121)
                return new(EngineIpcCallStatus.Timeout, null, "pipe_busy_timeout", sw.ElapsedMilliseconds);
        }

        try
        {
            using var pipe = new NamedPipeClientStream(".", shortName, PipeDirection.InOut, PipeOptions.Asynchronous);
            using var cts = new CancellationTokenSource(Math.Clamp(timeoutMs, 100, 10000));
            pipe.ConnectAsync(cts.Token).GetAwaiter().GetResult();

            byte[] req = Encoding.UTF8.GetBytes($"{{\"cmd\":\"{cmd}\"}}\n");
            pipe.WriteAsync(req, 0, req.Length, cts.Token).GetAwaiter().GetResult();
            pipe.FlushAsync(cts.Token).GetAwaiter().GetResult();

            using var ms = new MemoryStream(512);
            byte[] chunk = new byte[512];
            bool foundNewline = false;
            while (ms.Length < MaxResponseChars)
            {
                int read = pipe.ReadAsync(chunk, 0, chunk.Length, cts.Token).GetAwaiter().GetResult();
                if (read <= 0) break;
                int nl = Array.IndexOf(chunk, (byte)'\n', 0, read);
                if (nl >= 0)
                {
                    ms.Write(chunk, 0, nl);
                    foundNewline = true;
                    break;
                }
                ms.Write(chunk, 0, read);
            }
            if (!foundNewline && ms.Length == 0)
                return new(EngineIpcCallStatus.ProtocolError, null, "empty_response", sw.ElapsedMilliseconds);

            var parsed = ParseResponse(ms.ToArray());
            if (parsed == null)
                return new(EngineIpcCallStatus.ProtocolError, null, "invalid_json", sw.ElapsedMilliseconds);
            return new(EngineIpcCallStatus.Ok, parsed, parsed.Error, sw.ElapsedMilliseconds);
        }
        catch (UnauthorizedAccessException ex)
        {
            return new(EngineIpcCallStatus.AccessDenied, null, ex.Message, sw.ElapsedMilliseconds);
        }
        catch (OperationCanceledException)
        {
            return new(EngineIpcCallStatus.Timeout, null, "io_timeout", sw.ElapsedMilliseconds);
        }
        catch (TimeoutException)
        {
            return new(EngineIpcCallStatus.Timeout, null, "connect_timeout", sw.ElapsedMilliseconds);
        }
        catch (FileNotFoundException)
        {
            return new(EngineIpcCallStatus.Unavailable, null, "pipe_not_found", sw.ElapsedMilliseconds);
        }
        catch (IOException ex)
        {
            return new(EngineIpcCallStatus.ProtocolError, null, ex.Message, sw.ElapsedMilliseconds);
        }
    }

    internal static EngineIpcResponse? ParseResponse(ReadOnlySpan<byte> utf8)
    {
        try
        {
            using var doc = JsonDocument.Parse(utf8.ToArray());
            var r = doc.RootElement;
            if (r.ValueKind != JsonValueKind.Object) return null;
            int version = GetInt(r, "v");
            if (version < 1) return null;

            bool ok = GetBool(r, "ok");
            string cmd = GetString(r, "cmd");
            uint seq = GetUInt(r, "seq");
            string error = GetString(r, "error");
            string session = GetString(r, "session");
            int pid = GetInt(r, "pid");
            string build = GetString(r, "build");
            string enginePath = GetString(r, "engine_path");
            string engineIdentity = GetString(r, "engine_identity");
            string phase = GetString(r, "phase");
            long tickMs = GetLong(r, "tick_ms");
            long uptimeMs = GetLong(r, "uptime_ms");
            long lastOkMs = GetLong(r, "last_ok_ms");
            uint observedCount = GetUInt(r, "observed_count");

            EngineIpcWarnings warnings = new(false, false, false, false, -1);
            if (r.TryGetProperty("warnings", out var w) && w.ValueKind == JsonValueKind.Object)
            {
                warnings = new(
                    GetBool(w, "duplicate_rejected"),
                    GetBool(w, "incomplete"),
                    GetBool(w, "history_protected"),
                    GetBool(w, "log_limit"),
                    GetInt(w, "incident_days", -1));
            }

            var modules = new List<EngineIpcModule>();
            if (r.TryGetProperty("modules", out var mods) && mods.ValueKind == JsonValueKind.Array)
            {
                foreach (var m in mods.EnumerateArray())
                {
                    if (m.ValueKind != JsonValueKind.Object) continue;
                    modules.Add(new(
                        GetString(m, "name"),
                        GetInt(m, "status"),
                        GetBool(m, "committed"),
                        GetBool(m, "active"),
                        GetNullableBool(m, "watch_file"),
                        GetNullableBool(m, "reload_hotkey"),
                        GetNullableBool(m, "toggle_hotkey"),
                        GetNullableBool(m, "log_on")));
                }
            }

            EngineIpcRescue rescue = new("personal", "personal", 0, -1, false);
            if (r.TryGetProperty("rescue", out var rs) && rs.ValueKind == JsonValueKind.Object)
            {
                rescue = new(
                    GetString(rs, "policy", "personal"),
                    GetString(rs, "attempt", "personal"),
                    GetUInt(rs, "disable_mask"),
                    GetInt(rs, "flags", -1),
                    GetBool(rs, "claimed"));
            }

            EngineIpcLastReload lastReload = new(0, false, 0, "", 0);
            if (r.TryGetProperty("last_reload", out var lr) && lr.ValueKind == JsonValueKind.Object)
            {
                lastReload = new(
                    GetUInt(lr, "seq"),
                    GetBool(lr, "ok"),
                    GetUInt(lr, "reloaded"),
                    GetString(lr, "failed_mod"),
                    GetUInt(lr, "error"));
            }

            EngineIpcLastCapture lastCapture = new(0, false, 0, "", "");
            if (r.TryGetProperty("last_capture", out var lc) && lc.ValueKind == JsonValueKind.Object)
            {
                lastCapture = new(
                    GetUInt(lc, "seq"),
                    GetBool(lc, "ok"),
                    GetUInt(lc, "id"),
                    GetString(lc, "reason"),
                    GetString(lc, "file"));
            }

            uint reloaded = GetUInt(r, "reloaded", lastReload.Reloaded);
            string failedMod = GetString(r, "failed_mod", lastReload.FailedMod);
            uint failedError = GetUInt(r, "error", lastReload.Error);
            if (r.TryGetProperty("error", out var errProp) && errProp.ValueKind == JsonValueKind.String)
                failedError = lastReload.Error;

            uint captureId = GetUInt(r, "capture_id", lastCapture.Id);
            string captureReason = GetString(r, "reason", lastCapture.Reason);
            string captureFile = GetString(r, "file", lastCapture.File);
            bool rescueChanged = GetBool(r, "changed");
            string rescueReason = GetString(r, "reason");

            return new(
                version, ok, cmd, seq, error, session, pid, build, enginePath, engineIdentity,
                phase, tickMs, uptimeMs, lastOkMs, observedCount, warnings,
                modules.ToArray(), rescue, lastReload, lastCapture,
                reloaded, failedMod, failedError, captureId, captureReason, captureFile,
                rescueChanged, rescueReason);
        }
        catch (Exception ex) when (ex is JsonException or InvalidOperationException or FormatException)
        {
            return null;
        }
    }

    static string GetString(JsonElement obj, string name, string fallback = "") =>
        obj.TryGetProperty(name, out var p) && p.ValueKind == JsonValueKind.String ? (p.GetString() ?? fallback) : fallback;

    static bool GetBool(JsonElement obj, string name, bool fallback = false) =>
        obj.TryGetProperty(name, out var p) && (p.ValueKind is JsonValueKind.True or JsonValueKind.False) ? p.GetBoolean() : fallback;

    static bool? GetNullableBool(JsonElement obj, string name) =>
        obj.TryGetProperty(name, out var p) && (p.ValueKind is JsonValueKind.True or JsonValueKind.False) ? p.GetBoolean() : null;

    static int GetInt(JsonElement obj, string name, int fallback = 0) =>
        obj.TryGetProperty(name, out var p) && p.ValueKind == JsonValueKind.Number && p.TryGetInt32(out int v) ? v : fallback;

    static uint GetUInt(JsonElement obj, string name, uint fallback = 0) =>
        obj.TryGetProperty(name, out var p) && p.ValueKind == JsonValueKind.Number && p.TryGetUInt32(out uint v) ? v : fallback;

    static long GetLong(JsonElement obj, string name, long fallback = 0) =>
        obj.TryGetProperty(name, out var p) && p.ValueKind == JsonValueKind.Number && p.TryGetInt64(out long v) ? v : fallback;

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool WaitNamedPipeW(string name, uint timeoutMs);
}
