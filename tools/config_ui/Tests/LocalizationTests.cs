using System.IO;
using System.Text;
using System.Text.RegularExpressions;
using Microsoft.VisualStudio.TestTools.UnitTesting;

[TestClass]
[DoNotParallelize]
public sealed class LocalizationTests
{
    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("I18n")]
    [Timeout(30_000)]
    public void BilingualCatalogAndEnglishIniResourcesWork()
    {
        string prev = L10n.Preference;
        try
        {
            var cat = Catalog.Load();
            L10n.SetPreference(L10n.EnCode, persist: false);
            Assert.IsTrue(L10n.IsEnglish);
            Assert.AreEqual("en", L10n.EffectiveIniLanguage);

            // Every card and field must have a localized English display string
            foreach (var card in cat.Cards)
            {
                Assert.IsFalse(string.IsNullOrWhiteSpace(card.DisplayTitle), $"Empty English title for {card.Section}/{card.Key}");
                Assert.AreNotEqual(card.Title, card.DisplayTitle, $"Untranslated card title {card.Section}/{card.Key}");
            }
            foreach (var (sec, schema) in cat.Files)
            {
                foreach (var (k, f) in schema.Fields)
                {
                    Assert.IsFalse(string.IsNullOrWhiteSpace(f.DisplayEffect), $"Empty English effect for {sec}/{k}");
                    Assert.AreNotEqual(f.Effect, f.DisplayEffect, $"Untranslated effect for {sec}/{k}");
                }
            }

            // Embedded English default INIs parse cleanly and match schema defaults
            var asm = typeof(L10n).Assembly;
            foreach (var schema in cat.Files.Values)
            {
                byte[] enBytes = L10n.ReadDefaultIniBytes(asm, schema.Name, L10n.EnCode);
                string text = Encoding.UTF8.GetString(enBytes);
                Assert.IsTrue(text.Contains($"[{schema.Section}]"), $"Missing section header in English {schema.Name}");
                var snap = new IniSnapshot(enBytes, schema);
                Assert.AreEqual("Present", snap.State, $"English default INI {schema.Name} failed to parse: {snap.Error}");
                foreach (var (k, f) in schema.Fields)
                {
                    Assert.IsTrue(snap.Entries.TryGetValue(k, out var rows) && rows.Count == 1,
                        $"Missing or duplicate key {k} in English default {schema.Name}");
                    Assert.AreEqual(f.Default, rows[0].ParseRaw(f, true),
                        $"Default mismatch for {schema.Name}/{k} in English default INI");
                }
            }

            // Key UI strings translate cleanly
            Assert.AreNotEqual("全部配置", T("全部配置"));
            Assert.AreNotEqual("[设置终端]", T("[设置终端]"));
            Assert.AreEqual("On", TC("bool", "开"));
            Assert.AreEqual("Off", TC("bool", "关"));

            // Switching back to Chinese restores raw strings
            L10n.SetPreference(L10n.ZhCode, persist: false);
            Assert.IsTrue(L10n.IsChinese);
            Assert.AreEqual("全部配置", T("全部配置"));
            Assert.AreEqual("开", TC("bool", "开"));
        }
        finally
        {
            L10n.SetPreference(prev, persist: false);
        }
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("I18n")]
    [Timeout(30_000)]
    public void CommentLanguageRewritePreservesPlayerValuesAndCustomKeys()
    {
        string prev = L10n.Preference;
        var temp = Directory.CreateTempSubdirectory("SR-i18n-rewrite-");
        try
        {
            string copyRoot = Path.Combine(temp.FullName, "copy");
            Directory.CreateDirectory(copyRoot);
            string fakeEngine = Path.Combine(temp.FullName, "fake_engine.asi");
            File.WriteAllBytes(fakeEngine, Encoding.ASCII.GetBytes("FAKE_ENGINE_FOR_I18N_TEST"));
            string cfgDir = PluginTools.ConfigFixture(copyRoot, fakeEngine);
            File.Delete(Path.Combine(copyRoot, "SnowRunner.exe"));
            var asm = typeof(L10n).Assembly;

            // Start from Chinese default INIs and customize values + an out-of-range value + an unknown custom key
            var cat = Catalog.Load();
            foreach (var schema in cat.Files.Values)
            {
                byte[] zh = L10n.ReadDefaultIniBytes(asm, schema.Name, L10n.ZhCode);
                string txt = Encoding.UTF8.GetString(zh);
                if (schema.Name == "240Hz.ini")
                {
                    txt = txt.Replace("PhysicsHz=240", "PhysicsHz=180")
                             .Replace("DriveTorque=1.00", "DriveTorque=1.75")
                             + "\r\nMyCustomUserKey=42\r\n";
                }
                else if (schema.Name == "SR_Tweaks.ini")
                {
                    txt = Regex.Replace(txt, @"(?m)^DamageMultiplier=.*$", "DamageMultiplier=0");
                    txt = Regex.Replace(txt, @"(?m)^FuelMultiplier=.*$", "FuelMultiplier=0.25");
                }
                File.WriteAllBytes(Path.Combine(cfgDir, schema.Name), Encoding.UTF8.GetBytes(txt));
            }

            var copy = new ConfigCopy(copyRoot);
            var draft = copy.Read();

            // Rewrite Chinese INIs -> English comments
            var planEn = SavePlan.CreateCommentLanguageRewrite(draft, L10n.EnCode);
            Assert.AreEqual(3, planEn.Files.Length, "All 3 Chinese INIs should be rewritten to English comments");

            var hzAfter = Encoding.UTF8.GetString(planEn.Files.Single(f => f.Name == "240Hz.ini").After);
            Assert.IsTrue(hzAfter.Contains("PhysicsHz=180"), "PhysicsHz custom value must be preserved");
            Assert.IsTrue(hzAfter.Contains("DriveTorque=1.75"), "DriveTorque custom value must be preserved");
            Assert.IsTrue(hzAfter.Contains("MyCustomUserKey=42"), "Unknown custom key must be preserved");
            Assert.IsTrue(hzAfter.Contains("Variable-Rate Physics Module"), "English header comment must be present");

            // Commit via SaveStore and verify roundtrip back to Chinese comments preserves values too
            copy.Save(planEn);
            var draftEn = copy.Read();
            Assert.AreEqual(180m, draftEn.Values[("240Hz", "PhysicsHz")].Current);
            Assert.AreEqual(1.75m, draftEn.Values[("240Hz", "DriveTorque")].Current);
            Assert.AreEqual(0m, draftEn.Values[("SR_Tweaks", "DamageMultiplier")].Current);
            Assert.AreEqual(0.25m, draftEn.Values[("SR_Tweaks", "FuelMultiplier")].Current);

            // Idempotent when rewriting English -> English
            var noop = SavePlan.CreateCommentLanguageRewrite(draftEn, L10n.EnCode);
            Assert.AreEqual(0, noop.Files.Length, "Rewriting to the same language should produce 0 file changes");

            // Rewrite English -> Chinese comments preserves all values
            var planZh = SavePlan.CreateCommentLanguageRewrite(draftEn, L10n.ZhCode);
            Assert.AreEqual(3, planZh.Files.Length);
            copy.Save(planZh);
            var draftZh = copy.Read();
            Assert.AreEqual(180m, draftZh.Values[("240Hz", "PhysicsHz")].Current);
            Assert.AreEqual(1.75m, draftZh.Values[("240Hz", "DriveTorque")].Current);
            Assert.AreEqual(0m, draftZh.Values[("SR_Tweaks", "DamageMultiplier")].Current);
            Assert.AreEqual(0.25m, draftZh.Values[("SR_Tweaks", "FuelMultiplier")].Current);
        }
        finally
        {
            L10n.SetPreference(prev, persist: false);
            try { temp.Delete(true); } catch { }
        }
    }

    [TestMethod]
    [TestCategory("Era")]
    [TestCategory("I18n")]
    [Timeout(30_000)]
    public void EraWindowSwitchesToEnglishCleanlyWithoutCrash()
    {
        string prev = L10n.Preference;
        Exception? failure = null;
        var thread = new System.Threading.Thread(() =>
        {
            try
            {
                L10n.SetPreference(L10n.EnCode, persist: false);
                var win = new EraWindow(inTest: true);
                try
                {
                    win.Show();
                    win.UpdateLayout();
                    Assert.IsFalse(win.Title.Contains("配置终端"), $"Window title should be English, got: {win.Title}");

                    // Toggle back to Chinese live without restart
                    L10n.SetPreference(L10n.ZhCode, persist: false);
                    win.UpdateLayout();
                    Assert.IsTrue(win.Title.Contains("配置终端"), $"Window title should return to Chinese, got: {win.Title}");

                    // Toggle back to English live
                    L10n.SetPreference(L10n.EnCode, persist: false);
                    win.UpdateLayout();
                    Assert.IsFalse(win.Title.Contains("配置终端"), $"Window title should switch back to English, got: {win.Title}");
                }
                finally
                {
                    win.Close();
                    System.Windows.Threading.Dispatcher.CurrentDispatcher.InvokeShutdown();
                }
            }
            catch (Exception ex) { failure = ex; }
            finally { L10n.SetPreference(prev, persist: false); }
        });
        thread.SetApartmentState(System.Threading.ApartmentState.STA);
        thread.Start();
        Assert.IsTrue(thread.Join(25_000), "STA UI thread timed out");
        if (failure != null) throw new AssertFailedException("English EraWindow test failed: " + failure, failure);
    }
}
