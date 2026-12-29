using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

internal static partial class PluginTools
{
    // The receipt supplies provenance. Independently reject a mismatched program role even if
    // somebody copied its digest into both receipt files. Never load a candidate for inspection.
    static bool ProgramRole(string path,string name,string hash)
    {
        if (name==EngineName) return EngineContract.Read(path,hash)!=null;
        if (name=="SRConfig.exe") {
            var info=System.Diagnostics.FileVersionInfo.GetVersionInfo(path);
            return info.ProductName=="SRConfig" && info.OriginalFilename=="SRConfig.dll";
        }
        if (!IsProxyPayload(name) || new FileInfo(path).Length>128*1024*1024) return false;
        using var stream=FileAccessBoundary.OpenReadShared(path);
        try {
            using var reader=new System.Reflection.PortableExecutable.PEReader(stream);
            if (!EngineContract.NativeDll(reader)) return false;
            var bytes=reader.GetEntireImage().GetContent().AsSpan();
            return ProxyImage(bytes,name);
        } catch (BadImageFormatException) { return false; }
    }

    internal readonly record struct Pe64ImportInfo(bool IsValidPe64, bool HasSteamApi, bool HasEosSdk, bool HasXGameRuntime);

    internal static Pe64ImportInfo ReadPe64Imports(string path)
    {
        try {
            using var stream = FileAccessBoundary.OpenReadShared(path);
            using var reader = new System.Reflection.PortableExecutable.PEReader(stream);
            var h = reader.PEHeaders;
            if (h.CoffHeader.Machine != System.Reflection.PortableExecutable.Machine.Amd64 ||
                h.PEHeader?.Magic != System.Reflection.PortableExecutable.PEMagic.PE32Plus ||
                h.IsDll ||
                (h.CoffHeader.Characteristics & System.Reflection.PortableExecutable.Characteristics.ExecutableImage) == 0 ||
                h.SectionHeaders.Length == 0)
                return default;

            bool hasSteam = false, hasEos = false, hasXGame = false;
            var pe = h.PEHeader;
            long len = stream.Length;
            using var br = new BinaryReader(stream, Encoding.ASCII, leaveOpen: true);

            long RvaToOff(uint rva)
            {
                foreach (var s in h.SectionHeaders) {
                    uint span = Math.Max((uint)s.VirtualSize, (uint)s.SizeOfRawData);
                    if (rva >= (uint)s.VirtualAddress && (rva - (uint)s.VirtualAddress) < span) {
                        long delta = rva - (uint)s.VirtualAddress;
                        if (delta >= s.SizeOfRawData) return -1;
                        long off = s.PointerToRawData + delta;
                        return off >= 0 && off < len ? off : -1;
                    }
                }
                return -1;
            }

            void RecordDllName(uint nameRva)
            {
                if (nameRva == 0) return;
                long off = RvaToOff(nameRva);
                if (off < 0 || off >= len) return;
                stream.Position = off;
                int cap = (int)Math.Min(128, len - off);
                byte[] buf = br.ReadBytes(cap);
                int end = Array.IndexOf(buf, (byte)0);
                if (end < 0) end = buf.Length;
                if (end <= 0) return;
                string dll = Encoding.ASCII.GetString(buf, 0, end);
                if (dll.Equals("steam_api64.dll", StringComparison.OrdinalIgnoreCase)) hasSteam = true;
                else if (dll.Equals("EOSSDK-Win64-Shipping.dll", StringComparison.OrdinalIgnoreCase)) hasEos = true;
                else if (dll.Equals("XGameRuntime.dll", StringComparison.OrdinalIgnoreCase) ||
                         dll.Equals("XGameRuntime.Thunks.dll", StringComparison.OrdinalIgnoreCase)) hasXGame = true;
            }

            if (pe.ImportTableDirectory.RelativeVirtualAddress > 0 && pe.ImportTableDirectory.Size >= 20) {
                long off = RvaToOff((uint)pe.ImportTableDirectory.RelativeVirtualAddress);
                if (off >= 0) {
                    for (int i = 0; i < 256 && off + (i + 1) * 20L <= len; i++) {
                        stream.Position = off + i * 20L;
                        uint oft = br.ReadUInt32(), ts = br.ReadUInt32(), fc = br.ReadUInt32(), nameRva = br.ReadUInt32(), ft = br.ReadUInt32();
                        if ((oft | ts | fc | nameRva | ft) == 0) break;
                        RecordDllName(nameRva);
                    }
                }
            }
            if (pe.DelayImportTableDirectory.RelativeVirtualAddress > 0 && pe.DelayImportTableDirectory.Size >= 32) {
                long off = RvaToOff((uint)pe.DelayImportTableDirectory.RelativeVirtualAddress);
                if (off >= 0) {
                    for (int i = 0; i < 256 && off + (i + 1) * 32L <= len; i++) {
                        stream.Position = off + i * 32L;
                        uint attrs = br.ReadUInt32(), nameField = br.ReadUInt32();
                        uint hmod = br.ReadUInt32(), iat = br.ReadUInt32(), intl = br.ReadUInt32();
                        uint biat = br.ReadUInt32(), uiat = br.ReadUInt32(), dts = br.ReadUInt32();
                        if ((attrs | nameField | hmod | iat | intl | biat | uiat | dts) == 0) break;
                        uint nameRva = 0;
                        if ((attrs & 1) != 0) nameRva = nameField;
                        else if (nameField >= pe.ImageBase && (nameField - pe.ImageBase) <= uint.MaxValue)
                            nameRva = (uint)(nameField - pe.ImageBase);
                        RecordDllName(nameRva);
                    }
                }
            }
            return new(true, hasSteam, hasEos, hasXGame);
        } catch (Exception e) when (e is IOException or UnauthorizedAccessException or BadImageFormatException) {
            return default;
        }
    }

