using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Text.RegularExpressions;

internal static partial class PluginTools
{
    internal record Observation(string Game, string Engine, string Notice, bool Running=false,
        bool Pulse=false, bool Stalled=false, bool Alert=false, string? Archive=null, string? Bin=null,
        string? Session=null, EngineIpcResponse? LiveSnapshot=null);

    internal static string SnapshotClue(string? file)
    {
        var match=Regex.Match(file??"", @"^[0-9]{6}_([A-Z_]+?)(?:_[0-9]+)?\.log\z");
        return match.Groups[1].Value switch {
            "NAN_INF"=>T("数学已经无法解释这趟运输了。黑匣子曾记录到无效物理数值。"),
            "LAUNCH_SPIKE"=>T("本车尚未取得航空许可。黑匣子曾记录到速度突变。"),
            "SPIN_SPIKE"=>T("本车可能在练花滑。黑匣子曾记录到旋转异常。"),
            "DT_ANOMALY"=>T("黑匣子曾记录到物理时间步异常。"),
            _=>""
        };
    }

    internal static string ExitClue(uint code, string fault)
    {
        if (code==0) return fault.Length==0 ? T("有正常退出迹象。仅凭记录缺尾不能判断闪退。") :
            T("零退出码与异常记录并存，无法确认退出原因。");
        string hint = code switch {
            0xc0000005 => T("可能访问了无效内存。"),
            0xc00000fd => T("可能发生线程栈溢出。"),
            0xc000001d => T("可能执行了无效指令。"),
            0xc0000094 => T("可能发生整数除零。"),
            0xc0000374 => T("可能检测到堆损坏。"),
            0xc0000409 => T("可能触发快速失败保护。"),
            _ => T("原因未明，非零退出码也可能来自外部结束。")
        };
        return hint+T(" 无法据此判定责任插件。");
    }

    internal static string ExportIncident(Observation state)
    {
        string bin=state.Bin??throw new IOException(T("缺少目录"));
        var l=ResolveLayout(bin);
        string source=state.Archive??throw new IOException(T("无保全记录"));
        if(!Names.Equals(Path.GetDirectoryName(source),Path.Combine(bin,l.Diagnostics))) throw new IOException(T("登记位置改变"));
        return ManageIncident(bin,InspectIncident(source),false);
    }

    internal sealed class GameMonitor : IDisposable
    {
        Process? game;
        Microsoft.Win32.SafeHandles.SafeProcessHandle? limited;
        string clue="", bin="", session="", response="", beat="", issue="";
        long beatTickMs;
        DateTime start, observed;
        long? hung;
        long nextRead;
        PluginLayout? layout;
        string build="";
        bool supportsIpc;
        EngineIpcResponse? liveSnapshot;
        Observation? last;
        string? lastAttempt;
        long nextAttempt;
        double lastCpu;
        bool retentionChecked;
        string retention="", gap="";
        public void Dispose()
        {
            if(game==null) { limited?.Dispose(); limited=null; return; }
            try {
                var l=ResolveLayout(bin);
                if(!l.Status.StartsWith(T("卸载")))
                    WriteReport(bin,l.Data,"monitor",T("{0}\n观测中断 · 终端关闭、目录切换或退出信息不可读，无法确认退出结果。\n开始观测 {1:o}\n最后心跳 {2}", session, observed, beat));
            } catch { }
            limited?.Dispose();
            limited=null;
            game.Dispose();
            game=null;
        }

