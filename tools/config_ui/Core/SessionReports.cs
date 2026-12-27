using System.Diagnostics;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

internal static partial class PluginTools
{
    internal record Round(string Time, string Action, string Expected, string Actual, string Scene,
        string Config, string Combination, string Role, int Attempts, int Reproduced, bool HostLost,
        string Session, string Conclusion);

    internal static string LaunchKey(int pid, long fileTime) => $"{pid}-{fileTime:x16}";

    static EngineContract InstalledContract(string bin, PluginLayout layout)
    {
        var path = Path.Combine(bin,layout.Engine!);
        return EngineContract.Read(path,Digest(path)) ?? throw new IOException("无法核对当前引擎构建");
    }

    static string InstalledBuild(string bin, PluginLayout layout) =>
        InstalledContract(bin, layout).Build ?? throw new IOException("无法核对当前引擎构建");

    internal static string LastAttempt(string bin, PluginLayout layout)
    {
        string dir = Path.Combine(bin,layout.Runtime);
        if (!LayoutItem(dir,true)) return "";
        string? latest = Directory.EnumerateFiles(dir,"launch-*.attempt").Select(Path.GetFileName)
            .Where(s => Regex.IsMatch(s!,@"^launch-[0-9A-F]{16}-[0-9A-F]{8}\.attempt\z"))
            .Max(StringComparer.Ordinal);
        if (latest == null) return "";
        string path = Path.Combine(dir,latest);
        if (!LayoutItem(path,false) || new FileInfo(path).Length != 0) return "";
        return LaunchKey(Convert.ToInt32(latest.Substring(24,8),16),Convert.ToInt64(latest.Substring(7,16),16));
    }

    internal static string Response(string bin, PluginLayout layout, string session, string build)
    {
        const string pending = "引擎响应待确认，未找到与进程、启动时间、构建和引擎路径一致的初始化记录。";
        try
        {
            string latest = Path.Combine(bin,layout.Logs,"latest");
            string path = Path.Combine(latest,"plugin_conflicts.jsonl");
            NoLink(latest);
            NoLink(path);
            using var input = OpenReadShared(path);
            CheckSingle(input);
            if (input.Length > 16 * 1024 * 1024) return pending;
            using var reader = new StreamReader(input,Encoding.UTF8);
            bool started = false, bound = false;
            var states = new Dictionary<string,string>();
            for (int i=0;i<65536 && reader.ReadLine() is string row;i++)
            {
                if (row.Length == 0 && reader.Peek() == -1) break;
                JsonDocument doc;
                try { doc = JsonDocument.Parse(row); }
                catch (JsonException) when (i > 0 && reader.Peek() == -1) { break; }
                using (doc)
                {
                    var r = doc.RootElement;
                    string? kind = r.GetProperty("event").GetString();
                    string detail = r.GetProperty("detail").GetString() ?? throw new JsonException();
                    uint value = r.GetProperty("value").GetUInt32();
                    if (r.GetProperty("session").GetString() != session ||
                        !session.StartsWith(r.GetProperty("pid").GetInt32()+"-",StringComparison.Ordinal) ||
                        !Names.Equals(r.GetProperty("build").GetString(),build)) return pending;
                    if (i == 0 && kind == "start") started = true;
                    if (kind == "engine_path") bound = Names.Equals(detail.Replace('/','\\'),layout.Engine);
                    if (kind is "initialized" or "skipped")
                        states[detail] = kind == "initialized" ? "已初始化" : value switch { 0=>"初始化失败或未提交", 2=>"配置关闭或已有静态补丁", _=>"未提交，状态码 " + value };
                    if (started && bound && kind == "abort") return $"本局 {session} 初始化中止 · {detail}";
                    if (started && bound && kind == "ready" && states.Count == value)
                        return $"引擎已响应 · {session} · {build} · {layout.Engine}\n" +
                            string.Join("\n",states.Select(p=>p.Key+" · "+p.Value)) + "\n初始化记录不能证明玩法效果。";
                }
            }
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException or
            InvalidOperationException or KeyNotFoundException or FormatException) { }
        return pending;
    }