    internal static string DetectGamePlatform(string bin)
    {
        if (string.IsNullOrWhiteSpace(bin)) return "Unknown";
        string norm = bin.Replace('/', '\\').TrimEnd('\\');
        if (norm.Contains(@"\Epic Games\", StringComparison.OrdinalIgnoreCase))
            return "Epic";
        string? cur = norm;
        for (int i = 0; i < 3 && !string.IsNullOrEmpty(cur); i++) {
            if (Directory.Exists(Path.Combine(cur, ".egstore"))) return "Epic";
            if (File.Exists(Path.Combine(cur, "AppXManifest.xml"))) return "MSStore";
            string? parent = Path.GetDirectoryName(cur);
            if (string.IsNullOrEmpty(parent) || Names.Equals(parent, cur)) break;
            cur = parent;
        }
        if (File.Exists(Path.Combine(norm, "XGameRuntime.dll")) ||
            File.Exists(Path.Combine(norm, "XGameRuntime.Thunks.dll")))
            return "MSStore";
        string exePath = Path.Combine(norm, "SnowRunner.exe");
        if (File.Exists(exePath)) {
            var pe = ReadPe64Imports(exePath);
            if (pe.IsValidPe64) {
                if (pe.HasSteamApi) return "Steam";
                if (pe.HasXGameRuntime) return "MSStore";
            }
        }
        bool hasSteamApi = File.Exists(Path.Combine(norm, "steam_api64.dll"));
        if (hasSteamApi) return "Steam";
        if (norm.EndsWith(@"\en_us\Sources\Bin", StringComparison.OrdinalIgnoreCase))
            return "Epic";
        bool hasEos = File.Exists(Path.Combine(norm, "EOSSDK-Win64-Shipping.dll"));
        if (hasEos) return "Epic";
        if (norm.Contains(@"\steamapps\common\", StringComparison.OrdinalIgnoreCase)) return "Steam";
        return "Unknown";
    }

    internal static bool IsPe64Executable(string path) => ReadPe64Imports(path).IsValidPe64;

    internal static string VerifyUnknownSteamGame(string bin,string exePath,string actualHash,string expectedHash,string packageWarning="")
    {
        string prefix = string.IsNullOrWhiteSpace(packageWarning) ? "" : packageWarning.Trim() + " ";
        string expected = string.IsNullOrWhiteSpace(expectedHash) ? "无" : expectedHash.Trim().ToUpperInvariant();
        string platform = DetectGamePlatform(bin);
        if (platform == "Epic")
            throw new IOException(T("{0}检测到 Epic Games 版 SnowRunner，当前仅支持 Steam 版本。检测目录={1}；平台={2}；实际哈希={3}；期望哈希={4}；原因=不支持 Epic 平台", prefix, bin, platform, actualHash, expected));
        if (platform == "MSStore")
            throw new IOException(T("{0}检测到 Microsoft Store / Xbox 版 SnowRunner，当前仅支持 Steam 版本。检测目录={1}；平台={2}；实际哈希={3}；期望哈希={4}；原因=不支持 Microsoft Store / Xbox 平台", prefix, bin, platform, actualHash, expected));
        if (platform != "Steam")
            throw new IOException(T("{0}无法确认为受支持的 Steam 版本。检测目录={1}；平台={2}；实际哈希={3}；期望哈希={4}；原因=未检测到 steam_api64.dll、steamapps\\common 特征或 PE 导入表中的 steam_api64.dll", prefix, bin, platform, actualHash, expected));
        if (!IsPe64Executable(exePath))
            throw new IOException(T("{0}目标 SnowRunner.exe 不是有效的 64 位 PE32+ 可执行文件。检测目录={1}；平台={2}；实际哈希={3}；期望哈希={4}；原因=PE64 校验失败", prefix, bin, platform, actualHash, expected));
        bool hasSteamDll = File.Exists(Path.Combine(bin, "steam_api64.dll"));
        bool inSteamApps = bin.Replace('/', '\\').Contains(@"\steamapps\common\", StringComparison.OrdinalIgnoreCase);
        string movedNote = (!hasSteamDll && !inSteamApps) ? T(" · 已凭 PE 导入表识别移动 Steam 目录（缺少 steam_api64.dll）") : "";
        return T("[WARN] 未知 Steam 版本（已通过 64 位 PE 校验放行重建{0}） · 检测目录 {1} · 实际哈希 {2} · 期望哈希 {3} · 游戏启动时仍会逐站点校验签名", movedNote, bin, actualHash, expected);
    }

    const string HidPayload = "candidates/hid.dll", IpPayload = "candidates/iphlpapi.dll";
    static string CanonicalPayloadKey(string name) => name.Replace('\\', '/').ToLowerInvariant() switch {
        "proxies/version.dll" or "winmm.dll" => Proxy,
        "proxies/hid.dll" or "candidates/hid.dll" => HidPayload,
        "proxies/iphlpapi.dll" or "candidates/iphlpapi.dll" => IpPayload,
        _ => name
    };
    static bool IsProxyPayload(string name) => CanonicalPayloadKey(name) is Proxy or HidPayload or IpPayload;
    static string ProxyPayload(string entry) => entry switch {
        "hid.dll" => HidPayload, "iphlpapi.dll" => IpPayload,
        "version.dll" or "dinput8.dll" or Proxy => Proxy,
        _ => throw new IOException(T("未知入口 ")+entry)
    };

    static bool ProxyImage(ReadOnlySpan<byte> bytes,string name)
    {
        if (bytes.IndexOf("SR_Engine.asi"u8)<0) return false;
        // SR_Tweaks.asi also occurs in shared layout code. Require role-specific evidence.
        bool common = bytes.IndexOf("DirectInput8Create\0"u8)>=0 && bytes.IndexOf("GetFileVersionInfoW\0"u8)>=0;
        bool hid = bytes.IndexOf("HidD_GetHidGuid\0"u8)>=0 && bytes.IndexOf("HidD_FlushQueue\0"u8)>=0;
        bool ip = bytes.IndexOf("GetAdaptersAddresses\0"u8)>=0 && bytes.IndexOf("AddIPAddress\0"u8)>=0;
        return name switch {
            Proxy => common && !hid && !ip,
            HidPayload => hid && !common && !ip,
            IpPayload => ip && !common && !hid,
            _ => false
        };
    }

    // winmm.dll is the package resource key only. Keep old routes readable for recovery.
    static bool SupportedProxyTarget(string target) => target is "version.dll" or "dinput8.dll" or "hid.dll" or "iphlpapi.dll";

    static bool IsValidPeFile(string path)
    {
        try {
            var info = new FileInfo(path);
            if (!info.Exists || info.Length < 64 || info.Length > 256L * 1024 * 1024) return false;
            using var stream = FileAccessBoundary.OpenReadShared(path);
            using var reader = new System.Reflection.PortableExecutable.PEReader(stream);
            return reader.PEHeaders.PEHeader != null;
        } catch (Exception e) when (e is IOException or UnauthorizedAccessException or BadImageFormatException) {
            return false;
        }
    }

    // Proxy ownership is anchored on owned receipt + content hash / verified proxy role;
    // NTFS file_id changes across disk/folder moves are reported as a notice rather than hard-blocking.
    static bool ProxyWriteAllowed(bool rebuild,bool owned,string? id,Stamp? before,string? expectedHash=null,bool roleMatches=false) =>
        before==null ? rebuild || owned :
        owned && (before.Id==id || (!string.IsNullOrEmpty(expectedHash) && Names.Equals(before.Hash,expectedHash)) || roleMatches);

    static Change? Difference(string target,Stamp? before,Payload? provided) =>
        provided==null || provided.Hash==before?.Hash ? null : new(target,before,provided.Bytes);

    internal record ProgramPlan(string Report,string Token,bool ReplaceSelf,bool Changed,string? HelperHash=null,
        string[]? Modified=null,string Summary="",bool Partial=false);
    internal static ProgramPlan UpdatePrograms(string folder,string package,string action,string? expected=null,
        string[]? replace=null,string hostedPath="",IReadOnlyDictionary<string,string>? development=null)
    {
        if (package!="") package=Path.TrimEndingDirectorySeparator(Path.GetFullPath(package));
        string bin = Path.TrimEndingDirectorySeparator(Bin(folder));
        string home = UpdateHome(bin) ?? HomeForEngine(bin);
        bool existingHome=LayoutItem(Path.Combine(bin,home),true);
        string root = Path.Combine(bin,home), runtime = Path.Combine(root,"Runtime");
        string pending = JournalPath(bin,home);
        bool hasRuntime=LayoutItem(runtime,true);
        if (LayoutItem(Path.Combine(bin,Marker),false) ||
            LayoutItem(Path.Combine(bin,".sr-trial.json"),false) ||
            Directory.EnumerateFileSystemEntries(bin,".sr-new-*").Any() ||
            hasRuntime && Directory.EnumerateFileSystemEntries(runtime,"*.pending").Any(p=>!Names.Equals(p,pending)))
            throw new IOException(T("请先核对首装、试加载或卸载状态 ") + root);
        string Token(string value) => Sum(Encoding.UTF8.GetBytes(bin+"\n"+home+"\n"+action+"\n"+value));
        if (action=="RecoverUpdate") {
            var intent = ProgramStamp(pending);
            if (intent==null) return new(T("没有未完成的更新"),Token(""),false,false);
            var review=ReviewUndo(bin,home,intent);
            string key = Token(review.Token);
            if (expected==null) return new(T("将逆序撤销中断的程序变更 ") + pending,key,false,true);
            if (expected!=key) throw new IOException(T("事务已变化，请重新预演"));
            Idle(bin);
            using var pins=new UpdatePins(runtime, bin);
            using var lease = UpdateLease(root, bin);
            UndoProgram(bin,home,intent,review.Token);
            return new(T("已恢复更新前的程序"),key,false,false);
        }
        if (action is not ("Update" or "RepairPrograms" or "UpdateModified")) throw new IOException(action);
        if (LayoutItem(pending,false)) throw new IOException(T("请先用 RecoverUpdate 恢复 ") + pending);
        foreach (var name in new[]{"SR_Switch.v2","SR_Engine.disabled"})
            if (LayoutItem(Path.Combine(runtime,name),false)) throw new IOException(T("请先恢复已停用或救援中的程序 ") + name);
        string removedPath=Path.Combine(runtime,"removed.json");
        var removed=ProgramStamp(removedPath);
        if (removed!=null) {
            _=ReadRemoval(removedPath);
            if (action=="RepairPrograms") throw new IOException(T("已卸载，请明确选择重新安装或恢复卸载"));
        }
        string[] receipts = [Path.Combine(home,@"Runtime\layout.json"),Path.Combine(home,@"Runtime\installed.json")];
        var stamps = receipts.ToDictionary(k=>k,k=>ProgramStamp(Path.Combine(bin,k)));
        bool repair = action=="RepairPrograms";
        byte[] originalRecord=[];
        Stamp? validReceiptStamp=null;
        bool receiptRepairNeeded=false;
        string receiptRepairNotice="";
        var validReceipts = new List<(string Relative, Stamp Stamp, byte[] Raw)>();
        var damagedReceipts = new List<string>();
        foreach (var (relative,stamp) in stamps) {
            if (stamp==null) continue;
            try {
                using var validated=ReadInstallation(Path.Combine(bin,relative),out var raw,true);
                if (Sum(raw)!=stamp.Hash) throw new IOException(T("安装记录校验变化"));
                validReceipts.Add((relative, stamp, raw));
            } catch (Exception e) when (repair && e is IOException or JsonException or KeyNotFoundException or InvalidOperationException or FormatException) {
                damagedReceipts.Add(relative);
            }
        }
        bool rebuild=false;
        if (validReceipts.Count > 0 && validReceipts.All(v => v.Stamp.Hash == validReceipts[0].Stamp.Hash)) {
            validReceiptStamp = validReceipts[0].Stamp;
            originalRecord = validReceipts[0].Raw;
            if (damagedReceipts.Count > 0) {
                receiptRepairNeeded = true;
                receiptRepairNotice = T("检测到单边安装记录受损（{0}），将以完好记录重建修复并备份原损坏件", string.Join("、", damagedReceipts));
            }
        } else if (validReceipts.Count == 0 && damagedReceipts.Count == 0) {
            rebuild = true;
        } else if (repair) {
            rebuild = true;
            receiptRepairNeeded = true;
            receiptRepairNotice = validReceipts.Count > 1
                ? T("检测到双安装记录内容不一致，将按当前目录重建安装记录并备份旧记录")
                : T("检测到安装记录均已损坏，将按当前目录重建安装记录并备份原损坏件");
        } else {
            throw new IOException(T("安装记录冲突或发生变化，请保留双方并核对同次安装备份，或使用「修复程序」重建安装记录 ") + runtime);
        }
        var present = InstallInventory(bin,home);
        CheckProgramLocation(home,present);
        using var doc = rebuild ? RebuildRoute(bin,home,present,hostedPath) : JsonDocument.Parse(originalRecord);
        var r = doc.RootElement;
        string Field(string key) => r.GetProperty(key).GetString() ?? throw new IOException(key);
        string engine = Field("engine_path"), entry = Field("proxy_entry"), origin = Field("loader_origin");
        CheckRoute(home,engine,Field("mode"),origin,entry,Field("loader_version"));
        CheckProgramLocation(home,present,engine);
        bool coexist=origin=="own" && !rebuild && r.TryGetProperty("manual_proxy",out var manual) &&
            manual.ValueKind==JsonValueKind.True;
        var paths=PluginLayout.Dedicated(engine,Field("mode"),home);
        var rescueStamp=ProgramStamp(Path.Combine(runtime,Marker));
        RescueView? rescue=null;
        string diagnostics=Path.Combine(bin,paths.Diagnostics);
        if (LayoutItem(Path.Combine(runtime,Marker),false) ||
            LayoutItem(diagnostics,true) && Directory.EnumerateFileSystemEntries(diagnostics,"Rescue-*.json").Any()) {
            rescue=RescueJournal.ReadHistory(bin,paths);
            if (rescue.Conflict!="" || rescue.Interrupted)
                throw new IOException(T("请先核对 [666] 救援进度，保留原件。")+rescue.Report);
        }
        var marker=ProgramStamp(Path.Combine(bin,"SR_Hosted.v2"));
        bool addMarker=Field("mode")=="hosted" && marker==null;
        if (Field("state")!="complete" || r.GetProperty("layout_version").GetInt32()!=2 ||
            !addMarker && (marker!=null)!=(Field("mode")=="hosted"))
            throw new IOException(T("请先核对加载方式 ") + home);
        bool hasLastDeploy = LayoutItem(Path.Combine(bin,"_backups"),true) && LayoutItem(Path.Combine(bin,LastDeploy),false);
        string backups = Path.Combine(root,"Backups");
        if (LayoutItem(backups,true))
            foreach (string group in Directory.EnumerateDirectories(backups)) {
                foreach (string name in new[]{"pending.json","ACTIVE_DEFAULT_PROFILE.json","ACTIVE_POWER_TEST.json"})
                    if (LayoutItem(Path.Combine(group,name),false)) throw new IOException(T("请先恢复保存或测试状态 ") + group);
            }
        foreach (var item in present.Where(i=>!Names.Equals(i.PathName,engine)))
            if (item.IsLegacy || item.IsEngine)
                throw new IOException(T("加载候选冲突 ") + item.PathName);
        string front = Path.Combine(home,"SRConfig.exe");
        var targets = new Dictionary<string,string> { [engine]=EngineName,[front]="SRConfig.exe" };
        if (origin=="own") targets.Add(entry,ProxyPayload(entry));
        CheckSlots(home,targets.Keys);
        var record = JsonNode.Parse(r.GetRawText())!;
        var rows = record["files"]!.AsArray().ToDictionary(row=>row!["rel_dest"]!.GetValue<string>(),row=>row!,Names);
        string build = Field("build_id");
        string gameHash=GameEvidence;
        bool dev=development!=null;
        if (dev && (action!="Update" || removed!=null || rebuild && !present.Any(i=>i.PathName==engine)))
            throw new IOException(T("没有可确认的更新目标，请先核对宿主和安装状态 ")+root);
        string SourcePath(string name) => dev && name=="SRConfig.exe"
            ? Path.Combine(package,"dev-ui",name) : Path.Combine(package,name);
        var programs = dev ? development!.ToDictionary(k=>k.Key,k=>new Payload(FileAccessBoundary.ReadAllBytesShared(SourcePath(k.Key)),T("本地门禁")))
            : new Dictionary<string,Payload>(Names);
        string packageWarning="", manifestEvidence="";
        if (package!="" && (Names.Equals(bin,package) || package.StartsWith(bin+"\\",StringComparison.OrdinalIgnoreCase)))
            throw new IOException(T("请从游戏目录外选择发行包"));
        if (dev) {
            foreach (var (name,file) in programs) {
                if (file.Hash!=development![name]) throw new IOException(T("产物已变化 ")+name);
                if (!ProgramRole(SourcePath(name),name,file.Hash)) throw new IOException(T("产物身份不符 ")+name);
            }
            if (programs.TryGetValue(EngineName,out var incoming)) {
                var contract=EngineContract.Read(SourcePath(EngineName),incoming.Hash);
                if (contract==null || DevelopmentDifferences(contract,Catalog.Load().Contract).Any())
                    throw new IOException(T("门禁产物字段不一致，请联动重建"));
                build=contract.Build!;
            }
        } else if (package!="" || !repair) {
            try {
                var files=ReleasePrograms(package,out var releaseBuild,out var releaseGame);
                manifestEvidence=ProgramStamp(Path.Combine(package,"RELEASE_MANIFEST.json"))?.ToString()
                    ?? throw new IOException(T("发行清单已丢失"));
                programs=files;
                build=releaseBuild;
                gameHash=releaseGame;
            } catch (Exception e) when (repair && (SourceUnavailable(e) ||
                e is JsonException or KeyNotFoundException or InvalidOperationException or ArgumentException or FormatException)) {
                packageWarning=T("所选发行包无法核验，整包跳过，仅检查本地恢复包与当前终端。请重新完整解压 ")+package+" · "+e.Message;
            }
        }
        var changes = new List<Change>();
        var game=ProgramStamp(Path.Combine(bin,"SnowRunner.exe"))!;
        var catalog=Catalog.Load();
        bool supported=game.Hash==gameHash;
        string? unknownSteamNotice=null;
        if (rebuild && !present.Any(i=>i.PathName==engine) && !supported)
            unknownSteamNotice=VerifyUnknownSteamGame(bin,Path.Combine(bin,"SnowRunner.exe"),game.Hash,gameHash,packageWarning);
        var lines = new List<string> { root, T("上次工具写入 · {0} · {1}", Field("build_id"), engine),
            T("上次实际加载 · ")+LastLoaded(bin,PluginLayout.Dedicated(engine,Field("mode"),home)),
            supported?T("游戏版本匹配，实际运行待验证"):(unknownSteamNotice ?? T("游戏适配尚未验证，仅管理已装文件")),
            origin=="own"?T("自有入口 · ")+entry:T("沿用已有宿主，请确认实际扫描 ")+engine,
            T("保留已有个人配置和未知文件") };
        if (hasLastDeploy) lines.Add(T("提示：检测到开发部署记录 _backups\\last_deploy.json，已保留原件。"));
        if (removed!=null) lines.Add(T("重新安装，保留个人数据和旧隔离区，结束本次卸载恢复"));
        if (coexist) lines.Add(T("手动共存 · 仅维护已登记的本套入口，保留第三方宿主"));
        if (receiptRepairNotice!="") lines.Add(receiptRepairNotice);
        if (rebuild) lines.Add(T("重建记录，原有程序不登记为工具写入"));
        if (addMarker) {
            lines.Add(T("补回托管保护 SR_Hosted.v2"));
            changes.Add(new("SR_Hosted.v2",null,[]));
        }
        if (dev) lines.Add(T("本地门禁 · ")+string.Join("、",programs.Keys));
        else if (packageWarning!="") lines.Add(packageWarning);
        else if (package!="") lines.Add(T("发行包 · ")+build+" · "+package);
        var evidence = new List<string> { removed?.ToString() ?? "",validReceiptStamp?.Hash ?? "",package,build,game.ToString(),gameHash,hostedPath,marker?.ToString() ?? "",receiptRepairNeeded.ToString() };
        if (rescue!=null) evidence.Add(rescue.Token+rescueStamp);
        var active=rescue?.Locked==true ? rescue.Last!.Case : null;
        if (active!=null) lines.Add(T("保留 [666] 第 {0} 轮 {1}，配置只读，重启游戏后重新核实", active.Round, active.Policy));
        foreach (var item in stamps) evidence.Add(item.ToString());
        foreach (var item in present) evidence.Add(item.PathName+"="+item.Hash);
        if (origin=="bundled" && !LayoutItem(Path.Combine(bin,entry),false))
            lines.Add(T("通用入口缺失，请核对宿主，工具不会擅自新增或替换 ")+entry);
        if (!dev && package!="") evidence.Add(manifestEvidence);
        var modifiedTargets=new List<string>();
        bool keepEngine=false,keepFront=false,partial=origin=="bundled" && !present.Any(i=>Names.Equals(i.PathName,entry));
        var currentEngine=ProgramStamp(Path.Combine(bin,engine));
        var actual=currentEngine==null?null:EngineContract.Read(Path.Combine(bin,engine),currentEngine.Hash);
        lines.Add(T("当前磁盘 · ")+(actual?.Build ?? (currentEngine==null?T("缺失"):T("身份未确认")))+" · "+engine);
        if (dev) {
            keepEngine=!programs.ContainsKey(EngineName);
            keepFront=!programs.ContainsKey("SRConfig.exe");
            if (actual!=null) lines.AddRange(DevelopmentDifferences(actual,catalog.Contract));
        }
        foreach (var (target,name) in targets)
        {
            string path = Path.Combine(bin,target);
            if (!rows.TryGetValue(target,out var row))
                throw new IOException(T("无本套安装来源，请保留 ") + path);
            string hash = row["sha256"]!.GetValue<string>();
            if (target==engine && hash!=Field("engine_sha256")) throw new IOException(T("引擎记录冲突"));
            bool owned=row["owned"]?.GetValue<bool>()==true;
            if (hash!="" && !owned) throw new IOException(T("来源冲突 ")+target);
            if (dev && !programs.ContainsKey(name)) {
                lines.Add(T("跳过未选择 ")+target);
                continue;
            }
            var before = ProgramStamp(path);
            evidence.Add(target+before);
            lines.Add(target+T(" · 上次写入 ")+(hash.Length==64?hash[..12]:"无")+T(" · 磁盘 ")+(before?.Hash[..12] ?? T("缺失")));
            if (IsProxyPayload(name) && !SupportedProxyTarget(target)) {
                partial=true;
                lines.Add(T("保留现场，不安装、更新或补回 winmm.dll。请核对已有宿主，勿叠加入口。"));
                continue;
            }
            bool roleOk = before != null && ProgramRole(path, name, before.Hash);
            bool repairingDamaged = false;
            if (repair && before != null) {
                bool hashMatches = hash.Length == 64 && Names.Equals(before.Hash, hash);
                if (roleOk && (hash == "" || hashMatches)) {
                    lines.Add(T("保留完好文件 ") + target);
                    continue;
                }
                bool isDamagedBinary = new FileInfo(path).Length == 0 || !IsValidPeFile(path);
                bool canRepairOverwrite = isDamagedBinary || roleOk || (!IsProxyPayload(name) && (owned || target == engine || target == front));
                if (!canRepairOverwrite) {
                    partial = true;
                    lines.Add(T("检测到第三方有效程序或来源不明文件，保留原件 ") + target);
                    continue;
                }
                repairingDamaged = true;
                if (name == "SRConfig.exe")
                    lines.Add(T("检测到终端程序损坏或校验异常，将先备份原件再从可信来源修复替换。"));
                else
                    lines.Add((new FileInfo(path).Length == 0
                        ? T("检测到零字节损坏文件，将备份原件并重写修复 ")
                        : isDamagedBinary ? T("检测到损坏或截断的二进制文件，将备份原件并重写修复 ")
                        : T("检测到文件校验与登记不一致，将备份原件并重写修复 ")) + target);
            }
            bool proxyIdMigrated = IsProxyPayload(name) && before != null && owned && before.Id != row["file_id"]?.ToString();
            if (IsProxyPayload(name) && !ProxyWriteAllowed(rebuild,owned,row["file_id"]?.ToString(),before,hash,roleOk || repairingDamaged)) {
                partial=true;
                lines.Add(T("入口来源或文件身份未确认，保留现状，请核对宿主 ")+target);
                continue;
            }
            if (proxyIdMigrated)
                lines.Add(T("提示：检测到目录迁移或文件身份变化，已按内容哈希与程序角色核对放行 ") + target);
            Payload source;
            try {
                if (repair) source = RestoreProgram(root,name,hash,programs.GetValueOrDefault(name),lines.Add);
                else if (programs.TryGetValue(name, out var pkgPayload)) source = pkgPayload;
                else { partial=true; lines.Add(T("所选发行包未包含该组件，保留现状 ")+target); continue; }
            }
            catch (IOException e) when (repair) { partial=true; lines.Add(T("无法补回或修复 ")+target+" · "+e.Message); continue; }
            if (IsProxyPayload(name) && !ProxyImage(source.Bytes,name)) {
                partial=true; lines.Add(T("恢复来源与入口不符，保留现场 ")+target); continue;
            }
            if (repair && name==EngineName && source.Hash!=hash)
                lines.Add(T("恢复版本变更 · ")+Field("build_id")+" → "+
                    (programs.GetValueOrDefault(EngineName)?.Hash==source.Hash ? build : Catalog.Load().Current.Build));
            if (repair) evidence.Add(source.Source);
            evidence.Add(source.Hash);
            var change=Difference(target,before,source);
            if (change==null) { lines.Add(T("跳过相同 ")+target); continue; }
            if (active!=null && name==EngineName) {
                using var stream=new MemoryStream(source.Bytes,false);
                var nextEngine=EngineContract.Read(stream,source.Hash);
                if (nextEngine?.CanRescue(active.Policy,active.TrialSchema)!=true) {
                    keepEngine=partial=true;
                    lines.Add(T("暂停引擎替换 · 新引擎无法确认执行本轮救援。可仅更新兼容前端，或先在 [666] 结束救援后重试。"));
                    continue;
                }
            }
            if (before!=null && !roleOk && !repairingDamaged) {
                keepEngine |= name==EngineName;
                keepFront |= target==front;
                partial=true; lines.Add(T("保留身份不符的程序 ")+target);
                continue;
            }
            if (IsProxyPayload(name) && present.Any(i=>!Names.Equals(i.PathName,entry) && !Names.Equals(i.PathName,engine) &&
                HostRisk(i)) && (!coexist || ProxyRoutes(bin,present.Where(i=>!Names.Equals(i.PathName,entry))).Length!=0)) {
                partial=true; lines.Add(T("保留可能共用的入口，请先核实宿主 ")+target);
                continue;
            }
            if (before!=null && before.Hash!=hash && !repairingDamaged) {
                bool modified=owned && hash.Length==64 && (before.Id==row["file_id"]?.ToString() || roleOk);
                if (modified) modifiedTargets.Add(target);
                if (!modified || !(replace?.Contains(target)==true || action=="UpdateModified" && name==EngineName)) {
                    partial=true;
                    keepEngine |= name==EngineName;
                    keepFront |= target==front;
                    lines.Add((modified ? T("保留我的版本，所选包 ")+source.Hash[..12]+T(" · 可选备份并更新 ") : T("保留来源未确认的文件 "))+target);
                    continue;
                }
            }
            changes.Add(change);
            lines.Add($"{(before==null?"新增":repairingDamaged?"备份修复":"备份替换")} {target} · {source.Source} · {before?.Hash[..12] ?? "缺失"} → {source.Hash[..12]}");
        }
        void Limit(string target,string reason) {
            if (changes.RemoveAll(c=>c.Target==target)==0) return;
            partial=true;
            lines.RemoveAll(line=>line.StartsWith(T("备份替换 ")+target+" · ") || line.StartsWith(T("新增 ")+target+" · "));
            lines.Add(T("跳过 ")+target+" · "+reason);
        }
        if (keepEngine && (!dev || currentEngine!=null) && (actual==null || !catalog.Contract.Accepts(actual) ||
            programs.TryGetValue(EngineName,out var next) && !actual.Accepts(EngineContract.Read(SourcePath(EngineName),next.Hash))))
            Limit(front,T("保留的引擎接口与发行包不匹配或无法确认"));
        if (keepFront && (!dev || currentEngine!=null) && programs.TryGetValue(EngineName,out var candidate) &&
            (actual==null || !actual.Accepts(EngineContract.Read(SourcePath(EngineName),candidate.Hash))))
            Limit(engine,T("保留前端时无法确认引擎接口连续"));
        if (rebuild && actual==null && !changes.Any(c=>c.Target==engine))
            throw new IOException(T("缺少可核实的引擎，请保留未知文件并选择可信发行包 ")+engine);
        if (actual==null && !changes.Any(c=>c.Target==engine)) Limit(entry,T("引擎无法确认或恢复"));
        if (removed!=null && !changes.Any(c=>c.Target==engine))
            throw new IOException(T("卸载后未能重新安装引擎，请核对占用或先恢复卸载 ")+engine);
        if (changes.Any(c=>c.Target==engine || c.Target==entry)) CheckLaunchPath(root);
        bool recordsNeedWrite=stamps.Values.Any(v=>v==null) || receiptRepairNeeded;
        List<Change> settings=[];
        if (active==null && (repair || rebuild && !dev)) {
            try { settings=MissingSettings(bin,home,backups,lines,evidence,()=>partial=true); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) {
                partial=true;
                lines.Add(T("无法核对配置，保留原件，请检查 Config 权限及路径 ")+e.Message);
            }
        }
        if (recordsNeedWrite && !rebuild) lines.Add(receiptRepairNeeded ? T("修复受损安装记录") : T("补回缺失的安装记录"));
        bool changed=changes.Count>0 || settings.Count>0 || recordsNeedWrite;
        string summary=partial?T("部分组件保留或无法补回"):changed?
            (removed!=null?T("重新安装"):rebuild?T("重建插件"):repair || changes.Any(c=>c.Before==null) || recordsNeedWrite?T("修复插件"):T("更新插件")):
            repair?T("没有需要补回或修复的文件"):T("与所选发行包一致");
        lines.Insert(0,summary);
        bool self = changes.Any(c=>c.Target==front && Names.Equals(Path.Combine(bin,front),Environment.ProcessPath));
        evidence.AddRange(changes.Select(c=>c.Target));
        string token = Token(string.Join("\n",evidence));
        string report = string.Join("\n",lines);
        if (expected==null) return new(report,token,self,changed,programs.GetValueOrDefault("SRConfig.exe")?.Hash,modifiedTargets.ToArray(),summary,partial);
        if (expected!=token || self) throw new IOException(T("目标变化或正在使用，请退出游戏目录内的终端，从游戏外的可信发行包重新预演"));
        if (!changed) return new(report,token,false,false,Partial:partial);
        Idle(bin);
        using var binPins=new UpdatePins(bin, bin);
        if (!existingHome && !CreateDirectoryW(NativePath(root),IntPtr.Zero)) {
            int err = Marshal.GetLastWin32Error();
            throw new IOException(FileAccessBoundary.FormatWin32AccessFailure(T("创建插件目录"), root, err));
        }
        using var rootPins=new UpdatePins(root, bin);
        if (!hasRuntime && !CreateDirectoryW(NativePath(runtime),IntPtr.Zero)) {
            int err = Marshal.GetLastWin32Error();
            throw new IOException(FileAccessBoundary.FormatWin32AccessFailure(T("创建 Runtime 目录"), runtime, err));
        }
        using var runtimePins=new UpdatePins(runtime, bin);
        using var busy = UpdateLease(root, bin);
        if (UpdatePrograms(bin,package,action,null,replace,hostedPath,development).Token!=token) throw new IOException(T("预演已变化，请重新核对"));
        IEnumerable<Change> Records(Dictionary<string,Stamp> staged)
        {
            foreach (var (target,stamp) in staged) {
                if (target=="SR_Hosted.v2" && !rows.ContainsKey(target)) {
                    record["files"]!.AsArray().Add(new JsonObject {
                        ["rel_dest"]=target,["sha256"]=stamp.Hash,["file_id"]=stamp.Id,["owned"]=true
                    });
                    continue;
                }
                rows[target]["owned"]=true;
                rows[target]["sha256"]=stamp.Hash;
                rows[target]["file_id"]=stamp.Id;
                if (target==engine) {
                    record["engine_sha256"]=stamp.Hash;
                    if (!repair || stamp.Hash!=Field("engine_sha256"))
                        record["build_id"]=programs.GetValueOrDefault(EngineName)?.Hash==stamp.Hash ? build : Catalog.Load().Current.Build;
                }
            }
            record["game_bin"]=bin;
            var bytes = JsonSerializer.SerializeToUtf8Bytes(record);
            foreach (var key in receipts)
                if (changes.Count>0 || stamps[key]==null || receiptRepairNeeded)
                    yield return new(key,stamps[key],changes.Count==0 && !rebuild && !receiptRepairNeeded
                        ? originalRecord : bytes);
        }
        string vault = CommitPrograms(bin,home,changes,Records,verifyStage:(target,path,hash)=>{
            if (targets.TryGetValue(target,out var name) && !ProgramRole(path,name,hash))
                throw new IOException(T("载荷与程序用途不符 ")+name);
        },rebuild:recordsNeedWrite,removed:removed,rescue:rescueStamp);
        if (vault!="") lines.Add(T("已提交，程序备份 ")+vault);
        foreach (var file in settings) {
            try { PublishMissing(bin,file); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) {
                partial=true;
                lines.Add(T("配置未补回，请排除占用或权限问题后重试 ")+file.Target+" · "+e.Message);
            }
        }
        foreach (var change in changes.Where(c=>targets.ContainsKey(c.Target))) {
            try { CacheProgram(root,new(change.Bytes,T("已提交"))); }
            catch (Exception e) { lines.Add(T("恢复包未同步，请保留发行包 · ")+e.Message); }
        }
        return new(string.Join("\n",lines),token,false,true,Partial:partial);
    }
}
