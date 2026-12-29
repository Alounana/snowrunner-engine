using System.Globalization;
using System.IO;
using System.Security.Cryptography;
using System.Text;

record Replacement(string Name, byte[] Before, byte[] After, bool Missing = false, string? Relative = null)
{
    public string Target => Relative ?? Name;
    public static string Hash(byte[] data) => Convert.ToHexString(SHA256.HashData(data));
    public string Old => Hash(Before);
    public string New => Hash(After);

    // Show actual differing lines, including deletions of appended keys on restore.
    public string Describe()
    {
        string[] Lines(byte[] bytes) => Encoding.UTF8.GetString(bytes).ReplaceLineEndings("\n").Split('\n');
        if (Missing) return Target + T("（文件缺失，将从备份恢复）\n") + Encoding.UTF8.GetString(After);
        var a = Lines(Before);
        var b = Lines(After);
        var result = new StringBuilder(Target + "\n");
        for (int i = 0; i < Math.Max(a.Length, b.Length); i++)
            if (a.ElementAtOrDefault(i) != b.ElementAtOrDefault(i))
                result.AppendLine($"{i+1}  {a.ElementAtOrDefault(i) ?? T("（无）")} → {b.ElementAtOrDefault(i) ?? T("（删除）")}");
        return result.ToString();
    }
}

record SavePlan(string Root, string EngineHash, Replacement[] Files, string EnginePath = "SR_Engine.asi", string? Notice = null)
{
    sealed record BytePatch(int Start, int End, byte[] Replacement);

    static string DetectNewline(byte[] raw, Encoding enc)
    {
        byte[] lf = enc.GetBytes("\n");
        byte[] cr = enc.GetBytes("\r");
        int lfPos = raw.AsSpan().IndexOf(lf);
        int crPos = raw.AsSpan().IndexOf(cr);
        if (crPos >= 0 && (lfPos < 0 || crPos < lfPos))
            return (crPos + cr.Length == lfPos) ? "\r\n" : "\r";
        return lfPos >= 0 ? "\n" : "\r\n";
    }

    static bool EndsWithNewline(MemoryStream stream, Encoding enc)
    {
        byte[] lf = enc.GetBytes("\n");
        byte[] cr = enc.GetBytes("\r");
        if (stream.Length < lf.Length) return false;
        ReadOnlySpan<byte> buf = stream.GetBuffer().AsSpan(0, (int)stream.Length);
        return buf.EndsWith(lf) || buf.EndsWith(cr);
    }