        void CheckAttempt()
        {
            if(Environment.TickCount64<nextAttempt) return;
            nextAttempt=Environment.TickCount64+5000;
            try {
                var l=ResolveLayout(bin);
                if(l.Status!="启用") return;
                string key=LastAttempt(bin,l);
                if(key!="" && session!="" && string.CompareOrdinal(key.Split('-')[1],session.Split('-')[1])<0)
                    return;
                if(lastAttempt==null) {
                    lastAttempt=key;
                    string reports=Path.Combine(bin,l.Diagnostics);
                    if (!Directory.Exists(reports)) return;
                    string? recent=Directory.EnumerateFiles(reports,"*.json")
                        .Where(p=>Regex.IsMatch(Path.GetFileName(p),@"^(monitor|exit)-\d{17}-[a-f0-9]{32}\.json\z"))
                        .MaxBy(p=>File.GetLastWriteTimeUtc(p));
                    if(recent!=null && Path.GetFileName(recent).StartsWith("monitor-"))
                        last=new(T("未启动"),T("等待游戏"),T("上次观测未取得退出结果，无法确认退出原因。"));
                    return;
                }
                if(key=="" || key==lastAttempt) return;
                lastAttempt=key;
                if(key==session) return;
                last=new(T("未启动"),T("未观测到进程"),T("发现新的启动记录，但未取得对应进程。可能启动时间很短，无法确认退出原因。"));
                WriteReport(bin,l.Data,"monitor",key+"\n"+last.Notice);
            } catch { }
        }

        bool Attach(string target)
        {
            using var live = GameProcessLocator.Query("SnowRunner", target);
            if (live.Snapshots.Length == 0) return false;
            if (live.Snapshots.Length > 1) throw new InvalidOperationException("multiple matching game processes");
            var snap = live.Snapshots[0];
            var lim = GameProcessLocator.TryOpenLimitedHandle(snap.Pid);
            if (snap.StartUtc is not DateTime started)
            {
                lim?.Dispose();
                throw new InvalidOperationException("cannot read process start time");
            }
            start = started;
            observed=DateTime.UtcNow;
            session = snap.LaunchKey ?? LaunchKey(snap.Pid, start.ToFileTimeUtc());
            game = live.DetachProcess(snap.Pid);
            limited=lim;
            clue=response=beat=issue=retention=gap="";
            beatTickMs=0;
            retentionChecked=false;
            lastCpu=0;
            lastAttempt=session;
            build="";
            supportsIpc=false;
            liveSnapshot=null;
            try {
                var current=ResolveLayout(bin);
                var contract=InstalledContract(bin,current);
                build=contract.Build ?? "";
                supportsIpc=contract.SupportsIpc;
                if(!current.Status.StartsWith(T("卸载")))
                    WriteReport(bin,current.Data,"monitor",T("{0}\n观测开始 {1:o}，若缺少后续退出结果则无法确认。", session, observed));
            } catch { gap=T("未能登记观测起点。"); }
            layout=null;
            nextRead=0;
            hung=null;
            last=null;
            return true;
        }

        public Observation Poll(string? target)
        {
            if (!Names.Equals(bin,target)) {
                Dispose();
                bin=target??"";
                session="";
                lastAttempt=null;
                nextAttempt=0;
                last=null;
            }
            if (bin=="") return new(T("未定位"),T("待确认"),T("请在设置终端选择游戏目录。"));
            try {
                if (game==null && !Attach(bin)) {
                    CheckAttempt();
                    return last??new(T("未启动"),T("等待游戏"),T("保持终端开启即可监测。未观测到的退出无法确认。"));
                }
                game!.Refresh();
                bool exited = GameProcessLocator.IsExited(game, limited);
                if (!exited && limited == null &&
                    (!GameProcessLocator.TryQueryInfoNoHandle(game.Id, out long liveFt, out _) ||
                     (liveFt > 0 && liveFt != start.ToFileTimeUtc())))
                {
                    exited = true;
                }
                if (exited) {
                    try {
                        last=Finish(game);
                        limited?.Dispose();
                        limited=null;
                        game.Dispose();
                        game=null;
                        return last;
                    } catch { Dispose(); return last=new(T("已退出"),T("待确认"),T("观测中断，无法读取退出结果。")); }
                }
                long now=Environment.TickCount64;
                if(now>=nextRead) {
                    nextRead=now+2000;
                    ReadLiveSignals();
                }
                bool window=false, ok=false;
                try { window=game.MainWindowHandle!=IntPtr.Zero; ok=window && game.Responding; } catch { }
                if (!window && GameProcessLocator.TryQueryWindowState(game.Id, out bool foundWin, out bool winHung) && foundWin) {
                    window = true;
                    ok = !winHung;
                }
                bool pulse=Fresh();
                if (!window && response=="ready") {
                    window = true;
                    ok = true;
                }
                if(window && !ok) hung??=now;
                else hung=null;
                double cpu=GameProcessLocator.TryGetCpuMs(game, limited);
                var health=WindowHealth((now-(hung??now))/1000,pulse,response=="ready",cpu-lastCpu>200);
                lastCpu=cpu;
                string state=!window?T("等待窗口"):ok?T("运行中"):health.State;
                string note=string.Join("\n",new[]{health.Hint,issue,retention,gap}.Where(x=>x!=""));
                return new(state,Engine(),note,true,pulse,health.Stalled,Bin:bin,Session:session,LiveSnapshot:liveSnapshot);
            } catch(Exception) {
                return new(T("无法确认"),T("待确认"),T("进程已变化、存在多个实例或访问受限，将自动重试。"));
            }
        }