    internal static string? ConfirmManual(string bin,PluginLayout layout,string session,ISet<string> before)
    {
        string latest = Path.Combine(bin,layout.Logs,"latest");
        string dir = Path.Combine(latest,"anomalies");
        string path = Path.Combine(latest,"plugin_conflicts.jsonl");
        NoLink(latest);
        NoLink(dir);
        NoLink(path);
        using var input = OpenReadShared(path);
        CheckSingle(input);
        if (input.Length > 16 * 1024 * 1024) return null;
        using var reader = new StreamReader(input,Encoding.UTF8);
        var ids = new HashSet<uint>();
        bool bound = false;
        string build = InstalledBuild(bin,layout);
        for (int i=0;i<65536 && reader.ReadLine() is string line;i++) {
            if (line.Length == 0 && reader.Peek() == -1) break;
            try {
                using var doc = JsonDocument.Parse(line);
                var r = doc.RootElement;
                if (r.GetProperty("session").GetString()!=session || !Names.Equals(r.GetProperty("build").GetString(),build))
                    return null;
                string? kind = r.GetProperty("event").GetString(), detail = r.GetProperty("detail").GetString();
                uint id = r.GetProperty("value").GetUInt32();
                if (kind=="engine_path") bound=Names.Equals(detail?.Replace('/','\\'),layout.Engine);
                if (kind=="capture_request" && detail=="manual") ids.Add(id);
                if (bound && kind=="snapshot" && ids.Contains(id) && detail!=null &&
                    Regex.IsMatch(detail,@"^\d{6}_MANUAL_F12(?:_\d+)?\.log\z")) {
                    string file = Path.Combine(dir,detail);
                    if (!before.Contains(file) && LayoutItem(file,false) && new FileInfo(file).Length>0)
                        return $"发现本局手动快照 #{id}  {detail}";
                }
            } catch (JsonException) when (i > 0 && reader.Peek() == -1) {
                break;
            } catch (Exception ex) when (ex is JsonException or InvalidOperationException or KeyNotFoundException or FormatException) {
                return null;
            }
        }
        return null;
    }

    internal record UiReloadReceipt(int Sequence, bool Ok, uint ReloadedCount);

    internal static UiReloadReceipt? ReadLatestUiReload(TextReader reader, string session, string build, string? enginePath)
    {
        bool bound = false;
        int seq = 0;
        UiReloadReceipt? latest = null;
        for (int i = 0; i < 65536 && reader.ReadLine() is string line; i++)
        {
            if (line.Length == 0 && reader.Peek() == -1) break;
            try
            {
                using var doc = JsonDocument.Parse(line);
                var r = doc.RootElement;
                if (r.GetProperty("session").GetString() != session ||
                    !Names.Equals(r.GetProperty("build").GetString(), build)) return null;
                string? kind = r.GetProperty("event").GetString();
                string? detail = r.GetProperty("detail").GetString();
                uint val = r.GetProperty("value").GetUInt32();
                if (kind == "engine_path") bound = Names.Equals(detail?.Replace('/', '\\'), enginePath);
                if (bound && kind == "ui_reload")
                {
                    seq++;
                    latest = new(seq, Names.Equals(detail, "ok"), val);
                }
            }
            catch (JsonException) when (i > 0 && reader.Peek() == -1) { break; }
            catch (Exception ex) when (ex is JsonException or InvalidOperationException or KeyNotFoundException or FormatException)
            { return null; }
        }
        return latest;
    }

    internal static UiReloadReceipt? ReadLatestUiReload(string bin, PluginLayout layout, string session, string build)
    {
        try
        {
            string latest = Path.Combine(bin, layout.Logs, "latest");
            string path = Path.Combine(latest, "plugin_conflicts.jsonl");
            NoLink(latest);
            NoLink(path);
            using var input = OpenReadShared(path);
            CheckSingle(input);
            if (input.Length > 16 * 1024 * 1024) return null;
            using var reader = new StreamReader(input, Encoding.UTF8);
            return ReadLatestUiReload(reader, session, build, layout.Engine);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return null; }
    }

