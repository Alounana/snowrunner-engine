using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Text;
using System.Text.Json;

internal static partial class PluginTools
{
    internal sealed record InstallChoice(string Entry = "Auto", string Folder = "")
    {
        internal bool ManualProxy => Entry is "hid" or "iphlpapi" or "version" or "dinput8" or "AutoCoexist";
        // A proposed first install only. Never infer an existing data root from this choice.
        internal string Data => Entry=="Universal" ? @"plugins\SR_Plugin" :
            PluginFolders.Contains(Folder,Names) ? DefaultHome(Folder) : throw ManualHost(Folder);
        internal string Engine => Path.Combine(Entry.StartsWith("Hosted", StringComparison.Ordinal) ? Folder : Data,
            Entry is "NestedDll" or "HostedDll" ? "SR_Engine.dll" : EngineName);
    }
    internal sealed record InstallPlan(string Folder, string Package, string Build, string Manifest, string Preview,
        InstallChoice Choice, string Snapshot);

    internal sealed class InstallConflict(string message) : IOException(message);

    internal static void CheckExistingPlugins(string folder, string? additional = null, bool clean = false)
    {
        string bin = Bin(folder);

        var home=UpdateHome(bin);
        var files = ScanPlugins(bin, additional, dedicated:true, data:home ?? PluginLayout.Home);
        if (clean && home!=null) throw new InstallConflict("已有数据目录，请在 SRConfig 核对安装与恢复 "+home);
        var conflicts = files.Where(m => m.BlockReason != null || m.IsEngine)
            .Select(m => $"{m.BlockReason ?? "现有配套引擎"} · {Path.Combine(bin, m.PathName)}").ToArray();
        if (conflicts.Length == 0) return;
        throw new InstallConflict("已暂停安装，未改动下列文件。\n\n" + string.Join("\n", conflicts) +
            "\n\n请核对来源和现有加载方式。保留正在使用的托管引擎和第三方插件。" +
            "仅在确认文件已废弃后，备份并手动移出加载目录。");
    }

    static void CheckInstallPaths(string bin, string package, InstallChoice? choice)
    {
        if (choice!=null) _=choice.Data;
        CheckExistingPlugins(bin, choice?.Folder, true);
        NoLink(package);
        NoLink(Path.Combine(package, "defaults"));
        NoLink(Path.Combine(package, "candidates"));
        foreach (string path in new[] { "_backups", @"_backups\last_deploy.json", "plugins", "scripts", "mods",
            "240Hz.ini", "SR_Tweaks.ini", "SR_Coop.ini" }.Concat(Managed)
            .Concat(Legacy).Concat(Legacy.Select(n => Path.Combine("plugins", n)))
            .Concat(Legacy.Select(n => Path.Combine("scripts", n))))
        {
            string target = Path.Combine(bin, path);
            if (Path.Exists(target)) NoLink(target);
        }
    }

    // The package cannot use a conflict fingerprint as proof of ownership.
    internal static Catalog RequireCurrentPackage(JsonElement manifest)
    {
        var catalog = Catalog.Load();
        var payload = manifest.GetProperty("files").EnumerateArray().ToDictionary(
            row => row.GetProperty("arc_path").GetString()!, row => row.GetProperty("sha256").GetString(), Names);
        bool Matches(string key, Dictionary<string, string> expected)
        {
            var rows = manifest.GetProperty(key).EnumerateObject().ToDictionary(p => p.Name, p => p.Value.GetString(), Names);
            return rows.Count == expected.Count && expected.All(p => rows.GetValueOrDefault(p.Key) == p.Value);
        }
        if (manifest.GetProperty("build_id").GetString() != catalog.Current.Build ||
            !Names.Equals(payload.GetValueOrDefault(EngineName), catalog.Current.Sha256) ||
            !Names.Equals(payload.GetValueOrDefault(Proxy), catalog.ProxyHash) ||
            catalog.Alternatives.Any(p => !Names.Equals(payload.GetValueOrDefault(p.Key),p.Value)) ||
            !Matches("standalone_hashes", catalog.Standalone) || !Matches("blocked_binaries", catalog.Blocked))
            throw new IOException("发行包与当前引擎、入口或冲突指纹不匹配，请保留原件。");
        return catalog;
    }

    static string HomeForEngine(string bin)
    {
        var engines=ScanPlugins(bin,dedicated:true).Where(i=>i.IsEngine).ToArray();
        if (engines.Length>1) throw new IOException("请先核对多个引擎 "+string.Join("、",engines.Select(i=>i.PathName)));
        return DefaultHome(Path.GetDirectoryName(engines.SingleOrDefault()?.PathName ?? "") ?? "");
    }

    internal static string ProgramAction(string bin,bool repair)
    {
        var home=UpdateHome(bin);
        if (home!=null && LayoutItem(Path.Combine(bin,home,"Runtime"),true) && LayoutItem(JournalPath(bin,home),false))
            return "RecoverUpdate";
        if (repair) return "RepairPrograms";
        if (home!=null && !LoadTrial.Pending(bin)) return "Update";
        if (home==null && (LayoutItem(Path.Combine(bin,"SR_Hosted.v2"),false) ||
            ScanPlugins(bin,dedicated:true).Any(i=>i.IsEngine)))
            return "Update";
        return "Install";
    }

