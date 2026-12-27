#if DEBUG
using System.IO;
static class InstallLifecycleTests
{
    public static async Task Run(string root, string bin, string package)
    {
        var plan = await PluginTools.PreviewInstall(bin,package);
        await PluginTools.Install(plan);
        var paths = PluginTools.Writable(bin);
        ConfigLayoutTests.Run(bin,paths);
        FeedbackTests.Differences(bin,paths);
        FeedbackTests.Session(bin,paths);
        await PluginTools.Collect(bin,Path.Combine(bin,paths.Feedback));
        FeedbackTests.CheckArchive(bin,paths,true);
        File.WriteAllBytes(Path.Combine(bin,paths.Runtime,"launch-0000000000000002-0000002A.attempt"),[]);
        await PluginTools.Collect(bin,Path.Combine(bin,paths.Feedback));
        FeedbackTests.CheckArchive(bin,paths,false);
        string report = PluginTools.Manage(bin,false,false,null);
        if (!report.Contains("[WOULD-MOVE]")) throw new InvalidOperationException(report);
    }
}
#endif
