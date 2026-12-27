using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

internal static partial class PluginTools
{
    internal static string CrashEvidence(string text,string build)
    {
        var m=Regex.Match(text,@"FATAL (?:UNHANDLED )?EXCEPTION \((VEH|UEF)\)\r?\nBuildID=([^\r\n]+)\r?\nExceptionCode=(?:0x)?([0-9a-fA-F]{8})\b");
        if(!m.Success) return "";
        string fileBuild = m.Groups[2].Value.Trim();
        string code=m.Groups[3].Value;
        string buildNote = !string.IsNullOrEmpty(build) && !Names.Equals(fileBuild, build)
            ? $"（崩溃构建 {fileBuild}，与当前磁盘构建 {build} 不同）"
            : "";
        var lines=new List<string>{$"同局异常线索 · {m.Groups[1]} 0x{code}{buildNote}"};
        var module=Regex.Match(text,@"(?m)^Module=([^\r\n]+?)  RVA=((?:0x)?[0-9A-Fa-f]+)");
        var cave=Regex.Match(text,@"(?m)^Cave=([^\r\n]{1,80})");
        if(module.Success) lines.Add($"异常位置 · {Path.GetFileName(module.Groups[1].Value)} + {module.Groups[2]}");
        else if(cave.Success) lines.Add("异常位置 · 插件代码区 "+cave.Groups[1].Value);
        if(text.Contains("KnownFingerprint=#5B NetProtocolReplication::OnNodeDisconnected"))
            lines.Add("匹配已知断线异常，可能在清理网络节点时访问了空槽。");
        else if(code.Equals("C0000005",StringComparison.OrdinalIgnoreCase)) {
            string op=Regex.Match(text,@"(?m)^AccessOp=(READ|WRITE|DEP)").Groups[1].Value;
            lines.Add(op switch {
                "READ"=>"读取内存时发生访问冲突。",
                "WRITE"=>"写入内存时发生访问冲突。",
                "DEP"=>"尝试执行不可执行的内存。",
                _=>"发生内存访问冲突。"
            });
        }
        var frames=Regex.Matches(text,@"(?m)^  #\d+  ([^\\/\r\n]{1,128})\+0x[0-9A-Fa-f]+")
            .Select(x=>x.Groups[1].Value).Distinct(Names).Take(4).ToArray();
        if(frames.Length>0) lines.Add("调用栈涉及 · "+string.Join(" → ",frames));
        int pos=text.IndexOf("--- Recent Blackbox Samples",StringComparison.Ordinal);
        if(pos>=0) {
            string tail=text[pos..].Split("=== CRASH DUMP:",2)[0];
            var samples=Regex.Matches(tail,@"(?m)^    \d+ms  g=(-?\d+) thr=(\S+) brk=(\S+) spd=(\S+) v=\([^\r\n]{1,100}\) \|w\|=(\S+) dt=(\S+)");
            if(samples.Count>0) {
                var s=samples[^1].Groups;
                lines.Add($"末条物理样本 · {s[4]} km/h · 挡位 {s[1]} · 油门 {s[2]} · 制动 {s[3]} · 角速度 {s[5]} rad/s · 步长 {s[6]} ms");
                if(tail.Contains("NAN_INF") || s[4].Value=="NaN") lines.Add("物理样本出现非有限数值。");
                else if(tail.Contains("LAUNCH_SPIKE")) lines.Add("物理样本出现速度突变。");
                else if(tail.Contains("SPIN_SPIKE")) lines.Add("物理样本出现旋转异常。");
            }
        }
        lines.Add("栈中模块及物理样本仅供排查，不能确定责任或驾驶车辆。");
        return string.Join("\n",lines);
    }

