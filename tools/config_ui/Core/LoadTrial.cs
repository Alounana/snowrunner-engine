using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using Microsoft.Win32.SafeHandles;

internal static partial class PluginTools
{
    internal sealed class LoadTrial : IDisposable
    {
        // Stable journal IDs. Inner locations rank first. Never accept paths from a journal.
        static readonly InstallChoice[] Slots = [new("HostedAsi", "plugins"), new("HostedAsi", "scripts"),
            new("HostedDll", "mods"), new("HostedRoot"), new("NestedAsi", "plugins"),
            new("NestedAsi", "scripts"), new("NestedDll", "mods"), new("NestedRoot")];
        const string Journal = ".sr-trial.json";
        sealed record Entry(int Slot, string Id);
        sealed record State(Guid Round, string Bin, string Hash, Entry[] Entries, Entry[]? Created = null);
        readonly string bin;
        readonly State state;
        readonly FileStream journal;
        readonly DateTime ready;
        readonly List<FileStream> held = [];
        internal readonly string Summary;
        internal string Observation { get; private set; } = "";
        internal string? ExitCodeNotice { get; private set; }
        Process? game;
        SafeProcessHandle? session;

        InstallChoice? result;
        bool observed;
        bool powerMapped;

        static byte[] Marker()
        {
            using var resource = typeof(LoadTrial).Assembly.GetManifestResourceStream("load_marker.dll")
                ?? throw new IOException(T("此构建未包含试加载探针，请用完整包试加载"));
            using var bytes = new MemoryStream();
            resource.CopyTo(bytes);
            return bytes.ToArray();
        }

        static string ProbePath(string bin,Guid round,int slot) =>
            Path.Combine(bin,slot>=4 ? Slots[slot].Data : Slots[slot].Folder,
                $"SR_Probe_{"BCDAEFGH"[slot]}_{round:N}." + (slot is 2 or 6 ? "dll" : "asi"));

        internal static void CheckPaths(string bin)
        {
            for (int i=0;i<Slots.Length;i++) {
                string temp=ProbePath(bin,Guid.Empty,i)+".tmp";
                if (temp.Length>=260) throw new IOException(T("试加载暂存路径过长，请缩短游戏路径或直接指定已确认的宿主位置 ")+temp);
            }
        }

        static string Location(string bin, Guid round, int slot)
        {
            string dir = Slots[slot].Folder;
            if (dir.Length > 0) ValidateHost(bin, dir);
            if (slot >= 4) {
                dir = Slots[slot].Data;
                if (!LayoutItem(Path.Combine(bin, dir), true)) throw new IOException(T("试加载目录丢失"));
            }
            return ProbePath(bin,round,slot);
        }

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        static extern bool CreateDirectoryW(string name, IntPtr security);

        static string DirectoryId(string path, bool remove = false, string? expected = null)
        {
            using var h = CreateFileW(path, remove ? 0x10080u : 0x80u, 3, IntPtr.Zero, 3, 0x02200000, IntPtr.Zero);
            if (h.IsInvalid || !GetFileInformationByHandle(h, out var i) ||
                (i.Attributes & 0x410) != 0x10 || (i.IndexHi | i.IndexLo) == 0)
                throw new IOException(T("无法确认试加载目录身份 ") + path);
            string id = FormattableString.Invariant($"{i.Volume}-{i.IndexHi}-{i.IndexLo}-{i.CreatedHi}-{i.CreatedLo}");
            if (expected != null && id != expected) throw new IOException(T("试加载目录已更换 ") + path);
            int delete = 1;
            if (remove && (Directory.EnumerateFileSystemEntries(path).Any() ||
                !SetFileInformationByHandle(h, 4, ref delete, 4)))
                throw new IOException(T("目录非空或无法移除，保留现场 ") + path);
            return id;
        }

        static string Identity(FileStream file)
        {
            CheckSingle(file);
            if (!GetFileInformationByHandle(file.SafeFileHandle, out var i)) throw new IOException(T("读取探针身份失败"));
            return FormattableString.Invariant($"{i.Volume}-{i.IndexHi}-{i.IndexLo}");
        }

        internal static string EnvironmentKey(InstallPlan plan)
        {
            string? key = plan.Preview.Split('\n').SingleOrDefault(s => s.StartsWith("[ENV] ", StringComparison.Ordinal))?[6..].Trim();
            if (key?.Length != 64 || !key.All(Uri.IsHexDigit))
                throw new IOException(T("需要支持试加载的完整首装包"));
            return key;
        }