        internal static bool IsHeartbeatFresh(string beatIso, long beatMonotonicMs, long nowTickMs, DateTimeOffset nowUtc)
        {
            if (beatMonotonicMs > 0)
            {
                long elapsed = nowTickMs - beatMonotonicMs;
                return elapsed is >= 0 and <= 95_000;
            }
            return beatIso != "" && DateTimeOffset.TryParse(beatIso, out var t) &&
                (nowUtc - t).TotalSeconds is >= -2 and <= 95;
        }

        bool Fresh() => IsHeartbeatFresh(beat, beatTickMs, Environment.TickCount64, DateTimeOffset.UtcNow);
        string Engine() => response=="ready" ? Fresh() ? T("心跳正常") : T("已响应 · 心跳待确认")
            : response=="abort" ? T("初始化中止") : T("响应待确认");

        FileStream Open(string path) => FileAccessBoundary.OpenReadShared(path);

        string Latest(PluginLayout l) => Path.Combine(bin, l.Logs, "latest");

        bool Bound(JsonElement r) => r.GetProperty("session").GetString()==session &&
            r.GetProperty("pid").GetInt32()==game!.Id;

        static readonly TimeSpan StartClockGrace = TimeSpan.FromMinutes(2);
        static readonly TimeSpan ExitFlushGrace = TimeSpan.FromMinutes(5);

        internal record SignalParseResult(string Response, string Beat, long BeatTickMs, string Clue, string Warning, int IncidentDays, string ObservedBuild = "");

        internal static SignalParseResult ParseSignals(TextReader reader, string session, int pid, string build, string? enginePath)
        {
            bool bound=false;
            string response="", beat="", clue="", warning="", observedBuild="";
            long beatTickMs=0;
            int days=-1;
            for(int i=0;i<65536 && reader.ReadLine() is string line;i++) {
                if (line.Length==0 && reader.Peek()==-1) break;
                JsonDocument doc;
                try { doc=JsonDocument.Parse(line); }
                catch (JsonException) when (i>0 && reader.Peek()==-1) { break; }
                using (doc) {
                    var r=doc.RootElement;
                    string? kind=r.GetProperty("event").GetString();
                    string rowBuild=r.TryGetProperty("build", out var bp) ? (bp.GetString() ?? "") : "";
                    if (r.GetProperty("session").GetString()!=session ||
                        r.GetProperty("pid").GetInt32()!=pid ||
                        i==0 && kind!="start") throw new IOException();
                    if (i == 0 && !string.IsNullOrEmpty(rowBuild)) observedBuild = rowBuild;
                    else if (!string.IsNullOrEmpty(observedBuild) && !string.IsNullOrEmpty(rowBuild) && !Names.Equals(observedBuild, rowBuild))
                        throw new IOException();
                    if(kind=="engine_path") bound=true;
                    if(!bound) continue;
                    if(kind is "ready" or "abort") response=kind;
                    if(kind=="incident_days") days=r.GetProperty("value").GetInt32();
                    if(kind=="history_protected") warning=T("历史记录超限或无法安全轮转。请检查 [109] 容量、已保全现场和文件占用。");
                    if(kind=="skipped" && r.GetProperty("value").GetUInt32()==0) warning=T("有模块未能初始化，请查看环境诊断。");
                    if(kind=="duplicate_rejected") warning=T("已拒绝重复加载引擎，请核对安装位置。");
                    if(kind=="snapshot" && SnapshotClue(r.GetProperty("detail").GetString()) is { Length: >0 } hint)
                        clue=hint;
                    if(kind=="observed") {
                        var stamp=DateTime.ParseExact(r.GetProperty("ts").GetString()!,"yyyy-MM-dd HH:mm:ss.fff",
                            System.Globalization.CultureInfo.InvariantCulture);
                        beat=new DateTimeOffset(stamp,TimeSpan.FromMinutes(r.GetProperty("offset_min").GetInt32())).ToString("o");
                        if (r.TryGetProperty("last_ok_ms", out var tickProp) && tickProp.TryGetInt64(out long tickVal) && tickVal > 0)
                            beatTickMs = tickVal;
                    }
                }
            }
            return new(response, beat, beatTickMs, clue, warning, days, observedBuild);
        }

