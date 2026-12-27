using System.IO;
using System.Reflection;
using System.Text.Json;

internal static partial class PluginTools
{
    // Offline editor tests only. Never register an existing folder.
    internal static string ConfigFixture(string bin, string source, bool hosted = false)
    {
        if (Directory.EnumerateFileSystemEntries(bin).Any()) throw new IOException(bin);
        string engine = hosted ? @"scripts\SR_Engine.dll" : @"SR_Plugin\SR_Engine.asi";
        var layout = PluginLayout.Dedicated(engine, hosted ? "hosted" : "proxy",
            hosted ? @"scripts\SR_Plugin" : PluginLayout.Home);
        string At(string relative) => Path.Combine(bin, relative);
        foreach (var path in new[] { layout.Config, layout.Backups, layout.Runtime, layout.Logs,
                                     layout.Diagnostics, layout.Feedback })
            Directory.CreateDirectory(At(path));
        File.Copy(source, At(engine));
        File.WriteAllText(At("SnowRunner.exe"), "");
        if (hosted) File.WriteAllText(At("SR_Hosted.v2"), "");
        var identity = FileIdentity(At(engine));
        var catalog = Catalog.Load();
        var files = new List<object> {
            new { rel_dest = engine, owned = true, file_id = identity.Id, sha256 = identity.Hash }
        };
        foreach (var schema in catalog.Files.Values)
        {
            string resource = Path.GetFileNameWithoutExtension(schema.Name) + ".default.ini";
            using var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream(resource)!;
            files.Add(new { rel_dest = Path.Combine(layout.Config, schema.Name), owned = true,
                sha256 = Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(stream)) });
        }
        var json = JsonSerializer.Serialize(new {
            layout_version = 2, state = "complete", game_bin = bin, engine_path = engine,
            mode = layout.Mode, loader_origin = hosted ? "existing" : "own",
            proxy_entry = hosted ? "" : "winmm.dll", loader_version = "",
            engine_sha256 = identity.Hash, build_id = catalog.Current.Build, files
        });
        File.WriteAllText(At(layout.Receipt), json);
        File.WriteAllText(Path.Combine(At(layout.Runtime), "installed.json"), json);
        return At(layout.Config);
    }
}
