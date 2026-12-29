using System.IO;
using System.Reflection;
using System.Text;

internal static partial class PluginTools
{
    internal static string Differences(ConfigLayout layout, string destination, string[] names,
        string? exported = null, SavePlan? plan = null)
    {
        var handles = new List<FileStream>();
        try
        {
            var catalog = Catalog.Load();
            catalog.Contract.RequireComplete(layout, names);
            var notes = new List<string> { T("基准为当前工具内嵌的 Schema 默认配置，已核对引擎字段声明") };
            var warnings = new List<string>();
            var files = new Dictionary<string,string>();
            int count = 0;
            foreach (var (section,schema) in catalog.Files)
            {
                string name = schema.Name;
                if (!names.Contains(name, Names)) continue;
                string path = exported == null ? layout.Target(name) : Path.Combine(exported,name);
                var input = OpenReadShared(path);
                handles.Add(input);
                if (input.Length > 4194304) throw new IOException(name + T(" 超过大小限制"));
                var raw = new byte[input.Length];
                input.ReadExactly(raw);
                var changed = plan?.Files.FirstOrDefault(f => f.Name == name);
                if (changed != null && Replacement.Hash(raw) != changed.New) throw new IOException(name + T(" 保存后又有变化"));
                string resource = Path.GetFileNameWithoutExtension(name) + ".default.ini";
                using var original = Assembly.GetExecutingAssembly().GetManifestResourceStream(resource)
                    ?? throw new IOException(T("缺少基准 ") + resource);
                using var buffer = new MemoryStream();
                original.CopyTo(buffer);
                var baseline = new IniSnapshot(buffer.ToArray(),schema);
                if (baseline.State != "Present") throw new IOException(T("默认文件损坏 ") + name);
                notes.Add(T("{0} 默认 SHA256 {1}  本次 {2}", name, baseline.Fingerprint, Replacement.Hash(raw)));
                var snapshot = new IniSnapshot(raw,schema);
                if (snapshot.State != "Present") { warnings.Add(name + " " + snapshot.Error); continue; }
                // Assign each entry to its actual section before comparing. Do not merge names across sections.
                var sections = new Dictionary<int,string>();
                string current = "";
                int line = 0;
                using var reader = new StringReader(Encoding.UTF8.GetString(raw).TrimStart('\uFEFF'));
                while (reader.ReadLine() is string text)
                {
                    line++;
                    text = text.Trim();
                    if (text.Length == 0 || text[0] is ';' or '#') continue;
                    if (text[0] == '[') { current = text.Contains(']') ? text[1..text.IndexOf(']')].Trim() : ""; continue; }
                    if (!text.Contains('=') || !text[..text.IndexOf('=')].All(char.IsAscii))
                        warnings.Add(T("{0} 第 {1} 行无法识别", name, line));
                    sections[line] = current;
                }
                var body = new StringBuilder();
                foreach (var (key,rows) in snapshot.Entries)
                {
                    var selected = rows.Where(r => Names.Equals(sections.GetValueOrDefault(r.Line),section)).ToArray();
                    if (selected.Length != rows.Count) warnings.Add(T("{0} {1} 节名不匹配", name, key));
                    string canonical = schema.Fields.Keys.FirstOrDefault(k => Names.Equals(k,key)) ?? "";
                    if (selected.Length != 1 || !schema.Fields.TryGetValue(canonical,out var field) ||
                        !baseline.Entries.TryGetValue(canonical,out var defaults) || defaults.Count != 1 ||
                        defaults[0].Parse(field,true) is not decimal normal || selected[0].Parse(field,true) is not decimal value ||
                        selected[0].Parse(field,false) != value)
                    {
                        warnings.Add(T("{0} {1} 未知、重复、缺少基准或值无效", name, key));
                        continue;
                    }
                    if (field.Normalize((float)value) == field.Normalize((float)normal)) continue;
                    body.AppendLine($"{canonical}={selected[0].Token}");
                    count++;
                }
                if (body.Length > 0) files[name] = $"[{section}]\r\n{body}";
            }
            if (notes.Count != names.Length + 1) throw new IOException(T("比较范围与配置目录不符"));
            string status = warnings.Count > 0 ? T("差异部分完成，已识别 {0} 项，未比较项见摘要", count) :
                count == 0 ? T("与默认一致，0 项改动") : T("相对默认文件改动 {0} 项", count);
            var parent = Path.GetDirectoryName(destination)!;
            Directory.CreateDirectory(parent);
            string stage = destination + "." + Guid.NewGuid().ToString("N") + ".partial";
            string absolute = Path.GetFullPath(stage);
            string native = absolute.StartsWith(@"\\?\",StringComparison.Ordinal) ? absolute :
                absolute.StartsWith(@"\\",StringComparison.Ordinal) ? @"\\?\UNC\" + absolute[2..] : @"\\?\" + absolute;
            if (!CreateDirectoryW(native,IntPtr.Zero))
                throw new IOException(T("无法建立差异暂存目录 ") + System.Runtime.InteropServices.Marshal.GetLastWin32Error());
            NoLinkWithin(stage, parent);
            files[T("摘要.txt")] = string.Join("\r\n",new[]{status}.Concat(notes).Concat(warnings));
            foreach (var (name,text) in files)
            {
                using var output = new FileStream(Path.Combine(stage,name),FileMode.CreateNew,FileAccess.Write,FileShare.None);
                output.Write(Encoding.UTF8.GetBytes(text));
                output.Flush(true);
            }
            foreach (var (name,text) in files)
                if (FileIdentity(Path.Combine(stage,name)).Hash != Replacement.Hash(Encoding.UTF8.GetBytes(text)))
                    throw new IOException(T("差异文件校验失败 ") + name);
            Directory.Move(stage,destination);
            return status + "\n" + destination;
        }
        catch (Exception ex) { return T("完整配置已保留，差异未完成。修正后请重新导出。\n") + ex.Message; }
        finally { foreach (var h in handles) h.Dispose(); }
    }
}