        internal static string SummarizeIpcWarnings(EngineIpcResponse resp)
        {
            if (resp.Warnings.DuplicateRejected) return T("已拒绝重复加载引擎，请核对安装位置。");
            if (resp.Warnings.HistoryProtected) return T("历史记录超限或无法安全轮转。请检查 [109] 容量、已保全现场和文件占用。");
            if (resp.Modules.Any(m => !m.Committed && m.Status == 0)) return T("有模块未能初始化，请查看环境诊断。");
            if (resp.Warnings.Incomplete) return T("部分插件或模块扫描受限，详情请查看环境诊断。");
            return "";
        }

        void ReadLiveSignals()
        {
            try {
                layout??=ResolveLayout(bin);
                if(layout.Status!="启用") { liveSnapshot=null; issue=T("登记状态 · ")+layout.Status; return; }
                if (!supportsIpc && layout.Engine != null) {
                    var c = EngineContract.Read(Path.Combine(bin, layout.Engine), Digest(Path.Combine(bin, layout.Engine)));
                    if (c != null) { build = c.Build ?? build; supportsIpc = c.SupportsIpc; }
                }
                if (!supportsIpc) {
                    liveSnapshot = null;
                    issue = T("当前运行的是旧版引擎，不支持实时通信；请退出游戏并更新插件。");
                    return;
                }
                var call = EngineIpcClient.QueryStatus(game!.Id, 400);
                if (call.Status == EngineIpcCallStatus.Ok && call.Response is { } resp &&
                    EngineIpcClient.MatchesProcessSession(resp, session, game.Id))
                {
                    liveSnapshot = resp;
                    if (!string.IsNullOrEmpty(resp.Build)) build = resp.Build;
                    response = string.IsNullOrEmpty(resp.Phase) ? "ready" : resp.Phase;
                    beatTickMs = resp.TickMs > 0 ? resp.TickMs : Environment.TickCount64;
                    beat = DateTimeOffset.Now.ToString("o");
                    if (!string.IsNullOrEmpty(resp.LastCapture.File) &&
                        SnapshotClue(resp.LastCapture.File) is { Length: > 0 } hint)
                        clue = hint;
                    if (!retentionChecked && response == "ready" && resp.Warnings.IncidentDays >= 0) {
                        retentionChecked = true;
                        try { retention = ExpireIncidents(bin, resp.Warnings.IncidentDays); }
                        catch { retention = T("到期现场无法安全核对，已保留。"); }
                    }
                    issue = response == "abort" ? T("本局引擎初始化中止，请检查环境诊断。") : SummarizeIpcWarnings(resp);
                    return;
                }
                liveSnapshot = null;
                if (call.Status == EngineIpcCallStatus.AccessDenied) {
                    issue = T("检测到引擎实时通道，但当前前端权限受限无法连接（请以与游戏相同权限运行 SRConfig）。");
                    return;
                }
                if (call.Status == EngineIpcCallStatus.Timeout) {
                    issue = T("引擎实时通道响应超时，将继续自动重试。");
                    return;
                }
                issue = (beat != "" || beatTickMs > 0) && !Fresh()
                    ? T("引擎实时心跳已中断，请检查游戏是否卡顿或已退出。")
                    : "";
            } catch {
                liveSnapshot = null;
                issue = T("暂未核实本局插件实时通道，游戏进程仍单独监测。");
            }
        }

