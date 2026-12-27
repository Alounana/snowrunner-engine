using System.Globalization;
using System.IO;

static class RuleTests
{
    static void Check(bool ok, string message)
    {
        if (!ok) throw new InvalidOperationException(message);
    }

    public static void Run()
    {
        var files = Catalog.Load().Files;
        var hz = files["240Hz"];
        var tw = files["SR_Tweaks"];
        var co = files["SR_Coop"];
        var active = new RuntimeState(Bypassed: false, TerrainAllowed: true, DiagnosticAttached: true,
            SuspensionPath: true, Watcher: true, ManualReload: true, ManualAwdOverride: false, Baseline: false);
        foreach (var schema in files.Values)
        {
            var defaults = schema.Resolve(new Dictionary<string, decimal>());
            foreach (var key in new[] { "IceLoadAssist", "IceGroundAssist", "AllGearGovernor", "SaddleAssist", "IceTerrainRestore", "SoilRutLimit" })
                if (schema.Fields.ContainsKey(key))
                    Check(schema.Evaluate(key, defaults, active with { TerrainAllowed = false }).Eligible ==
                          (key is not ("IceTerrainRestore" or "SoilRutLimit")), key + " terrain guard");
            foreach (var (key, f) in schema.Fields)
            {
                Check(f.CanWrite(f.Default) && defaults[key] == (float)f.Default, key);
                Check(f.Options.Values.All(f.CanWrite), key);
                Check(schema.Evaluate(key, defaults, active).Eligible.HasValue, key);
                string Timing(bool watcher, bool manual) => schema.Evaluate(key, defaults,
                    active with { Watcher = watcher, ManualReload = manual }).Timing;
                if (f.Reload is "登记" or "重启")
                    Check(Timing(true, false) == "需重启游戏生效" && Timing(false, true) == "需重启游戏生效", key);
                else if (f.Reload != "启停")
                    Check(Timing(true, false) == "重读成功后，" + f.Reload &&
                          Timing(false, true) == Timing(true, false) &&
                          Timing(false, false).Contains("重启游戏生效"), key);
                Check(f.Normalize(float.NaN) == null && f.Normalize(float.PositiveInfinity) == null, key);
            }
        }
        void Swap(Schema schema, string old, string parent, params string[] keys)
        {
            foreach (var k in keys)
            {
                Check(schema.Fields[k].Owner == parent && schema.Fields[k].Parent == parent, k);
                foreach (int on in new[] { 0, 1 })
                {
                    var v = schema.Resolve(new Dictionary<string, decimal> { [old] = 1 - on, [parent] = on });
                    if (schema.Fields[k].Kind == "bool") v[k] = 1;
                    float before = v[k];
                    Check(schema.Evaluate(k, v, active).Eligible == (on == 1) && before == v[k], k);
                }
            }
        }
        Swap(tw, "LowRangeCap", "EngineBrake", "FixOpenOverspeedDrag");
        Swap(tw, "MudEntryFix", "MudThrustDirFix", "MudSoftFricRhsCap", "MudSoftFricTauFloor");
        Swap(co, "CoopNetFix", "CoopSyncFix", "CoopInterpDelayMs");
        Swap(co, "CoopSyncFix", "CoopNetFix", "CoopFixMq1Spin", "CoopNullSlot5bFix", "CoopOwnTimeoutMs",
             "CoopOwnHoldMs", "CoopReplFairQueue", "CoopStrictTeleport", "CoopPeerOob5cFix");
        var h = hz.Resolve(new Dictionary<string, decimal> { ["Core"] = 0, ["WinchStrengthScale"] = 2,
            ["SuspensionStrengthScale"] = 2, ["Hotkeys"] = 0, ["HotkeyBeep"] = 1, ["ManualSnapshotHotkey"] = 1 });
        void Expect(Schema s, Dictionary<string, float> v, bool? expected, params string[] keys)
        {
            foreach (var k in keys) Check(s.Evaluate(k, v, active).Eligible == expected, k);
        }
        Expect(hz, h, false, "WinchReelMaxSpeed", "DriveTorque", "ReloadHotkey");
        Expect(hz, h, true, "WinchStrengthScale", "LaunchMinScale", "SuspensionStrengthScale", "HotkeyBeep");
        h["Winch"] = 0;
        Expect(hz, h, false, "WinchStrengthScale", "WinchReelMaxSpeed");
        h["Enabled"] = 0;
        Expect(hz, h, true, "ManualSnapshotHotkey");
        Expect(hz, h, false, "WinchStrengthScale");
        foreach (var f in hz.Fields.Values.Where(f => f.Follow != null))
        {
            var d = new Dictionary<string, decimal> { [f.Follow!] = 2 };
            Check(hz.Resolve(d)[f.Key] == 2, f.Key);
            d[f.Key] = 3;
            Check(hz.Resolve(d)[f.Key] == 3 && hz.Resolve(d.Reverse().ToDictionary())[f.Key] == 3, f.Key);
        }
        Check(hz.Resolve(new Dictionary<string, decimal> { ["MudDrag"] = 0 })["MudSupport"] == .2f, "floor");
        var t = tw.Resolve(new Dictionary<string, decimal> { ["SuspDynamic"] = 0, ["Skyhook"] = 1,
            ["LevelAssist"] = 1, ["FrameDynamic"] = 1, ["SteerControl"] = 0, ["ArticulatedSteer"] = 1,
            ["SoilRutLimit"] = 1, ["QuickWinchWeakThreshold"] = 1, ["QuickWinchStrongThreshold"] = .5m,
            ["TireProgStart"] = .2m, ["TireProgFull"] = .2m, ["SuspZoneFrom"] = .8m, ["SuspZoneTo"] = .8m });
        Expect(tw, t, true, "FrameViscoGain", "SkyhookRoll", "LevelAssistStrength", "SteerHighRate");
        Expect(tw, t, false, "SuspForce", "SteerRateLimit");
        Check(t["QuickWinchStrongThreshold"] == 1 && t["TireProgFull"] == .2f + .02f &&
              t["SuspZoneTo"] == .8f + .05f, "constraints");
        var causes = "DirtRoad Slope Ice Mud Water Slip".Split().Select(k => "AutoAwd" + k).ToArray();
        foreach (var k in causes) t[k] = 0;
        Expect(tw, t, false, "AutoAwdEngageDelay", "AutoAWD");
        foreach (var k in causes)
        {
            t[k] = 1;
            Expect(tw, t, true, "AutoAwdEngageDelay", "AutoAWD");
            t[k] = 0;
        }
        t["AutoAwdSlip"] = 1;
        Check(tw.Evaluate("AutoAWD", t, active with { ManualAwdOverride = true }).Eligible == false, "manual");
        t["SteerControl"] = 1;
        t["ArticulatedSteer"] = t["SteerAngleLimit"] = 0;
        t["SteerRateLimit"] = 1;
        Expect(tw, t, false, "SteerHighMaxScale");
        Expect(tw, t, true, "SteerHighRate");
        t["StaticSurfRestitutionFix"] = t["StaticSurfaceFix"] = t["ImpactReshape"] = 1;
        Expect(tw, t, true, "StaticSurfRestitution");
        t["StaticSurfRestitutionFix"] = 0;
        Expect(tw, t, false, "StaticSurfRestitution");
        Expect(tw, t, true, "ImpactReshape");
        var restartKeys = files.Values.SelectMany(s => s.Fields.Values.Where(f => f.Reload is "重启" or "登记" or "启停").Select(f => $"{s.Section}/{f.Key}")).OrderBy(x => x).ToArray();
        Check(restartKeys.SequenceEqual(["240Hz/HistoryLimitMiB", "240Hz/HistorySessions", "240Hz/IncidentDays"]),
            "unexpected restart-only keys: " + string.Join(", ", restartKeys));
        Check(tw.Evaluate("FuelMultiplier", t, active with { Watcher = false, ManualReload = false })
              .Timing.Contains("重启游戏生效"), "reload");
        Check(tw.Evaluate("SoilRutLimit", t, active with { TerrainAllowed = false }).Eligible == false &&
              tw.Evaluate("SoilRutLimit", t, active with { TerrainAllowed = null }).Eligible == null &&
              tw.Evaluate("SoilRutLimit", t, active).SaveWarning.Length > 0, "save");
        var c = co.Resolve(new Dictionary<string, decimal> { ["CoopSendRateHz"] = 10, ["CoopTrailerStiffMin"] = 1,
            ["CoopTrailerStiffMax"] = .5m, ["CoopDiag"] = 1, ["CoopDiagKeepOnToggle"] = 1 });
        Check(c["CoopSendRateHz"] == 20 && !co.Fields["CoopSendRateHz"].CanWrite(10), "rate");
        Check(co.RuntimePreview(c)["CoopTrailerStiffMax"] == 1 && c["CoopTrailerStiffMax"] == .5f, "trailer");
        c["CoopSyncFix"] = 0;
        c["CoopAutoBuffer"] = 1;
        c["CoopUpstreamDelayMs"] = 100;
        c["CoopAutoBufferMaxMs"] = 80;
        Check(co.RuntimePreview(c)["CoopAutoBufferMaxMs"] == 133, "buffer fallback");
        var paused = active with { Bypassed = true };
        Check(co.Evaluate("CoopDiag", c, paused).Eligible == true &&
              co.Evaluate("CoopNetFix", c, paused).Eligible == false, "bypass");
        c["CoopDiagKeepOnToggle"] = 0;
        Check(co.Evaluate("CoopDiag", c, paused).Eligible == false, "diag");
        if (Environment.GetEnvironmentVariable("SR_CONFIG_CASES") is string path)
        {
            int count = 0;
            foreach (string line in File.ReadLines(path))
            {
                var x = line.Split(' ');
                float? result = files[x[0]].Fields[x[1]].Normalize(float.Parse(x[2], CultureInfo.InvariantCulture));
                Check(x[3] == "0" ? result == null : result == float.Parse(x[4], CultureInfo.InvariantCulture), line);
                count++;
            }
            File.WriteAllText(path + ".checked", count.ToString());
        }
    }
}
