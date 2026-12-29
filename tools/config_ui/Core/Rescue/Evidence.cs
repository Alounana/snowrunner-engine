using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Text.RegularExpressions;

internal static partial class PluginTools
{
    internal record Proof(string Name, string Hash, long Bytes, string? Archive = null);
    internal record Scene(Guid Id, string Token, string Installation, string Build, DateTimeOffset Time,
        string Session, bool Running, string[] Before, string Reason = "[666] 玩家手动保全");
    internal record SceneEvidence(Scene Target, int Revision, DateTimeOffset Saved, bool Waiting, string Capture,
        Proof[] Files, string[] Gaps, bool Requested)
    {
        public bool Ready => !Waiting && Catalog.Load().Files.Values.All(f => Files.Any(x => x.Name == f.Name));
        public string Summary => $"{Target.Time:MM-dd HH:mm:ss} · {Target.Session} · " +
            (Waiting ? T("待退游补齐") : Gaps.Length > 0 ? T("部分保全") : T("已保全")) + T(" · {0} 项\n", Files.Length) +
            Capture + "\n" + string.Join("\n", Gaps) + (Ready ? "" : T("\n暂不能切换，请补齐原件或导出缺项报告。"));
    }

    static string ScenePath(RescueJournal j, string token) => Path.Combine(j.Root, j.Paths.Diagnostics,
        "scene-" + RescueHash(System.Text.Encoding.UTF8.GetBytes(token)) + ".json");
    static string Blob(RescueJournal j, string hash) => Path.Combine(j.Root, j.Paths.Backups, $"proof-{hash}.bin");

    static T ReadProof<T>(string path, string? hash = null)
    {
        NoLink(path);
        using var f = OpenReadShared(path);
        CheckSingle(f);
        if (f.Length > 4 * 1024 * 1024 || hash != null && FileIdentity(f).Hash != hash)
            throw new IOException(L10n.T("现场记录校验失败"));
        f.Position = 0;
        try { return JsonSerializer.Deserialize<T>(f) ?? throw new IOException(L10n.T("现场记录为空")); }
        catch (JsonException e) { throw new IOException(L10n.T("现场记录损坏"), e); }
    }

    static Scene? PendingScene(RescueJournal j, string token)
    {
        string path = ScenePath(j, token);
        if (!LayoutItem(path, false)) return null;
        var s = ReadProof<Scene>(path);
        if (s.Token != token || s.Installation != s.Id.ToString("N") || s.Id == Guid.Empty ||
            s.Before == null || s.Session == null || s.Session != "" && !Regex.IsMatch(s.Session, @"^\d+-[0-9a-f]{16}\z"))
            throw new IOException(T("现场归属不符"));
        return s;
    }

    static SceneEvidence? LatestProof(RescueJournal j, Scene s)
    {
        string prefix = $"proof-{s.Id:N}-";
        string? file = Directory.EnumerateFiles(Path.Combine(j.Root,j.Paths.Diagnostics), prefix+"*.json")
            .Max(StringComparer.Ordinal);
        if (file == null) return null;
        var hash = Path.GetFileNameWithoutExtension(file).Split('-').Last();
        var e = ReadProof<SceneEvidence>(file, hash);
        if (e.Target == null || e.Target with { Before = s.Before } != s || e.Files == null || e.Gaps == null ||
            Path.GetFileName(file) != $"{prefix}{e.Revision:D8}-{hash}.json") throw new IOException(T("现场版本不符"));
        return e;
    }

    static void RequireOriginals(RescueJournal j, Guid id, string token)
    {
        var s = PendingScene(j,token);
        if (s == null || s.Id != id || LatestProof(j,s) is not { Ready:true } saved)
            throw new IOException(T("请先补齐现场原件。"));
        foreach (var f in Catalog.Load().Files.Values)
        {
            var proof = saved.Files.Single(x=>x.Name==f.Name);
            string hash = FileIdentity(Path.Combine(j.Root,j.Paths.Config,f.Name)).Hash;
            if (hash != proof.Hash || FileIdentity(Blob(j,hash)).Hash != hash)
                throw new IOException(f.Name+T(" 或保全原件已变化，请保留双方并重新核对。"));
        }
    }

    static string TargetSession(RescueJournal j, out bool running, ConfigCopy? copy = null)
    {
        if (copy != null) { running = false; return LastAttempt(j.Root, j.Paths); }
        using var live = GameProcessLocator.Query("SnowRunner", j.Root);
        running = live.TotalAlive != 0;
        if (!running) return LastAttempt(j.Root, j.Paths);
        if (live.Snapshots.Length != 1 || live.Snapshots[0].LaunchKey is not string launchKey)
            throw new IOException(T("无法确定唯一目标游戏"));
        return launchKey;
    }

    static string[] Shots(string folder)
    {
        string dir = Path.Combine(folder,"anomalies");
        if (!LayoutItem(folder,true) || !LayoutItem(dir,true)) return [];
        return Directory.EnumerateFiles(dir,"??????_MANUAL_F12*.log").Select(x=>Path.GetFileName(x)).Take(512).ToArray();
    }