    static string SafeReport(string bin, string text)
    {
        text = text.Replace(bin,"<Bin>",StringComparison.OrdinalIgnoreCase);
        return Regex.Replace(text,@"(?:[A-Za-z]:[\\/]|\\\\)[^\r\n]*","<本机路径>");
    }

    static string WriteReport(string bin,string home,string kind,string detail,Round? round=null)
    {
        string dir = Path.Combine(bin,home,"Diagnostics");
        if (!LayoutItem(dir,true)) Directory.CreateDirectory(dir);
        NoLinkWithin(dir, bin);
        string name = $"{kind}-{DateTime.UtcNow:yyyyMMddHHmmssfff}-{Guid.NewGuid():N}.json";
        var bytes = JsonSerializer.SerializeToUtf8Bytes(new {
            format=1, operation=kind, time=DateTimeOffset.Now, detail=SafeReport(bin,detail), round
        });
        if (bytes.Length > 65536) throw new IOException("报告过长，请缩短描述");
        Persist(Path.Combine(dir,name),bytes);
        return name;
    }

    internal static Diagnosis InspectAndRecord(string bin, ConfigCopy? copy = null)
    {
        var result = Diagnose(bin, copy);
        string text = SafeReport(bin,result.Summary+"\n"+result.Detail);
        try {
            var layout = ResolveLayout(bin, copy);
            if (layout.Status.StartsWith("卸载")) return result;
            string name = WriteReport(bin,layout.Data,"environment",text);
            return result with { Detail=result.Detail+"\n已保存到 Diagnostics\\"+name };
        } catch (Exception) {
            return result with { Detail=result.Detail+"\n未能自动保存到 Diagnostics，可点「导出诊断记录」另存 TXT。以下为反馈摘要\n"+text };
        }
    }

    internal static string CompareRounds(IEnumerable<Round> source)
    {
        var lines = new List<string> { "场景 / 配置 / 身份 | 启用组合 | 复现/尝试 | 局次 | 对照条件 | 人工结论" };
        Round? first = null;
        foreach (var r in source) {
            first ??= r;
            var flags = new List<string>();
            if (r.HostLost || first.HostLost) flags.Add("共享宿主失效，对照无效");
            if (r.Scene != first.Scene || r.Config != first.Config || r.Role != first.Role || r.Action != first.Action)
                flags.Add("场景、配置、身份或操作有变化");
            if (r.Attempts <= 0 || new[]{r.Session,r.Scene,r.Config,r.Combination,r.Role}.Any(string.IsNullOrWhiteSpace))
                flags.Add("证据不足");
            lines.Add($"{r.Scene} / {r.Config} / {r.Role} | {r.Combination} | {r.Reproduced}/{r.Attempts} | {r.Session} | " +
                (flags.Count == 0 ? "待人工复核" : string.Join("，",flags)) + " | " + r.Conclusion);
        }
        return string.Join("\n",lines);
    }

    internal static string RecordRound(string bin,Round round,ConfigCopy? copy=null)
    {
        if (round.Attempts < 0 || round.Reproduced < 0 || round.Reproduced > round.Attempts)
            throw new IOException("复现次数必须在 0 和尝试次数之间。");
        var layout = ResolveLayout(bin, copy);
        if (layout.Status.StartsWith("卸载")) throw new IOException(layout.Status);
        if (round.Session.Length > 0 && round.Session != LastAttempt(bin,layout))
            throw new IOException("观测局次发生变化，请重新核对。");
        string name = WriteReport(bin,layout.Data,"round","玩家填写，未自动归因",round);
        var rounds = new List<Round>();
        string dir = Path.Combine(bin,layout.Diagnostics);
        foreach (var path in Directory.EnumerateFiles(dir,"round-*.json").OrderDescending().Take(20).Reverse()) {
            try {
                if (!LayoutItem(path,false) || new FileInfo(path).Length > 65536) continue;
                using var doc = ReadLayoutRecord(path);
                if (doc.RootElement.GetProperty("round").Deserialize<Round>() is Round r) rounds.Add(r);
            } catch (Exception) { continue; }
        }
        return "已记录 " + name + "，最近 20 轮按首行比较。打包前请检查隐私。\n" + CompareRounds(rounds);
    }
}
