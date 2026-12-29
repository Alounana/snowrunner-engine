using System.IO;
using System.Reflection.PortableExecutable;
using System.Security.Cryptography;
using System.Text.Json;

// Capability evidence only. Never use this section for program ownership.
record EngineContract(int Format, int Interface, Dictionary<string, Dictionary<string,string>> Files,
                      string? Build = null, int Rescue = 0, string? TrialSchema = null, int Ipc = 0)
{
    internal bool SupportsIpc => Interface >= 1 && Ipc >= 1;

    internal bool Accepts(EngineContract? other) =>
        other != null && Format == other.Format && Interface == other.Interface;

    internal bool CanRescue(string policy, string schema) =>
        Interface >= 1 && Rescue >= 3 && (policy is "standard" or "cautious" ||
            policy == "normal" && schema is { Length:64 } && TrialSchema == schema);

    internal bool Supports(EngineContract? other, string name, string key) =>
        Accepts(other) && Files.TryGetValue(name, out var local) && local.TryGetValue(key, out var expected) &&
        other!.Files.TryGetValue(name, out var remote) && remote.GetValueOrDefault(key) == expected;

    internal void RequireComplete(ConfigLayout layout, IEnumerable<string> names)
    {
        var actual = Read(Path.Combine(layout.Root, layout.EnginePath), layout.Hash!);
        foreach (string name in names)
            if (!Files.TryGetValue(name, out var fields) || fields.Keys.Any(k => !Supports(actual, name, k)) ||
                actual!.Files[name].Count != fields.Count)
                throw new IOException(name + T(" 缺少完整匹配的字段声明，整份恢复已暂停。"));
    }

    // A damaged or newer declaration still signals a possible second engine.
    // Only Read can grant capabilities. Neither check grants ownership.
    internal static bool NativeDll(PEReader pe) =>
        pe.PEHeaders.IsDll && pe.PEHeaders.CoffHeader.Machine == Machine.Amd64 &&
        pe.PEHeaders.PEHeader?.Magic == PEMagic.PE32Plus;

    internal static bool Candidate(string path)
    {
        using var stream = PluginTools.OpenReadShared(path);
        try {
            using var pe = new PEReader(stream);
            return NativeDll(pe) && pe.PEHeaders.SectionHeaders.Any(s => s.Name == ".srcfg");
        }
        catch (Exception ex) when (ex is BadImageFormatException or ArgumentException or OverflowException)
        { return false; }
    }

    internal static EngineContract? Read(string path, string expected)
    {
        try
        {
            using var stream = PluginTools.OpenReadShared(path);
            return Read(stream, expected);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { return null; }
    }

    internal static EngineContract? Read(Stream stream, string expected)
    {
        try
        {
            if (stream.Length > 128 * 1024 * 1024 ||
                Convert.ToHexString(SHA256.HashData(stream)) != expected) return null;
            stream.Position = 0;
            using var pe = new PEReader(stream);
            if (!NativeDll(pe)) return null;
            var sections = pe.PEHeaders.SectionHeaders.Where(s => s.Name == ".srcfg").ToArray();
            if (sections.Length != 1 || sections[0].VirtualSize is < 2 or > 1048576 ||
                sections[0].VirtualSize > sections[0].SizeOfRawData) return null;
            byte[] bytes = new byte[sections[0].VirtualSize];
            stream.Position = sections[0].PointerToRawData;
            stream.ReadExactly(bytes);
            if (bytes[^1] != 0) return null;
            return Parse(bytes.AsSpan(0, bytes.Length - 1));
        }
        catch (Exception ex) when (ex is BadImageFormatException or IOException or UnauthorizedAccessException
                                      or ArgumentException or OverflowException) { return null; }
    }

    internal static EngineContract? Parse(ReadOnlySpan<byte> payload)
    {
        try
        {
            var reader = new Utf8JsonReader(payload, new JsonReaderOptions { MaxDepth = 4 });
            var keys = new Stack<HashSet<string>>();
            while (reader.Read())
            {
                if (reader.TokenType == JsonTokenType.StartObject) keys.Push(new(StringComparer.OrdinalIgnoreCase));
                if (reader.TokenType == JsonTokenType.EndObject) keys.Pop();
                if (reader.TokenType == JsonTokenType.PropertyName && !keys.Peek().Add(reader.GetString()!)) return null;
            }
            var value = JsonSerializer.Deserialize<EngineContract>(payload);
            if (value is not { Format: >= 1, Interface: >= 1, Files: not null, Build: not null } ||
                string.IsNullOrWhiteSpace(value.Build) || value.Build.Length > 64 ||
                value.Build.Any(c => char.IsControl(c) || c > 0x7E) ||
                value.Files.Values.Any(f => f == null || f.Values.Any(v => v is not { Length: 64 } ||
                    !v.All(char.IsAsciiHexDigit)))) return null;
            return value;
        }
        catch (Exception ex) when (ex is JsonException or InvalidOperationException) { return null; }
    }
}