    internal static (string State,string Hint,bool Stalled) WindowHealth(long seconds,bool pulse,bool engine,bool active)
    {
        if(seconds<30) return ("等待响应","",false);
        if(seconds<120 && (pulse || active))
            return ("可能正在加载",pulse ? "窗口暂未响应，插件仍有近期心跳。请等待加载完成。" :
                "窗口暂未响应，游戏仍有处理活动，可能正在加载。",false);
        string reason=pulse ? "插件仍有近期心跳。" : engine ? "插件心跳缺失或已过期。" : "尚未确认插件响应。";
        return ("疑似卡死",$"窗口已连续 {seconds} 秒未响应。{reason}长加载也可能出现此情况，请等待恢复或尝试抓拍。",true);
    }

    static readonly string[] LogNames=["boot.log","240hz.log","tweaks.log","coop.log","trace.log",
        "plugin_conflicts.jsonl","offroad_prof.csv","offroad_steps.csv","offroad_ruts.csv","offroad_soil.csv"];

    internal static string Usage(string bin, string? expected, ConfigCopy? copy = null)
    {
        var l = ResolveLayout(bin, copy);
        string root=Path.Combine(bin,l.Logs), latest=Path.Combine(root,"latest");
        string path=Path.Combine(latest,"plugin_conflicts.jsonl");
        using var input=FileAccessBoundary.OpenReadShared(path);
        if(input.Length>16*1024*1024) throw new IOException("诊断记录超过读取范围");
        using var reader=new StreamReader(input);
        var limits=new Dictionary<string,long>();
        var full=new HashSet<string>();
        string? session=null;
        string? logBuild=null;
        bool bound=false;
        string? diskBuild=null;
        try { diskBuild = InstalledBuild(bin,l); } catch { }
        for(int i=0;i<2049 && reader.ReadLine() is string line;i++) {
            if (line.Length == 0 && reader.Peek() == -1) break;
            JsonDocument doc;
            try { doc = JsonDocument.Parse(line); }
            catch (JsonException) when (i > 0 && reader.Peek() == -1) { break; }
            using (doc) {
                var r=doc.RootElement;
                var kind=r.GetProperty("event").GetString();
                var key=r.GetProperty("detail").GetString()??"";
                session??=r.GetProperty("session").GetString();
                logBuild??=r.TryGetProperty("build", out var bp) ? bp.GetString() : null;
                if((i==0 && kind!="start") || session!=r.GetProperty("session").GetString() ||
                   expected!=null && expected!=session)
                    throw new IOException("当前局次不匹配");
                if(kind=="engine_path") bound=true;
                if(bound && kind=="log_limit") limits[key]=r.GetProperty("value").GetUInt32();
                if(bound && kind=="log_full") full.Add(key);
            }
        }
        if(session==null) throw new IOException("缺少有效的日志局次记录");
        string buildNote = !string.IsNullOrEmpty(logBuild) && !string.IsNullOrEmpty(diskBuild) && !Names.Equals(logBuild, diskBuild)
            ? $"（构建 {logBuild}，磁盘已更新为 {diskBuild}）"
            : "";
        var result=new List<string>{(expected==null?"最近有记录的局次 ":"本局 ")+session+buildNote,"文件名    已用 / 上限    剩余（MiB）"};
        foreach(string name in LogNames) {
            try {
                string file=Path.Combine(latest,name);
                long used=0;
                if(File.Exists(file)) {
                    using var stream=FileAccessBoundary.OpenReadShared(file);
                    used=stream.Length;
                    if(name=="boot.log") {
                        stream.Position=Math.Max(0,used-65536);
                        using var tail=new StreamReader(stream);
                        foreach(Match hit in Regex.Matches(tail.ReadToEnd(),@"File byte limit reached: ([\w.]+)"))
                            full.Add(hit.Groups[1].Value);
                    }
                }
                if(!limits.TryGetValue(name,out long limit)) {result.Add($"{name}    {used/1048576d:F3} / 未确认");continue;}
                string status=full.Contains(name)||used>=limit?"已写满":$"余 {(limit-used)/1048576d:F3}";
                result.Add($"{name}    {used/1048576d:F3} / {limit/1048576}    {status}");
            } catch(IOException) {result.Add(name+"    无法读取");}
        }
        return string.Join("\n",result);
    }
}
