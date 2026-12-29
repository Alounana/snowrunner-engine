using System.Diagnostics;
using System.Text.Json;
using System.IO;
using System.Threading;

internal static partial class PluginTools
{
    internal static string ModulePath(string path) => GameProcessLocator.ModulePath(path);

    internal static bool GamePath(string bin, string? path) => GameProcessLocator.GamePath(bin, path);

    internal sealed record Diagnosis(string Summary, string Detail);
    // A path in the module snapshot says nothing about ownership or initialization.
    internal static string ModuleSources(string bin, IEnumerable<string> paths)
    {
        var modules = paths.Select(ModulePath).ToArray();
        string Describe(string name)
        {
            var origins = modules.Where(path => Names.Equals(Path.GetFileName(path), name))
                .Select(path => Names.Equals(path, Path.Combine(bin, name)) ? T("游戏目录") :
                    Names.Equals(path, Path.Combine(Environment.SystemDirectory, name)) ? T("系统目录") : T("其他路径"))
                .Distinct().OrderBy(x => x, StringComparer.Ordinal);
            return name + " · " + string.Join("、", origins.DefaultIfEmpty(T("未见映射")));
        }
        string[] names = ["winmm.dll", "version.dll", "dinput8.dll", "hid.dll", "iphlpapi.dll", "dbghelp.dll"];
        return T("同名模块路径（仅本次快照，归属和功能待核对）\n") + string.Join("\n", names.Select(Describe));
    }

    internal static string IpcPipeName(int pid) => EngineIpcClient.PipeFullPath(pid);

    internal static bool HasWatcher(int pid) => EngineIpcClient.ProbeAvailable(pid);

    internal static string Evidence(PluginFile[] engines, bool mapped, bool watcher)
    {
        bool known = engines.Length == 1 && engines[0].Known != null;
        string disk = engines.Length switch {
            0 => T("未发现"), > 1 => T("多份候选"), _ => known ? T("已安装") : T("身份待核对")
        };
        return T("文件 · {0}\n引擎 · {1}\n", disk, (known && mapped ? T("路径已映射") : T("映射待确认"))) +
            T("实时通道 · {0}", (known && mapped && watcher ? T("已就绪") : T("待确认")));
    }