    internal static async Task<InstallPlan> PreviewInstall(string folder, string package, InstallChoice? choice = null)
    {
        var bin = Bin(folder);
        package = Path.GetFullPath(package);
        if (Names.Equals(Path.TrimEndingDirectorySeparator(package), Path.TrimEndingDirectorySeparator(bin)))
            throw new IOException("请将发行包解压到游戏目录外。");
        CheckInstallPaths(bin, package, choice);
        string manifest = Path.Combine(package, "RELEASE_MANIFEST.json");
        NoLink(manifest);
        string hash = Digest(manifest);
        using var manifestStream = OpenReadShared(manifest);
        using var doc = JsonDocument.Parse(manifestStream);
        string build = RequireCurrentPackage(doc.RootElement).Current.Build;
        choice ??= new();
        if (!choice.ManualProxy && LayoutItem(Path.Combine(bin, PowerProxy), false) &&
            PowerOnly(InstallInventory(bin, PluginLayout.Home))) {
            string[] freeSlots = FreeCoexistProxies(bin);
            string hint = freeSlots.Length > 0
                ? $" 可改用空闲自有入口独立共存：{string.Join(" / ", freeSlots)}（推荐 {freeSlots[0]}）。"
                : "";
            throw new IOException(PowerWarning + hint);
        }
        if (choice.Entry is "HostedDll" or "HostedAsi") ValidateHost(bin, choice.Folder);
        var execution = await RunToolStructured(bin, package, true, null, choice).ConfigureAwait(false);
        string? snapshot = ExternalToolProtocol.IsHex64(execution.Envelope?.Snapshot)
            ? execution.Envelope!.Snapshot
            : ExtractLegacySnapshot(execution.Output);
        if (!ExternalToolProtocol.IsHex64(snapshot)) throw new IOException("安装预演缺少校验信息。");
        return new(bin, package, build, hash, execution.Output, choice, snapshot!);
    }

    internal static async Task<string> Install(InstallPlan plan)
    {
        string bin = Bin(plan.Folder);
        GameClosed();
        CheckInstallPaths(bin, plan.Package, plan.Choice);
        if (Digest(Path.Combine(plan.Package, "RELEASE_MANIFEST.json")) != plan.Manifest)
            throw new IOException("发行清单已改变，请重新预演。");
        var execution = await RunToolStructured(bin, plan.Package, false, null, plan.Choice, plan.Snapshot).ConfigureAwait(false);
        return execution.Output;
    }

    internal static async Task<RescuePackagePreviewResult> PreviewRescuePackage(
        string bin,
        string output,
        Guid id,
        bool notes,
        bool logs,
        CancellationToken cancel = default)
    {
        var execution = await RunToolStructured(
            Bin(bin), null, false, output,
            rescueId: id.ToString("N"),
            withNotes: notes,
            withEvidence: logs,
            expectedRescue: null,
            cancel: cancel).ConfigureAwait(false);

        string? digest = ExternalToolProtocol.IsHex64(execution.Envelope?.Digest)
            ? execution.Envelope!.Digest.ToUpperInvariant()
            : ExtractTrailingHex64(execution.Output);
        if (!ExternalToolProtocol.IsHex64(digest))
            throw new IOException(execution.Output);

        string summary = StripTrailingDigestLine(execution.Output, digest!);
        return new RescuePackagePreviewResult(summary, digest!, execution.Output, execution.UsedStructuredProtocol);
    }

    internal static async Task<string> CreateRescuePackage(
        string bin,
        string output,
        Guid id,
        bool notes,
        bool logs,
        string stamp)
    {
        var execution = await RunToolStructured(
            Bin(bin), null, false, output,
            rescueId: id.ToString("N"),
            withNotes: notes,
            withEvidence: logs,
            expectedRescue: stamp,
            cancel: default).ConfigureAwait(false);
        return execution.Output;
    }

    internal static async Task<string> RescuePackage(string bin, string output, Guid id, bool notes, bool logs, string? stamp = null, CancellationToken cancel = default)
    {
        var execution = await RunToolStructured(
            Bin(bin), null, false, output,
            rescueId: id.ToString("N"),
            withNotes: notes,
            withEvidence: logs,
            expectedRescue: stamp,
            cancel: stamp == null ? cancel : default).ConfigureAwait(false);
        return execution.Output;
    }

    internal static async Task<CollectLogsResult> CollectStructured(string folder, string output, CancellationToken cancel = default)
    {
        string bin = Bin(folder);
        var dir = new DirectoryInfo(output);
        if (!dir.Exists) throw new DirectoryNotFoundException(output);
        // The embedded collector checks each directory before descent and skips unsafe
        // files individually so that safe siblings and the warnings survive in the ZIP.
        var execution = await RunToolStructured(bin, null, false, dir.FullName, cancel: cancel).ConfigureAwait(false);
        string text = execution.Partial && !execution.Output.StartsWith("部分内容未收集", StringComparison.Ordinal)
            ? "部分内容未收集，请核对警告。\n" + execution.Output
            : execution.Output;
        string? archive = string.IsNullOrWhiteSpace(execution.Envelope?.ArchivePath)
            ? null
            : execution.Envelope!.ArchivePath;
        string[] warnings = execution.Envelope?.Warnings ?? [];
        return new CollectLogsResult(text, execution.Partial, archive, warnings, execution.UsedStructuredProtocol);
    }

