using System.Globalization;
using System.IO;
using System.Security.Cryptography;
using System.Text;

record IniEntry(int Line, int Offset, int Length, string Token, string ColdToken)
{
    public decimal? Parse(Field field, bool hot)
    {
        string s = hot ? Token : ColdToken;
        if (s.Length == 0) return null;
        if (field.Kind == "bool")
        {
            if (hot) return s.ToLowerInvariant() switch {
                "1" or "yes" or "true" or "on" or "y" or "t" => 1,
                "0" or "no" or "false" or "off" or "n" or "f" => 0, _ => null };
            return char.ToLowerInvariant(s[0]) switch {
                '1' or 'y' or 't' => 1, '0' or 'n' or 'f' => 0,
                'o' => s.StartsWith("on", StringComparison.OrdinalIgnoreCase) ? 1 : 0, _ => null };
        }
        int end = s[0] is '+' or '-' ? 1 : 0;
        while (end < s.Length && char.IsAsciiDigit(s[end])) end++;
        if (end < s.Length && s[end] == '.') {
            end++;
            while (end < s.Length && char.IsAsciiDigit(s[end])) end++;
        }
        if (hot && end != s.Length) return null;
        return Number(s[..end], out var n) && field.Normalize((float)n) != null ? n : null;
    }

    public static bool Number(string token, out decimal n)
    {
        // Don't round away significant digits in an editable decimal.
        n = 0;
        string digits = token.TrimStart('+', '-');
        if (digits.Contains('.')) digits = digits.TrimEnd('0');
        if (digits.Contains('.') && digits.Length - digits.IndexOf('.') > 29) return false;
        if (digits.Replace(".", "").TrimStart('0').Length > 28) return false;
        return decimal.TryParse(token, NumberStyles.AllowLeadingSign | NumberStyles.AllowDecimalPoint,
                                CultureInfo.InvariantCulture, out n);
    }
}

sealed class IniSnapshot
{
    public string State { get; private set; } = "Present";
    public string? Error { get; private set; }
    public ReadOnlyMemory<byte> Bytes { get; private set; }
    public string? Fingerprint { get; private set; }
    public Dictionary<string, List<IniEntry>> Entries { get; } = new(StringComparer.OrdinalIgnoreCase);
    public bool HotAccepted { get; private set; }

    public IniSnapshot(string error, bool missing=false) { State = missing ? "Missing" : "Unreadable"; Error = error; }

    public IniSnapshot(string path, Schema schema)
    {
        try
        {
            using var stream = PluginTools.OpenReadShared(path);
            if (stream.Length > 4 * 1024 * 1024) throw new InvalidDataException("文件超过 4 MiB");
            byte[] raw = new byte[stream.Length];
            stream.ReadExactly(raw);
            Parse(raw, schema);
        }
        catch (FileNotFoundException) { State = "Missing"; Error = "缺文件"; }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException)
        {
            State = "Unreadable";
            Error = e is InvalidDataException ? e.Message : "无法读取，检查权限或文件占用";
        }
    }

    public IniSnapshot(byte[] raw, Schema schema) => Parse(raw, schema);

    void Parse(byte[] raw, Schema schema)
    {
        int line = 1;
        try
        {
            if (raw.Length > 4 * 1024 * 1024) throw new InvalidDataException("文件超过 4 MiB");
            if (raw.Length == 0) throw new InvalidDataException("零字节配置，保留原件，请核对个人备份");
            Bytes = raw;
            Fingerprint = Convert.ToHexString(SHA256.HashData(raw));
            var utf8 = new UTF8Encoding(false, true);
            int start = raw.AsSpan().StartsWith(Encoding.UTF8.Preamble) ? 3 : 0;
            while (start < raw.Length)
            {
                int end = start;
                while (end < raw.Length && raw[end] != '\r' && raw[end] != '\n') end++;
                string text = utf8.GetString(raw, start, end - start);
                if (text.Contains('\0')) throw new InvalidDataException($"第 {line} 行含空字节");
                int eq = text.IndexOf('=');
                if (eq > 0)
                {
                    string key = text[..eq].Trim(' ', '\t');
                    if (key.Length > 0 && key[0] is not (';' or '#' or '[') && key.All(char.IsAscii))
                    {
                        int pos = eq + 1;
                        while (pos < text.Length && text[pos] is ' ' or '\t') pos++;
                        string tail = text[pos..].TrimEnd(' ', '\t');
                        int comment = tail.IndexOfAny([';', '#']);
                        string token = comment < 0 ? tail : tail[..comment].TrimEnd(' ', '\t');
                        var entry = new IniEntry(line, start + utf8.GetByteCount(text.AsSpan(0, pos)),
                            utf8.GetByteCount(token), token, schema.Inline ? token : tail);
                        if (!Entries.TryGetValue(key, out var list)) Entries[key] = list = [];
                        list.Add(entry);
                    }
                }
                if (end < raw.Length && raw[end++] == '\r' && end < raw.Length && raw[end] == '\n') end++;
                start = end;
                line++;
            }
            bool valid = false;
            foreach (var (key, f) in schema.Fields)
                if (Entries.TryGetValue(key, out var rows))
                    foreach (var row in rows)
                        if (row.Parse(f, true) != null) valid = true;
                        else if (key == "Enabled") return;
            HotAccepted = valid;
        }
        catch (Exception e) when (e is DecoderFallbackException or InvalidDataException)
        {
            State = "Unreadable";
            Entries.Clear();
            Error = e is DecoderFallbackException ? $"第 {line} 行不是有效 UTF-8" :
                    e is InvalidDataException ? e.Message : "无法读取，检查权限或文件占用";
        }
    }
}