    public static SavePlan Create(Draft draft)
    {
        if (draft.Version is not { } version)
            throw new IOException(T("请先定位游戏目录或配置副本。"));
        string engine = version.EngineState == "Current" && !string.IsNullOrEmpty(version.Sha256)
            ? version.Sha256
            : "";
        var notices = new List<string>();
        if (!string.IsNullOrWhiteSpace(version.VersionNotice))
            notices.Add(version.VersionNotice);

        var files = new List<Replacement>();
        foreach (var group in draft.Changes.GroupBy(v => v.Schema))
        {
            var schema = group.Key;
            var snap = draft.Files[schema.Name];
            byte[] raw = snap.Bytes.ToArray();
            var enc = snap.TextEncoding;
            string nl = DetectNewline(raw, enc);

            var patches = new List<BytePatch>();
            var appends = new List<(Value Value, string Token)>();

            foreach (var v in group)
            {
                if (!(v.Append ? v.CanAppend : v.Available) || !v.F.CanWriteRaw(v.Current))
                    throw new InvalidDataException(v.F.Key);
                if (v.OutOfRange && v.F.RangeWarning(v.Current) is string rw)
                    notices.Add(T("提示：{0} / {1}={2} {3}", schema.Name, v.F.Key, v.Current, rw));

                string token = v.Current.ToString("0.############################", CultureInfo.InvariantCulture);
                if (v.Append || v.Rows.Length == 0)
                {
                    appends.Add((v, token));
                    continue;
                }

                // Keep the last occurrence as the authoritative edited line and drop earlier duplicate lines.
                var keeper = v.Rows[^1];
                for (int i = 0; i < v.Rows.Length - 1; i++)
                {
                    var dup = v.Rows[i];
                    if (dup.LineStartOffset >= 0 && dup.LineEndOffset >= dup.LineStartOffset)
                        patches.Add(new BytePatch(dup.LineStartOffset, dup.LineEndOffset, []));
                }

                bool replaceWholeTail = keeper.RawValueLength > keeper.Length &&
                    keeper.ParseRaw(v.F, true) == null &&
                    !keeper.ColdToken.Contains(';') && !keeper.ColdToken.Contains('#');
                int replaceLen = replaceWholeTail ? keeper.RawValueLength : keeper.Length;
                patches.Add(new BytePatch(keeper.Offset, keeper.Offset + replaceLen, enc.GetBytes(token)));
            }

            // Insert appended keys at the end of the target section when present, or at EOF with a new [Section] header.
            if (appends.Count > 0)
            {
                int insertPos = snap.HasTargetSection && snap.TargetSectionEndOffset >= 0
                    ? snap.TargetSectionEndOffset
                    : raw.Length;
                var sb = new StringBuilder();
                if (!snap.HasTargetSection && raw.Length == 0)
                    sb.Append('[').Append(schema.Section).Append(']').Append(nl);
                foreach (var (v, token) in appends)
                    sb.Append(v.F.Key).Append('=').Append(token).Append(nl);
                byte[] block = enc.GetBytes(sb.ToString());
                patches.Add(new BytePatch(insertPos, insertPos, block));
            }

            patches.Sort((a, b) => a.Start != b.Start ? a.Start.CompareTo(b.Start) : a.End.CompareTo(b.End));

            using var output = new MemoryStream(raw.Length + 256);
            int cursor = 0;
            foreach (var p in patches)
            {
                if (p.Start < cursor) throw new IOException(T("配置行区间重叠，无法安全写回 ") + schema.Name);
                if (p.Start > cursor) output.Write(raw, cursor, p.Start - cursor);
                if (p.Start == p.End && p.Replacement.Length > 0 && output.Length > 0 && !EndsWithNewline(output, enc))
                    output.Write(enc.GetBytes(nl));
                if (p.Replacement.Length > 0) output.Write(p.Replacement);
                cursor = p.End;
            }
            if (cursor < raw.Length) output.Write(raw, cursor, raw.Length - cursor);

            byte[] after = output.ToArray();
            var verify = new IniSnapshot(after, schema);
            if (verify.Error != null) throw new IOException(schema.Name + " " + verify.Error);
            foreach (var v in group)
                if (!verify.Entries.TryGetValue(v.F.Key, out var rows) || rows.Count != 1 ||
                    rows[0].ParseRaw(v.F, false) != v.Current || rows[0].ParseRaw(v.F, true) != v.Current)
                    throw new IOException(T("新值解析不一致 ") + v.F.Key);
            files.Add(new(schema.Name, raw, after, Relative: version.Layout.Ini[schema.Name].Relative));
        }

        string? notice = notices.Count > 0 ? string.Join("\n", notices.Distinct()) : null;
        return new(version.DirectoryPath, engine, files.ToArray(), version.Layout.EnginePath, notice);
    }

