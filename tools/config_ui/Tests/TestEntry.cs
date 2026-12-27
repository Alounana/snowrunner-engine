using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Windows;
using Microsoft.Testing.Platform.Builder;

static class TestEntry
{
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern int MessageBoxW(IntPtr hWnd, string text, string caption, uint type);

    static readonly string[] LegacyFlags =
    [
        "--module-sources", "--layout-unit", "--program-test", "--layout-test",
        "--contract-test", "--config-fixture", "--release-test", "--loader-test",
        "--trial-test", "--settings-test", "--era-test", "--entry-test", "--power-coexist-test",
        "--editor-test", "--list-coverage", "--simulate-dialog-hang",
        "--simulate-native-dialog", "--simulate-timeout"
    ];

    [STAThread]
    static int Main(string[] args)
    {
        if (args.Length > 0 && LegacyFlags.Contains(args[0], StringComparer.Ordinal))
            return RunLegacyCommand(args);

        return RunMtpAsync(args).GetAwaiter().GetResult();
    }

    static async Task<int> RunMtpAsync(string[] args)
    {
        var builder = await TestApplication.CreateBuilderAsync(args);
        SRConfig.Tests.SelfRegisteredExtensions.AddSelfRegisteredExtensions(builder, args);
        using var app = await builder.BuildAsync();
        return await app.RunAsync();
    }

