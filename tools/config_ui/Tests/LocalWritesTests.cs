using System.IO;

internal static partial class PluginTools
{
    static void CheckLocalWrites(string root)
    {
        static void Ensure(bool ok) { if (!ok) throw new Exception("local write isolation"); }
        static void Blocked(Action action)
        {
            try { action(); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { return; }
            throw new Exception("unexpected write");
        }
        string first = Path.Combine(root,"temp"), user = Path.Combine(root,"user");
        string pref = Path.Combine(user,"view.txt");
        SavePreference(pref,[1]);
        Action<Stream,byte[]>[] faults = [
            (_,_) => throw new UnauthorizedAccessException(),
            (_,_) => throw new IOException("busy", unchecked((int)0x80070020)),
            (s,b) => { s.WriteByte(b[0]); throw new IOException("full", unchecked((int)0x80070070)); },
            (s,b) => s.WriteByte(b[0])
        ];
        foreach (var fault in faults)
        {
            Blocked(() => SavePreference(pref,[2,3],fault));
            Ensure(File.ReadAllBytes(pref).SequenceEqual(new byte[]{1}));
            int attempts = 0;
            string file;
            using (var staged = StageScript("测试", () => first, () => user, (s,b) => {
                if (++attempts == 1) fault(s,b);
                else s.Write(b);
            }))
            {
                file = staged.Name;
                Ensure(attempts == 2 && Path.GetDirectoryName(file) == user && File.ReadAllText(file) == "测试");
            }
            File.Delete(file);
            Blocked(() => StageScript("test", () => first, () => user, fault).Dispose());
            Ensure(!Directory.EnumerateFiles(first).Any() && Directory.GetFiles(user).Single() == pref);
        }
        Blocked(() => StageScript("test", () => "", () => "relative").Dispose());
        using (File.Open(pref,FileMode.Open,FileAccess.Read,FileShare.None))
            Blocked(() => SavePreference(pref,[2]));
        File.SetAttributes(pref,FileAttributes.ReadOnly);
        try { Blocked(() => SavePreference(pref,[2])); }
        finally { File.SetAttributes(pref,FileAttributes.Normal); }
        Ensure(File.ReadAllBytes(pref).Single() == 1);
        SavePreference(pref,[3]);
        Ensure(File.ReadAllBytes(pref).Single() == 3);
    }
}
