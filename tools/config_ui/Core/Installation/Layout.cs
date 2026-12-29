using System.IO;
using System.Text.Json;

// All paths below are Bin-relative. Only the engine can be hosted outside the data root.
internal record PluginLayout(int Version, string Data, string Config, string Logs, string Diagnostics,
    string Backups, string Runtime, string Feedback, string Receipt, string? Engine, string? Mode)
{
    internal const string Home = "SR_Plugin";
    internal const string RecordPath = @"SR_Plugin\Runtime\layout.json";
    internal string InstallationWarning { get; init; } = "";
    internal string RescueWarning { get; init; } = "";
    internal string RecordWarning => InstallationWarning + RescueWarning;
    internal string Status { get; init; } = "启用";
    internal static PluginLayout Dedicated(string engine, string mode, string home = Home) =>
        new(2, home, home + @"\Config", home + @"\Logs", home + @"\Diagnostics", home + @"\Backups",
            home + @"\Runtime", home + @"\Feedback", home + @"\Runtime\layout.json", engine, mode);
    internal string Summary =>
        T("布局 v2 · {0} · {1}\n引擎候选 · {2}（实际加载请查看运行诊断）\n数据目录 · {3}\n配置 · {4}\n", Mode, (Status=="启用" ? T("磁盘候选") : T(Status)), Engine, Data, Config) +
        T("日志 · {0}\n诊断 · {1}\n备份 · {2}\n运行状态 · {3}\n反馈 · {4}{5}", Logs, Diagnostics, Backups, Runtime, Feedback, RecordWarning);
}

internal static partial class PluginTools
{
    // The loader must be able to rule out a parked engine even after Runtime is recreated.
    internal static void CheckLaunchPath(string root)
    {
        string path=Path.Combine(root,@"Runtime\SR_Engine.disabled");
        if (path.Length>=260)
            throw new IOException(T("启动前无法核对停用状态，路径超出 {0} 个字符。请移至较短的 Steam 库并重新选择 Bin。受限路径 {1}", path.Length-259, path));
    }

    // False only for missing paths. Allows reparse points (OneDrive/junctions) and hard links.
    internal static bool LayoutItem(string path, bool directory)
    {
        try
        {
            var attr = File.GetAttributes(path);
            if (attr.HasFlag(FileAttributes.Directory) != directory)
                throw new IOException(T("布局路径类型不匹配 ") + path);
            return true;
        }
        catch (Exception e) when (e is FileNotFoundException or DirectoryNotFoundException) { return false; }
    }

    static void CheckSingle(FileStream file) => FileAccessBoundary.CheckSingle(file);

    static JsonDocument ReadLayoutRecord(string path)
    {
        using var input = OpenReadShared(path);
        CheckSingle(input);
        if (input.Length > 4 * 1024 * 1024) throw new IOException(T("布局记录过大 ") + path);
        var doc = JsonDocument.Parse(input);
        if (doc.RootElement.ValueKind != JsonValueKind.Object ||
            doc.RootElement.EnumerateObject().GroupBy(p => p.Name, Names).Any(g => g.Count() != 1))
        {
            doc.Dispose();
            throw new IOException(T("布局记录无效或字段重复 ") + path);
        }
        return doc;
    }

    // Both filenames represent the same optional installation record. Read and hash the same bytes.
    static JsonDocument ReadInstallation(string path, out byte[] raw, bool inventory=false)
    {
        using var input=OpenReadShared(path);
        CheckSingle(input);
        if (input.Length==0) throw new IOException(T("零字节安装记录，请保留原件并核对备份 ")+path);
        if (input.Length>4*1024*1024) throw new IOException(T("安装记录过大 ")+path);
        raw=new byte[input.Length];
        input.ReadExactly(raw);
        JsonDocument? doc=null;
        try {
            doc=JsonDocument.Parse(raw);
            var r=doc.RootElement;
            static bool Unique(JsonElement obj)=>obj.EnumerateObject().Select(p=>p.Name).Distinct(Names).Count()==obj.EnumerateObject().Count();
            static string Text(JsonElement obj,string key,int cap=int.MaxValue) {
                string? value=obj.GetProperty(key).GetString();
                return value!=null && value.Length<cap && !value.Contains('\0') ? value : throw new JsonException(key);
            }
            if (!Unique(r) || r.GetProperty("layout_version").GetRawText()!="2" || Text(r,"state")!="complete")
                throw new JsonException();
            Text(r,"game_bin",260);
            string engine=Text(r,"engine_path",260), hash=Text(r,"engine_sha256",65);
            Text(r,"mode",32);
            Text(r,"loader_origin",20);
            Text(r,"loader_version",32);
            Text(r,"proxy_entry",32);
            if (inventory) {
                Text(r,"build_id");
                var entries=new Dictionary<string,string>(Names);
                foreach (var row in r.GetProperty("files").EnumerateArray()) {
                    string name=Text(row,"rel_dest"), digest=Text(row,"sha256");
                    bool owned=row.GetProperty("owned").GetBoolean();
                    if (!Unique(row) || name=="" || !entries.TryAdd(name,digest) ||
                        (owned ? digest.Length!=64 || !digest.All(char.IsAsciiHexDigit) : digest!=""))
                        throw new JsonException();
                }
                if (entries.GetValueOrDefault(engine)!=hash) throw new JsonException();
            }
            return doc;
        } catch (Exception e) when (e is JsonException or InvalidOperationException or KeyNotFoundException or ArgumentException) {
            doc?.Dispose();
            throw new IOException(T("安装记录不完整、损坏或格式未知，请保留原件并核对同次安装备份 ")+path,e);
        }
    }

