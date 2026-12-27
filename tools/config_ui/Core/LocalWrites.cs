using System.IO;

internal static partial class PluginTools
{
    internal static string UserData(params string[] parts) => UserDataStore.UserData(parts);
    internal static string FallbackUserData(params string[] parts) => UserDataStore.FallbackUserData(parts);

    internal static void SaveUserPreference(string primaryPath, string fallbackPath, byte[] bytes) =>
        UserDataStore.SaveUserPreference(primaryPath, fallbackPath, bytes);

    internal static string? ResolvePreferenceToRead(string primaryPath, string fallbackPath) =>
        UserDataStore.ResolvePreferenceToRead(primaryPath, fallbackPath);

    internal static string? WriteCrashLog(string source, Exception? ex, string? primaryPath = null, string? fallbackPath = null) =>
        UserDataStore.WriteCrashLog(source, ex, primaryPath, fallbackPath);

    internal static void SavePreference(string path, byte[] bytes, Action<Stream, byte[]>? write = null) =>
        UserDataStore.SavePreference(path, bytes, write);

    internal static FileStream StageScript(string script, Func<string> primary, Func<string> fallback,
        Action<Stream, byte[]>? write = null) =>
        UserDataStore.StageScript(script, primary, fallback, write);
}
