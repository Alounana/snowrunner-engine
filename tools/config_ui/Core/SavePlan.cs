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
        if (Missing) return Target + "（文件缺失，将从备份恢复）\n" + Encoding.UTF8.GetString(After);
        var a = Lines(Before);
        var b = Lines(After);
        var result = new StringBuilder(Target + "\n");
        for (int i = 0; i < Math.Max(a.Length, b.Length); i++)
            if (a.ElementAtOrDefault(i) != b.ElementAtOrDefault(i))
                result.AppendLine($"{i+1}  {a.ElementAtOrDefault(i) ?? "（无）"} → {b.ElementAtOrDefault(i) ?? "（删除）"}");
        return result.ToString();
    }
}

record SavePlan(string Root, string EngineHash, Replacement[] Files, string EnginePath = "SR_Engine.asi")
{
    public static SavePlan Create(Draft draft)
    {
        if (draft.Version is not { ReadOnly: false, Sha256: string engine } version)
            throw new IOException("请选择已识别的引擎副本。");
        var files = new List<Replacement>();
        foreach (var group in draft.Changes.GroupBy(v => v.Schema))
        {
            var schema = group.Key;
            byte[] raw = draft.Files[schema.Name].Bytes.ToArray();
            using var output = new MemoryStream();
            int cursor = 0;
            foreach (var v in group.OrderBy(v => v.Append ? int.MaxValue : v.Rows.Single().Offset))
            {
                if (!(v.Append ? v.CanAppend : v.Available) || !v.F.CanWrite(v.Current))
                    throw new InvalidDataException(v.F.Key);
                string token = v.Current.ToString("0.############################", CultureInfo.InvariantCulture);
                if (!v.Append)
                {
                    var row = v.Rows.Single();
                    output.Write(raw, cursor, row.Offset - cursor);
                    output.Write(Encoding.ASCII.GetBytes(token));
                    cursor = row.Offset + row.Length;
                    continue;
                }
                output.Write(raw, cursor, raw.Length - cursor);
                cursor = raw.Length;
                int first = Array.FindIndex(raw, b => b is 10 or 13);
                string nl = first < 0 ? "\r\n" : raw[first] == 10 ? "\n" :
                    raw.ElementAtOrDefault(first + 1) == 10 ? "\r\n" : "\r";
                if (output.Length > 0 && output.GetBuffer()[output.Length - 1] is not (10 or 13))
                    output.Write(Encoding.ASCII.GetBytes(nl));
                output.Write(Encoding.ASCII.GetBytes(v.F.Key + "=" + token + nl));
            }
            output.Write(raw, cursor, raw.Length - cursor);
            byte[] after = output.ToArray();
            var verify = new IniSnapshot(after, schema);
            if (verify.Error != null) throw new IOException(schema.Name + " " + verify.Error);
            foreach (var v in group)
                if (!verify.Entries.TryGetValue(v.F.Key, out var rows) || rows.Count != 1 ||
                    rows[0].Parse(v.F, false) != v.Current || rows[0].Parse(v.F, true) != v.Current)
                    throw new IOException("新值解析不一致 " + v.F.Key);
            files.Add(new(schema.Name, raw, after, Relative: version.Layout.Ini[schema.Name].Relative));
        }
        return new(version.DirectoryPath, engine, files.ToArray(), version.Layout.EnginePath);
    }
}
