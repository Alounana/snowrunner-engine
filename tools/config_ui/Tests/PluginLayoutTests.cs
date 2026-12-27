using System.IO;
static class PluginLayoutTests
{
    public static void Run(string parent)
    {
        string NewBin() {
            string bin = Directory.CreateDirectory(Path.Combine(parent, Guid.NewGuid().ToString("N"))).FullName;
            File.WriteAllText(Path.Combine(bin,"SnowRunner.exe"),"mock");
            return bin;
        }
        void Reject(string bin,string evidence) {
            try { PluginTools.ResolveLayout(bin); throw new InvalidOperationException("accepted "+evidence); }
            catch (IOException e) when (e.Message.Contains(evidence)) { }
        }
        foreach (string folder in new[]{@"plugins\中文 [BackupTruck] & 1",@"scripts\custom","modloader",
            @"OptiScaler\plugins","update",@"update\StageCoach"}) {
            string bin=NewBin();
            string image=Path.Combine(folder,"SR_Engine.dll");
            string host=Directory.CreateDirectory(Path.Combine(bin,folder)).FullName;
            File.WriteAllText(Path.Combine(bin,image),"candidate");
            void Manual(Action action) {
                try { action(); throw new InvalidOperationException("accepted "+image); }
                catch (IOException e) when (e.Message.Contains(folder)) { }
            }
            if (PluginTools.PrimaryMaintenance(bin)!="Update" || PluginTools.ProgramAction(bin,false)!="Update")
                throw new IOException("fresh install "+image);
            Manual(()=>PluginTools.CheckExistingPlugins(bin,clean:true));
            Manual(()=>_=new PluginTools.InstallChoice("HostedDll",folder).Data);
            Manual(()=>PluginTools.UpdatePrograms(bin,"","RepairPrograms"));
            Manual(()=>PluginTools.ToggleEngine(bin,false,null));
            Manual(()=>PluginTools.Manage(bin,false,false,null));
            if (Directory.Exists(Path.Combine(bin,"SR_Plugin"))) throw new IOException("created data on preview");
            using var locked=File.Create(Path.Combine(host,"unrelated.dll"));
            var paths=PluginTools.ResolveLayout(bin);
            if (paths.Data!="SR_Plugin" || paths.Engine!=image || Directory.Exists(Path.Combine(bin,paths.Data)) ||
                Directory.Exists(Path.Combine(host,"SR_Plugin"))) throw new IOException("preview "+image);
            string data=@"mods\SR_Plugin";
            string runtime=Directory.CreateDirectory(Path.Combine(bin,data,"Runtime")).FullName;
            var moved=PluginTools.ResolveConfig(bin);
            if (moved.Paths!.Data!=data || moved.Paths.Logs!=Path.Combine(data,"Logs") ||
                moved.Ini.Values.Any(i=>Path.GetDirectoryName(i.Relative)!=Path.Combine(data,"Config")) ||
                PluginTools.LocalGame(Path.Combine(bin,data))!.Single()!=bin) throw new IOException(image);
            string extra=Path.Combine(bin,"SR_Engine.asi");
            File.WriteAllText(extra,"copy");
            Reject(bin,image);
            File.Delete(extra);
            string adjacent=Directory.CreateDirectory(Path.Combine(host,"SR_Plugin","Config")).FullName;
            string ini=Path.Combine(adjacent,"240Hz.ini");
            File.WriteAllText(ini,"personal");
            Reject(bin,ini);
            File.Delete(ini);
            if (folder.StartsWith("update")) {
                string pending=Path.Combine(bin,"update","install.pending");
                File.WriteAllText(pending,"");
                Reject(bin,pending);
                File.Delete(pending);
            }
            string parked=Path.Combine(runtime,"SR_Engine.disabled");
            File.WriteAllText(parked,"parked");
            Reject(bin,image);
            File.Delete(Path.Combine(bin,image));
            if (PluginTools.ResolveConfig(bin).State!="Withdrawn") throw new IOException("parked "+folder);
        }
        foreach (string folder in new[]{@"scripts\Backups",@"update\Staging",@"update\work.tmp"}) {
            string bin=NewBin();
            string file=Path.Combine(Directory.CreateDirectory(Path.Combine(bin,folder)).FullName,"SR_Engine.asi");
            File.WriteAllText(file,"candidate");
            Reject(bin,folder);
        }
        if (new PluginTools.InstallChoice("Universal").Engine!=@"plugins\SR_Plugin\SR_Engine.asi" ||
            new PluginTools.InstallChoice("Auto").Engine!=@"SR_Plugin\SR_Engine.asi" ||
            new PluginTools.InstallChoice("HostedDll","mods").Engine!=@"mods\SR_Engine.dll" ||
            new PluginTools.InstallChoice("NestedAsi","scripts").Engine!=@"scripts\SR_Plugin\SR_Engine.asi")
            throw new IOException("install slots");
        // A root candidate is a supported location. Resolving it must not grant ownership or create a receipt.
        string root = NewBin();
        File.WriteAllText(Path.Combine(root,"SR_Engine.asi"),"{}");
        var layout = PluginTools.ResolveLayout(root);
        try { PluginTools.CheckExistingPlugins(root); throw new InvalidOperationException("accepted root for fresh install"); }
        catch (PluginTools.InstallConflict ex) when (ex.Message.Contains("SR_Engine.asi")) { }
        if (layout.Engine != "SR_Engine.asi" || Directory.Exists(Path.Combine(root,layout.Data)) ||
            File.ReadAllText(Path.Combine(root,"SR_Engine.asi")) != "{}")
            throw new InvalidOperationException("root host discovery changed the installation");
        foreach (string residue in new[]{ "240Hz.ini", @"_backups\last_deploy.json", @"SR_Plugin\Runtime\layout.json" }) {
            string bin = NewBin();
            string file = Path.Combine(bin,residue);
            Directory.CreateDirectory(Path.GetDirectoryName(file)!);
            File.WriteAllText(file,"{}");
            try { PluginTools.ResolveLayout(bin); throw new InvalidOperationException("accepted "+file); }
            catch(IOException) { }
            if(File.ReadAllText(file)!="{}") throw new InvalidOperationException("changed "+file);
        }
    }
}
