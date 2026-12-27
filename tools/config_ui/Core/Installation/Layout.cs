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
        $"布局 v2 · {Mode} · {(Status=="启用" ? "磁盘候选" : Status)}\n引擎候选 · {Engine}（实际加载请查看运行诊断）\n数据目录 · {Data}\n配置 · {Config}\n" +
        $"日志 · {Logs}\n诊断 · {Diagnostics}\n备份 · {Backups}\n运行状态 · {Runtime}\n反馈 · {Feedback}{RecordWarning}";
}

internal static partial class PluginTools
{
    // The loader must be able to rule out a parked engine even after Runtime is recreated.
    internal static void CheckLaunchPath(string root)
    {
        string path=Path.Combine(root,@"Runtime\SR_Engine.disabled");
        if (path.Length>=260)
            throw new IOException($"启动前无法核对停用状态，路径超出 {path.Length-259} 个字符。请移至较短的 Steam 库并重新选择 Bin。受限路径 {path}");
    }

    // False only for missing paths.
    internal static bool LayoutItem(string path, bool directory)
    {
        try
        {
            var attr = File.GetAttributes(path);
            if ((attr & FileAttributes.ReparsePoint) != 0 || attr.HasFlag(FileAttributes.Directory) != directory)
                throw new IOException("布局路径类型错误或包含链接 " + path);
            if (!directory)
            {
                using var input = OpenReadShared(path);
                CheckSingle(input);
            }
            return true;
        }
        catch (Exception e) when (e is FileNotFoundException or DirectoryNotFoundException) { return false; }
    }

    static void CheckSingle(FileStream file) => FileAccessBoundary.CheckSingle(file);

    static JsonDocument ReadLayoutRecord(string path)
    {
        using var input = OpenReadShared(path);
        CheckSingle(input);
        if (input.Length > 4 * 1024 * 1024) throw new IOException("布局记录过大 " + path);
        var doc = JsonDocument.Parse(input);
        if (doc.RootElement.ValueKind != JsonValueKind.Object ||
            doc.RootElement.EnumerateObject().GroupBy(p => p.Name, Names).Any(g => g.Count() != 1))
        {
            doc.Dispose();
            throw new IOException("布局记录无效或字段重复 " + path);
        }
        return doc;
    }

