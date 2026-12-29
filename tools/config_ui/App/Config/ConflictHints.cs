public partial class EraWindow
{
    // Static, deliberately conservative hints derived from the read-only audit cards.
    // They describe overlapping feature domains only. They do not detect plugins or
    // disable settings automatically, and the wording stays at "possible conflict".
    static readonly (string Plugin, HashSet<string> Keys)[] PossibleConflictKeys =
    [
        ("TrackLab", new HashSet<string>(StringComparer.OrdinalIgnoreCase)
        {
            "DriveTorque", "EngineBrake", "EngineBrakeStrength", "AutoDownshiftFix", "AutoSingleStepUp",
            "TireTorqueComp", "TireCurveComp", "TireTopSpeedComp", "LowGearTorque", "RealDiffLock",
            "RealAWD", "SteerControl", "ArticulatedSteer", "CornerSlip", "TerrainContactSmooth", "RutYield",
            "TerrainFlow", "MudEntryFix", "MudThrustDirFix", "WaterPaddle", "WaterEntryFix", "SuspDynamic",
            "SuspForce", "FrameDynamic", "FrameTorsionDamping", "Skyhook", "LevelAssist", "TireProgressive",
            "WheelDigFpsFix", "AirSteer"
        }),
        ("BZTM", new HashSet<string>(StringComparer.OrdinalIgnoreCase)
        {
            "DriveTorque", "EngineBrake", "EngineBrakeStrength", "AutoDownshiftFix", "AutoSingleStepUp",
            "RealDiffLock", "RealAWD", "AwdLoadFuel", "AwdPartTimeStiffness", "AwdTorsenStrength",
            "SteerControl", "ArticulatedSteer", "CornerSlip", "WaterPaddle", "WaterEntryFix", "ScoutFloat",
            "MudEntryFix", "MudThrustDirFix", "TerrainContactSmooth", "TerrainFlow", "AirSteer",
            "Skyhook", "LevelAssist", "CoopRemoteDrive", "CoopRemoteShift", "CoopRemoteWheelSleep",
            "CoopDiag", "CoopDiagMask", "CoopSendRateHz"
        }),
        ("CargoStrap", new HashSet<string>(StringComparer.OrdinalIgnoreCase)
        {
            "RecoverKeepCargo", "RecoverKeepUnpackedCargo", "TiltCargoUnpack", "CargoUnpackAngle",
            "TrailerDetachThreshold", "TowSnapTolerance", "TowAssist", "TowSteerTrail"
        }),
        ("Overdue Maintenance", new HashSet<string>(StringComparer.OrdinalIgnoreCase)
        {
            "RecoverKeepCargo", "RecoverKeepUnpackedCargo", "Damage", "DamageMultiplier", "WaterDamage",
            "WaterDamageMultiplier", "CraneForceMult", "CraneRefLength", "CraneLengthComp", "CraneMaxMult",
            "CraneMinTau", "CraneLoadSpeedMult", "QuickWinchSmart", "TrailerDetachThreshold", "HotReload",
            "PhotoMode", "InstantSave", "MapRotateSensitivity", "Compass", "TiltMeter"
        })
    ];

    internal static string? PossibleConflictNote(string key)
    {
        var hits = PossibleConflictNames(key);
        return hits.Length == 0 ? null : T("可能冲突：") + string.Join("、", hits) + T("（功能作用范围有重叠，未证实实际冲突）");
    }

    internal static string? PossibleConflictInline(string key)
    {
        var hits = PossibleConflictNames(key);
        return hits.Length == 0 ? null : T("可能冲突：") + string.Join("、", hits) + T("（未证实）");
    }

    internal static string[] PossibleConflictNames(string key) => PossibleConflictKeys
            .Where(x => x.Keys.Contains(key))
            .Select(x => x.Plugin)
            .ToArray();

    static string? PossibleConflictNote(Value value) => PossibleConflictNote(value.F.Key);

    static string? PossibleConflictInline(Value value) => PossibleConflictInline(value.F.Key);
}
