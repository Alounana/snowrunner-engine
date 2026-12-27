using System.IO;
using System.Text.Json;

internal static partial class PluginTools
{
    // Identify a role independently from ownership. A third-party dinput8 is not a second SR route.
    static string[] ProxyRoutes(string bin,IEnumerable<PluginFile> files)
    {
        var routes=new List<string>();
        foreach (var file in files.Where(f=>f.IsProxy)) {
            string entry=file.PathName.ToLowerInvariant();
            if (file.PathName.EndsWith(".spotter-backup",StringComparison.OrdinalIgnoreCase)) continue;
            string path=Path.Combine(bin,file.PathName);
            if (SupportedProxyTarget(entry) && ProgramRole(path,ProxyPayload(entry),file.Hash)) {
                routes.Add(entry);
                continue;
            }
            if (new[]{Proxy,HidPayload,IpPayload}.Any(role=>ProgramRole(path,role,file.Hash)))
                throw new IOException("本套入口名称与用途不符，请保留原件并核对 "+file.PathName);
        }
        return routes.ToArray();
    }

    // Reconstruct a route, never a prior write. Existing bytes without a receipt stay unowned.
    static JsonDocument RebuildRoute(string bin,string home,PluginFile[] files,string hostedPath)
    {
        bool marker=LayoutItem(Path.Combine(bin,"SR_Hosted.v2"),false);
        var engines=files.Where(i=>i.IsEngine).ToArray();
        if (engines.Length>1) throw new IOException("多个引擎候选，请核对 "+string.Join("、",engines.Select(i=>i.PathName)));
        string engine=engines.SingleOrDefault()?.PathName ?? Path.Combine(home,EngineName);
        if (engines.Length==0 && !marker && PowerOnly(files)) throw new IOException(PowerWarning);
        bool hosted=marker || hostedPath!="";
        string entry="";
        var routes=ProxyRoutes(bin,files);
        if (routes.Length>1 || routes.Length==1 && (hosted || !Names.Equals(home,PluginLayout.Home) ||
            !Names.Equals(engine,Path.Combine(home,EngineName))))
            throw new IOException("本套代理与加载位置冲突，保留现场，请核对 "+string.Join("、",routes));
        if (hosted) {
            if (hostedPath!="") engine=hostedPath;
            else if (engines.Length==0) throw new HostSelection(home);
        } else {
            if (!Names.Equals(home,PluginLayout.Home) || !Names.Equals(engine,Path.Combine(home,EngineName)))
                throw new HostSelection(home);
            if (routes.Length==1) {
                entry=routes[0];
            } else {
                if (files.Any(i=>HostRisk(i) && i.PathName!=engine)) throw new HostSelection(home);
                entry="version.dll";
            }
        }
        string front=Path.Combine(home,"SRConfig.exe");
        var paths=new List<string>{engine,front};
        if (!hosted) paths.Add(entry);
        CheckSlots(home,paths);
        return JsonSerializer.SerializeToDocument(new {
            layout_version=2,state="complete",game_bin=bin,engine_path=engine,engine_sha256="",
            build_id="无写入记录",mode=hosted?"hosted":"proxy",proxy_entry=entry,
            loader_origin=hosted?"existing":"own",loader_version="",
            files=paths.Select(rel=>new {rel_dest=rel,sha256="",file_id="",owned=false})
        });
    }

    internal sealed class HostSelection(string home) : IOException("请确认已有宿主实际扫描的位置，不会增加入口。")
    {
        internal string Home { get; }=home;
    }

    static List<Change> MissingSettings(string bin,string home,string backups,List<string> lines,List<string> evidence,Action? incomplete=null)
    {
        var result=new List<Change>();
        string dir=Path.Combine(bin,home,"Config");
        LayoutItem(dir,true);
        foreach (var schema in Catalog.Load().Files.Values) {
            string relative=Path.Combine(home,"Config",schema.Name);
            string path=Path.Combine(bin,relative);
            try {
                if (LayoutItem(path,false)) {
                    var snapshot=new IniSnapshot(path,schema);
                    if (snapshot.Error!=null || snapshot.Entries.Count==0) {
                        incomplete?.Invoke();
                        lines.Add(relative+" · 保留原件 · "+(snapshot.Error ?? "未识别到配置项，请核对内容和个人备份"));
                    }
                    continue;
                }
            } catch (Exception e) when (e is IOException or UnauthorizedAccessException) {
                incomplete?.Invoke();
                lines.Add(relative+" · 无法核对，保留原件，请检查权限和占用 · "+e.Message);
                continue;
            }
            byte[]? bytes=null;
            string source="没有可核验的个人备份，只能新建默认配置";
            if (LayoutItem(backups,true))
                foreach (var group in Directory.EnumerateDirectories(backups).OrderDescending(StringComparer.Ordinal)) {
                    try {
                        bytes=SaveStore.VerifiedOriginal(group,relative);
                        if (bytes==null) continue;
                        source="恢复个人备份 "+Path.GetFileName(group);
                        break;
                    } catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException) {
                        lines.Add("备份无法核验，保留 "+group+" · "+e.Message);
                    }
                }
            if (bytes==null) {
                using var input=typeof(PluginTools).Assembly.GetManifestResourceStream(
                    Path.GetFileNameWithoutExtension(schema.Name)+".default.ini") ?? throw new IOException(relative);
                using var data=new MemoryStream();
                input.CopyTo(data);
                bytes=data.ToArray();
            }
            lines.Add(relative+" · "+source);
            evidence.Add(relative+source+Sum(bytes));
            result.Add(new(relative,null,bytes));
        }
        return result;
    }

    // Publish independently after program commit. Program rollback must never consume personal files.
    static void PublishMissing(string bin,Change file)
    {
        Idle(bin);
        string path=Path.Combine(bin,file.Target);
        string dir=Path.GetDirectoryName(path)!;
        if (!LayoutItem(dir,true)) Directory.CreateDirectory(dir);
        using var pins=new UpdatePins(dir, bin);
        Expect(path,null);
        string temp=Path.Combine(dir,Guid.NewGuid().ToString("N")+".part");
        Persist(temp,file.Bytes);
        var stamp=ProgramStamp(temp)!;
        if (stamp.Hash!=Sum(file.Bytes)) throw new IOException(temp);
        Transfer(bin,temp,path,stamp);
        Expect(path,stamp);
    }
}
