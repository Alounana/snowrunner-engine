using System;
using System.IO;
using Microsoft.VisualStudio.TestTools.UnitTesting;

[TestClass]
public sealed class ConflictHintsTests
{
    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [TestCategory("ConfigUI")]
    public void AuditConflictHintsCoverTheFourSelectedPlugins()
    {
        StringAssert.Contains(EraWindow.PossibleConflictNote("WaterPaddle")!, "TrackLab");
        StringAssert.Contains(EraWindow.PossibleConflictNote("WaterPaddle")!, "BZTM");
        StringAssert.Contains(EraWindow.PossibleConflictNote("RecoverKeepCargo")!, "CargoStrap");
        StringAssert.Contains(EraWindow.PossibleConflictNote("RecoverKeepCargo")!, "Overdue Maintenance");
        StringAssert.Contains(EraWindow.PossibleConflictNote("DamageMultiplier")!, "Overdue Maintenance");
        Assert.IsFalse(EraWindow.PossibleConflictNote("WaterPaddle")!.Contains("审计"));
        Assert.IsFalse(EraWindow.PossibleConflictNote("WaterPaddle")!.Contains("功能域"));
        Assert.IsNull(EraWindow.PossibleConflictNote("DefinitelyUnrelatedSetting"));
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [TestCategory("ConfigUI")]
    public void CatalogDescriptionsExcludeDeveloperAndAuditJargon()
    {
        string[] banned =
        [
            "审计卡", "审计", "功能域", "构建站点", "共用站点", "站点描述表", "站点",
            "真实父项", "非基线", "各自挂接", "要求挂接", "保证挂接", "悬挂挂接",
            "补丁路径", "输出指针", "组位", "另验", "组合复测", "R4.8", "`"
        ];
        var catalog = Catalog.Load();
        foreach (var (section, schema) in catalog.Files)
        {
            foreach (var (key, field) in schema.Fields)
            {
                Assert.IsFalse(string.IsNullOrWhiteSpace(field.Effect), $"{section}/{key} missing Effect");
                foreach (var text in new[] { field.Effect, field.Hint, field.SaveWarning, EraWindow.PossibleConflictNote(key), EraWindow.PossibleConflictInline(key) })
                {
                    if (string.IsNullOrEmpty(text)) continue;
                    foreach (var term in banned)
                        Assert.IsFalse(text.Contains(term, StringComparison.Ordinal), $"{section}/{key} contains developer term '{term}': {text}");
                }
            }
        }
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [TestCategory("ConfigUI")]
    public void InlineConflictHintsStayCompactAndUnconfirmedOnly()
    {
        Assert.AreEqual("可能冲突：TrackLab、BZTM（未证实）", EraWindow.PossibleConflictInline("WaterPaddle"));
        Assert.AreEqual("可能冲突：CargoStrap、Overdue Maintenance（未证实）", EraWindow.PossibleConflictInline("RecoverKeepCargo"));
        Assert.AreEqual("可能冲突：Overdue Maintenance（未证实）", EraWindow.PossibleConflictInline("DamageMultiplier"));
        Assert.IsFalse(EraWindow.PossibleConflictInline("WaterPaddle")!.Contains("审计卡"));
        Assert.IsNull(EraWindow.PossibleConflictInline("DefinitelyUnrelatedSetting"));
    }

    [TestMethod]
    [TestCategory("Core")]
    [TestCategory("Contract")]
    [TestCategory("ConfigUI")]
    public void FirstLaunchDefaultsToSimpleView()
    {
        string dir = Path.Combine(Path.GetTempPath(), "SRConfigViewModeTest-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(dir);
        try
        {
            string pref = Path.Combine(dir, "view.txt");
            Assert.IsFalse(EraWindow.ReadViewMode(pref), "missing view.txt should default to simple view");

            File.WriteAllText(pref, "simple");
            Assert.IsFalse(EraWindow.ReadViewMode(pref), "simple preference should load simple view");

            File.WriteAllText(pref, "detailed\n");
            Assert.IsTrue(EraWindow.ReadViewMode(pref), "detailed preference should load detailed view");

            File.WriteAllText(pref, "unexpected");
            Assert.IsFalse(EraWindow.ReadViewMode(pref), "unknown preference should fall back to simple view");
        }
        finally
        {
            Directory.Delete(dir, true);
        }
    }
}