    /// <summary>
    /// Rewrites existing INI files onto the target-language default template while preserving
    /// every known key's effective value from the player's current INI and preserving any
    /// unknown custom keys at the end of the file.
    /// </summary>
    public static SavePlan CreateCommentLanguageRewrite(Draft draft, string targetLang)
    {
        if (draft.Version is not { } version)
            throw new IOException(T("请先定位游戏目录或配置副本。"));
        string engine = version.EngineState == "Current" && !string.IsNullOrEmpty(version.Sha256)
            ? version.Sha256
            : "";
        var asm = typeof(SavePlan).Assembly;
        var files = new List<Replacement>();
        bool isZh = string.Equals(targetLang, L10n.ZhCode, StringComparison.OrdinalIgnoreCase);

        foreach (var schema in Catalog.Load().Files.Values)
        {
            if (!draft.Files.TryGetValue(schema.Name, out var snap) || snap.State != "Present")
                continue;
            byte[] before = snap.Bytes.ToArray();
            byte[] template = L10n.ReadDefaultIniBytes(asm, schema.Name, targetLang);
            var tplSnap = new IniSnapshot(template, schema);
            if (tplSnap.State != "Present")
                throw new IOException(T("默认模板损坏：{0}", schema.Name));

            // Collect player's current raw tokens for known keys and preserve any unknown key lines.
            var playerTokens = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            foreach (var (k, rows) in snap.Entries)
            {
                if (rows.Count == 0 || !schema.Fields.TryGetValue(k, out var field)) continue;
                var keeper = rows[^1];
                decimal? parsed = keeper.ParseRaw(field, true) ?? keeper.ParseRaw(field, false);
                if (parsed.HasValue && field.CanWriteRaw(parsed.Value))
                    playerTokens[k] = parsed.Value.ToString("0.############################", CultureInfo.InvariantCulture);
                else if (!string.IsNullOrWhiteSpace(keeper.Token))
                    playerTokens[k] = keeper.Token;
            }

            var unknownLines = new List<string>();
            {
                string srcText = snap.TextEncoding.GetString(before).TrimStart('\uFEFF');
                string curSection = "";
                using var reader = new StringReader(srcText);
                while (reader.ReadLine() is string rawLine)
                {
                    string trimmed = rawLine.Trim();
                    if (trimmed.Length == 0 || trimmed[0] is ';' or '#') continue;
                    if (trimmed[0] == '[' && trimmed.Contains(']'))
                    {
                        curSection = trimmed[1..trimmed.IndexOf(']')].Trim();
                        continue;
                    }
                    int eq = trimmed.IndexOf('=');
                    if (eq <= 0) continue;
                    string key = trimmed[..eq].Trim();
                    if (!string.Equals(curSection, schema.Section, StringComparison.OrdinalIgnoreCase) ||
                        !schema.Fields.ContainsKey(key))
                    {
                        unknownLines.Add(rawLine);
                    }
                }
            }

            // Patch template bytes with preserved player values.
            var enc = tplSnap.TextEncoding;
            var patches = new List<BytePatch>();
            foreach (var (k, token) in playerTokens)
            {
                if (!tplSnap.Entries.TryGetValue(k, out var tplRows) || tplRows.Count == 0) continue;
                var targetRow = tplRows[^1];
                if (!string.Equals(targetRow.Token, token, StringComparison.Ordinal))
                    patches.Add(new BytePatch(targetRow.Offset, targetRow.Offset + targetRow.Length, enc.GetBytes(token)));
            }
            patches.Sort((a, b) => a.Start != b.Start ? a.Start.CompareTo(b.Start) : a.End.CompareTo(b.End));

            using var output = new MemoryStream(template.Length + 256);
            int cursor = 0;
            foreach (var p in patches)
            {
                if (p.Start < cursor) throw new IOException(T("配置行区间重叠，无法安全写回 {0}", schema.Name));
                if (p.Start > cursor) output.Write(template, cursor, p.Start - cursor);
                output.Write(p.Replacement);
                cursor = p.End;
            }
            if (cursor < template.Length) output.Write(template, cursor, template.Length - cursor);

            if (unknownLines.Count > 0)
            {
                string nl = "\r\n";
                if (!EndsWithNewline(output, enc)) output.Write(enc.GetBytes(nl));
                string hdr = isZh
                    ? $"{nl}; --- 保留的原文件自定义项 ---{nl}"
                    : $"{nl}; --- Preserved custom keys from previous INI ---{nl}";
                output.Write(enc.GetBytes(hdr));
                foreach (string ul in unknownLines)
                    output.Write(enc.GetBytes(ul + nl));
            }

            byte[] after = output.ToArray();
            var verify = new IniSnapshot(after, schema);
            if (verify.Error != null) throw new IOException(schema.Name + " " + verify.Error);
            foreach (var (k, _) in playerTokens)
            {
                if (!schema.Fields.TryGetValue(k, out var f)) continue;
                var oldVal = snap.Entries[k][^1].ParseRaw(f, true) ?? snap.Entries[k][^1].ParseRaw(f, false);
                var newVal = verify.Entries.TryGetValue(k, out var vr) && vr.Count > 0
                    ? (vr[^1].ParseRaw(f, true) ?? vr[^1].ParseRaw(f, false))
                    : null;
                if (oldVal != newVal)
                    throw new IOException(T("注释转换前后键值不一致：{0}/{1}", schema.Name, k));
            }

            if (!before.AsSpan().SequenceEqual(after))
                files.Add(new(schema.Name, before, after, Relative: version.Layout.Ini[schema.Name].Relative));
        }

        return new(version.DirectoryPath, engine, files.ToArray(), version.Layout.EnginePath);
    }
}