    internal static SceneEvidence PreserveScene(string folder, string token, Action<string>? fault = null,
        string? exitSession = null, Guid? expectedId = null, ConfigCopy? copy = null, bool allowRunning = false)
    {
        string bin = TargetRoot(folder, copy);
        var store = new SaveStore(bin, copy);
        using var lease = store.Enter();
        store.RequireNoPending(true);
        var j = RescueJournal.Open(bin,Writable(bin, copy));
        var view = j.Inspect();
        if (view.Token != token || view.Conflict != "") throw new IOException(T("救援进度已变更"));
        string sceneToken = view.Locked ? $"active-{view.Token}" : token;
        var s = PendingScene(j, sceneToken);
        if (expectedId.HasValue && expectedId.Value != Guid.Empty && (s?.Id ?? Guid.Empty)!=expectedId.Value) throw new IOException(T("现场已变化，请重新检查"));
        string latest = Path.Combine(bin,j.Paths.Logs,"latest");
        if (exitSession != null && s?.Session != exitSession) throw new IOException(T("退出局次不符"));
        bool fresh = s == null;
        if (s == null) {
            j.EnsureDirectory(j.Paths.Diagnostics);
            var time = DateTimeOffset.Now;
            string target = TargetSession(j,out bool running,copy);
            var id=Guid.NewGuid();
            string reason = view.Locked ? T("[666] 救援中追加保全") : T("[666] 玩家手动保全");
            s = new(id,sceneToken,id.ToString("N"),j.Build,time,target,running,running ? Shots(latest) : [],reason);
            PublishRescue(ScenePath(j,sceneToken),JsonSerializer.SerializeToUtf8Bytes(s));
        }
        var last = LatestProof(j,s);
        bool runningNow = copy == null && RescuePhase(false) is GamePhase.Running or GamePhase.Unknown;
        bool wait = !allowRunning && runningNow;

        string capture = last?.Capture ?? (copy != null ? T("独立副本环境，未向真实游戏发送抓拍") : s.Running ? T("抓拍中断或未确认") : T("游戏未运行，未请求抓拍"));
        bool sent = last?.Requested ?? false;
        var gaps = new List<string>();
        var files = last?.Files.ToList() ?? [];
        void Try(string label, Action work) {
            try { work(); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or
                InvalidOperationException or KeyNotFoundException or System.ComponentModel.Win32Exception or InvalidDataException)
            { gaps.Add(label+" · "+SafeReport(bin,ex.Message)); }
        }
        if (fresh && s.Running) Try(T("抓拍"), () => {
            if (j.Build.Length == 0) throw new IOException(T("接口声明缺失或不兼容，未发送请求"));
            if (TargetSession(j, out bool live) != s.Session || !live)
                throw new IOException(T("局次已变或游戏已退出"));
            int pid = int.Parse(s.Session.Split('-')[0]);
            var call = EngineIpcClient.Capture(pid, 3000);
            if (call.Status == EngineIpcCallStatus.AccessDenied)
                throw new IOException(T("权限受限无法连接引擎实时抓拍通道"));
            if (call.Status != EngineIpcCallStatus.Ok || call.Response is not { } resp)
                throw new IOException(T("引擎实时抓拍通道未就绪（旧版引擎请更新后重试）"));
            sent = true;
            if (resp.Ok)
            {
                string file = string.IsNullOrEmpty(resp.CaptureFile) ? T("(已写入)") : resp.CaptureFile;
                capture = T("发现本局手动快照 #{0}  {1}", resp.CaptureId, file);
            }
            else
            {
                capture = resp.CaptureReason switch {
                    "disabled" => T("手动抓拍开关已关闭（ManualSnapshot=0）"),
                    "manual_budget" => T("本局手动抓拍次数已达上限"),
                    _ => T("抓拍写入失败")
                };
            }
        });
        long budget = 256L*1024*1024 - files.Sum(x=>x.Bytes);
        var reuse = new Dictionary<string,Proof>();
        void Save(string name, byte[] data, bool original=false) {
            string hash = RescueHash(data);
            var prior=files.FirstOrDefault(x=>x.Name==name && x.Hash==hash);
            if (prior!=null && (prior.Archive==null && LayoutItem(Blob(j,hash),false) &&
                FileIdentity(Blob(j,hash)).Hash==hash || prior.Archive!=null && reuse.GetValueOrDefault(name)==prior)) return;
            if (prior!=null) { files.Remove(prior); budget+=prior.Bytes; }
            if (original && files.Any(x=>x.Name==name)) throw new IOException(T("个人配置已变化，保留首次原件"));
            if (budget<data.Length) throw new IOException(T("本轮达到 256 MiB，请导出或释放无关现场"));
            if (reuse.TryGetValue(name,out var zip) && zip.Hash==hash) files.Add(zip);
            else {
                string dest = Blob(j,hash);
                if (!LayoutItem(dest,false)) {
                    fault?.Invoke(name);
                    NoLink(Path.GetDirectoryName(dest)!);
                    PublishRescue(dest,data);
                }
                if (FileIdentity(dest).Hash!=hash) throw new IOException(T("原件回读不符"));
                files.Add(new(name,hash,data.Length));
            }
            budget-=data.Length;
        }
        byte[] Read(string path, int max) {
            NoLink(path);
            using var input = OpenReadShared(path);
            CheckSingle(input);
            long size = input.Length;
            if (size>max) gaps.Add(Path.GetFileName(path)+T(" 超限，仅保存前段"));
            byte[] bytes = new byte[Math.Min(size,max)];
            input.ReadExactly(bytes);
            if (input.Length!=size) gaps.Add(Path.GetFileName(path)+T(" 仍在写入"));
            return bytes;
        }
        foreach (var f in Catalog.Load().Files.Values) Try(f.Name,()=>{
            string path = Path.Combine(bin,j.Paths.Config,f.Name);
            NoLink(path);
            if (new FileInfo(path).Length>4194304) throw new IOException(T("原件超限"));
            var data = Read(path,4194304);
            if (RescueHash(data)!=FileIdentity(path).Hash) throw new IOException(T("读取时发生变化"));
            Save(f.Name,data,true);
        });
        if (s.Session=="") gaps.Add(T("没有启动凭据，不能确认日志局次"));
        else {
            Try(T("启动凭据"),()=>{
                var parts=s.Session.Split('-');
                string name=$"launch-{parts[1].ToUpperInvariant()}-{int.Parse(parts[0]):X8}.attempt";
                Save(name,Read(Path.Combine(bin,j.Paths.Runtime,name),0));
            });
            Try(T("自动现场"),()=>ReuseIncident(j,s,files,reuse));
            Try(T("观测"),()=>{
                bool exit=false;
                foreach (string file in Directory.EnumerateFiles(Path.Combine(bin,j.Paths.Diagnostics),"*.json")
                    .Where(x=>Regex.IsMatch(Path.GetFileName(x),@"^(exit|monitor)-\d{17}-[a-f0-9]{32}\.json\z"))) {
                    byte[] data=Read(file,65536);
                    using var doc=JsonDocument.Parse(data);
                    if (doc.RootElement.GetProperty("detail").GetString()?.StartsWith(s.Session+"\n",StringComparison.Ordinal)!=true) continue;
                    Save(Path.GetFileName(file),data);
                    exit |= Path.GetFileName(file).StartsWith("exit-");
                }
                if (!exit) gaps.Add(T("尚无同局退出观测，终端可能未常驻"));
            });
            Try(T("日志"),()=>{
                string dir=FindSceneLogs(j,s);
                if (sent && dir==latest && !capture.StartsWith(T("发现"))) {
                    var before=s.Before.Select(x=>Path.Combine(dir,"anomalies",x)).ToHashSet(Names);
                    if (LayoutItem(Path.Combine(dir,"anomalies"),true) && ConfirmManual(bin,j.Paths,s.Session,before) is string result)
                        capture=result;
                }
                using var pin=OpenReadShared(Path.Combine(dir,"plugin_conflicts.jsonl"));
                CheckSingle(pin);
                if (FindSceneLogs(j,s)!=dir) throw new IOException(T("日志已轮转"));
                foreach (string name in LogNames.Append("crash.log")) {
                    string path=Path.Combine(dir,name);
                    if (name=="crash.log" && !File.Exists(path)) continue;
                    Try(name,()=>Save("latest/"+name,Read(path,16*1024*1024)));
                }
                string shots=Path.Combine(dir,"anomalies");
                if (LayoutItem(shots,true))
                    foreach (var path in Directory.EnumerateFiles(shots).Where(x=>Regex.IsMatch(Path.GetFileName(x),@"^[A-Za-z0-9_.-]+\.(log|jsonl)\z")))
                        Try(Path.GetFileName(path),()=>Save("latest/anomalies/"+Path.GetFileName(path),Read(path,16*1024*1024)));
                if (FindSceneLogs(j,s)!=dir) throw new IOException(T("日志轮转，需重新核实"));
            });
            if (s.Running && !capture.StartsWith(T("发现"))) gaps.Add(T("抓拍缺少同局落盘凭据"));
        }
        runningNow |= copy == null && RescuePhase(false) is GamePhase.Running or GamePhase.Unknown;
        wait |= !allowRunning && runningNow;
        if (wait) gaps.Add(T("进程可能仍在写入，请退游后补齐"));
        else if (runningNow) gaps.Add(T("游戏运行中保全现场，部分运行日志可能仍在写入（已保留个人配置原件，仍可继续启用救援，当场生效）"));
        var result=new SceneEvidence(s,(last?.Revision??0)+1,DateTimeOffset.Now,wait,capture,files.ToArray(),gaps.ToArray(),sent);
        if (RescueJournal.Open(bin,Writable(bin,copy))!=j || j.Inspect().Token!=token) throw new IOException(T("安装或救援已变化"));
        byte[] manifest=JsonSerializer.SerializeToUtf8Bytes(result);
        if (manifest.Length>4194304) throw new IOException(T("现场清单过大"));
        PublishRescue(Path.Combine(bin,j.Paths.Diagnostics,$"proof-{s.Id:N}-{result.Revision:D8}-{RescueHash(manifest)}.json"),manifest);
        return result;
    }
}
