#if DEBUG
using System.IO;
using System.IO.Compression;
using System.Text.Json;

static class SettingsTests
{
    public static async Task Run(string output)
    {
        string root = Directory.CreateDirectory(Path.Combine(output, "试用 " + Guid.NewGuid().ToString("N"))).FullName;
        string bin = Directory.CreateDirectory(Path.Combine(root, "Game", "Sources", "Bin")).FullName;
        string pkg = Directory.CreateDirectory(Path.Combine(root, "发行包")).FullName;
        string At(string name) => Path.Combine(bin, name);
        void Check(bool test, string label)
        {
            if (!test) throw new InvalidOperationException(label);
        }
        PluginLayoutTests.Run(root);
        File.WriteAllText(At("SnowRunner.exe"), "MZ_MOCK");
        var steam = Directory.CreateDirectory(Path.Combine(root, "Steam", "steamapps"));
        string lib = Path.Combine(root, "独立库");
        Check(PluginTools.FindGames([root]).Length == 0, "no game");
        string detected = Directory.CreateDirectory(Path.Combine(lib, @"steamapps\common\SnowRunner\Sources\Bin")).FullName;
        File.WriteAllText(Path.Combine(detected, "SnowRunner.exe"), "mock");
        File.WriteAllText(Path.Combine(steam.FullName, "libraryfolders.vdf"), "\"path\" \"" + lib.Replace(@"\", @"\\") + "\"");
        Check(PluginTools.FindGames([steam.Parent!.FullName, lib]).SequenceEqual([detected]), "vdf dedup");
        Check(PluginTools.FindGames([steam.Parent.FullName, bin]).Length == 2, "multiple games");
        File.WriteAllLines(Path.Combine(root, "detected.txt"), PluginTools.FindGames());
        File.WriteAllText(At("steam_api64.dll"), "mock");
        PluginInventoryTests.Run(bin);
        await Task.CompletedTask;
    }
}
#endif