    internal static PluginLayout ResolveLayout(string bin, ConfigCopy? copy = null)
    {
        bin = Path.GetFullPath(bin);
        if (!Directory.Exists(bin)) throw new DirectoryNotFoundException(bin);
        string At(string relative) => Path.Combine(bin, relative);
        try
        {
            if (copy != null && (!Names.Equals(bin, copy.Root) || LayoutItem(At("SnowRunner.exe"), false)))
                throw new IOException(T("请单独复制插件目录，副本根目录不能包含 SnowRunner.exe。"));
            var warnings = new List<string>();
            bool old = LayoutItem(At("_backups"), true) && LayoutItem(At(LastDeploy), false);
            if (old) warnings.Add(T("检测到开发部署记录 _backups\\last_deploy.json，已按只读兼容模式继续并保留原件。"));
            string? existing = UpdateHomeWithWarning(bin, out string? multiHomeWarn);
            if (multiHomeWarn != null) warnings.Add(multiHomeWarn);
            var files = ScanPlugins(bin, inspectOnly:true, dedicated:true, data:existing ?? PluginLayout.Home);
            var engines = files.Where(f => f.IsEngine).ToArray();
            if (files.Any(f => f.IsLegacy))
                warnings.Add(T("检测到旧版独立模块：") + string.Join("、", files.Where(f => f.IsLegacy).Select(f => f.PathName)) + T("，建议移出以免冲突。"));
            if (engines.Length > 1)
                warnings.Add(T("检测到多份引擎候选：") + string.Join("、", engines.Select(f => f.PathName)) + T("，请核对仅保留一个活动引擎。"));
            string engine = engines.FirstOrDefault(f => f.Known != null)?.PathName
                ?? engines.FirstOrDefault()?.PathName ?? "";
            string parent = Path.GetDirectoryName(engine) ?? "";
            string home = existing ?? DefaultHome(parent);
            if (engine != "")
            {
                try { VerifyHostRoute(bin, engine, home); }
                catch (IOException ex) { warnings.Add(ex.Message); }
            }
            string runtime = Path.Combine(home,"Runtime");
            bool hasRuntime = LayoutItem(At(runtime),true);
            if (!hasRuntime && LayoutItem(At(Marker),false))
                warnings.Add(T("发现根目录散装救援标记 ") + At(Marker));
            if (hasRuntime && Directory.EnumerateFileSystemEntries(At(runtime),"*.pending").Any())
            {
                string pendingMsg = LayoutItem(At(Path.Combine(runtime,"removal.pending")),false)
                    ? T("检测到未完成的卸载事务（removal.pending），建议在设置页核对恢复卸载：") + runtime
                    : T("检测到未完成事务（*.pending），建议在设置页核对安装与恢复：") + runtime;
                warnings.Add(pendingMsg);
            }
            string park = Path.Combine(runtime,"SR_Engine.disabled");
            bool parked = LayoutItem(At(park),false);
            if (parked && engine != "")
                warnings.Add(T("停用与活动引擎并存，请核对 ") + park + T(" 和 ") + engine);
            string mode = LayoutItem(At("SR_Hosted.v2"),false) ? "hosted" : T("自动识别");
            string? selected=null, proof=null, recordedMode=null;
            bool conflict=false, moved=false;
            foreach (string name in new[]{"layout.json","installed.json"})
            {
                string relative=Path.Combine(runtime,name);
                if (!LayoutItem(At(relative),false)) continue;
                try
                {
                    using var doc=ReadInstallation(At(relative),out var bytes);
                    string hash=Sum(bytes);
                    if (proof!=null && proof!=hash) conflict=true;
                    proof=hash;
                    selected??=relative;
                    var record=doc.RootElement;
                    if (Names.Equals(record.GetProperty("engine_path").GetString(),engine))
                        recordedMode=record.GetProperty("mode").GetString();
                    else if (engine!="") moved=true;
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException)
                {
                    warnings.Add(T("安装记录 {0} 损坏或无法解析（{1}），已按磁盘实际布局继续，可在设置页修复记录。", relative, ex.Message));
                }
            }
            var layout = PluginLayout.Dedicated(parked && engine == "" ? park : engine, conflict ? mode : recordedMode ?? mode, home);
            if (warnings.Count > 0)
                layout = layout with { InstallationWarning = "\n" + string.Join("\n", warnings) };
            if (conflict) layout=layout with { InstallationWarning=layout.InstallationWarning+T("\n安装记录冲突，保留双方并核对同次安装备份 ")+At(runtime) };
            else if (selected!=null) layout=layout with { Receipt=selected };
            if (moved) layout=layout with { InstallationWarning=layout.InstallationWarning+T("\n登记位置已变化，请核对当前宿主扫描目录。旧记录不能授权替换程序。") };
            if (HasRescueMarker(At(Path.Combine(runtime,Marker))))
                layout=layout with { RescueWarning=T("\n发现救援标记，请查看 666 紧急救援 ")+runtime };
            if (LayoutItem(At(Path.Combine(runtime,"SR_Switch.v2")),false))
                layout=layout with { RescueWarning=layout.RescueWarning+T("\n救援切换中断，启动暂停，请进入 666 恢复 ")+runtime };
            if (LayoutItem(At(Path.Combine(layout.Runtime, "removed.json")), false))
            {
                if (copy != null) throw new IOException(T("不能编辑已移除或卸载中断的副本。"));
                string marker = At(Path.Combine(layout.Runtime,"removed.json"));
                try
                {
                    var state = ReadRemoval(marker);
                    return layout with { Status = (state.Partial?T("卸载部分完成，已停用，仍有文件保留"):T("卸载完成，保留数据"))+T("，可重装或恢复卸载") };
                }
                catch (Exception ex) when (ex is IOException or JsonException)
                {
                    return layout with { Status = T("卸载记录损坏，保留数据，可重装或恢复"), InstallationWarning = layout.InstallationWarning + "\n" + ex.Message };
                }
            }
            if (parked && engine == "" && copy == null) return layout with { Status = "已撤回" };
            if (engine == "")
            {
                if (LayoutItem(At(layout.Config), true))
                    return layout with { Status = T("未发现活动引擎（仍可查看/编辑个人 INI）") };
                throw new IOException(T("请核对宿主扫描位置和正式文件名 SR_Engine.asi 或 SR_Engine.dll · ") + home);
            }
            if (!Names.Equals(Path.ChangeExtension(engine,".asi"),Path.Combine(parent,EngineName)))
                layout = layout with { InstallationWarning = layout.InstallationWarning + T("\n引擎文件名非标准：") + engine };
            var identity = FileIdentity(At(engine));
            if (copy != null)
                copy.Verify(At(engine), identity.Id, identity.Hash);
            return layout;
        }
        catch (Exception e) when (e is JsonException or InvalidOperationException or KeyNotFoundException or ArgumentException)
        {
            throw new IOException(T("布局记录无法解析，禁止回写 Bin。"), e);
        }
    }

