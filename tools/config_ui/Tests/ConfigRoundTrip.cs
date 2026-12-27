#if ROUNDTRIP
using System.IO;

static class ConfigRoundTrip
{
    static decimal Alternate(Value v)
    {
        var f = v.F;
        return f.Allowed.Select(i => (decimal)i).Concat(new decimal[] {
            0, 1, 2, .25m, (decimal)f.Min, (decimal)f.Max, (decimal)f.Max - 1, f.RateFloor
        }).First(n => n != v.Opening && f.CanWrite(n));
    }

    public static void Run(string root)
    {
        foreach (var folder in Directory.GetDirectories(root))
        {
            void Check(bool ok, string key)
            {
                if (!ok) throw new InvalidOperationException(folder + " / " + key);
            }
            string bin = Directory.CreateDirectory(Path.Combine(folder, "copy")).FullName;
            string config = PluginTools.ConfigFixture(bin, Path.Combine(folder, "SR_Engine.asi"));
            File.Delete(Path.Combine(bin, "SnowRunner.exe"));
            foreach (string ini in Directory.GetFiles(folder, "*.ini"))
                File.Copy(ini, Path.Combine(config, Path.GetFileName(ini)));
            var copy = new ConfigCopy(bin);
            var draft = copy.Read();
            Check(draft.Version!.EngineState == "Current", "version");
            var original = draft.Files.ToDictionary(p => p.Key, p => p.Value.Bytes.ToArray());
            var catalog = Catalog.Load();
            var expected = catalog.Files.Values.SelectMany(s => s.Fields.Keys.Select(k => (s.Section, k)));
            Check(draft.Values.Keys.ToHashSet().SetEquals(expected), "catalog");

            foreach (var v in draft.Values.Values)
            {
                Check(v.Available == (v.Rows.Length == 1) && v.CanAppend == (v.Rows.Length == 0), v.F.Key);
                draft.Set(v, Alternate(v), v.CanAppend);
            }
            Check(draft.Changes.Count() == draft.Values.Count, "edits");
            var store = copy.Store();
            var group = store.Commit(SavePlan.Create(draft))!;
            var saved = draft;
            draft = copy.Read();
            var reopened = draft;
            Check(reopened != saved && reopened.Version!.EngineState == "Current", "reload folder");
            foreach (var (key, prior) in saved.Values)
                Check(reopened.Values[key].Current == prior.Current, prior.F.Key);
            Check(!reopened.Changes.Any() && !reopened.CanUndo && SavePlan.Create(reopened).Files.Length == 0, "reopen");
            using var output = new StreamWriter(Path.Combine(folder, "values.tsv"));
            foreach (var schema in saved.Values.Values.Select(v => v.Schema).Distinct())
            {
                var name = schema.Name;
                File.Copy(Path.Combine(config, name), Path.Combine(folder, name + ".saved"));
                var cold = saved.Preview(schema);
                var hot = saved.Preview(schema, true);
                foreach (var key in schema.Fields.Keys)
                {
                    var v = saved.Values[(schema.Section, key)];
                    var read = reopened.Values[(schema.Section, key)];
                    if (v.Changed)
                        Check(read.Available && read.Cold == v.Current && read.Hot == v.Current, key);
                    else Check(v.Rows.Select(r => r.Token).SequenceEqual(read.Rows.Select(r => r.Token)), key);
                    string action = v.Append ? "append" : v.Changed ? "edit" : "locked";
                    output.WriteLine(FormattableString.Invariant($"{name}\t{key}\t{action}\t{v.Current}\t{cold[key]:R}\t{hot[key]:R}"));
                }
            }
            var restore = store.Preview(group, false);
            Check(restore.Files.Length == original.Count && store.Commit(restore) != null, "restore");
            draft = copy.Read();
            Check(!draft.Changes.Any() && !store.Groups(true).Any() && store.Groups(false).Length == 2, "groups");
            foreach (var (name, bytes) in original)
                Check(draft.Files[name].Bytes.Span.SequenceEqual(bytes), name);
        }
    }
}
#endif
