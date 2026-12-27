using System.IO;
static class ConfigLayoutTests
{
    public static void Run(string bin,PluginLayout paths)
    {
        RescueTests.CheckMovedEngine(Path.Combine(bin, paths.Engine!));
        var layout = PluginTools.ResolveConfig(bin);
        foreach (string name in layout.Ini.Keys)
            if (layout.Target(name)!=Path.Combine(bin,paths.Config,name)) throw new IOException(name);
        var draft = new Draft(bin);
        if (draft.Version?.ReadOnly != false) throw new IOException("read-only draft");
        var store = new SaveStore(bin);
        const string key = "240Hz.ini";
        string file = layout.Target(key);
        byte[] original = File.ReadAllBytes(file);
        byte[] after = [..original,.."\r\n; fixture\r\n"u8];
        var plan = new SavePlan(bin,layout.Hash!,[new(key,original,after,Relative:layout.Ini[key].Relative)],layout.EnginePath);
        var backup = store.Commit(plan)!;
        if (!File.ReadAllBytes(file).SequenceEqual(after)) throw new IOException("save");
        store.Commit(store.Preview(backup,false));
        if (!File.ReadAllBytes(file).SequenceEqual(original)) throw new IOException("restore");
        PluginTools.PreserveScene(bin,PluginTools.InspectRescue(bin).Token);
        PluginTools.ChangeOverride(bin,false,layout);
        try { store.Commit(plan); throw new InvalidOperationException("default override"); }
        catch(IOException) { }

        if (!PluginTools.ReadOverride(bin)) throw new IOException("marker");
        PluginTools.ChangeOverride(bin,true,layout);
        string export = Directory.CreateTempSubdirectory("SRExport-").FullName;
        string pending = Path.Combine(bin, paths.Runtime, "update.pending");
        string duplicate = Path.Combine(bin, "duplicate.asi");
        string link = Path.Combine(bin, paths.Config, "SR_Coop.ini");
        string safe = link + ".saved";
        try {
            File.WriteAllText(pending, "incomplete");
            File.Copy(Path.Combine(bin, layout.EnginePath), duplicate);
            File.Move(link, safe);
            File.WriteAllBytes(file, [0xff, 0, 0x41]);
            string output = PluginTools.ExportIni(bin, export).Split('\n')[0];
            if (!File.ReadAllBytes(file).SequenceEqual(File.ReadAllBytes(Path.Combine(output,key))) ||
                File.Exists(Path.Combine(output,"SR_Coop.ini")) || !File.Exists(pending)) throw new IOException("pending export");
            try { PluginTools.ExportIni(bin); throw new InvalidOperationException("pending backup"); }
            catch (IOException) { }
        } finally {
            File.Delete(pending);
            File.Delete(duplicate);
            if (File.Exists(safe)) File.Move(safe, link);
            File.WriteAllBytes(file, original);
            Directory.Delete(export,true);
        }
        PluginTools.ExportIni(bin);
        if (PluginTools.ListBackups(bin).Length==0) throw new IOException("backup");
    }
}