    // Both filenames represent the same optional installation record. Read and hash the same bytes.
    static JsonDocument ReadInstallation(string path, out byte[] raw, bool inventory=false)
    {
        using var input=OpenReadShared(path);
        CheckSingle(input);
        if (input.Length==0) throw new IOException("零字节安装记录，请保留原件并核对备份 "+path);
        if (input.Length>4*1024*1024) throw new IOException("安装记录过大 "+path);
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
            throw new IOException("安装记录不完整、损坏或格式未知，请保留原件并核对同次安装备份 "+path,e);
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
                throw new IOException("请单独复制插件目录，副本根目录不能包含 SnowRunner.exe。");
            bool old = LayoutItem(At("_backups"), true) && LayoutItem(At(LastDeploy), false);
            string? existing=UpdateHome(bin);
            if (old) throw new IOException("发现开发部署记录，保留现场 " + LastDeploy);
            var files = ScanPlugins(bin, inspectOnly:true, dedicated:true, data:existing ?? PluginLayout.Home);
            var engines = files.Where(f => f.IsEngine).ToArray();
            if (files.Any(f => f.IsLegacy) || engines.Length > 1)
                throw new IOException("加载候选冲突，请核对并仅保留一个活动引擎，移出旧独立模块 " + string.Join("、", files.Where(f=>f.IsLegacy || f.IsEngine).Select(f => f.PathName)));
            string engine = engines.SingleOrDefault()?.PathName ?? "";
            string parent = Path.GetDirectoryName(engine) ?? "";
            string home = existing ?? DefaultHome(parent);
            if (engine!="") VerifyHostRoute(bin,engine,home);
            string runtime = Path.Combine(home,"Runtime");
            bool hasRuntime = LayoutItem(At(runtime),true);
            if (!hasRuntime && LayoutItem(At(Marker),false)) throw new IOException("发现散装救援标记 " + At(Marker));
            if (hasRuntime && Directory.EnumerateFileSystemEntries(At(runtime),"*.pending").Any())
                throw new IOException(LayoutItem(At(Path.Combine(runtime,"removal.pending")),false) ? "卸载中断，请恢复卸载 "+runtime : "存在未完成事务，请先查看安装与恢复 " + runtime);
            string park = Path.Combine(runtime,"SR_Engine.disabled");
            bool parked = LayoutItem(At(park),false);
            if (parked && engine != "") throw new IOException("停用与活动引擎并存，请核对 " + park + " 和 " + engine);
            string mode = LayoutItem(At("SR_Hosted.v2"),false) ? "hosted" : "自动识别";
            string? selected=null, proof=null, recordedMode=null;
            bool conflict=false, moved=false;
            foreach (string name in new[]{"layout.json","installed.json"})
            {
                string relative=Path.Combine(runtime,name);
                if (!LayoutItem(At(relative),false)) continue;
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
            var layout = PluginLayout.Dedicated(parked ? park : engine, conflict ? mode : recordedMode ?? mode, home);
            if (conflict) layout=layout with { InstallationWarning="\n安装记录冲突，保留双方并核对同次安装备份 "+At(runtime) };
            else if (selected!=null) layout=layout with { Receipt=selected };
            if (moved) layout=layout with { InstallationWarning=layout.InstallationWarning+"\n登记位置已变化，请核对当前宿主扫描目录。旧记录不能授权替换程序。" };
            if (HasRescueMarker(At(Path.Combine(runtime,Marker))))
                layout=layout with { RescueWarning="\n发现救援标记，请查看 666 紧急救援 "+runtime };
            if (LayoutItem(At(Path.Combine(runtime,"SR_Switch.v2")),false))
                layout=layout with { RescueWarning=layout.RescueWarning+"\n救援切换中断，启动暂停，请进入 666 恢复 "+runtime };
            foreach (string dir in new[] { layout.Config, layout.Logs, layout.Diagnostics, layout.Backups, layout.Feedback })
                LayoutItem(At(dir), true);
            if (LayoutItem(At(Path.Combine(layout.Runtime, "removed.json")), false))
            {
                if (copy != null) throw new IOException("不能编辑已移除或卸载中断的副本。");
                string marker = At(Path.Combine(layout.Runtime,"removed.json"));
                var state = ReadRemoval(marker);
                return layout with { Status = (state.Partial?"卸载部分完成，已停用，仍有文件保留":"卸载完成，保留数据")+"，可重装或恢复卸载" };
            }
            if (parked && copy == null) return layout with { Status = "已撤回" };
            CheckLaunchPath(At(home));
            if (engine == "" || !Names.Equals(Path.ChangeExtension(engine,".asi"),Path.Combine(parent,EngineName)))
                throw new IOException("请核对宿主扫描位置和正式文件名 SR_Engine.asi 或 SR_Engine.dll · " + home + " · " + engine);
            var identity = FileIdentity(At(engine));
            if (copy != null)
                copy.Verify(At(engine), identity.Id, identity.Hash);
            return layout;
        }
        catch (Exception e) when (e is JsonException or InvalidOperationException or KeyNotFoundException or ArgumentException)
        {
            throw new IOException("布局记录无法解析，禁止回写 Bin。", e);
        }
    }

    static void CheckRoute(string home, string engine, string mode, string origin, string entry, string loader)
    {
        string parent = Path.GetDirectoryName(home) ?? "";
        bool valid = origin switch {
            "own" => mode == "proxy" && parent == "" && engine == @"SR_Plugin\SR_Engine.asi" &&
                entry is "winmm.dll" or "version.dll" or "dinput8.dll" or "hid.dll" or "iphlpapi.dll",
            "bundled" => mode == "hosted" && parent == "plugins" && entry == "dinput8.dll" &&
                loader == "10.1.4" && engine == @"plugins\SR_Plugin\SR_Engine.asi",
            "existing" => mode == "hosted" && entry == "" &&
                (Path.GetDirectoryName(engine) == home || Path.GetDirectoryName(engine) == parent) &&
                (Path.GetFileName(engine) == EngineName || parent != "" && Path.GetFileName(engine) == "SR_Engine.dll"),
            _ => false
        };
        if (!valid) throw new IOException("非首发登记组合 " + home + " · " + engine);
    }