        internal static bool Pending(string folder) => LayoutItem(Path.Combine(Bin(folder), Journal), false);

        internal static void PrepareFolders(string folder)
        {
            string bin = Bin(folder);
            GameClosed(bin);
            CheckPaths(bin);
            CheckExistingPlugins(bin,clean:true);
            foreach (var slot in Slots.Take(3))
            {
                string path = Path.Combine(bin, slot.Folder);
                if (!LayoutItem(path, true)) Directory.CreateDirectory(path);
                ValidateHost(bin, slot.Folder);
            }
        }

        internal LoadTrial(string folder)
        {
            bin = Bin(folder);
            GameClosed(bin);
            CheckPaths(bin);
            CheckExistingPlugins(bin,clean:true);
            var bytes = Marker();
            var round = Guid.NewGuid();
            var entries = new List<Entry>();
            var notes = new List<string>();
            // Stage under non-loadable names. Publish the recovery record before any live module.
            var created = new List<Entry>();
            try
            {
                if (Pending(bin)) throw new IOException(T("请先清理上轮试加载"));
                for (int i = 4; i < Slots.Length; ++i)
                {
                    GameClosed(bin);
                    if (Slots[i].Folder.Length > 0) ValidateHost(bin, Slots[i].Folder);
                    string dir = Path.Combine(bin, Slots[i].Data);
                    if (!CreateDirectoryW(dir, IntPtr.Zero)) throw new IOException(T("专属目录已占用或不可写 ") + dir);
                    created.Add(new(i, DirectoryId(dir)));
                }
                for (int i = 0; i < Slots.Length; i++)
                {
                    string path = Location(bin, round, i);
                    if (path.Length >= 260 || Path.Exists(path) || Path.Exists(path + ".tmp"))
                        throw new IOException(T("试加载路径占用或过长 ") + path);
                    using var f = new FileStream(path + ".tmp", FileMode.CreateNew, FileAccess.ReadWrite, FileShare.None);
                    f.Write(bytes);
                    f.Flush(true);
                    entries.Add(new(i, Identity(f)));
                    notes.Add(Path.GetRelativePath(bin, path));
                }
                state = new(round, bin, Convert.ToHexString(SHA256.HashData(bytes)), entries.ToArray(), created.ToArray());
                // Our four empty probe roots deliberately coexist until cleanup.
                for (int i=4;i<Slots.Length;i++) {
                    string temp=Location(bin,round,i)+".tmp";
                    if (Directory.EnumerateFileSystemEntries(Path.Combine(bin,Slots[i].Data)).Any(p=>!Names.Equals(p,temp)))
                        throw new InstallConflict(T("试加载目录已变化 ")+Slots[i].Data);
                }
                if (ScanPlugins(bin,dedicated:true).Any(f=>f.IsEngine || f.IsLegacy))
                    throw new InstallConflict(T("试加载前发现引擎或独立模块，请核对宿主目录"));
                journal = new FileStream(Path.Combine(bin, Journal), FileMode.CreateNew, FileAccess.ReadWrite, FileShare.None);
                JsonSerializer.Serialize(journal, state);
                journal.Flush(true);
                foreach (var e in entries)
                {
                    GameClosed(bin);
                    string path = Location(bin, round, e.Slot);
                    Verify(path + ".tmp", e, state);
                    File.Move(path + ".tmp", path);
                    held.Add(FileAccessBoundary.OpenPinnedForCommit(path));
                    Verify(path, e, state);
                }
                Summary = string.Join("\n", notes);
                ready = DateTime.UtcNow;
            }
            catch
            {
                Dispose();
                if (journal == null) {
                    foreach (var e in entries)
                        Remove(Location(bin, round, e.Slot) + ".tmp", Convert.ToHexString(SHA256.HashData(bytes)), bin);
                    foreach (var d in created) DirectoryId(Path.Combine(bin, Slots[d.Slot].Data), true, d.Id);
                }
                throw;
            }
        }

        static void Verify(string path, Entry e, State s)
        {
            NoLink(path);
            if (FileIdentity(path) != (e.Id, s.Hash)) throw new IOException(T("探针身份或内容已变，保留现场 ") + path);
        }

