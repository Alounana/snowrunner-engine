using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;

record IniEntry(
    int Line,
    int Offset,
    int Length,
    string Token,
    string ColdToken,
    int LineStartOffset = -1,
    int LineEndOffset = -1,
    int RawValueLength = -1,
    string Section = "")
{
    public decimal? Parse(Field field, bool hot)
    {
        decimal? raw = ParseRaw(field, hot);
        return raw is decimal n && field.Normalize((float)n) != null ? n : null;
    }

    public decimal? ParseRaw(Field field, bool hot)
    {
        string s = hot ? Token : ColdToken;
        if (s.Length == 0) return null;
        if (field.Kind == "bool")
        {
            if (hot) return s.ToLowerInvariant() switch
            {
                "1" or "yes" or "true" or "on" or "y" or "t" => 1,
                "0" or "no" or "false" or "off" or "n" or "f" => 0,
                _ => null
            };
            return char.ToLowerInvariant(s[0]) switch
            {
                '1' or 'y' or 't' => 1,
                '0' or 'n' or 'f' => 0,
                'o' => s.StartsWith("on", StringComparison.OrdinalIgnoreCase) ? 1 : 0,
                _ => null
            };
        }
        int end = s[0] is '+' or '-' ? 1 : 0;
        while (end < s.Length && char.IsAsciiDigit(s[end])) end++;
        if (end < s.Length && s[end] == '.')
        {
            end++;
            while (end < s.Length && char.IsAsciiDigit(s[end])) end++;
        }
        if (hot && end != s.Length) return null;
        return Number(s[..end], out var n) && float.IsFinite((float)n) ? n : null;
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
    public string? Notice { get; private set; }
    public ReadOnlyMemory<byte> Bytes { get; private set; }
    public string? Fingerprint { get; private set; }
    public Dictionary<string, List<IniEntry>> Entries { get; } = new(StringComparer.OrdinalIgnoreCase);
    public Dictionary<string, List<IniEntry>> OtherSectionEntries { get; } = new(StringComparer.OrdinalIgnoreCase);
    public bool HotAccepted { get; private set; }
    public Encoding TextEncoding { get; private set; } = new UTF8Encoding(false);
    public string EncodingLabel { get; private set; } = "UTF-8";
    public bool HasTargetSection { get; private set; }
    public int TargetSectionEndOffset { get; private set; } = -1;

    public IniSnapshot(string error, bool missing = false) { State = missing ? "Missing" : "Unreadable"; Error = error; }

    public IniSnapshot(string path, Schema schema)
    {
        try
        {
            using var stream = PluginTools.OpenReadShared(path);
            if (stream.Length > 4 * 1024 * 1024) throw new InvalidDataException(T("文件超过 4 MiB"));
            byte[] raw = new byte[stream.Length];
            stream.ReadExactly(raw);
            Parse(raw, schema);
        }
        catch (FileNotFoundException) { State = "Missing"; Error = T("缺文件"); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException)
        {
            State = "Unreadable";
            Error = e is InvalidDataException ? e.Message : T("无法读取，检查权限或文件占用");
        }
    }

    public IniSnapshot(byte[] raw, Schema schema) => Parse(raw, schema);

    static (Encoding Encoding, int BomLength, string Label, bool IsUtf16) DetectEncoding(byte[] raw)
    {
        if (raw.Length >= 3 && raw[0] == 0xEF && raw[1] == 0xBB && raw[2] == 0xBF)
            return (new UTF8Encoding(false, true), 3, "UTF-8 BOM", false);
        if (raw.Length >= 2 && raw[0] == 0xFF && raw[1] == 0xFE)
            return (new UnicodeEncoding(bigEndian: false, byteOrderMark: false), 2, "UTF-16 LE", true);
        if (raw.Length >= 2 && raw[0] == 0xFE && raw[1] == 0xFF)
            return (new UnicodeEncoding(bigEndian: true, byteOrderMark: false), 2, "UTF-16 BE", true);

        // Heuristic: UTF-16 without BOM (alternating NULs on ASCII header/keys)
        if (raw.Length >= 4 && raw.Length % 2 == 0)
        {
            int evenZero = 0, oddZero = 0, sample = Math.Min(raw.Length, 256);
            for (int i = 0; i < sample; i += 2)
            {
                if (raw[i] == 0) evenZero++;
                if (raw[i + 1] == 0) oddZero++;
            }
            int pairs = sample / 2;
            if (oddZero > pairs / 3 && evenZero == 0)
                return (new UnicodeEncoding(bigEndian: false, byteOrderMark: false), 0, "UTF-16 LE", true);
            if (evenZero > pairs / 3 && oddZero == 0)
                return (new UnicodeEncoding(bigEndian: true, byteOrderMark: false), 0, "UTF-16 BE", true);
        }

        // Strict UTF-8 first; if invalid bytes appear (e.g. Notepad GBK/ANSI Chinese comments),
        // validate as strict GBK (CP936 with MB_ERR_INVALID_CHARS) so genuine GBK succeeds while
        // corrupted binary bytes (such as stray 0xFF) are still flagged as encoding errors.
        var strictUtf8 = new UTF8Encoding(false, true);
        try
        {
            _ = strictUtf8.GetString(raw);
            return (strictUtf8, 0, "UTF-8", false);
        }
        catch (DecoderFallbackException)
        {
            if (Win32CodePageEncoding.IsValidCodePage(936, raw))
                return (new Win32CodePageEncoding(936), 0, "GBK/ANSI", false);
            return (strictUtf8, 0, "UTF-8", false);
        }
    }

    static bool IsCr(byte[] raw, int pos, bool utf16, bool bigEndian) =>
        utf16 ? (pos + 1 < raw.Length && (bigEndian ? (raw[pos] == 0 && raw[pos + 1] == '\r') : (raw[pos] == '\r' && raw[pos + 1] == 0)))
              : raw[pos] == '\r';

    static bool IsLf(byte[] raw, int pos, bool utf16, bool bigEndian) =>
        utf16 ? (pos + 1 < raw.Length && (bigEndian ? (raw[pos] == 0 && raw[pos + 1] == '\n') : (raw[pos] == '\n' && raw[pos + 1] == 0)))
              : raw[pos] == '\n';

    void Parse(byte[] raw, Schema schema)
    {
        int line = 1;
        try
        {
            if (raw.Length > 4 * 1024 * 1024) throw new InvalidDataException(T("文件超过 4 MiB"));
            Bytes = raw;
            Fingerprint = Convert.ToHexString(SHA256.HashData(raw));
            if (raw.Length == 0)
            {
                TextEncoding = new UTF8Encoding(false);
                EncodingLabel = "UTF-8";
                Notice = T("零字节配置文件，当前按默认值预览，可直接编辑并保存补全。");
                HotAccepted = false;
                return;
            }

            var (encoding, bomLen, label, isUtf16) = DetectEncoding(raw);
            bool bigEndian = label == "UTF-16 BE";
            int step = isUtf16 ? 2 : 1;
            TextEncoding = encoding;
            EncodingLabel = label;
            if (label is "GBK/ANSI" or "UTF-16 LE" or "UTF-16 BE")
                Notice = T("检测到非 UTF-8 编码（{0}），已兼容读取并保留原编码与注释。", label);

            var comparer = StringComparer.OrdinalIgnoreCase;
            var allEntries = new List<(string Key, IniEntry Entry)>();
            string currentSection = "";
            int start = bomLen;
            while (start < raw.Length)
            {
                int end = start;
                while (end + step <= raw.Length && !IsCr(raw, end, isUtf16, bigEndian) && !IsLf(raw, end, isUtf16, bigEndian))
                    end += step;
                if (isUtf16 && end < raw.Length && end + step > raw.Length) end = raw.Length;

                string text = encoding.GetString(raw, start, end - start);
                if (!isUtf16 && text.Contains('\0')) throw new InvalidDataException(T("第 {0} 行含空字节", line));

                int lineEndWithNewline = end;
                if (end + step <= raw.Length && IsCr(raw, end, isUtf16, bigEndian))
                {
                    lineEndWithNewline += step;
                    if (lineEndWithNewline + step <= raw.Length && IsLf(raw, lineEndWithNewline, isUtf16, bigEndian))
                        lineEndWithNewline += step;
                }
                else if (end + step <= raw.Length && IsLf(raw, end, isUtf16, bigEndian))
                {
                    lineEndWithNewline += step;
                }

                string trimmed = text.Trim();
                if (trimmed.Length > 0 && trimmed[0] == '[')
                {
                    int close = trimmed.IndexOf(']');
                    if (close > 0)
                    {
                        currentSection = trimmed[1..close].Trim();
                        if (comparer.Equals(currentSection, schema.Section))
                        {
                            HasTargetSection = true;
                            TargetSectionEndOffset = lineEndWithNewline;
                        }
                    }
                }
                else
                {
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
                            int valueOffset = start + encoding.GetByteCount(text.AsSpan(0, pos));
                            int tokenByteLen = encoding.GetByteCount(token);
                            int rawValueLen = encoding.GetByteCount(tail);
                            var entry = new IniEntry(
                                line,
                                valueOffset,
                                tokenByteLen,
                                token,
                                schema.Inline ? token : tail,
                                start,
                                lineEndWithNewline,
                                rawValueLen,
                                currentSection);

                            allEntries.Add((key, entry));
                            if (HasTargetSection && comparer.Equals(currentSection, schema.Section))
                                TargetSectionEndOffset = lineEndWithNewline;
                        }
                    }
                    else if (HasTargetSection && comparer.Equals(currentSection, schema.Section))
                    {
                        TargetSectionEndOffset = lineEndWithNewline;
                    }
                }

                start = lineEndWithNewline;
                line++;
            }

            // When the file explicitly contains [schema.Section], isolate keys from other [Section]s
            // so cross-section same-name keys never falsely trigger duplicates. When [schema.Section]
            // is absent (e.g. flat INI or renamed header), match the C parser and accept all sections.
            foreach (var (key, entry) in allEntries)
            {
                bool belongsToTarget = !HasTargetSection || entry.Section.Length == 0 ||
                    comparer.Equals(entry.Section, schema.Section);
                var bucket = belongsToTarget ? Entries : OtherSectionEntries;
                if (!bucket.TryGetValue(key, out var list)) bucket[key] = list = [];
                list.Add(entry);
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
            Error = e is DecoderFallbackException ? T("第 {0} 行编码解析失败", line) :
                    e is InvalidDataException ? e.Message : T("无法读取，检查权限或文件占用");
        }
    }

    sealed class Win32CodePageEncoding(uint codePage) : Encoding
    {
        const uint MbErrInvalidChars = 0x00000008u;

        internal static bool IsValidCodePage(uint codePage, byte[] bytes)
        {
            if (bytes.Length == 0) return true;
            return MultiByteToWideChar(codePage, MbErrInvalidChars, bytes, bytes.Length, null, 0) > 0;
        }
        public override int GetByteCount(char[] chars, int index, int count)
        {
            if (count == 0) return 0;
            char[] slice = index == 0 && count == chars.Length ? chars : chars.AsSpan(index, count).ToArray();
            int len = WideCharToMultiByte(codePage, 0, slice, slice.Length, null, 0, IntPtr.Zero, IntPtr.Zero);
            return len > 0 ? len : Encoding.UTF8.GetByteCount(slice);
        }

        public override int GetByteCount(ReadOnlySpan<char> chars)
        {
            if (chars.IsEmpty) return 0;
            char[] arr = chars.ToArray();
            int len = WideCharToMultiByte(codePage, 0, arr, arr.Length, null, 0, IntPtr.Zero, IntPtr.Zero);
            return len > 0 ? len : Encoding.UTF8.GetByteCount(chars);
        }

        public override int GetBytes(char[] chars, int charIndex, int charCount, byte[] bytes, int byteIndex)
        {
            if (charCount == 0) return 0;
            char[] slice = charIndex == 0 && charCount == chars.Length ? chars : chars.AsSpan(charIndex, charCount).ToArray();
            byte[] buf = new byte[Math.Max(1, bytes.Length - byteIndex)];
            int written = WideCharToMultiByte(codePage, 0, slice, slice.Length, buf, buf.Length, IntPtr.Zero, IntPtr.Zero);
            if (written > 0) Buffer.BlockCopy(buf, 0, bytes, byteIndex, written);
            return Math.Max(0, written);
        }

        public override int GetCharCount(byte[] bytes, int index, int count)
        {
            if (count == 0) return 0;
            byte[] slice = index == 0 && count == bytes.Length ? bytes : bytes.AsSpan(index, count).ToArray();
            int len = MultiByteToWideChar(codePage, 0, slice, slice.Length, null, 0);
            return len > 0 ? len : count;
        }

        public override int GetChars(byte[] bytes, int byteIndex, int byteCount, char[] chars, int charIndex)
        {
            if (byteCount == 0) return 0;
            byte[] slice = byteIndex == 0 && byteCount == bytes.Length ? bytes : bytes.AsSpan(byteIndex, byteCount).ToArray();
            char[] buf = new char[Math.Max(1, chars.Length - charIndex)];
            int written = MultiByteToWideChar(codePage, 0, slice, slice.Length, buf, buf.Length);
            if (written > 0) Array.Copy(buf, 0, chars, charIndex, written);
            return Math.Max(0, written);
        }

        public override int GetMaxByteCount(int charCount) => charCount * 4 + 4;
        public override int GetMaxCharCount(int byteCount) => byteCount + 2;

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        static extern int MultiByteToWideChar(uint codePage, uint flags, [In] byte[] multiByteStr, int cbMultiByte, [Out] char[]? wideCharStr, int cchWideChar);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        static extern int WideCharToMultiByte(uint codePage, uint flags, [In] char[] wideCharStr, int cchWideChar, [Out] byte[]? multiByteStr, int cbMultiByte, IntPtr defaultChar, IntPtr usedDefaultChar);
    }
}