        void ReadExitSignalsFromLog()
        {
            try {
                layout??=ResolveLayout(bin);
                if(layout.Status!="启用") { issue=T("登记状态 · ")+layout.Status; return; }
                string latest=Latest(layout);
                using var input=Open(Path.Combine(latest,"plugin_conflicts.jsonl"));
                if(input.Length>16*1024*1024) throw new IOException();
                using var reader=new StreamReader(input);
                var parsed=ParseSignals(reader, session, game!.Id, build, layout.Engine);
                if (!string.IsNullOrEmpty(parsed.ObservedBuild)) build = parsed.ObservedBuild;
                if (parsed.Response!="") response=parsed.Response;
                if (parsed.Beat!="") beat=parsed.Beat;
                if (parsed.BeatTickMs>0) beatTickMs=parsed.BeatTickMs;
                if (parsed.Clue!="") clue=parsed.Clue;
                if(!retentionChecked && response=="ready" && parsed.IncidentDays>=0) {
                    retentionChecked=true;
                    try {retention=ExpireIncidents(bin,parsed.IncidentDays);}
                    catch {retention=T("到期现场无法安全核对，已保留。");}
                }
                issue=response=="abort" ? T("本局引擎初始化中止，请检查环境诊断。") : parsed.Warning;
            } catch {
                if (response == "") issue=T("暂未核实本局插件信号，游戏进程仍单独监测。");
            }
        }

        string Fault(string folder,DateTime end)
        {
            string path=Path.Combine(folder,"crash.log");
            if(!File.Exists(path)) return "";
            using var f=Open(path);
            var time=File.GetLastWriteTimeUtc(path);
            if(time<start-StartClockGrace || time>end+ExitFlushGrace) return "";
            using var reader=new StreamReader(f);
            char[] head=new char[256*1024];
            return CrashEvidence(new string(head,0,reader.ReadBlock(head)),build);
        }

        bool Matches(string folder)
        {
            try {
                if (!Directory.Exists(folder)) return false;
                using var f=Open(Path.Combine(folder,"plugin_conflicts.jsonl"));
                if(f.Length>16*1024*1024) return false;
                using var reader=new StreamReader(f);
                using var doc=JsonDocument.Parse(reader.ReadLine()??"");
                return Bound(doc.RootElement) && doc.RootElement.GetProperty("event").GetString()=="start";
            } catch { return false; }
        }

        string? FindSession(PluginLayout l)
        {
            string root=Path.Combine(bin,l.Logs);
            if (!Directory.Exists(root)) return null;
            foreach(string name in new[]{"latest","prev"}) {
                string path=Path.Combine(root,name);
                if(Matches(path)) return path;
            }
            string history=Path.Combine(root,"history");
            if(!Directory.Exists(history)) return null;
            return Directory.EnumerateDirectories(history).Take(64).FirstOrDefault(Matches);
        }