        internal void Observe()
        {
            using var live = GameProcessLocator.Query("SnowRunner", bin);
            if (live.TotalAlive != 1)
                throw new IOException(T("未找到唯一的本轮游戏进程，请退出后重新试加载"));
            if (live.Snapshots.Length != 1 || live.Snapshots[0].StartUtc is not DateTime startUtc || startUtc < ready)
                throw new IOException(T("启动时间或游戏路径与本轮不符"));
            var snap = live.Snapshots[0];
            var lim = GameProcessLocator.TryOpenLimitedHandle(snap.Pid);
            if (lim == null)
                throw new IOException(T("无法读取游戏加载模块（可能受权限或启动方式限制），请检查权限后重试"));
            game = live.DetachProcess(snap.Pid);
            session = lim;
            string[] paths;
            try
            {
                paths = game.Modules.Cast<ProcessModule>().Select(m => GameProcessLocator.ModulePath(m.FileName)).ToArray();
            }
            catch (Exception ex) when (ex is System.ComponentModel.Win32Exception or UnauthorizedAccessException or InvalidOperationException)
            {
                throw new IOException(T("无法读取游戏加载模块（可能受权限或启动方式限制），请检查权限后重试"), ex);
            }
            // Probe locations do not identify the loader that mapped them.
            powerMapped = paths.Contains(Path.Combine(bin, PowerProxy), Names);
            var hits = new List<string>();
            foreach (var e in state.Entries.OrderByDescending(e => e.Slot >= 4))
            {
                string path = Location(bin, state.Round, e.Slot);
                Verify(path, e, state);
                if (paths.Any(p => Names.Equals(Path.GetFileName(path), Path.GetFileName(p)) && !Names.Equals(path, p)))
                    throw new IOException(T("同名探针加载路径不符，请重新检查"));
                if (!paths.Contains(path, Names)) continue;
                hits.Add(path);
                result ??= Slots[e.Slot];
            }
            if (GameProcessLocator.IsExited(game, session) || !paths.Contains(Path.Combine(bin, "SnowRunner.exe"), Names))
                throw new IOException(T("无法核对本轮进程"));
            journal.WriteByte((byte)'\n');
            JsonSerializer.Serialize(journal, new { state.Round, game.Id, ready, hits });
            journal.Flush(true);
            Observation = powerMapped ? PowerWarning : hits.Count == 0 ? T("未观察到本轮探针。") :
                T("本次观察到 ") + string.Join("、", hits.Select(p => Path.GetRelativePath(bin, p))) +
                T("\n首选 ") + result!.Engine + T("\n配套目录 ") + result.Data;
            observed = true;
        }

        internal InstallChoice Finish()
        {
            GameClosed(bin);
            if (!observed)
                throw new IOException(T("尚未观察到游戏加载结果，试加载未完成"));
            if (state.Entries.Length != Slots.Length)
                throw new IOException(T("部分位置未检查，无法确认无宿主"));
            if (session == null || !GameProcessLocator.TryGetExitCode(session, out uint code))
                ExitCodeNotice = T("未能读取游戏退出码，但已保留本轮观察到的模块加载结果。");
            else if (code != 0)
                ExitCodeNotice = T("游戏以非 0 退出码 (0x{0:X8}) 退出，已保留本轮观察到的模块加载结果。", code);
            Dispose();
            Cleanup(bin, state.Round);
            if (powerMapped) throw new IOException(PowerWarning);
            return result ?? new("Auto");
        }

        public void Dispose()
        {
            foreach (var f in held) f.Dispose();
            session?.Dispose();
            game?.Dispose();
            journal?.Dispose();
        }

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        static extern SafeFileHandle CreateFileW(string name, uint access, uint share, IntPtr security,
            uint creation, uint flags, IntPtr template);
        [DllImport("kernel32.dll", SetLastError = true)]
        static extern bool SetFileInformationByHandle(SafeFileHandle file, int kind, ref int value, uint length);

        // Delete the checked object via its open handle by content SHA-256 (plus NoLink + CheckSingle).
        // Do not bind NTFS FileId so disk/folder moves or tool upgrades never brick trial cleanup.
        static void Remove(string path, string hash, string? bin = null)
        {
            GameClosed(bin);
            NoLink(path);
            using var handle = CreateFileW(path, 0x80010000, 0, IntPtr.Zero, 3, 0x00200000, IntPtr.Zero);
            if (handle.IsInvalid) throw new IOException(T("无法独占试加载文件 ") + path);
            using var f = new FileStream(handle, FileAccess.Read);
            CheckSingle(f);
            int delete = 1;
            if (!Names.Equals(Convert.ToHexString(SHA256.HashData(f)), hash) ||
                !SetFileInformationByHandle(handle, 4, ref delete, 4))
                throw new IOException(T("试加载文件已变化或无法清理，保留现场 ") + path);
        }

