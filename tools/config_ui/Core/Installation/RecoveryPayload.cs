using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Text;
using System.Text.Json;

internal static partial class PluginTools
{
    internal static string GameEvidence => Assembly.GetExecutingAssembly()
        .GetCustomAttributes<AssemblyMetadataAttribute>().SingleOrDefault(a=>a.Key=="SteamGameHash")?.Value ?? "";

    internal record Payload(byte[] Bytes,string Source)
    {
        public string Hash { get; } = Sum(Bytes);
    }

    [System.Diagnostics.CodeAnalysis.UnconditionalSuppressMessage("SingleFile","IL3000",
        Justification="Only the published single-file application can supply its own complete executable.")]
    internal static bool SingleFile => string.IsNullOrEmpty(Assembly.GetExecutingAssembly().Location);

    internal static Payload EmbeddedProgram(string name)
    {
        var catalog = Catalog.Load();
        if (name=="SRConfig.exe" && catalog.Current.Sha256!="" &&
            SingleFile &&
            Environment.ProcessPath is string exe && ProgramRole(exe,name,""))
            return new(FileAccessBoundary.ReadAllBytesShared(exe),T("当前单文件发行终端"));
        var hash = name switch {
            EngineName => catalog.Current.Sha256, Proxy => catalog.ProxyHash,
            HidPayload or IpPayload => catalog.Alternatives.GetValueOrDefault(name) ?? throw new IOException(T("请提供可信发行包 ")+name),
            _ => throw new IOException(T("请提供可信发行包 ") + name)
        };
        using var input = Assembly.GetExecutingAssembly().GetManifestResourceStream("repair."+name)
            ?? throw new IOException(T("开发前端未附带程序，请选择可信发行包 ") + name);
        using var output = new MemoryStream();
        input.CopyTo(output);
        var payload = new Payload(output.ToArray(),T("发行前端内嵌"));
        if (payload.Hash!=hash) throw new IOException(T("内嵌程序校验失败 ") + name);
        return payload;
    }

    static string ArchiveName(string hash)
    {
        if (hash.Length!=64 || !hash.All(char.IsAsciiHexDigit)) throw new IOException(T("无有效的已装摘要"));
        return hash+".zip";
    }

    static Payload ReadArchive(string path,string expected)
    {
        if (!LayoutItem(path,false)) throw new FileNotFoundException(path);
        using var file = FileAccessBoundary.OpenReadShared(path);
        CheckSingle(file);
        using var zip = new ZipArchive(file,ZipArchiveMode.Read);
        if (zip.Entries.Count!=2 || zip.GetEntry("sha256") is not { Length: 64 } manifest ||
            zip.GetEntry("payload") is not { Length: >0 and <= 536870912 } entry) throw new IOException(path);
        using (var input = manifest.Open()) {
            var hash = new byte[64];
            input.ReadExactly(hash);
            if (Encoding.ASCII.GetString(hash)!=expected || input.ReadByte()!=-1) throw new IOException(path);
        }
        using var stream = entry.Open();
        var bytes = new byte[entry.Length];
        stream.ReadExactly(bytes);
        var result = new Payload(bytes,T("本地恢复包"));
        if (stream.ReadByte()!=-1 || result.Hash!=expected) throw new IOException(T("恢复包摘要不符 ") + path);
        return result;
    }

    static bool SourceUnavailable(Exception e) => e is IOException or UnauthorizedAccessException or
        InvalidDataException or NotSupportedException or System.ComponentModel.Win32Exception;

    internal static Payload RestoreProgram(string root,string name,string expected,Payload? external=null,
        Action<string>? notice=null)
    {
        string dir = Path.Combine(root,".Recovery");
        if (expected!="") {
            try {
                if (LayoutItem(dir,true)) return ReadArchive(Path.Combine(dir,ArchiveName(expected)),expected);
            } catch (FileNotFoundException) { }
            catch (Exception e) when (SourceUnavailable(e)) {
                notice?.Invoke(T("本地恢复包无法读取或校验，保留原件并检查其他来源 ")+name+" · "+dir+" · "+e.Message);
            }
        }
        if (external?.Hash==expected) return external;
        try {
            var embedded = EmbeddedProgram(name);
            return embedded.Hash==expected || external==null ? embedded : external;
        } catch (Exception e) when (SourceUnavailable(e)) {
            if (external!=null) return external;
            throw new IOException(e.Message+T("。请从游戏外打开可信发行终端，或选手动修复并指定完整解压包。"),e);
        }
    }