    static int RunLegacyCommand(string[] args)
    {
        if (args is ["--list-coverage"])
        {
            var matrix = new
            {
                Editor = new
                {
                    MstestCategory = "Editor",
                    LegacyFlag = "--editor-test",
                    Covers = new[] { "RuleTests", "Shortcuts/QuickOptions", "Whole-file INI read/unknown-engine read-only", "SaveTests & backup rotation" },
                    DoesNotCover = new[] { "Full ERA multi-page rendering & batching", "Browse back/forward history", "Diagnostics export UI", "Rescue modal & follow-up UI" }
                },
                FullEra = new
                {
                    MstestCategory = "Era",
                    LegacyFlag = "--era-test <png>",
                    Covers = new[] { "Simple & Detailed ERA views", "Batch rendering & layout measurements", "Browse navigation & search/filter/collapse/undo", "Diagnostics export & Rescue modal UI", "Install entry options (--entry-test)" },
                    DoesNotCover = new[] { "C parser differential table (run test_config_ui.py)", "Single-file extraction roundtrip (run test_config_roundtrip.py)", "Real Steam host loading (manual playtest)" }
                },
                Core = new
                {
                    MstestCategory = "Core",
                    LegacyFlag = "--contract-test / --program-test / --layout-unit / --module-sources / --settings-test",
                    Covers = new[] { ".srcfg engine contract", "Program update/repair/rollback transactions", "Plugin layout & module inventory" }
                },
                Guard = new
                {
                    MstestCategory = "Guard",
                    LegacyFlag = "--simulate-dialog-hang / --simulate-native-dialog / --simulate-timeout",
                    Covers = new[] { "ISystemDialogService fail-fast", "Win32 WH_CBT native modal dialog auto-close", "Bounded timeout watchdog + evidence JSON" }
                }
            };
            Console.WriteLine(JsonSerializer.Serialize(matrix, new JsonSerializerOptions { WriteIndented = true }));
            return 0;
        }
        if (args is ["--simulate-dialog-hang"])
        {
            try
            {
                UnattendedGuard.RunWpf("cli_simulate_dialog_hang", TimeSpan.FromSeconds(10), window =>
                {
                    TestStepRecorder.Step("cli_trigger_pick_folder");
                    _ = SystemDialogs.Current.PickFolder(window, "CLI Simulated Dialog");
                }, hardExitOnTimeout: true);
                return 0;
            }
            catch (Exception e) { Console.Error.WriteLine(e.Message); return 1; }
        }
        if (args is ["--simulate-native-dialog"])
        {
            try
            {
                UnattendedGuard.RunWpf("cli_simulate_native_dialog", TimeSpan.FromSeconds(10), window =>
                {
                    TestStepRecorder.Step("cli_trigger_native_messagebox");
                    MessageBoxW(IntPtr.Zero, "CLI Rogue Win32 Dialog", "RogueCLI", 0);
                }, hardExitOnTimeout: true);
                return 0;
            }
            catch (Exception e) { Console.Error.WriteLine(e.Message); return 1; }
        }
        if (args is ["--simulate-timeout"])
        {
            try
            {
                UnattendedGuard.RunWpf("cli_simulate_timeout", TimeSpan.FromMilliseconds(2000), window =>
                {
                    TestStepRecorder.Step("cli_infinite_dispatcher_wait");
                    var blocked = new System.Windows.Threading.DispatcherFrame();
                    System.Windows.Threading.Dispatcher.PushFrame(blocked);
                }, hardExitOnTimeout: true);
                return 0;
            }
            catch (TimeoutException e) { Console.Error.WriteLine(e.Message); return 124; }
        }
        if (args is ["--module-sources"])
        {
            try { PluginInventoryTests.CheckModuleSources(); Console.WriteLine("PASS module sources"); return 0; }
            catch (Exception e) { Console.Error.WriteLine(e); return 1; }
        }
        if (args is ["--layout-unit"])
        {
            try
            {
                var tests = Directory.CreateTempSubdirectory("SR-layout-");
                PluginLayoutTests.Run(tests.FullName);
                tests.Delete(true);
                return 0;
            }
            catch (Exception e) { Console.Error.WriteLine(e); return 1; }
        }
        if (args is ["--program-test"])
        {
            try { PluginTools.ProgramTests(); Console.WriteLine("PASS program transactions"); return 0; }
            catch (Exception e) { Console.Error.WriteLine(e); return 1; }
        }
        if (args is ["--layout-test", var root, var home, var image])
        {
            try
            {
                var layout = PluginTools.ResolveConfig(root);
                if (layout.State != "Current" || Path.Combine(root, layout.Paths!.Data) != home ||
                    Path.Combine(root, layout.EnginePath) != image) return 2;
                return 0;
            }
            catch (IOException) { return 1; }
        }
        if (args is ["--contract-test", var path])
        {
            try { ContractTests.Run(path); return 0; }
            catch (Exception e) { Console.Error.WriteLine(e); return 1; }
        }
#if DEBUG
        if (args is ["--config-fixture", var empty, var engine])
        {
            PluginTools.ConfigFixture(empty, engine);
            return 0;
        }
        if (args is ["--release-test", var fixture, var pkg])
        {
            try
            {
                InstallLifecycleTests.Run(fixture, fixture, pkg).GetAwaiter().GetResult();
                File.WriteAllText(Path.Combine(fixture, "result.txt"), "PASS");
                return 0;
            }
            catch (Exception e)
            {
                File.WriteAllText(Path.Combine(fixture, "result.txt"), e.ToString());
                return 1;
            }
        }
        if (args is ["--loader-test", var archive])
        {
            LoaderChainTests.Run(archive);
            return 0;
        }
        if (args is ["--trial-test", var trialOutput, ..])
        {
            try
            {
                LoadTrialTests.Run(trialOutput, args.Length == 3 ? args[2] : null);
                PluginLayoutTests.Run(Directory.CreateDirectory(Path.Combine(trialOutput, Guid.NewGuid().ToString("N"))).FullName);
                File.WriteAllText(Path.Combine(trialOutput, "result.txt"), "PASS");
                return 0;
            }
            catch (Exception error)
            {
                File.WriteAllText(Path.Combine(trialOutput, "result.txt"), error.ToString());
                return 1;
            }
        }
        if (args is ["--settings-test", var output])
        {
            SettingsTests.Run(output).GetAwaiter().GetResult();
            return 0;
        }
#endif
        if (args is ["--era-test", _] or ["--entry-test", _] or ["--entry-test", _, _, _, _] or ["--power-coexist-test", _, _, _])
        {
            string eraPng = args[1];
            try
            {
                UnattendedGuard.RunWpfAsync(args[0], TimeSpan.FromSeconds(105), async era =>
                {
                    if (args[0] == "--entry-test")
                    {
                        TestStepRecorder.Step("test_entry_options");
                        era.TestEntryOptions(eraPng);
                        if (args.Length == 5)
                        {
                            TestStepRecorder.Step("check_manual_preview");
                            await era.CheckManualPreview(args[2], args[3], args[4]);
                        }
                    }
                    else if (args[0] == "--power-coexist-test")
                    {
                        TestStepRecorder.Step("check_power_coexist_dialog");
                        await era.CheckPowerCoexistDialog(args[2], args[3], eraPng);
                    }
                    else
                    {
                        TestStepRecorder.Step("test_and_capture");
                        era.TestAndCapture(eraPng);
                    }
                }, hardExitOnTimeout: true);
                return 0;
            }
            catch (Exception error)
            {
                Console.Error.WriteLine(error);
                return error is TimeoutException ? 124 : 1;
            }
        }
        if (args is ["--editor-test"])
        {
            try
            {
                UnattendedGuard.RunWpf("--editor-test", TimeSpan.FromSeconds(80), window =>
                {
                    TestStepRecorder.Step("run_editor_tests");
                    window.RunEditorTests();
                }, hardExitOnTimeout: true);
                return 0;
            }
            catch (Exception error)
            {
                Console.Error.WriteLine(error);
                return error is TimeoutException ? 124 : 1;
            }
        }
        Console.Error.WriteLine("Unknown test command: " + string.Join(" ", args));
        return 2;
    }
}