    internal static async Task<string> Collect(string folder, string output) =>
        (await CollectStructured(folder, output).ConfigureAwait(false)).Output;

    static async Task<string> InspectInstall(string ps, string script, string bin, string package, InstallChoice choice)
    {
        _ = ps;
        var parameters = new Dictionary<string, object?>
        {
            ["GameBin"] = bin,
            ["Entry"] = choice.Entry,
            ["HostFolder"] = choice.Folder,
            ["NonInteractive"] = true,
            ["DryRun"] = true
        };
        var extraEnv = new Dictionary<string, string?>
        {
            ["SR_INSTALL_BAT"] = Path.Combine(package, "安装升级_Install.bat")
        };
        var execution = await ExternalToolProtocol.RunPowerShellScriptAsync(script, parameters, extraEnv).ConfigureAwait(false);
        if (execution.ExitCode != 0) throw new IOException($"安装预演失败，请核对目录与发行包。\n{execution.Output}");
        return execution.Output;
    }

    static string? ExtractLegacySnapshot(string output)
    {
        const string prefix = "[SNAPSHOT] ";
        return output.Split('\n')
            .Select(line => line.TrimEnd('\r'))
            .SingleOrDefault(line => line.StartsWith(prefix, StringComparison.Ordinal))?[prefix.Length..].Trim();
    }

    static string? ExtractTrailingHex64(string output)
    {
        string last = output.Split('\n').LastOrDefault()?.Trim() ?? "";
        return ExternalToolProtocol.IsHex64(last) ? last.ToUpperInvariant() : null;
    }

    static string StripTrailingDigestLine(string output, string digest)
    {
        var lines = output.Replace("\r\n", "\n").Split('\n').ToList();
        while (lines.Count > 0 && string.IsNullOrWhiteSpace(lines[^1])) lines.RemoveAt(lines.Count - 1);
        if (lines.Count > 0 && string.Equals(lines[^1].Trim(), digest, StringComparison.OrdinalIgnoreCase))
            lines.RemoveAt(lines.Count - 1);
        return string.Join("\n", lines);
    }

    // Use only the PowerShell payload compiled into this executable via stdin pipeline
    // (no temporary .ps1 file staging on disk). The package supplies the manifest and
    // files verified by the release installer.
    static async Task<ExternalToolExecutionResult> RunToolStructured(
        string bin,
        string? package,
        bool preview,
        string? output,
        InstallChoice? choice = null,
        string? snapshot = null,
        string? rescueId = null,
        bool withNotes = false,
        bool withEvidence = false,
        string? expectedRescue = null,
        CancellationToken cancel = default)
    {
        bool install = package != null;
        string script = ExternalToolProtocol.ExtractEmbeddedPowerShell(install ? "install.bat" : "collect.bat");
        var parameters = new Dictionary<string, object?>
        {
            ["GameBin"] = bin,
            ["NonInteractive"] = true
        };
        var extraEnv = new Dictionary<string, string?>();

        if (install)
        {
            extraEnv["SR_INSTALL_BAT"] = Path.Combine(package!, "安装升级_Install.bat");
            parameters["Entry"] = choice!.Entry;
            if (choice.Folder.Length > 0)
            {
                if (!preview) ValidateHost(bin, choice.Folder);
                parameters["HostFolder"] = choice.Folder;
            }
            if (preview)
            {
                parameters["DryRun"] = true;
            }
            else
            {
                parameters["ExpectedPlan"] = snapshot ?? throw new IOException("请先预演。");
            }
        }
        else
        {
            parameters["OutDir"] = output!;
            parameters["IncludePrev"] = true;
            parameters["IncludeHistory"] = true;
            parameters["SignalWarnExit"] = true;
            if (!string.IsNullOrWhiteSpace(rescueId))
            {
                parameters["RescueId"] = rescueId;
                if (withNotes) parameters["WithNotes"] = true;
                if (withEvidence) parameters["WithEvidence"] = true;
                if (expectedRescue != null) parameters["ExpectedRescue"] = expectedRescue;
            }
        }

        var execution = await ExternalToolProtocol.RunPowerShellScriptAsync(
            script,
            parameters,
            extraEnv,
            cancel).ConfigureAwait(false);

        if (install)
        {
            if (execution.ExitCode != 0)
            {
                string prefix = preview ? "安装预演失败，请核对目录与发行包。" : $"发行工具退出码 {execution.ExitCode}";
                throw new IOException($"{prefix}\n{execution.Output}");
            }
            return execution;
        }

        if (execution.Partial && execution.ExitCode is 0 or 2)
            return execution;
        if (execution.ExitCode != 0)
            throw new IOException($"发行工具退出码 {execution.ExitCode}\n{execution.Output}");
        return execution;
    }
}
