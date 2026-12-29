using System.IO;

internal static partial class PluginTools
{
    // Only these four parents can own a data directory. Loader discovery is wider.
    internal static string? UpdateHome(string bin)
    {
        var homes = PluginFolders.Where(dir=>dir=="" || LayoutItem(Path.Combine(bin,dir),true))
            .Select(dir=>Path.Combine(dir,PluginLayout.Home)).Where(dir=>LayoutItem(Path.Combine(bin,dir),true)).ToArray();
        if (homes.Length>1) throw new IOException(T("数据目录重复，请保留原件并核对 ") + string.Join("、",homes));
        return homes.SingleOrDefault();
    }

    internal static string? UpdateHomeWithWarning(string bin, out string? warning)
    {
        warning = null;
        var homes = PluginFolders.Where(dir => dir == "" || LayoutItem(Path.Combine(bin, dir), true))
            .Select(dir => Path.Combine(dir, PluginLayout.Home))
            .Where(dir => LayoutItem(Path.Combine(bin, dir), true))
            .ToArray();
        if (homes.Length <= 1) return homes.SingleOrDefault();
        warning = T("检测到多个插件数据目录：") + string.Join("、", homes) + T("，已优先按含活动引擎或配置的目录继续，请核对清理多余旧目录。");
        return homes.FirstOrDefault(h => File.Exists(Path.Combine(bin, h, EngineName)) || File.Exists(Path.Combine(bin, h, "SR_Engine.dll")))
            ?? homes.FirstOrDefault(h => Directory.Exists(Path.Combine(bin, h, "Config")))
            ?? homes[0];
    }

    static string DefaultHome(string parent) =>
        PluginFolders.Contains(parent,Names) ? Path.Combine(parent,PluginLayout.Home) : PluginLayout.Home;

    static IOException ManualHost(string path) => new IOException(
        T("请手动管理宿主位置 {0}。退出游戏，备份到游戏外，停用时移出引擎，恢复或更新时只放回一份正式引擎。", path) +
        T("保留原 SR_Plugin 和第三方宿主。若事务中断，请先移出额外副本，再重新预演恢复。"));

    // Only original slots have a reversible program transaction. Configuration follows ResolveLayout.
    static void CheckProgramLocation(string home,IEnumerable<PluginFile> files,string? expected=null)
    {
        string parent=Path.GetDirectoryName(home) ?? "";
        foreach (var file in files.Where(f=>f.IsEngine)) {
            string dir=Path.GetDirectoryName(file.PathName) ?? "";
            if ((!Names.Equals(dir,parent) && !Names.Equals(dir,home)) ||
                !(Names.Equals(Path.GetFileName(file.PathName),EngineName) ||
                  parent!="" && Names.Equals(Path.GetFileName(file.PathName),"SR_Engine.dll")) ||
                expected!=null && !Names.Equals(expected,file.PathName))
                throw ManualHost(file.PathName);
        }
    }

    static readonly HashSet<string> ReservedRoles = new(StringComparer.OrdinalIgnoreCase) {
        "bak","backup","backups",".cache","log","temp","tmp","withdraw",T("撤回"),"_backups","cache","logs",
        "SR_Logs","rescue","recovery","stage","staging","pending","withdrawn","removed","disabled",
        "rollback",T("备份"),T("缓存"),T("日志"),T("救援"),T("暂存"),T("已撤回"),PluginLayout.Home
    };

    static bool Staged(string name) => Path.GetExtension(name).ToLowerInvariant() is ".pending" or ".tmp" or ".new" or ".part";
    static bool Temporary(string name) => name.StartsWith(".sr-new-",StringComparison.OrdinalIgnoreCase);

    static void VerifyHostRoute(string bin,string engine,string home)
    {
        string parent=Path.GetDirectoryName(engine) ?? "";
        if (Path.Combine(bin,engine).Length>=260) throw new IOException(T("引擎路径过长，请缩短目录 ")+engine);
        if (Names.Equals(parent,home) || PluginFolders.Contains(parent,Names)) return;
        string child=Path.GetFileName(parent);
        bool update=Names.Equals(parent.Split('\\')[0],"update");
        if (ReservedRoles.Contains(child) || Temporary(child) || update && Staged(child))
            throw new IOException(T("备份、暂存或保留位置不能启用，请核对宿主正式目录 ")+engine);
        if (!update) return;
        foreach (string folder in new[]{"update",parent}.Distinct(Names))
            foreach (string path in Directory.EnumerateFileSystemEntries(Path.Combine(bin,folder))) {
                string name=Path.GetFileName(path);
                if (Temporary(name) || name.ToLowerInvariant() is "update.pending" or "install.pending" or "removal.pending" ||
                    name.StartsWith("SR_Engine.",StringComparison.OrdinalIgnoreCase) && Staged(name))
                    throw new IOException(T("更新未完成，请核对 {0} 和 {1}", path, engine));
            }
    }

    // Never adopt an adjacent home. Look for evidence even if its engine has moved away.
    static void CheckAdjacent(string dir,bool root=true)
    {
        if (!LayoutItem(dir,true)) return;
        foreach (string path in Directory.EnumerateFileSystemEntries(dir)) {
            string name=Path.GetFileName(path).ToLowerInvariant();
            if (name.EndsWith(".pending",StringComparison.Ordinal) ||
                name is "sr_engine.asi" or "sr_engine.dll" or "240hz.ini" or "sr_tweaks.ini" or "sr_coop.ini"
                    or "sr_engine.disabled" or "sr_defaults.v2" or "sr_switch.v2" or "removed.json" or "layout.json" or "installed.json")
                throw new IOException(T("非标准数据位置疑似有个人配置或运行记录，请保留并核对 ")+path);
            if (root && name is "config" or "runtime") CheckAdjacent(path,false);
        }
    }

    static HashSet<string> LoaderFolders(string bin,string data,bool preview)
    {
        var roots=new HashSet<string>(PluginFolders,Names) { "update","modloader",data };
        if (LayoutItem(Path.Combine(bin,"OptiScaler"),true)) roots.Add(@"OptiScaler\plugins");
        foreach (string parent in new[]{"plugins","scripts","update"}) {
            string dir=Path.Combine(bin,parent);
            if (!LayoutItem(dir,true)) continue;
            foreach (string sub in Directory.EnumerateDirectories(dir)) {
                if (sub[^1] is '.' or ' ') continue;
                if (preview && File.GetAttributes(sub).HasFlag(FileAttributes.ReparsePoint)) continue;
                roots.Add(Path.GetRelativePath(bin,sub));
            }
        }
        if (!preview)
        {
            foreach (string folder in roots) {
                string dir=Path.Combine(bin,folder);
                if (!LayoutItem(dir,true) || PluginFolders.Contains(folder,Names) || Names.Equals(folder,data)) continue;
                string name=Path.GetFileName(folder);
                if (!ReservedRoles.Contains(name) && !Temporary(name) &&
                    !(Names.Equals(Path.GetDirectoryName(folder),"update") && Staged(name)))
                    CheckAdjacent(Path.Combine(dir,PluginLayout.Home));
            }
        }
        return roots;
    }
}