    internal static PluginLayout Writable(string bin, ConfigCopy? copy = null)
    {
        var paths = ResolveLayout(bin, copy);
        string profile = Path.Combine(bin,paths.Backups,"ini_user_profile");
        if (LayoutItem(profile,true) && (LayoutItem(Path.Combine(profile,"ACTIVE_DEFAULT_PROFILE.json"),false) ||
            LayoutItem(Path.Combine(profile,"ACTIVE_POWER_TEST.json"),false)))
            throw new IOException("开发测试配置生效中，请先恢复个人配置");
        if (paths.Status != "启用") throw new IOException(paths.Status);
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
                ini[s.Name] = new(rel, exists ? [rel] : [], exists ? null : "缺失，当前预览默认值，按 [903] 保存可单独创建 " + rel, Missing:!exists);
            } catch (Exception e) when (e is IOException or UnauthorizedAccessException) {
                ini[s.Name] = new(rel, [], e.Message);
            }
        }
        if (paths.Status.StartsWith("卸载")) throw new IOException(paths.Status);
        string engine=Path.Combine(bin,paths.Engine!);
        string? hash=paths.Status=="启用" ? Digest(engine) : null;
        string state=hash==null ? "Withdrawn" : EngineContract.Read(engine,hash)==null ? "Unknown" : "Current";
        return new(bin,state,paths.Engine!,hash,ini) { Paths = paths };
    }
}

record IniLocation(string Relative, string[] Copies, string? Error, bool Missing=false)
{
    public string Display => (Error == null ? "个人配置路径 " + Relative : Path.GetFileName(Relative) + " · 只读 · " + Error) +
        (Copies.Length == 0 ? (Missing ? " · 未发现文件" : " · 无法核实") : " · 发现 " + string.Join("、", Copies));
}

// Bind paths relative to Bin. A saved path is evidence to compare, never authority to write.
record ConfigLayout(string Root, string State, string EnginePath, string? Hash, Dictionary<string, IniLocation> Ini)
{
    public PluginLayout? Paths { get; init; }
    public string Target(string name, string? expected = null)
    {
        if (!Ini.TryGetValue(name, out var item)) throw new IOException("非配置目标 " + name);
        if (item.Error != null) throw new SaveStore.Conflict(name + " · " + item.Error);
        if (expected != null && !StringComparer.Ordinal.Equals(expected, item.Relative))
            throw new SaveStore.Conflict($"配置位置已变化 {expected} → {item.Relative}，请重新读取。");
        return Path.Combine(Root, item.Relative);
    }

    public string RequireEngine(string hash, string? expected = null)
    {
        if (Hash != hash || State != "Current" ||
            expected != null && !StringComparer.OrdinalIgnoreCase.Equals(EnginePath, expected))
            throw new SaveStore.Conflict("引擎位置、版本或加载候选已变化，请检查插件兼容性。");
        return Path.Combine(Root, EnginePath);
    }

    string Status => State switch {
        "Current" => "配套版本", "Withdrawn" => "已撤回 · 只读",
        "Dedicated" => "独立目录 · 只读", "Missing" => "未发现", "Conflict" => "加载候选冲突", "Unknown" => "未知版本", _ => "无法读取"
    };
    public string Description => (Paths?.Summary ?? "布局待核对") + "\n" + $"按磁盘布局推定，保存配置后当场热重载生效（仅历史日志轮转参数需重启游戏生效）。\n引擎 · {Status}" +
        (Hash == null ? "" : " · " + EnginePath) + "\n" +
        string.Join("\n", Ini.Values.Select(v => v.Display));
}

internal static partial class PluginTools
{
    internal static ConfigLayout ResolveConfig(string bin) =>
        DedicatedConfig(bin, ResolveLayout(bin));
}
