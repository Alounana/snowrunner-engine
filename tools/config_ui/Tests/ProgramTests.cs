using System.IO;

internal static partial class PluginTools
{
    internal static void ProgramTests()
    {
        static void Check(bool ok,string where) { if (!ok) throw new Exception(where); }
        static void Fails(Action action) {
            try { action(); } catch (IOException) { return; }
            throw new Exception("missing failure");
        }
        string boundary=new string('界',259-@"\Runtime\SR_Engine.disabled".Length);
        const string special=@"库 [1] & (2)! $test ' 中文";
        string probe=InspectInstall(Path.Combine(Environment.SystemDirectory,"WindowsPowerShell","v1.0"),
            "param($GameBin,$Entry,$HostFolder,[switch]$NonInteractive,[switch]$DryRun)\n"+
            "[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false); "+
            "Write-Output \"测试/$GameBin/$Entry/$HostFolder/$NonInteractive/$DryRun\""+new string(' ',100000),
            special,special,new("HostedAsi","plugins")).GetAwaiter().GetResult();
        Check(probe=="测试/"+special+"/HostedAsi/plugins/True/True","preview pipe "+probe);
        CheckLaunchPath(boundary);
        Fails(()=>CheckLaunchPath(boundary+"x"));
        LoadTrial.CheckPaths(@"C:\中文 [A]& (B)!");
        Fails(()=>LoadTrial.CheckPaths(boundary));
        Check(!SupportedProxyTarget(Proxy) && !SupportedProxyTarget("WINMM.DLL") &&
            SupportedProxyTarget("hid.dll") && SupportedProxyTarget("iphlpapi.dll") && !SupportedProxyTarget("dbghelp.dll") &&
            SupportedProxyTarget("version.dll") && SupportedProxyTarget("dinput8.dll"),"package name is not a target");
        var localHost=new Stamp("1-2-3",new string('A',64));
        Check(ProxyWriteAllowed(false,true,localHost.Id,localHost),"own entry");
        Check(!ProxyWriteAllowed(false,true,"1-2-4",localHost),"same hash replacement host");
        Check(!ProxyWriteAllowed(true,false,null,localHost) && !ProxyWriteAllowed(false,false,null,null),
            "unowned host stays unowned after removal");
        Check(ProxyWriteAllowed(true,false,null,null) && ProxyWriteAllowed(false,true,null,null),"new or missing own entry");
        RescueUpdateTests();
        var priorContract = Catalog.Load().Contract;
        var next = priorContract with { Build = priorContract.Build=="ABCDEF01" ? "12345678" : "ABCDEF01" };
        var file = priorContract.Files.First(f=>f.Value.Count>=2);
        var key = file.Value.Keys.First();
        var unchangedKey = file.Value.Keys.Skip(1).First();
        Check(!DevelopmentDifferences(priorContract,next).Any() && priorContract.Supports(next,file.Key,key),
            "compatible independent build");
        var newer = next with { Interface=next.Interface+1 };
        Check(!priorContract.Accepts(newer) && DevelopmentDifferences(priorContract,newer).Any(),"unknown interface");
        var changed = next with { Files = new(priorContract.Files) {
            [file.Key] = new(file.Value) { [key]="changed" }
        }};
        Check(!priorContract.Supports(changed,file.Key,key) && priorContract.Supports(changed,file.Key,unchangedKey)
            && DevelopmentDifferences(priorContract,changed).Single().Contains(key),"field mismatch stays local");
        Check(!priorContract.Accepts(null) && !priorContract.Supports(next,file.Key,"__unknown__"),"missing evidence");
        if (Catalog.Load().Current.Sha256!="") {
            if (File.Exists("dist/SnowRunner_pristine.exe"))
                Check(GameEvidence==Digest("dist/SnowRunner_pristine.exe"),"game evidence");
            foreach (string name in new[]{EngineName,Proxy,HidPayload,IpPayload}) {
                var payload=EmbeddedProgram(name);
                if (IsProxyPayload(name))
                    foreach (string role in new[]{Proxy,HidPayload,IpPayload})
                        Check(ProxyImage(payload.Bytes,role)==(role==name),"proxy payload identity "+role);
                Check(ProgramRole(Path.GetFullPath(Path.Combine("build",name)),name,payload.Hash),name);
            }
        }
        const string home="SR_Plugin", first=@"SR_Plugin\SR_Engine.asi", second=@"SR_Plugin\SRConfig.exe";
        var temp = Directory.CreateTempSubdirectory("sr-program-ut-");
        try {
            string bin=temp.FullName, root=Path.Combine(bin,home);
            CheckLocalWrites(bin);
            string pending=JournalPath(bin,home), engine=Path.Combine(bin,first), front=Path.Combine(bin,second);
            string personal=Path.Combine(root,@"Config\personal.ini");
            Directory.CreateDirectory(Path.GetDirectoryName(personal)!);
            Directory.CreateDirectory(Path.Combine(root,"Backups"));
            Directory.CreateDirectory(Path.Combine(root,"Runtime"));
            Persist(engine,[1]);
            Persist(front,[2]);
            Persist(personal,[3]);
            string host=Path.Combine(bin,"version.dll");
            Persist(host,"external host"u8.ToArray());
            var inventory=InstallInventory(bin,home);
            Fails(()=>RebuildRoute(bin,home,inventory,""));
            using (var existing=RebuildRoute(bin,home,inventory,first))
                Check(existing.RootElement.GetProperty("files").EnumerateArray().All(row=>
                    row.GetProperty("rel_dest").GetString()!="version.dll"),"external host excluded");
            Check(File.ReadAllText(host)=="external host","host untouched");
            File.Delete(host);
            if (Catalog.Load().Current.Sha256!="") {
                string ip=Path.Combine(bin,"IPHLPAPI.dll"), externalInput=Path.Combine(bin,"dinput8.dll");
                Persist(ip,EmbeddedProgram(IpPayload).Bytes);
                Persist(externalInput,"external host"u8.ToArray());
                var mixed=InstallInventory(bin,home);
                using var inferred=RebuildRoute(bin,home,mixed,"");
                Check(inferred.RootElement.GetProperty("proxy_entry").GetString()=="iphlpapi.dll" &&
                    inferred.RootElement.GetProperty("files").EnumerateArray().All(row=>
                        !row.GetProperty("owned").GetBoolean() && row.GetProperty("rel_dest").GetString()!="dinput8.dll"),
                    "infer one unowned proxy beside external host");
                Fails(()=>RebuildRoute(bin,home,mixed,first));
                Persist(host,EmbeddedProgram(Proxy).Bytes);
                Fails(()=>RebuildRoute(bin,home,InstallInventory(bin,home),""));
                File.Delete(host);
                File.Delete(externalInput);
                File.Delete(ip);
            }
            Persist(Path.Combine(bin,"POWRPROF.dll"),"external"u8.ToArray());
            Persist(host,"other"u8.ToArray());
            var powerOnly = new PluginFile[] { new("POWRPROF.dll", "foreign", null) };
            Fails(()=>RebuildRoute(bin,home,powerOnly,first));
            using (var alternateHost=RebuildRoute(bin,home,[..powerOnly, new("version.dll","other",null)],first))
                Check(alternateHost.RootElement.GetProperty("proxy_entry").GetString()=="","other host remains external");
            using (var kept=RebuildRoute(bin,home,[..powerOnly, new(first,"existing",null)],first))
                Check(kept.RootElement.GetProperty("engine_path").GetString()==first,"existing engine remains usable");
            File.Delete(host);
            File.Delete(Path.Combine(bin,"POWRPROF.dll"));
            // A name is only a candidate. No record, one copy, a bad sibling and contradictory copies.
            string a=Path.Combine(root,@"Runtime\layout.json"), b=Path.Combine(root,@"Runtime\installed.json");
            Persist(Path.Combine(bin,"SnowRunner.exe"),[]);
            // Both roots remain writable. Local discovery must not use the old recorded absolute path.
            string moved=Path.Combine(bin,"移动 [1] & (2)!"), nested=Path.Combine(moved,"plugins",home);
            Directory.CreateDirectory(nested);
            Persist(Path.Combine(moved,"SnowRunner.exe"),[]);
            Check(LocalGame(nested)!.Single()==moved && LocalGame(root)!.Single()==bin,"local terminal");
            Check(FindGames([bin,moved,bin]).Length==2,"ambiguous roots");
            var deep=Path.Combine(moved,new string('界',100),new string('x',100),"Backups");
            Directory.CreateDirectory(deep);
            string src=Path.Combine(deep,"before.bin"), dst=Path.Combine(deep,"after.bin");
            Check(src.Length>260,"long fixture");
            Persist(src,[7]);
            var fileStamp=ProgramStamp(src)!;
            var shift=new Relocation(src,dst,fileStamp.Id,fileStamp.Hash);
            MoveChecked(shift,false);
            MoveChecked(shift,true);
            Expect(src,fileStamp);
            var unknown=ResolveConfig(bin);
            Check(unknown.State=="Unknown" && unknown.Ini.Values.All(i=>i.Missing),"unknown engine and missing INIs");
            Check(Compatibility.Inspect(bin).Files.Values.All(f=>f.State=="Missing"),"missing vs unreadable");
            using (var rebuilt=RebuildRoute(bin,home,[],"")) {
                var good=System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(rebuilt.RootElement);
                foreach (var (single,sibling) in new[]{(a,b),(b,a)}) {
                    Persist(single,good);
                    var found=ResolveLayout(bin);
                    Check(found.Mode=="proxy" && Path.Combine(bin,found.Receipt)==single && !File.Exists(sibling),"single record");
                    string[] Snapshot() => Directory.EnumerateFileSystemEntries(bin,"*",SearchOption.AllDirectories)
                        .Order().Select(path=>path+" "+File.GetLastWriteTimeUtc(path).Ticks).ToArray();
                    var beforePreview=Snapshot();
                    var preview=UpdatePrograms(bin,"","RepairPrograms");
                    Check(UpdatePrograms(bin,"","RepairPrograms").Token==preview.Token &&
                        beforePreview.SequenceEqual(Snapshot()),"repeat preview created or touched files");
                    Check(preview.Report.Contains("补回缺失的安装记录") && !File.Exists(sibling),"preview only");
                    var package=Directory.CreateTempSubdirectory("sr-incomplete-");
                    try {
                        string manifest=Path.Combine(package.FullName,"RELEASE_MANIFEST.json");
                        Fails(()=>UpdatePrograms(bin,package.FullName,"Update"));
                        foreach (string? sample in new string?[] { null,"{","{}",
                            """{"steam_exe_sha256":"fake","build_id":"ignored","layout_version":2,"files":[]}""" }) {
                            if (sample!=null) File.WriteAllText(manifest,sample);
                            var fallback=UpdatePrograms(bin,package.FullName,"RepairPrograms");
                            Check(fallback.Report.Contains("整包跳过") && !fallback.Report.Contains("ignored")
                                && fallback.Report.Contains("补回缺失的安装记录") && fallback.Changed==preview.Changed
                                && !File.Exists(sibling),"discard entire rejected package");
                        }
                    } finally { package.Delete(true); }
                    using (File.Open(single,FileMode.Open,FileAccess.ReadWrite,FileShare.None))
                        Check(ResolveLayout(bin).RecordWarning != "", "locked receipt degrades to warning");
                    foreach (byte[] bad in new byte[][] { [],good[..^1],"{}"u8.ToArray(),"unknown"u8.ToArray() }) {
                        File.WriteAllBytes(sibling,bad);
                        Check(ResolveLayout(bin).RecordWarning != "", "damaged receipt degrades to warning");
                        // #36: RepairPrograms tolerates one-sided damaged receipt and plans rebuild instead of bricking.
                        var repairDamagedReceipt = UpdatePrograms(bin,"","RepairPrograms");
                        Check(repairDamagedReceipt.Changed && repairDamagedReceipt.Report.Contains("单边安装记录受损"),"repair single damaged receipt");
                        Check(File.ReadAllBytes(sibling).SequenceEqual(bad) && File.ReadAllBytes(single).SequenceEqual(good),"retain both during preview");
                    }
                    File.WriteAllText(sibling,rebuilt.RootElement.GetRawText().Replace("version.dll","winmm.dll"));
                    Check(ResolveLayout(bin).RecordWarning!="" && ResolveLayout(bin).Mode=="自动识别","conflicting routes");
                    if (Catalog.Load().Current.Sha256 != "") {
                        var repairConflicting = UpdatePrograms(bin,"","RepairPrograms");
                        Check(repairConflicting.Changed && repairConflicting.Report.Contains("重建安装记录"),"repair conflicting receipts");
                    } else {
                        // In tests-debug without embedded engine payload, rebuilding from conflicting receipts with a 1-byte dummy engine requires a package.
                        Fails(()=>UpdatePrograms(bin,"","RepairPrograms"));
                    }
                    File.Delete(sibling);
                    File.Delete(single);
                }
            }
            var stamp=ProgramStamp(engine)!;
            Check(OwnsProgram(true,stamp.Hash,stamp,true),"owned");
            Check(!OwnsProgram(false,stamp.Hash,stamp,true) && !OwnsProgram(true,stamp.Hash,stamp,false) &&
                !OwnsProgram(true,stamp.Hash,ProgramStamp(front)!,true),"preserve unknown and modified files");
            string parked=Path.Combine(root,"Runtime","SR_Engine.disabled");
            var move=new Relocation(engine,parked,stamp.Id,stamp.Hash);
            MoveChecked(move,false);
            Persist(engine,[9]);
            Fails(()=>MoveChecked(move,true));
            Expect(parked,stamp);
            Check(File.ReadAllBytes(engine)[0]==9,"occupied restore");
            File.Move(engine,engine+".keep");
            MoveChecked(move,true);
            Expect(engine,stamp);
            var removed=Path.Combine(root,"Runtime","removed.json");
            Persist(removed,[6]);
            var prior=ProgramStamp(removed);
            bool retired=false;
            Fails(()=>CommitPrograms(bin,home,[new(first,stamp,[4])],_=>[],
                at=>{if (at=="retired") { retired=true; throw new IOException(at); }},removed:prior));
            Check(retired,"reached retirement boundary");
            Expect(removed,prior);
            Expect(engine,stamp);
            CommitPrograms(bin,home,[new(first,stamp,[1])],_=>[],removed:prior);
            Expect(removed,null);
            using (var route=RebuildRoute(bin,home,[],"")) {
                var layout=route.RootElement;
                Check(layout.GetProperty("proxy_entry").GetString()=="version.dll","own route");
                Check(layout.GetProperty("files").EnumerateArray().All(f=>!f.GetProperty("owned").GetBoolean()),"no adoption");
            }
            Fails(()=>RebuildRoute(bin,home,[new("unknown.asi","",null)],""));
            Fails(()=>RebuildRoute(bin,home,[new(first,"",null),new(EngineName,"",null)],""));
            using (var route=RebuildRoute(bin,home,[new("unknown.asi","",null)],first))
                Check(route.RootElement.GetProperty("loader_origin").GetString()=="existing","explicit host");
            string backups=Path.Combine(root,"Backups");
            string relative=Path.Combine(home,@"Config\240Hz.ini");
            string iniPath=Path.Combine(bin,relative);
            foreach (byte[] bad in new byte[][] { [],[0xc3],"unknown"u8.ToArray() }) {
                File.WriteAllBytes(iniPath,bad);
                bool partial=false;
                Check(MissingSettings(bin,home,backups,[],[],()=>partial=true).Count==2 && partial,"isolated bad INI");
                Check(File.ReadAllBytes(iniPath).SequenceEqual(bad),"preserve bad INI");
            }
            using (File.Open(iniPath,FileMode.Open,FileAccess.ReadWrite,FileShare.None)) {
                Check(MissingSettings(bin,home,backups,[],[]).Count==2,"locked sibling");
                Check(!ResolveConfig(bin).Ini["240Hz.ini"].Missing,"locked vs absent");
            }
            File.Delete(iniPath);
            var defaults=MissingSettings(bin,home,backups,[],[]);
            Check(defaults.Count==3 && !File.Exists(Path.Combine(bin,relative)),"read-only default preview");
            byte[] ini="[240Hz]\r\n; personal\r\n"u8.ToArray();
            string group=Directory.CreateDirectory(Path.Combine(backups,"20261222")).FullName;
            string saved=Path.Combine(group,"240Hz.ini");
            Persist(saved,ini);
            Persist(Path.Combine(group,"saved.json"),System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(new {
                Engine=Sum([1]),EnginePath=first,WithScenes=true,
                Files=new[]{new {Name="240Hz.ini",Relative=relative,Old=Sum(ini),New=Sum([2])}}
            }));
            var restore=MissingSettings(bin,home,backups,[],[]).Single(f=>f.Target==relative);
            Check(restore.Bytes.SequenceEqual(ini),"personal before defaults");
            File.WriteAllBytes(saved,[9]);
            Fails(()=>SaveStore.VerifiedOriginal(group,relative));
            PublishMissing(bin,restore);
            Fails(()=>PublishMissing(bin,restore));
            Check(MissingSettings(bin,home,backups,[],[]).Count==2,"never replace existing INI");
            string receipt=Path.Combine(home,@"Runtime\layout.json");
            CommitPrograms(bin,home,[],_=>[new(receipt,null,[7])],rebuild:true);
            Check(File.ReadAllBytes(Path.Combine(bin,receipt))[0]==7,"metadata only");
            var original=ProgramStamp(engine);
            var other=ProgramStamp(front);
            Check(Difference(first,original,new Payload([1],"same"))==null,"identical");
            Check(Difference(second,other,null)==null,"omitted");
            Check(Difference(second,null,new Payload([1],"new")) is { Before:null },"new");
            List<Change> changes=[new(first,original,[4]),new(second,other,[5])];
            string Run(Action<string> inject) => CommitPrograms(bin,home,changes,_=>[],inject);
            string[] points=["ready","pending","park0","publish0","park1","publish1","verified"];
            foreach (string point in points) {
                bool hit=false;
                Fails(()=>Run(at=>{if (at==point) { hit=true; throw new IOException(point); }}));
                Check(hit && !File.Exists(pending),point);
                Expect(engine,original);
                Expect(front,other);
            }
            Fails(()=>CheckSlots(home,[@"SR_Plugin\Config\personal.ini"]));
            Fails(()=>CheckSlots(home,[@"..\unknown.dll"]));
            Fails(()=>CheckSlots(home,[first,first]));
            int count=Directory.GetDirectories(Path.Combine(root,"Backups")).Length;
            CommitPrograms(bin,home,[],_=>throw new Exception());
            Check(count==Directory.GetDirectories(Path.Combine(root,"Backups")).Length,"empty");
            using (UpdateLease(root)) Fails(()=>UpdateLease(root).Dispose());
            using (UpdateLease(root)) { }
            string runtimeDir=Path.Combine(root,"Runtime");
            var lastWrite=File.GetLastWriteTimeUtc(engine);
            foreach (var gate in new[]{"SR_Engine.disabled",Marker,"SR_Switch.v2","removal.pending"}) {
                string stop=Path.Combine(runtimeDir,gate);
                Fails(()=>Run(at=>{ if (at=="park0") Persist(stop,[7]); }));
                Expect(engine,null);
                Check(File.ReadAllBytes(stop)[0]==7 && File.Exists(pending),gate);
                Fails(()=>UpdatePrograms(bin,"","RecoverUpdate"));
                File.Delete(stop);
                var preview=UpdatePrograms(bin,"","RecoverUpdate");
                UpdatePrograms(bin,"","RecoverUpdate",preview.Token);
                Check(!UpdatePrograms(bin,"","RecoverUpdate").Changed,"repeat undo");
                Expect(engine,original);
            }
            string external=Path.Combine(Directory.CreateDirectory(Path.Combine(bin,@"OptiScaler\plugins")).FullName,EngineName);
            Fails(()=>Run(at=>{ if (at=="park0") Persist(external,[9]); }));
            Expect(engine,null);
            Fails(()=>UpdatePrograms(bin,"","RecoverUpdate"));
            Check(File.ReadAllBytes(external)[0]==9 && File.Exists(pending),"external engine kept");
            File.Delete(external);
            var retry=UpdatePrograms(bin,"","RecoverUpdate");
            Persist(external,[8]);
            Fails(()=>UpdatePrograms(bin,"","RecoverUpdate",retry.Token));
            Expect(engine,null);
            File.Delete(external);
            UpdatePrograms(bin,"","RecoverUpdate",retry.Token);
            Expect(engine,original);
            // #36: Same-content substitute (e.g. disk move / new FileId) and missing discarded *.new still allow RecoverUpdate.
            string hold=Path.Combine(root,"hold");
            string pauseGate=Path.Combine(runtimeDir,"SR_Switch.v2");
            string backup="";
            string discardedNew="";
            Fails(()=>Run(at=>{
                if (at!="retired") return;
                var review=ReviewUndo(bin,home,ProgramStamp(pending)!);
                string vaultDir=VaultPath(bin,home,review.Journal.Id);
                backup=Path.Combine(vaultDir,"0.old");
                discardedNew=Path.Combine(vaultDir,"0.new");
                File.Move(backup,hold);
                File.Copy(hold,backup);
                if (File.Exists(discardedNew)) File.Delete(discardedNew);
                Persist(pauseGate,[7]); // suspend automatic catch-block rollback so RecoverUpdate runs explicitly
            }));
            Check(File.Exists(pending),"update.pending retained while suspended");
            File.Delete(pauseGate);
            var movedRecover=UpdatePrograms(bin,"","RecoverUpdate");
            Check(movedRecover.Changed,"recover allowed after FileId change and missing .new");
            File.Delete(backup);
            File.Move(hold,backup);
            var stale=UpdatePrograms(bin,"","RecoverUpdate");
            var interrupted=ProgramStamp(pending)!;
            foreach (var stop in new[]{"unpublish1","restore1","unpublish0","restore0","reverting"}) {
                bool hit=false;
                Fails(()=>UndoProgram(bin,home,interrupted,boundary:at=>{
                    if (at==stop) { hit=true; throw new IOException(at); }
                }));
                Check(hit && File.Exists(pending),stop);
                Fails(()=>UpdatePrograms(bin,"","RecoverUpdate",stale.Token));
            }
            UndoProgram(bin,home,interrupted);
            Expect(engine,original);
            Expect(front,other);
            Check(File.GetLastWriteTimeUtc(engine)==lastWrite,"undo preserves original timestamp");
            string removalFile=Path.Combine(runtimeDir,"removed.json");
            Persist(removalFile,[8]);
            var priorRemoval=ProgramStamp(removalFile);
            Fails(()=>CommitPrograms(bin,home,changes,_=>[],at=>{
                if (at=="retired") Persist(removalFile,[9]);
            },removed:priorRemoval));
            Check(File.ReadAllBytes(removalFile)[0]==9 && File.Exists(pending),"later removal marker");
            File.Move(removalFile,Path.Combine(root,"later-removal"));
            var reentry=ProgramStamp(pending)!;
            Fails(()=>UndoProgram(bin,home,reentry,boundary:at=>{
                if (at=="reverting") throw new IOException(at);
            }));
            Expect(removalFile,priorRemoval);
            UndoProgram(bin,home,reentry);
            Expect(removalFile,priorRemoval);
            Expect(engine,original);
            Expect(front,other);
            File.Delete(removalFile);
            string outside=Path.Combine(root,"outside");
            Fails(()=>Run(at=>{
                if (at!="publish1") return;
                File.Move(front,outside);
                Persist(front,[9]);
                File.WriteAllBytes(personal,[6]);
                throw new IOException(at);
            }));
            var intent=ProgramStamp(pending)!;
            Fails(()=>UndoProgram(bin,home,intent));
            Check(File.ReadAllBytes(front)[0]==9,"outside");
            File.Move(front,Path.Combine(root,"preserved"));
            File.Move(outside,front);
            UndoProgram(bin,home,intent);
            Expect(engine,original);
            Expect(front,other);
            Check(File.ReadAllBytes(personal)[0]==6,"personal");
            changes=[new(first,original,[4])];
            CommitPrograms(bin,home,changes,_=>[]);
            Expect(front,other);
            int beforeCount=Directory.GetDirectories(Path.Combine(root,"Backups")).Length;
            var repeated=Difference(first,ProgramStamp(engine),new Payload([4],"repeat"));
            CommitPrograms(bin,home,repeated==null ? [] : [repeated],_=>throw new Exception());
            Check(beforeCount==Directory.GetDirectories(Path.Combine(root,"Backups")).Length,"repeat");
            original=ProgramStamp(engine);
            File.Move(front,Path.Combine(root,"omitted"));
            changes=[new(first,original,[8]),new(second,null,[5])];
            Fails(()=>Run(at=>{if (at=="verified") throw new IOException(at);}));
            Expect(front,null);
            bool done=false;
            Fails(()=>Run(at=>{if (at=="committed") { done=true; throw new IOException(at); }}));
            Check(done && !File.Exists(pending) && File.ReadAllBytes(engine)[0]==8 && File.ReadAllBytes(front)[0]==5,"commit");
            var source=new Payload([7,8,9],"source");
            CacheProgram(root,source);
            CacheProgram(root,source);
            Check(RestoreProgram(root,EngineName,source.Hash).Hash==source.Hash,"archive");
            string archive=Path.Combine(root,".Recovery",ArchiveName(source.Hash));
            var externalFallback=new Payload([1,2,3],"externalFallback");
            Check(RestoreProgram(root,EngineName,source.Hash,externalFallback).Source=="本地恢复包","cache before external");
            var notices=new List<string>();
            using (File.Open(archive,FileMode.Open,FileAccess.ReadWrite,FileShare.None))
                Check(RestoreProgram(root,EngineName,source.Hash,externalFallback,notices.Add)==externalFallback && notices.Count==1,"busy cache");
            File.WriteAllBytes(archive,[0]);
            Check(RestoreProgram(root,EngineName,source.Hash,externalFallback,notices.Add)==externalFallback && notices.Count==2,"broken cache");
            if (Catalog.Load().Current.Sha256!="") {
                Check(RestoreProgram(root,EngineName,source.Hash).Hash==Catalog.Load().Current.Sha256,"embedded after corruption");
                Check(RestoreProgram(root,Proxy,"").Hash==Catalog.Load().ProxyHash,"embedded without record");
            } else Fails(()=>RestoreProgram(root,EngineName,source.Hash));
            Check(RestoreProgram(root,EngineName,source.Hash,source)==source,"fallback");
            Check(File.ReadAllBytes(archive)[0]==0,"preserved");

            // Steam version gate for rebuild when engine is absent
            byte[] pe64 = new byte[0x400];
            pe64[0] = 0x4D; pe64[1] = 0x5A;
            BitConverter.GetBytes(0x80u).CopyTo(pe64, 0x3C);
            pe64[0x80] = 0x50; pe64[0x81] = 0x45;
            BitConverter.GetBytes((ushort)0x8664).CopyTo(pe64, 0x84);
            BitConverter.GetBytes((ushort)1).CopyTo(pe64, 0x86);
            BitConverter.GetBytes((ushort)0xF0).CopyTo(pe64, 0x94);
            BitConverter.GetBytes((ushort)0x0022).CopyTo(pe64, 0x96);
            BitConverter.GetBytes((ushort)0x020B).CopyTo(pe64, 0x98);
            string steamBin = Directory.CreateDirectory(Path.Combine(temp.FullName, "steam-rebuild", "Sources", "Bin")).FullName;
            string steamExe = Path.Combine(steamBin, "SnowRunner.exe");
            File.WriteAllBytes(steamExe, pe64);
            string peHash = Digest(steamExe);
            Check(IsPe64Executable(steamExe), "valid pe64 exe");
            Check(DetectGamePlatform(steamBin) == "Unknown", "unknown without steam api");
            Fails(() => VerifyUnknownSteamGame(steamBin, steamExe, peHash, new string('A', 64)));
            File.WriteAllText(Path.Combine(steamBin, "steam_api64.dll"), "");
            Check(DetectGamePlatform(steamBin) == "Steam", "steam with steam_api64");
            string warn = VerifyUnknownSteamGame(steamBin, steamExe, peHash, new string('A', 64));
            Check(warn.Contains("[WARN]") && warn.Contains(peHash) && warn.Contains(new string('A', 64)) && warn.Contains(steamBin), "unknown steam warning");
            if (Catalog.Load().Current.Sha256 != "") {
                string rebuildHome = Path.Combine(steamBin, home);
                Directory.CreateDirectory(Path.Combine(rebuildHome, "Runtime"));
                Directory.CreateDirectory(Path.Combine(rebuildHome, "Config"));
                var rebuildPlan = UpdatePrograms(steamBin, "", "RepairPrograms");
                Check(rebuildPlan.Report.Contains("[WARN]") && rebuildPlan.Report.Contains(peHash), "repair rebuild allows valid unknown steam pe64");
                File.WriteAllBytes(steamExe, "not-pe"u8.ToArray());
                Fails(() => UpdatePrograms(steamBin, "", "RepairPrograms"));
                File.WriteAllBytes(steamExe, pe64);
                File.Delete(Path.Combine(steamBin, "steam_api64.dll"));
                Fails(() => UpdatePrograms(steamBin, "", "RepairPrograms"));
                File.WriteAllText(Path.Combine(steamBin, "steam_api64.dll"), "");
            }
            File.WriteAllBytes(steamExe, "not-pe"u8.ToArray());
            Check(!IsPe64Executable(steamExe), "invalid pe64 rejected");
            Fails(() => VerifyUnknownSteamGame(steamBin, steamExe, Digest(steamExe), new string('A', 64)));
            string epicBin = Directory.CreateDirectory(Path.Combine(temp.FullName, "epic-rebuild", "en_us", "Sources", "Bin")).FullName;
            string epicExe = Path.Combine(epicBin, "SnowRunner.exe");
            File.WriteAllBytes(epicExe, pe64);
            Check(DetectGamePlatform(epicBin) == "Epic", "epic path detected");
            Fails(() => VerifyUnknownSteamGame(epicBin, epicExe, peHash, peHash));

            // Moved Steam directory recognized via PE64 delay/normal import table + MSStore + FreeCoexistProxies
            static byte[] BuildPe64WithImport(string dllName, bool delay)
            {
                byte[] b = new byte[0x600];
                b[0] = 0x4D; b[1] = 0x5A;
                BitConverter.GetBytes(0x80u).CopyTo(b, 0x3C);
                b[0x80] = 0x50; b[0x81] = 0x45;
                BitConverter.GetBytes((ushort)0x8664).CopyTo(b, 0x84);
                BitConverter.GetBytes((ushort)1).CopyTo(b, 0x86);
                BitConverter.GetBytes((ushort)0xF0).CopyTo(b, 0x94);
                BitConverter.GetBytes((ushort)0x0022).CopyTo(b, 0x96);
                BitConverter.GetBytes((ushort)0x020B).CopyTo(b, 0x98);
                BitConverter.GetBytes(16u).CopyTo(b, 0x98 + 108);
                int sec = 0x80 + 24 + 0xF0;
                BitConverter.GetBytes(0x400u).CopyTo(b, sec + 8);
                BitConverter.GetBytes(0x1000u).CopyTo(b, sec + 12);
                BitConverter.GetBytes(0x400u).CopyTo(b, sec + 16);
                BitConverter.GetBytes(0x200u).CopyTo(b, sec + 20);
                byte[] nameBytes = System.Text.Encoding.ASCII.GetBytes(dllName + "\0");
                nameBytes.CopyTo(b, 0x300);
                if (delay) {
                    BitConverter.GetBytes(0x1000u).CopyTo(b, 0x98 + 216);
                    BitConverter.GetBytes(0x40u).CopyTo(b, 0x98 + 220);
                    BitConverter.GetBytes(1u).CopyTo(b, 0x200);
                    BitConverter.GetBytes(0x1100u).CopyTo(b, 0x204);
                } else {
                    BitConverter.GetBytes(0x1000u).CopyTo(b, 0x98 + 120);
                    BitConverter.GetBytes(0x28u).CopyTo(b, 0x98 + 124);
                    BitConverter.GetBytes(0x1100u).CopyTo(b, 0x20C);
                }
                return b;
            }
            string movedSteamBin = Directory.CreateDirectory(Path.Combine(temp.FullName, "moved-copy", "Sources", "Bin")).FullName;
            string movedSteamExe = Path.Combine(movedSteamBin, "SnowRunner.exe");
            File.WriteAllText(Path.Combine(movedSteamBin, "EOSSDK-Win64-Shipping.dll"), "eos");
            File.WriteAllBytes(movedSteamExe, BuildPe64WithImport("steam_api64.dll", delay: true));
            Check(ReadPe64Imports(movedSteamExe) is { IsValidPe64: true, HasSteamApi: true }, "delay import steam_api64");
            Check(DetectGamePlatform(movedSteamBin) == "Steam", "moved steam recognized via delay import even with EOSSDK");
            string movedWarn = VerifyUnknownSteamGame(movedSteamBin, movedSteamExe, Digest(movedSteamExe), new string('A', 64));
            Check(movedWarn.Contains("移动 Steam 目录"), "moved steam warning note");
            File.WriteAllBytes(movedSteamExe, BuildPe64WithImport("XGameRuntime.dll", delay: false));
            Check(DetectGamePlatform(movedSteamBin) == "MSStore", "msstore detected via import");
            Fails(() => VerifyUnknownSteamGame(movedSteamBin, movedSteamExe, Digest(movedSteamExe), new string('A', 64)));
            Check(new InstallChoice("AutoCoexist").ManualProxy, "AutoCoexist is manual proxy");
            string slotsBin = Directory.CreateDirectory(Path.Combine(temp.FullName, "coexist-slots")).FullName;
            Check(string.Join(",", FreeCoexistProxies(slotsBin)) == "version,hid,iphlpapi,dinput8", "all free slots");
            File.WriteAllText(Path.Combine(slotsBin, "version.dll"), "ext");
            Directory.CreateDirectory(Path.Combine(slotsBin, "hid.dll"));
            Check(string.Join(",", FreeCoexistProxies(slotsBin)) == "iphlpapi,dinput8", "cascade skips occupied file and dir");
            Check(ResolveTrialNoHitChoice(slotsBin, new("Auto")).Entry == "iphlpapi", "trial no-hit falls back to first free own slot");
            Check(ResolveTrialNoHitChoice(slotsBin, new("NestedAsi", "plugins")).Entry == "NestedAsi", "trial no-hit preserves explicit hosted choice");
            File.WriteAllText(Path.Combine(slotsBin, "iphlpapi.dll"), "ext");
            File.WriteAllText(Path.Combine(slotsBin, "dinput8.dll"), "ext");
            Check(ResolveTrialNoHitChoice(slotsBin, new("Auto")).Entry == "Auto", "trial no-hit stays Auto when all own slots occupied");

            // #36: Real-structure Bin with vanilla game DLLs allows uninstalling own proxy, migrating FileId, and repairing 0-byte SR_Engine.asi.
            if (Catalog.Load().Current.Sha256 != "" || (File.Exists("build/SR_Engine.asi") && File.Exists("build/winmm.dll"))) {
                string realBin = Directory.CreateDirectory(Path.Combine(temp.FullName, "real-structure", "Sources", "Bin")).FullName;
                string realHome = Path.Combine(realBin, home);
                Directory.CreateDirectory(Path.Combine(realHome, "Runtime"));
                Directory.CreateDirectory(Path.Combine(realHome, "Config"));
                Directory.CreateDirectory(Path.Combine(realHome, "Backups"));
                File.WriteAllBytes(Path.Combine(realBin, "SnowRunner.exe"), BuildPe64WithImport("steam_api64.dll", delay: false));
                foreach (string vanilla in new[] { "steam_api64.dll", "fmod.dll", "fmodstudio.dll", "bink2w64.dll", "d3dcompiler_47.dll", "nvngx_dlss.dll", "oo2core_8_win64.dll" })
                    File.WriteAllBytes(Path.Combine(realBin, vanilla), "vanilla-game-runtime"u8.ToArray());
                var enginePayload = Catalog.Load().Current.Sha256 != ""
                    ? EmbeddedProgram(EngineName)
                    : new Payload(File.ReadAllBytes("build/SR_Engine.asi"), "本地构建");
                var proxyPayload = Catalog.Load().Current.Sha256 != ""
                    ? EmbeddedProgram(Proxy)
                    : new Payload(File.ReadAllBytes("build/winmm.dll"), "本地构建");
                string realEngine = Path.Combine(realHome, EngineName);
                string realProxy = Path.Combine(realBin, "version.dll");
                string realFront = Path.Combine(realHome, "SRConfig.exe");
                File.WriteAllBytes(realEngine, enginePayload.Bytes);
                File.WriteAllBytes(realProxy, proxyPayload.Bytes);
                File.Copy(Environment.ProcessPath!, realFront, true);
                CacheProgram(realHome, enginePayload);
                CacheProgram(realHome, proxyPayload);
                var eStamp = ProgramStamp(realEngine)!;
                var pStamp = ProgramStamp(realProxy)!;
                var fStamp = ProgramStamp(realFront)!;
                string buildId = EngineContract.Read(realEngine, eStamp.Hash)?.Build ?? Catalog.Load().Current.Build;
                var receiptObj = new {
                    state = "complete",
                    layout_version = 2,
                    mode = "proxy",
                    loader_origin = "own",
                    loader_version = "sr-universal",
                    proxy_entry = "version.dll",
                    engine_path = Path.Combine(home, EngineName),
                    engine_sha256 = eStamp.Hash,
                    build_id = buildId,
                    game_bin = realBin,
                    files = new[] {
                        new { rel_dest = Path.Combine(home, EngineName), sha256 = eStamp.Hash, file_id = eStamp.Id, owned = true },
                        new { rel_dest = "version.dll", sha256 = pStamp.Hash, file_id = pStamp.Id, owned = true },
                        new { rel_dest = Path.Combine(home, "SRConfig.exe"), sha256 = fStamp.Hash, file_id = fStamp.Id, owned = true }
                    }
                };
                byte[] receiptBytes = System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(receiptObj);
                string layoutReceipt = Path.Combine(realHome, "Runtime", "layout.json");
                string installedReceipt = Path.Combine(realHome, "Runtime", "installed.json");
                File.WriteAllBytes(layoutReceipt, receiptBytes);
                File.WriteAllBytes(installedReceipt, receiptBytes);

                // 1) Corrupt SR_Engine.asi to 0 bytes -> RepairPrograms restores it cleanly.
                File.WriteAllBytes(realEngine, []);
                var zeroRepairPreview = UpdatePrograms(realBin, "", "RepairPrograms");
                Check(zeroRepairPreview.Changed && zeroRepairPreview.Report.Contains("零字节"), "0-byte engine repair preview: " + zeroRepairPreview.Report);
                UpdatePrograms(realBin, "", "RepairPrograms", zeroRepairPreview.Token);
                Check(Digest(realEngine) == enginePayload.Hash, "0-byte engine repaired to valid payload");

                // 1b) Conflicting dual receipts with valid engine -> RepairPrograms rebuilds both receipts cleanly.
                File.WriteAllText(installedReceipt, File.ReadAllText(layoutReceipt).Replace("version.dll", "winmm.dll"));
                var conflictRepair = UpdatePrograms(realBin, "", "RepairPrograms");
                Check(conflictRepair.Changed && conflictRepair.Report.Contains("双安装记录内容不一致"), "conflicting receipt repair preview: " + conflictRepair.Report);
                UpdatePrograms(realBin, "", "RepairPrograms", conflictRepair.Token);
                Check(Digest(layoutReceipt) == Digest(installedReceipt), "conflicting receipts unified after repair");

                // Restore owned receipt for subsequent uninstall tests.
                File.WriteAllBytes(layoutReceipt, receiptBytes);
                File.WriteAllBytes(installedReceipt, receiptBytes);

                // 2) Single-file mismatch (modified engine) no longer wipes out other valid uninstall items.
                File.WriteAllBytes(realEngine, "modified-engine-content"u8.ToArray());
                string partialPreview = Manage(realBin, entry: true, restore: false, expected: null);
                Check(partialPreview.Contains("[KEEP] " + Path.Combine(home, EngineName)) &&
                    partialPreview.Contains("[WOULD-MOVE] version.dll"), "single-file mismatch keeps other uninstall moves: " + partialPreview);
                File.WriteAllBytes(realEngine, enginePayload.Bytes);

                // 3) Simulate FileId migration on version.dll + vanilla DLLs present -> Uninstall with removeEntry=true succeeds!
                string movedProxy = realProxy + ".copy";
                File.Copy(realProxy, movedProxy, true);
                File.Delete(realProxy);
                File.Move(movedProxy, realProxy);
                string uninstallPreview = Manage(realBin, entry: true, restore: false, expected: null);
                Check(uninstallPreview.Contains("[WOULD-MOVE] version.dll") && uninstallPreview.Contains("文件身份已迁移") &&
                    !uninstallPreview.Contains("[SHARED]"), "real-structure uninstall allows migrated own proxy: " + uninstallPreview);
                string token = uninstallPreview.Split('\n').Last(l => l.StartsWith("[SNAPSHOT] "))["[SNAPSHOT] ".Length..].Trim();
                string uninstallDone = Manage(realBin, entry: true, restore: false, expected: token);
                Check(uninstallDone.StartsWith("[OK]") && !File.Exists(realProxy) && !File.Exists(realEngine), "real-structure uninstall removed engine and proxy");
                Check(File.Exists(Path.Combine(realBin, "steam_api64.dll")), "vanilla game DLL untouched");
            }
        } finally { temp.Delete(true); }
    }
}