    static void CheckRoute(string home, string engine, string mode, string origin, string entry, string loader)
    {
        string normHome = home.Replace('/', '\\').TrimEnd('\\');
        string normEngine = engine.Replace('/', '\\').TrimEnd('\\');
        string parent = Path.GetDirectoryName(normHome) ?? "";
        string engineDir = Path.GetDirectoryName(normEngine) ?? "";
        string engineFile = Path.GetFileName(normEngine);
        bool valid = origin.ToLowerInvariant() switch {
            "own" => Names.Equals(mode, "proxy") && parent == "" && Names.Equals(normEngine, @"SR_Plugin\SR_Engine.asi") &&
                entry.ToLowerInvariant() is "winmm.dll" or "version.dll" or "dinput8.dll" or "hid.dll" or "iphlpapi.dll",
            "bundled" => Names.Equals(mode, "hosted") && Names.Equals(parent, "plugins") && Names.Equals(entry, "dinput8.dll") &&
                Names.Equals(normEngine, @"plugins\SR_Plugin\SR_Engine.asi"),
            "existing" => Names.Equals(mode, "hosted") && entry == "" &&
                (Names.Equals(engineDir, normHome) || Names.Equals(engineDir, parent)) &&
                (Names.Equals(engineFile, EngineName) || parent != "" && Names.Equals(engineFile, "SR_Engine.dll")),
            _ => false
        };
        if (!valid) throw new IOException(T("非首发登记组合 ") + home + " · " + engine);
    }

