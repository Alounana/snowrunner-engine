using System.IO;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.RegularExpressions;
using Microsoft.Win32.SafeHandles;

internal static partial class PluginTools
{
    internal record Incident(string Path,string Id,string Hash,DateTime Created,string Summary,bool Registered,bool Migrated=false)
    {
        public override string ToString() => $"{Created.ToLocalTime():yyyy-MM-dd HH:mm:ss}   {Summary.Split('\n')[0]}";
    }
    record Seal(string Id,string Hash,long Created);
    static readonly Regex IncidentName=new(@"^incident-([0-9]+-[0-9a-f]{16})-[a-f0-9]{32}\.zip\z");

    static void SealIncident(string path)
    {
        var identity=FileIdentity(path);
        Persist(path+".seal",JsonSerializer.SerializeToUtf8Bytes(new Seal(identity.Id,identity.Hash,File.GetCreationTimeUtc(path).Ticks)));
    }

    static Incident InspectIncident(string file)
    {
        var m=IncidentName.Match(Path.GetFileName(file));
        if(!m.Success) throw new IOException(T("现场名称无效"));
        NoLink(file);
        using var input=FileAccessBoundary.OpenReadShared(file);
        CheckSingle(input);
        if(input.Length>256L*1024*1024) throw new IOException(T("现场包过大，请手动检查"));
        var identity=FileIdentity(input);
        input.Position=0;
        using var zip=new ZipArchive(input,ZipArchiveMode.Read);
        var entry=zip.GetEntry("SESSION.txt")??throw new IOException(T("缺少现场摘要"));
        if(entry.Length>65536) throw new IOException(T("摘要过大"));
        using var reader=new StreamReader(entry.Open());
        char[] buffer=new char[65537];
        string summary=new(buffer,0,reader.ReadBlock(buffer));
        if(summary.Length>65536 || !summary.StartsWith(m.Groups[1].Value+"\n",StringComparison.Ordinal))
            throw new IOException(T("现场局次不符"));
        DateTime created=File.GetCreationTimeUtc(file);
        bool registered=false, migrated=false;
        if(LayoutItem(file+".seal",false)) {
            try {
                using var doc=ReadLayoutRecord(file+".seal");
                var seal=doc.RootElement.Deserialize<Seal>();
                if(seal!=null && Names.Equals(seal.Hash, identity.Hash)) {
                    registered=true;
                    migrated=seal.Id!=identity.Id || seal.Created!=created.Ticks;
                    if(seal.Created>0 && seal.Created<=DateTime.MaxValue.Ticks)
                        created=new DateTime(seal.Created,DateTimeKind.Utc);
                }
            } catch(Exception e) when (e is IOException or JsonException or UnauthorizedAccessException) {
                registered=false;
            }
        }
        return new(file,identity.Id,identity.Hash,created,summary,registered,migrated);
    }

    internal static (Incident[] Items,int Skipped) Incidents(string bin, ConfigCopy? copy = null)
    {
        string dir=Path.Combine(bin,ResolveLayout(bin, copy).Diagnostics);
        if (!LayoutItem(dir, true)) return ([], 0);
        NoLink(dir);
        var list=new List<Incident>();
        int skipped=0;
        foreach(string path in Directory.EnumerateFiles(dir,"incident-*.zip")) {
            try { list.Add(InspectIncident(path)); }
            catch(Exception) {skipped++;}
        }
        return (list.OrderByDescending(i=>i.Created).ToArray(),skipped);
    }

    internal static string ManageIncident(string bin,Incident item,bool release, ConfigCopy? copy = null)
    {
        var l=ResolveLayout(bin, copy);
        string dir=Path.Combine(bin,l.Diagnostics);
        if(!Names.Equals(dir,Path.GetDirectoryName(item.Path)) || !IncidentName.IsMatch(Path.GetFileName(item.Path)))
            throw new IOException(T("登记目录已变化"));
        using var lease=release ? new SaveStore(bin, copy).Enter() : null;
        if (release && copy == null) RequireFreeIncident(bin,item);
        var pins=new List<SafeFileHandle>();
        try {
            var target = new DirectoryInfo(dir);
            for(var d=target;d!=null;d=d.Parent)
                pins.Add(OpenPinnedDirectory(d, IsManagedStrictDir(d, target, bin)));
            using var handle=CreateFileW(item.Path,release?0x80010000u:0x80000000u,0,IntPtr.Zero,3,0x00200000,IntPtr.Zero);
            if(handle.IsInvalid) {
                int err = Marshal.GetLastWin32Error();
                throw new IOException(T("现场正被占用或已移动 · ") + FileAccessBoundary.FormatWin32AccessFailure(T("独占现场包"), item.Path, err));
            }
            using var input=new FileStream(handle,FileAccess.Read);
            if(!Names.Equals(FileIdentity(input).Hash, item.Hash)) throw new IOException(T("现场内容已变化，请刷新"));
            if(release) {
                if(!SetFileInformationByHandle(handle,4,[1],1)) throw new IOException(T("无法释放现场"));
                try {
                    string sealPath = item.Path + ".seal";
                    if (LayoutItem(sealPath, false)) { NoLink(sealPath); File.Delete(sealPath); }
                } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
                return item.Registered
                    ? T("已释放现场，保留退出报告和导出的反馈包。")
                    : T("已按内容核对并释放未登记/密封失效的现场，保留退出报告和导出的反馈包。");
            }
            string dest=Path.Combine(bin,l.Feedback);
            if (!LayoutItem(dest,true)) Directory.CreateDirectory(dest);
            NoLink(dest);
            string path=Path.Combine(dest,Path.GetFileNameWithoutExtension(item.Path)+"-"+Guid.NewGuid().ToString("N")[..8]+".zip");
            input.Position=0;
            using var output=File.Open(path,FileMode.CreateNew,FileAccess.ReadWrite,FileShare.None);
            input.CopyTo(output);
            output.Flush(true);
            output.Position=0;
            if(FileIdentity(output).Hash!=item.Hash) throw new IOException(T("导出回读不符"));
            return path;
        } finally {foreach(var pin in pins) pin.Dispose();}
    }

    internal static bool Expired(Incident item,int days,DateTime now) =>
        item.Registered && days is >0 and <=3650 && item.Created<=now.AddDays(-days);

    static string ExpireIncidents(string bin,int days)
    {
        if(days<=0 || days>3650) return "";
        // A log event alone cannot authorize deletion. Require a single, matching saved value.
        var layout=ResolveLayout(bin);
        if(layout.Status!="启用" || ReadOverride(bin)) return "";
        string path=Path.Combine(bin,layout.Config,"240Hz.ini");
        if(!LayoutItem(path,false)) return "";
        using var pin=FileAccessBoundary.OpenPinnedForCommit(path);
        CheckSingle(pin);
        var schema=Catalog.Load().Files["240Hz"];
        var ini=new IniSnapshot(path,schema);
        var key=schema.Fields["IncidentDays"];
        if(ini.Error!=null || !ini.Entries.TryGetValue(key.Key,out var entries) || entries.Count!=1 ||
           entries[0].Parse(key,false)!=days || entries[0].Parse(key,true)!=days)
            return T("现场期限与已保存设置不一致，已保留。");
        var (items,skipped)=Incidents(bin);
        int count=0;
        foreach(var item in items.Where(i=>Expired(i,days,DateTime.UtcNow))) {
            try {ManageIncident(bin,item,true);count++;}
            catch {skipped++;}
        }
        return count+skipped==0?"":T("到期现场已释放 {0} 份，未能核实或释放 {1} 份。", count, skipped);
    }
}
