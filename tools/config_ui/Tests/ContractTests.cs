using System.IO;
using System.Security.Cryptography;

static class ContractTests
{
    internal static void Run(string path)
    {
        static void Check(bool valid)
        {
            if (!valid) throw new InvalidDataException("contract mismatch");
        }
        var catalog = Catalog.Load();
        var local = catalog.Contract;
        var hash = Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(path)));
        var actual = EngineContract.Read(path, hash) ?? throw new InvalidDataException("missing .srcfg");
        var temp=Directory.CreateTempSubdirectory("sr-contract-");
        try {
            string sub=Directory.CreateDirectory(Path.Combine(temp.FullName,"scripts","custom")).FullName;
            string renamed=Path.Combine(sub,"other.dll");
            byte[] bytes=File.ReadAllBytes(path);
            File.WriteAllBytes(renamed,[..bytes,1]);
            Check(EngineContract.Candidate(renamed));
            Check(PluginTools.InstallInventory(temp.FullName,"SR_Plugin").Single() is { IsEngine:true, Known:null });
            var headers=new System.Reflection.PortableExecutable.PEReader(new MemoryStream(bytes));
            using (headers) {
                var section=headers.PEHeaders.SectionHeaders.Single(s=>s.Name==".srcfg");
                bytes[section.PointerToRawData]=0;
            }
            File.WriteAllBytes(renamed,bytes);
            Check(EngineContract.Candidate(renamed) &&
                EngineContract.Read(renamed,Convert.ToHexString(SHA256.HashData(bytes)))==null);
            File.WriteAllText(renamed,"external host");
            Check(!EngineContract.Candidate(renamed));
        } finally { temp.Delete(true); }
        Check(catalog.Current.Sha256 == "" && EngineContract.Read(path, "") == null);
        Check(EngineContract.Parse("{}"u8) == null && EngineContract.Parse("{\"Format\":1,\"Format\":2}"u8) == null);
        Check(actual.CanRescue("standard","") && actual.CanRescue("normal",local.TrialSchema!));
        Check(!local.Accepts(null) && !local.Accepts(actual with { Interface = 2 }));
        Check(!PluginTools.DevelopmentDifferences(actual,local).Any());
        Check(PluginTools.DevelopmentDifferences(actual,local with { Interface=2 }).Any());
        foreach (var schema in catalog.Files.Values)
        {
            using var resource = typeof(Catalog).Assembly.GetManifestResourceStream(
                Path.GetFileNameWithoutExtension(schema.Name) + ".default.ini");
            Check(resource is { Length: > 0 });
            foreach (var key in schema.Fields.Keys)
            {
                Check(local.Supports(actual, schema.Name, key));
                Check(local.Supports(actual with { Build = "12345678" }, schema.Name, key));
            }
            var fields = actual.Files[schema.Name];
            fields.Add("AdditionalKey", new string('A', 64));
            fields["Enabled"] = new string('0', 64);
            var differences=PluginTools.DevelopmentDifferences(actual,local).ToArray();
            Check(differences.Any(d=>d.Contains(schema.Name) && d.Contains("AdditionalKey")));
            Check(differences.Any(d=>d.Contains(schema.Name) && d.Contains("Enabled")));
            Check(!local.Supports(actual, schema.Name, "Enabled"));
            Check(!local.Supports(actual, schema.Name, "AdditionalKey"));
            Check(local.Supports(actual, schema.Name, schema.Fields.Keys.First(k => k != "Enabled")));
        }
    }
}