        static bool IsSha256Hex(string? value) =>
            value is { Length: 64 } && value.All(Uri.IsHexDigit);

        internal static void Cleanup(string folder, Guid? expected = null)
        {
            string bin = Bin(folder), path = Path.Combine(bin, Journal);
            GameClosed(bin);
            NoLink(path);
            string hash;
            State s;
            using (var f = FileAccessBoundary.OpenReadShared(path))
            {
                CheckSingle(f);
                if (f.Length > 32768) throw new IOException(T("试加载记录过大"));
                hash = Convert.ToHexString(SHA256.HashData(f));
                f.Position = 0;
                using var reader = new StreamReader(f);
                s = JsonSerializer.Deserialize<State>(reader.ReadLine() ?? "") ?? throw new IOException(T("缺少试加载记录"));
            }
            if (s.Round == Guid.Empty || (expected != null && s.Round != expected) ||
                !IsSha256Hex(s.Hash) || s.Entries is not { Length: > 0 and <= 8 } ||
                s.Entries.Any(e => e == null || e.Slot is < 0 or > 7) || s.Entries.DistinctBy(e => e.Slot).Count() != s.Entries.Length)
                throw new IOException(T("试加载记录不完整或已损坏，可选择强制清理残件"));
            var created = s.Created ?? s.Entries.Where(e => e.Slot >= 4).Select(e => new Entry(e.Slot, "")).ToArray();
            if (created.Any(d => d == null || d.Slot is < 4 or > 7))
                throw new IOException(T("试加载目录登记不完整"));
            bool Present(Entry d)
            {
                var slot = Slots[d.Slot];
                if (slot.Folder.Length > 0) ValidateHost(bin, slot.Folder);
                string dir = Path.Combine(bin, slot.Data);
                if (!LayoutItem(dir, true)) return false;
                DirectoryId(dir);
                return true;
            }
            var dirs = created.Where(Present).ToDictionary(d => d.Slot);
            foreach (var e in s.Entries)
            {
                if (e.Slot >= 4 && !dirs.ContainsKey(e.Slot)) continue;
                string dir = Slots[e.Slot].Folder;
                if (dir.Length > 0 && !LayoutItem(Path.Combine(bin, dir), true)) continue;
                string target = Location(bin, s.Round, e.Slot);
                foreach (string name in new[] { target, target + ".tmp" })
                    if (LayoutItem(name, false)) Remove(name, s.Hash, bin);
            }
            foreach (var d in dirs.Values)
                if (Present(d)) DirectoryId(Path.Combine(bin, Slots[d.Slot].Data), true);
            Remove(path, hash, bin);
        }

        internal static string ForceCleanup(string folder)
        {
            string bin = Bin(folder), path = Path.Combine(bin, Journal);
            GameClosed(bin);
            int removedProbes = 0, removedDirs = 0;
            // Remove any leftover SR_Probe_* files in standard trial folders (never following reparse points).
            var searchDirs = Slots.Select(s => s.Folder).Concat(Slots.Where(s => s.Data.Length > 0).Select(s => s.Data))
                .Distinct(Names).ToArray();
            foreach (string rel in searchDirs)
            {
                string dir = rel.Length == 0 ? bin : Path.Combine(bin, rel);
                if (!LayoutItem(dir, true)) continue;
                foreach (string file in Directory.EnumerateFiles(dir, "SR_Probe_*"))
                {
                    if (!LayoutItem(file, false)) continue;
                    NoLink(file);
                    using (var f = FileAccessBoundary.OpenReadShared(file)) CheckSingle(f);
                    File.Delete(file);
                    removedProbes++;
                }
            }
            foreach (var slot in Slots.Skip(4))
            {
                string dir = Path.Combine(bin, slot.Data);
                if (!LayoutItem(dir, true)) continue;
                try
                {
                    if (!Directory.EnumerateFileSystemEntries(dir).Any())
                    {
                        DirectoryId(dir, true);
                        removedDirs++;
                    }
                }
                catch (IOException) { }
            }
            if (LayoutItem(path, false))
            {
                NoLink(path);
                File.Delete(path);
            }
            return T("已强制清理试加载残件（移除 {0} 个探针文件、{1} 个空专属目录及 .sr-trial.json；保留所有非空目录与其他文件）。", removedProbes, removedDirs);
        }
    }
}