    internal static PluginLayout Writable(string bin, ConfigCopy? copy = null)
    {
        var paths = ResolveLayout(bin, copy);
        string profile = Path.Combine(bin,paths.Backups,"ini_user_profile");
        if (LayoutItem(profile,true) && (LayoutItem(Path.Combine(profile,"ACTIVE_DEFAULT_PROFILE.json"),false) ||
            LayoutItem(Path.Combine(profile,"ACTIVE_POWER_TEST.json"),false)))
            throw new IOException(T("开发测试配置生效中，请先恢复个人配置"));
        if (paths.Status != "启用") throw new IOException(T(paths.Status));
        return paths;
    }

    internal static PluginLayout WritableForConfig(string bin, ConfigCopy? copy = null)
    {
        var paths = ResolveLayout(bin, copy);
        string profile = Path.Combine(bin, paths.Backups, "ini_user_profile");
        if (LayoutItem(profile, true) && (LayoutItem(Path.Combine(profile, "ACTIVE_DEFAULT_PROFILE.json"), false) ||
            LayoutItem(Path.Combine(profile, "ACTIVE_POWER_TEST.json"), false)))
            throw new IOException(T("开发测试配置生效中，请先恢复个人配置"));
        return paths;
    }

    internal static ConfigLayout DedicatedConfig(string bin, PluginLayout paths)
    {
        var ini = new Dictionary<string, IniLocation>();
        foreach (var s in Catalog.Load().Files.Values)
        {
            string rel = Path.Combine(paths.Config, s.Name);
            try {
                bool exists = LayoutItem(Path.Combine(bin, rel), false);
                ini[s.Name] = new(rel, exists ? [rel] : [], exists ? null : T("缺失，当前预览默认值，按 [903] 保存可单独创建 ") + rel, Missing:!exists);
            } catch (Exception e) when (e is IOException or UnauthorizedAccessException) {
                ini[s.Name] = new(rel, [], e.Message);
            }
        }
        string engineRel = paths.Engine ?? "";
        string engine = engineRel.Length > 0 ? Path.Combine(bin, engineRel) : "";
        string? hash = paths.Status == "启用" && engine.Length > 0 && File.Exists(engine) ? Digest(engine) : null;
        string state = paths.Status == "已撤回" ? "Withdrawn"
            : hash == null ? "Unknown"
            : EngineContract.Read(engine, hash) == null ? "Unknown" : "Current";
        return new(bin, state, engineRel, hash, ini) { Paths = paths };
    }
}

record IniLocation(string Relative, string[] Copies, string? Error, bool Missing=false)
{
    public string Display => (Error == null ? T("个人配置路径 ") + Relative : Path.GetFileName(Relative) + T(" · 只读 · ") + Error) +
        (Copies.Length == 0 ? (Missing ? T(" · 未发现文件") : T(" · 无法核实")) : T(" · 发现 ") + string.Join("、", Copies));
}

// Bind paths relative to Bin. A saved path is evidence to compare, never authority to write.
record ConfigLayout(string Root, string State, string EnginePath, string? Hash, Dictionary<string, IniLocation> Ini)
{
    public PluginLayout? Paths { get; init; }
    public string Target(string name, string? expected = null)
    {
        if (!Ini.TryGetValue(name, out var item)) throw new IOException(T("非配置目标 ") + name);
        if (item.Error != null) throw new SaveStore.Conflict(name + " · " + item.Error);
        if (expected != null && !StringComparer.Ordinal.Equals(expected, item.Relative))
            throw new SaveStore.Conflict(T("配置位置已变化 {0} → {1}，请重新读取。", expected, item.Relative));
        return Path.Combine(Root, item.Relative);
    }

    public string RequireEngine(string hash, string? expected = null)
    {
        if (Hash != hash || State != "Current" ||
            expected != null && !StringComparer.OrdinalIgnoreCase.Equals(EnginePath, expected))
            throw new SaveStore.Conflict(T("引擎位置、版本或加载候选已变化，请检查插件兼容性。"));
        return Path.Combine(Root, EnginePath);
    }

    string Status => State switch {
        "Current" => T("配套版本"), "Withdrawn" => T("已撤回 · 只读"),
        "Dedicated" => T("独立目录 · 只读"), "Missing" => T("未发现"), "Conflict" => T("加载候选冲突"), "Unknown" => T("未知版本"), _ => T("无法读取")
    };
    public string Description => (Paths?.Summary ?? T("布局待核对")) + "\n" + T("按磁盘布局推定，保存配置后当场热重载生效（仅历史日志轮转参数需重启游戏生效）。\n引擎 · {0}", Status) +
        (Hash == null ? "" : " · " + EnginePath) + "\n" +
        string.Join("\n", Ini.Values.Select(v => v.Display));
}

internal static partial class PluginTools
{
    internal static ConfigLayout ResolveConfig(string bin) =>
        DedicatedConfig(bin, ResolveLayout(bin));
}