        Observation Finish(Process p)
        {
            bool hasExit = GameProcessLocator.TryGetExitInfo(p, limited, out uint code, out DateTime end);
            if (!hasExit) { code = 0; end = DateTime.UtcNow; }
            layout=null;
            liveSnapshot=null;
            ReadExitSignalsFromLog();
            string fault="", entry=T("入口待确认");
            string? folder=null;
            if(layout!=null && !layout.Status.StartsWith(T("卸载"))) {
                try { if(LastAttempt(bin,layout)==session) entry=T("已观察到入口"); } catch { }
                try {
                    folder=FindSession(layout);
                    if(folder!=null) {
                        string candidate=Fault(folder,end);
                        if(Matches(folder)) fault=candidate;
                    }
                } catch { issue+=T(" 异常证据不可读。"); }
            }
            bool alert=(hasExit && code!=0) || fault!="";
            string title=!alert ? T("本次运输已结束") : !hasExit || code==0 ? T("退出情况待核对") :
                (end-start).TotalSeconds<60 ? T("今天不适合出车。") : T("本次运输提前结束。");
            string exitLine = hasExit ? T("退出码 0x{0:X8}（{1}）", code, code) : T("退出码 权限受限未读（已按本局日志核对）");
            string summary=T("{0}\n\n{1:MM-dd HH:mm:ss}  ·  运行 {2:dd\\\\.hh\\\\:mm\\\\:ss}\n{3}\n", title, end.ToLocalTime(), end-start, exitLine)+
                (fault=="" ? T("未确认同局致命异常") : fault)+"\n\n"+(hasExit ? ExitClue(code,fault) : "");
            if(alert && clue!="") summary+="\n\n"+clue+T(" 这条线索无法证明退出原因。");
            string detail=T("{0}\n启动 {1:o}\n观测 {2:o}\n退出 {3:o}\n{4} · {5}\n最后心跳 {6}\n{7}\n{8}", session, start, observed, end, entry, Engine(), beat, issue, summary);
            string? archive=null;
            if(layout!=null && !layout.Status.StartsWith(T("卸载"))) {
                try { WriteReport(bin,layout.Data,"exit",detail); }
                catch { summary+=T("\n退出报告未能保存。"); }
                if(alert) {
                    try {
                        archive=Preserve(layout,detail,folder,end);
                        try {SealIncident(archive);} catch {summary+=T("\n现场登记失败，仅可查看或导出。");}
                        summary+=folder==null ? T("\n仅保全退出摘要，缺少已核实的本局日志。") : T("\n已保全本局记录及可用抓拍。");
                    } catch { summary+=T("\n现场保全失败，请尽快打包。"); }
                }
            try { CompleteScene(bin,session); } catch { summary+=T("\n救援现场未能补齐，请从 [666] 重试。"); }
            } else summary+=T("\n未确认登记目录，未保存报告。");
            return new(T("已退出"),T("已停止"),summary,Alert:alert,Archive:archive,Bin:bin,Session:session);
        }

        string Preserve(PluginLayout l,string detail,string? folder,DateTime end)
        {
            string dir=Path.Combine(bin,l.Diagnostics);
            Directory.CreateDirectory(dir);
            NoLinkWithin(dir, bin);
            string path=Path.Combine(dir,$"incident-{session}-{Guid.NewGuid():N}.zip");
            string pending=path+".partial";
            using(var output=File.Open(pending,FileMode.CreateNew,FileAccess.Write,FileShare.None))
            {
            using var zip=new ZipArchive(output,ZipArchiveMode.Create);
            using(var writer=new StreamWriter(zip.CreateEntry("SESSION.txt").Open())) writer.Write(detail);
            if(folder!=null) {
                if(!Matches(folder)) throw new IOException();
                void CopyFiles(string root,string prefix) {
                    if (!Directory.Exists(root)) return;
                    foreach(string file in Directory.EnumerateFiles(root)) {
                        string name=Path.GetFileName(file);
                        if(prefix=="latest/" ? name is not ("boot.log" or "240hz.log" or "tweaks.log" or
                            "trace.log" or "coop.log" or "offroad_prof.csv" or "offroad_steps.csv" or "offroad_ruts.csv" or
                            "offroad_soil.csv" or "plugin_conflicts.jsonl" or "crash.log") :
                            !Regex.IsMatch(name,@"^[A-Za-z0-9_.-]+\.(log|jsonl)\z")) continue;
                        var stamp=File.GetLastWriteTimeUtc(file);
                        if(stamp<start-StartClockGrace || stamp>end+ExitFlushGrace) continue;
                        using var stream=Open(file);
                        using var dest=zip.CreateEntry(prefix+Path.GetFileName(file),CompressionLevel.Fastest).Open();
                        stream.CopyTo(dest);
                    }
                }
                CopyFiles(folder,"latest/");
                string shots=Path.Combine(folder,"anomalies");
                if(Directory.Exists(shots)) CopyFiles(shots,"latest/anomalies/");
                if(!Matches(folder)) throw new IOException();
            }
            }
            File.Move(pending,path);
            return path;
        }
    }
}