    internal static Diagnosis Diagnose(string folder, ConfigCopy? copy = null)
    {
        string bin = TargetRoot(folder, copy);
        PluginLayout layout;
        PluginFile[] files;
        string detail;
        try
        {
            layout = ResolveLayout(bin, copy);
            bool dedicated = layout.Version == 2;
            files = ScanPlugins(bin, inspectOnly:true, dedicated:dedicated, data:layout.Data);
            if (layout.RecordWarning!="") detail=layout.Summary + "\n" + (copy?.Layout() ?? ResolveConfig(bin)).Description;
            else if (dedicated && LayoutItem(Path.Combine(bin,layout.Receipt),false))
            {
                try
                {
                    using var doc = ReadInstallation(Path.Combine(bin, layout.Receipt),out _,true);
                    var root = doc.RootElement;
                    string origin = root.TryGetProperty("loader_origin", out var kind) ? kind.GetString() switch {
                        "bundled" => T("随包通用加载器"), "own" => T("自有代理"), "existing" => T("沿用已有宿主"),
                        _ => T("来源待核对")
                    } : T("来源待核对");
                    string entry = root.GetProperty("proxy_entry").GetString()!;
                    var known = RecordedHashes(root);
                    var rows = files.Where(f => f.IsProxy).Select(f => f.PathName +
                        (Names.Equals(known.GetValueOrDefault(f.PathName), f.Hash) ? T(" · 与记录一致") : T(" · 归属待核对"))).ToArray();
                    detail = T("包内通用入口 · {0}\n安装记录 · {1} {2}\n磁盘入口 · ", (File.Exists(Path.Combine(AppContext.BaseDirectory,"RELEASE_MANIFEST.json")) ? T("发现发行包，安装前再校验") : T("未确认")), origin, entry) +
                        (rows.Length == 0 ? T("未见常用入口，外部宿主需另核对") : string.Join("、", rows)) +
                        T("\n第三方宿主日志 · 未采集\n") + (copy?.Layout() ?? ResolveConfig(bin)).Description;
                    if (entry.Length > 0 && !files.Any(f => f.IsProxy && Names.Equals(entry, f.PathName)))
                        detail += T("\n需核对 · 未发现登记入口");
                }
                catch (Exception ex) when (ex is IOException or JsonException or KeyNotFoundException or InvalidOperationException)
                {
                    detail = layout.Summary + T("\n安装记录告警 · {0}\n", ex.Message) + (copy?.Layout() ?? ResolveConfig(bin)).Description;
                }
            }
            else detail = layout.Summary + T("\n未登记。若尚无可用宿主，请在安装页检查加载入口。\n") + (copy?.Layout() ?? ResolveConfig(bin)).Description;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException or InvalidOperationException or KeyNotFoundException)
        {
            return new(T("需核对 · 暂停运行状态判断"), e.Message);
        }
        var engines = files.Where(f => f.IsEngine).Select(f =>
            EngineContract.Read(Path.Combine(bin,f.PathName),f.Hash) is { } contract
                ? f with { Known = new("Current",contract.Build!) } : f).ToArray();
        Diagnosis Result(string note, bool mapped = false, bool watcher = false) =>
            new(Evidence(engines, mapped, watcher),
                $"{DateTimeOffset.Now:yyyy-MM-dd HH:mm:ss zzz}\n{bin}\n{note}\n\n{detail}");
        bool identified = engines.Length == 1 && engines[0].Known != null;
        if (!identified) detail = T("需核对 · 未定位唯一已识别引擎，暂停引擎状态判断。\n") + detail;
        if (copy != null)
            return Result(T("⟦ 独立副本诊断 ⟧ 仅检查副本布局、引擎声明与 INI 文件，不关联真实游戏进程。"));

        using var live = GameProcessLocator.Query("SnowRunner", bin);
        try
        {
            if (live.Snapshots.Length != 1)
                return Result(live.Snapshots.Length == 0 ? T("本会话未发现该目录的游戏。进入游戏后重新检查。") : T("需核对 · 多个游戏进程。"));
            var snap = live.Snapshots[0];
            if (snap.StartUtc is not DateTime startUtc)
                return Result(T("需核对 · 无法读取游戏进程启动时间，请重新检查。"));
            var game = live.GetProcess(snap.Pid);
            string id = T("PID {0} · 启动于 {1:yyyy-MM-dd HH:mm:ss}", snap.Pid, startUtc.ToLocalTime());
            HashSet<string>? modules = null;
            try
            {
                modules = game.Modules.Cast<ProcessModule>().Select(m => GameProcessLocator.ModulePath(m.FileName)).ToHashSet(Names);
            }
            catch (Exception ex) when (ex is System.ComponentModel.Win32Exception or UnauthorizedAccessException
                or InvalidOperationException or NotSupportedException)
            {
                detail += T("\n进程模块列表受权限限制，已跳过模块枚举并改为核对事件与运行日志。");
            }
            if (GameProcessLocator.IsExited(game)) return Result(T("进程已退出，请重新检查。"));
            if (modules != null)
            {
                detail += "\n" + ModuleSources(bin, modules);
                var entries = files.Where(f => f.IsProxy && modules.Contains(Path.Combine(bin, f.PathName))).ToArray();
                id += T("\n进程入口 · ") + (entries.Length == 0 ? T("未见常用入口映射") : string.Join("、", entries.Select(f => f.PathName)));
            }
            if (!identified) return Result(id);
            string path = Path.Combine(bin, engines[0].PathName);
            bool mapped = modules == null || modules.Contains(path);
            if (modules != null && !mapped)
                return Result(id + T("\n需核对 · 未见该路径的模块，延迟加载后请重查。"));
            bool watcher = HasWatcher(snap.Pid);
            if (GameProcessLocator.IsExited(game) || !Names.Equals(Digest(path), engines[0].Hash))
                return Result(T("需核对 · 游戏已退出或文件发生变化，请重查。"));
            string session = snap.LaunchKey ?? LaunchKey(snap.Pid, startUtc.ToFileTimeUtc());
            var contract = EngineContract.Read(path, engines[0].Hash);
            string response;
            bool ipcConfirmed = false;
            if (contract is not { SupportsIpc: true })
            {
                response = T("当前运行的是旧版引擎，不支持实时通信通道；请退出游戏并使用本终端更新插件。");
            }
            else
            {
                var ipc = EngineIpcClient.QueryStatus(snap.Pid, 600);
                if (ipc.Status == EngineIpcCallStatus.Ok && ipc.Response is { } resp &&
                    EngineIpcClient.MatchesProcessSession(resp, session, snap.Pid))
                {
                    watcher = true;
                    ipcConfirmed = true;
                    string rescueDesc = resp.Rescue.Policy switch {
                        "cautious" => T("保守救援"),
                        "normal" => T("正常配置试用"),
                        "standard" => T("标准救援"),
                        _ => T("个人配置")
                    };
                    string modLines = string.Join("\n", resp.Modules.Select(m =>
                        m.Name + " · " + (m.Committed
                            ? (m.Active ? T("已初始化（活跃）") : T("已初始化（已暂停）"))
                            : m.Status == 2 ? T("配置关闭或已有静态补丁") : T("未提交，状态码 {0}", m.Status))));
                    string buildNote = !string.IsNullOrEmpty(contract.Build) && !Names.Equals(resp.Build, contract.Build)
                        ? T("\n提示：运行中引擎构建 {0} 与磁盘当前文件 {1} 不同（重启游戏后加载磁盘新版）。", resp.Build, contract.Build)
                        : "";
                    response = T("引擎实时通道已连通（{0} ms）· {1} · {2} · {3}{4}\n", ipc.ElapsedMs, resp.Session, resp.Build, (string.IsNullOrEmpty(resp.EnginePath) ? layout.Engine : resp.EnginePath), buildNote) +
                        T("当前策略 · {0}", rescueDesc) + (resp.Rescue.DisableMask != 0 ? T("（临时关闭掩码 0x{0:X}）", resp.Rescue.DisableMask) : "") + "\n" +
                        modLines + T("\n初始化记录不能证明玩法效果。");
                }
                else if (ipc.Status == EngineIpcCallStatus.AccessDenied)
                {
                    watcher = true;
                    response = T("检测到引擎实时通道，但当前前端权限受限无法连接（请以与游戏相同权限运行 SRConfig）。");
                }
                else
                {
                    response = T("引擎实时通道暂未响应（可能仍在等待游戏启动初始化，稍后请重查）。");
                }
            }
            if (GameProcessLocator.IsExited(game)) return Result(T("进程已退出，请重新检查。"));
            string mappingNote = modules != null ? T("模块映射 · {0}", path) : T("模块映射 · 受权限限制未枚举（以实时通道回执为准）");
            bool confirmedMapped = modules != null ? mapped : (watcher || ipcConfirmed);
            return Result($"{id}\n{mappingNote}\n{response}", confirmedMapped, watcher);
        }
        catch (Exception ex) when (ex is System.ComponentModel.Win32Exception or InvalidOperationException
            or UnauthorizedAccessException or IOException or NotSupportedException)
        {
            return Result(T("需核对 · 无法读取运行状态，") + ex.Message);
        }
    }
}