    internal static void CacheProgram(string root,Payload payload)
    {
        string dir = Path.Combine(root,".Recovery");
        if (!LayoutItem(dir,true)) {
            if (!CreateDirectoryW(NativePath(dir),IntPtr.Zero)) throw new IOException(dir);
            File.SetAttributes(dir,File.GetAttributes(dir)|FileAttributes.Hidden);
        }
        using var pins=new UpdatePins(dir, root);
        string path = Path.Combine(dir,ArchiveName(payload.Hash));
        if (LayoutItem(path,false)) { ReadArchive(path,payload.Hash); return; }
        string temp = Path.Combine(dir,Guid.NewGuid().ToString("N")+".part");
        using (var file = File.Open(temp,FileMode.CreateNew,FileAccess.Write,FileShare.None)) {
            using (var zip = new ZipArchive(file,ZipArchiveMode.Create,true)) {
                using (var output = zip.CreateEntry("sha256").Open()) output.Write(Encoding.ASCII.GetBytes(payload.Hash));
                using (var output = zip.CreateEntry("payload").Open()) output.Write(payload.Bytes);
            }
            file.Flush(true);
        }
        var stamp = ProgramStamp(temp)!;
        ReadArchive(temp,payload.Hash);
        MoveChecked(new(temp,path,stamp.Id,stamp.Hash),false);
    }

    // Verify only the actual program payloads present in the package rather than rejecting the whole
    // package when optional docs (README) or unused candidate proxies were removed.
    static Dictionary<string,Payload> ReleasePrograms(string package,out string build,out string gameHash)
    {
        package = Path.GetFullPath(package);
        string manifest = Path.Combine(package,"RELEASE_MANIFEST.json");
        using var doc = ReadLayoutRecord(manifest);
        var m = doc.RootElement;
        gameHash=m.GetProperty("steam_exe_sha256").GetString()!;
        build = m.GetProperty("build_id").GetString()!;
        if (m.GetProperty("layout_version").GetInt32()!=2 || string.IsNullOrEmpty(build)) throw new IOException(manifest);
        var files = m.GetProperty("files").EnumerateArray().ToDictionary(
            row=>row.GetProperty("arc_path").GetString()!,row=>row.GetProperty("sha256").GetString()!,Names);
        if (!files.ContainsKey(EngineName)) throw new IOException(manifest);
        if (m.TryGetProperty("frontend", out var fe) && fe.TryGetProperty("sha256", out var feHash) && feHash.GetString() is string fh)
            files["SRConfig.exe"] = fh;

        var result = new Dictionary<string,Payload>(Names);
        foreach (var (name, expectedHash) in files)
        {
            string canonical = CanonicalPayloadKey(name);
            bool isProgram = canonical is EngineName or "SRConfig.exe" || IsProxyPayload(canonical);
            if (!isProgram) continue;
            string path = Path.Combine(package, name);
            if (!LayoutItem(path, false))
            {
                if (Names.Equals(canonical, EngineName))
                    throw new IOException(T("缺少发行引擎文件 ") + path);
                continue;
            }
            var payload = new Payload(FileAccessBoundary.ReadAllBytesShared(path), T("所选发行包"));
            if (!Names.Equals(payload.Hash, expectedHash))
                throw new IOException(T("发行文件校验失败 ") + path);
            if (!ProgramRole(path, canonical, payload.Hash))
                throw new IOException(T("发行程序身份不符 ") + name);
            result[canonical] = payload;
        }
        if (!result.ContainsKey(EngineName))
            throw new IOException(T("发行包缺少核心引擎 ") + EngineName);
        var contract=EngineContract.Read(Path.Combine(package,EngineName),result[EngineName].Hash);
        if (contract==null || (!string.IsNullOrEmpty(contract.Build) && !Names.Equals(contract.Build, build)))
            throw new IOException(T("发行引擎声明与清单不符"));
        return result;
    }
}
