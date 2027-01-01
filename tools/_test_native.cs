// What tools\test.ps1 needs beyond PowerShell: which sources a program is linked from, content hashes, and Windows job
// objects that hold a run within its limits. Compiled by Add-Type, also in Windows PowerShell 5.1: C# 5 only.
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;

namespace TsrTest {

// Reads build.ninja, "ninja -t deps" and "nm -A -P -g" line by line. Of a static library only the members the linker takes
// count, found as it finds them: by the symbols that are still undefined.
public sealed class BuildGraph {
    sealed class Edge {
        public string Rule = "";
        public List<string> Inputs = new List<string>(), Order = new List<string>();
        public List<string> Settings = new List<string>();
    }
    sealed class Member {
        public List<string> Needs = new List<string>(), Has = new List<string>();
    }

    readonly Dictionary<string, Edge> edges = new Dictionary<string, Edge>(StringComparer.Ordinal);
    readonly Dictionary<string, List<string>> deps = new Dictionary<string, List<string>>(StringComparer.Ordinal);
    readonly Dictionary<string, Member> objects = new Dictionary<string, Member>(StringComparer.Ordinal);
    readonly Dictionary<string, Dictionary<string, Member>> archives = new Dictionary<string, Dictionary<string, Member>>(StringComparer.Ordinal);
    readonly string prefix;

    public BuildGraph(string repository) { prefix = repository.Replace('\\', '/').TrimEnd('/').ToLowerInvariant() + "/"; }

    static readonly string[] Volatile = { "DEP_FILE", "OBJECT_DIR", "OBJECT_FILE_DIR", "TARGET_FILE", "TARGET_PDB", "TARGET_COMPILE_PDB", "TARGET_SUPPORT_DIR", "description" };

    public void ReadNinja(TextReader reader) {
        Edge edge = null;
        string line;
        while ((line = reader.ReadLine()) != null) {
            while (line.EndsWith("$", StringComparison.Ordinal) && !line.EndsWith("$$", StringComparison.Ordinal)) {
                line = line.Substring(0, line.Length - 1) + (reader.ReadLine() ?? "").TrimStart();
            }
            if (line.StartsWith("build ", StringComparison.Ordinal)) { edge = ReadEdge(line); continue; }
            if (line.Length == 0 || line[0] != ' ') { edge = null; continue; }
            if (edge == null) continue;
            string setting = line.Trim();
            int equals = setting.IndexOf(" =", StringComparison.Ordinal);
            if (equals > 0 && Array.IndexOf(Volatile, setting.Substring(0, equals)) < 0) edge.Settings.Add(setting);
        }
    }

    Edge ReadEdge(string line) {
        List<string> words = Words(line, 6);
        Edge edge = new Edge();
        List<string> outputs = new List<string>();
        int part = 0; // outputs, explicit and implicit inputs, order only
        foreach (string word in words) {
            if (part == 0) {
                if (word == "|") continue;
                bool last = word.EndsWith("\n", StringComparison.Ordinal);
                outputs.Add(last ? word.Substring(0, word.Length - 1) : word);
                if (last) part = 1;
            } else if (part == 1) { edge.Rule = word; part = 2; }
            else if (word == "|") continue;
            else if (word == "||" || word == "|@") part = word == "||" ? 3 : 4;
            else if (part == 2) edge.Inputs.Add(word);
            else if (part == 3) edge.Order.Add(word);
        }
        foreach (string output in outputs) edges[output.Replace("${cmake_ninja_workdir}", "")] = edge;
        return edge;
    }

    // Splits at spaces that are not escaped; the colon after the outputs marks its word with a line feed.
    static List<string> Words(string line, int from) {
        List<string> words = new List<string>();
        StringBuilder word = new StringBuilder();
        bool outputs = true;
        for (int i = from; i <= line.Length; ++i) {
            char c = i < line.Length ? line[i] : ' ';
            if (c == '$' && i + 1 < line.Length && " :$".IndexOf(line[i + 1]) >= 0) { word.Append(line[++i]); continue; }
            if (c == ':' && outputs) { word.Append('\n'); outputs = false; continue; }
            if (c != ' ') { word.Append(c); continue; }
            if (word.Length > 0) words.Add(word.ToString());
            word.Length = 0;
        }
        return words;
    }

    public void ReadDeps(TextReader reader) {
        List<string> current = null;
        Dictionary<string, string> kept = new Dictionary<string, string>(StringComparer.Ordinal);
        string line;
        while ((line = reader.ReadLine()) != null) {
            if (line.Length == 0) continue;
            if (line[0] != ' ') {
                int end = line.IndexOf(": #deps", StringComparison.Ordinal);
                current = null;
                if (end > 0 && line.IndexOf("(STALE)", StringComparison.Ordinal) < 0) deps[line.Substring(0, end)] = current = new List<string>();
                continue;
            }
            if (current == null) continue;
            string file = line.Trim(), same;
            if (!kept.TryGetValue(file, out same)) kept[file] = same = file;
            current.Add(same);
        }
    }

    public void ReadSymbols(TextReader reader) {
        string line;
        while ((line = reader.ReadLine()) != null) {
            int colon = line.IndexOf(": ", StringComparison.Ordinal);
            if (colon < 0) continue;
            string[] fields = line.Substring(colon + 2).Split(' ');
            if (fields.Length < 2) continue;
            Member member = MemberOf(line.Substring(0, colon).Replace('\\', '/'));
            if (fields[1] == "U") member.Needs.Add(fields[0]);
            else if (fields[1] != "w" && fields[1] != "v") member.Has.Add(fields[0]);
        }
    }

    Member MemberOf(string place) {
        int open = place.EndsWith("]", StringComparison.Ordinal) ? place.LastIndexOf('[') : -1;
        Dictionary<string, Member> all = objects;
        string name = place;
        if (open > 0) {
            string archive = place.Substring(0, open);
            name = place.Substring(open + 1, place.Length - open - 2);
            if (!archives.TryGetValue(archive, out all)) archives[archive] = all = new Dictionary<string, Member>(StringComparer.Ordinal);
        }
        Member member;
        if (!all.TryGetValue(name, out member)) all[name] = member = new Member();
        return member;
    }

    static bool Links(Edge edge) { return edge.Rule.Contains("_EXECUTABLE_LINKER_") || edge.Rule.Contains("_SHARED_LIBRARY_LINKER_") || edge.Rule.Contains("_MODULE_LIBRARY_LINKER_"); }
    static bool Archives(Edge edge) { return edge.Rule.Contains("_STATIC_LIBRARY_LINKER_"); }

    // The libraries and the objects given to the linker whose symbols have to be read, for the targets.
    public string[] SymbolFiles(string[] targets) {
        HashSet<string> files = new HashSet<string>(StringComparer.Ordinal), seen = new HashSet<string>(StringComparer.Ordinal);
        Stack<string> waiting = new Stack<string>(targets);
        while (waiting.Count > 0) {
            Edge edge;
            string name = waiting.Pop();
            if (!seen.Add(name) || !edges.TryGetValue(name, out edge)) continue;
            foreach (string input in edge.Inputs) {
                Edge made;
                if (Links(edge) && edges.TryGetValue(input, out made)) {
                    if (Archives(made) || !Links(made)) files.Add(input);
                }
                waiting.Push(input);
            }
            foreach (string input in edge.Order) waiting.Push(input);
        }
        string[] list = new string[files.Count];
        files.CopyTo(list);
        Array.Sort(list, StringComparer.Ordinal);
        return list;
    }

    public bool Knows(string target) { return edges.ContainsKey(target); }

    // The repository's files a target is made of, in lower case, and a digest of how it is compiled and linked. Nothing when
    // something it is made of was never built, so that nobody knows what that includes.
    public string[] FilesOf(string target, out string recipe) {
        Walk walk = new Walk();
        recipe = "";
        if (!edges.ContainsKey(target)) return null;
        Visit(target, walk);
        if (walk.Unknown) return null;
        walk.Settings.Sort(StringComparer.Ordinal);
        recipe = Hashes.OfText(string.Join("\n", walk.Settings.ToArray()));
        string[] files = new string[walk.Files.Count];
        walk.Files.CopyTo(files);
        Array.Sort(files, StringComparer.Ordinal);
        return files;
    }

    sealed class Walk {
        public HashSet<string> Seen = new HashSet<string>(StringComparer.Ordinal), Files = new HashSet<string>(StringComparer.Ordinal);
        public List<string> Settings = new List<string>();
        public bool Unknown;
    }

    void Visit(string name, Walk walk) {
        Stack<string> waiting = new Stack<string>();
        waiting.Push(name);
        while (waiting.Count > 0) {
            string file = waiting.Pop();
            if (!walk.Seen.Add(file)) continue;
            Edge edge;
            if (!edges.TryGetValue(file, out edge)) { AddFile(file, walk); continue; }
            walk.Settings.Add(file + " " + edge.Rule + " " + string.Join(" ", edge.Settings.ToArray()));
            List<string> read;
            if (deps.TryGetValue(file, out read)) { foreach (string one in read) waiting.Push(one); }
            else if (edge.Rule.Contains("_COMPILER_")) walk.Unknown = true;
            if (Links(edge)) { foreach (string part in Linked(edge)) waiting.Push(part); }
            else foreach (string input in edge.Inputs) waiting.Push(input);
            // An object's own order lists every library beside it, and says nothing about its contents.
            if (edge.Rule.Contains("_COMPILER_") || Archives(edge)) continue;
            foreach (string before in edge.Order) {
                Edge made;
                if (!edges.TryGetValue(before, out made) || !Archives(made)) waiting.Push(before);
            }
        }
    }

    void AddFile(string file, Walk walk) {
        string path = file.Replace('\\', '/').ToLowerInvariant();
        if (path.StartsWith(prefix, StringComparison.Ordinal)) walk.Files.Add(path.Substring(prefix.Length));
    }

    // The linker's inputs, with the members it takes in place of each library made here.
    List<string> Linked(Edge edge) {
        List<string> parts = new List<string>();
        List<string> libraries = new List<string>();
        Queue<Member> open = new Queue<Member>();
        bool whole = string.Join(" ", edge.Settings.ToArray()).Contains("whole-archive");
        foreach (string input in edge.Inputs) {
            Edge made;
            Member member;
            if (edges.TryGetValue(input, out made) && Archives(made) && !whole && archives.ContainsKey(input)) { libraries.Add(input); continue; }
            parts.Add(input);
            if (objects.TryGetValue(input, out member)) open.Enqueue(member);
            // Without the symbols of an object nobody can tell what it takes from a library.
            else if (made != null && made.Rule.Contains("_COMPILER_")) { whole = true; }
        }
        if (whole) { parts.AddRange(libraries); return parts; }
        Dictionary<string, List<KeyValuePair<string, string>>> homes = new Dictionary<string, List<KeyValuePair<string, string>>>(StringComparer.Ordinal);
        foreach (string library in libraries) {
            foreach (KeyValuePair<string, Member> member in archives[library]) {
                foreach (string symbol in member.Value.Has) {
                    List<KeyValuePair<string, string>> of;
                    if (!homes.TryGetValue(symbol, out of)) homes[symbol] = of = new List<KeyValuePair<string, string>>();
                    of.Add(new KeyValuePair<string, string>(library, member.Key));
                }
            }
        }
        HashSet<string> taken = new HashSet<string>(StringComparer.Ordinal);
        while (open.Count > 0) {
            foreach (string symbol in open.Dequeue().Needs) {
                List<KeyValuePair<string, string>> of;
                if (!homes.TryGetValue(symbol, out of)) continue;
                foreach (KeyValuePair<string, string> home in of) {
                    if (!taken.Add(home.Key + "[" + home.Value)) continue;
                    open.Enqueue(archives[home.Key][home.Value]);
                    foreach (string input in edges[home.Key].Inputs) {
                        if (input.EndsWith("/" + home.Value, StringComparison.Ordinal) || input == home.Value) parts.Add(input);
                    }
                }
            }
        }
        return parts;
    }
}

public static class Hashes {
    static string Hex(byte[] hash) {
        StringBuilder text = new StringBuilder(2 * hash.Length);
        foreach (byte b in hash) text.Append(b.ToString("x2"));
        return text.ToString();
    }
    public static string OfText(string text) { using (SHA256 sha = SHA256.Create()) return Hex(sha.ComputeHash(new UTF8Encoding(false).GetBytes(text))); }

    // "SHA256 PATH" of each of the repository's files, read in pieces.
    public static string[] OfFiles(string repository, string[] paths) {
        string[] lines = new string[paths.Length];
        using (SHA256 sha = SHA256.Create()) {
            for (int i = 0; i < paths.Length; ++i) {
                using (FileStream stream = new FileStream(Path.Combine(repository, paths[i]), FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete, 1 << 16, FileOptions.SequentialScan)) {
                    lines[i] = Hex(sha.ComputeHash(stream)) + " " + paths[i];
                }
            }
        }
        return lines;
    }
}

public sealed class JobUsage {
    public long Memory, PeakMemory, PeakProcess; // committed by its processes, by all at once and by one, in bytes
    public double CpuSeconds;
    public int Processes, Started;
    public bool HitMemoryLimit;
}

// A Windows job object: what is started in it stays in it, shares its limits and ends when the last handle is closed.
public sealed class Job : IDisposable {
    [StructLayout(LayoutKind.Sequential)]
    struct BasicLimits {
        public long PerProcessUserTimeLimit, PerJobUserTimeLimit;
        public uint LimitFlags;
        public UIntPtr MinimumWorkingSetSize, MaximumWorkingSetSize;
        public uint ActiveProcessLimit;
        public UIntPtr Affinity;
        public uint PriorityClass, SchedulingClass;
    }
    [StructLayout(LayoutKind.Sequential)]
    struct ExtendedLimits {
        public BasicLimits Basic;
        public ulong ReadOperations, WriteOperations, OtherOperations, ReadBytes, WriteBytes, OtherBytes;
        public UIntPtr ProcessMemoryLimit, JobMemoryLimit, PeakProcessMemoryUsed, PeakJobMemoryUsed;
    }
    [StructLayout(LayoutKind.Sequential)]
    struct Accounting {
        public long UserTime, KernelTime, PeriodUserTime, PeriodKernelTime;
        public uint PageFaults, TotalProcesses, ActiveProcesses, TerminatedProcesses;
    }
    [StructLayout(LayoutKind.Sequential)] struct CpuRate { public uint Flags, Rate; }
    [StructLayout(LayoutKind.Sequential)] struct Port { public IntPtr Key, Handle; }

    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)] static extern IntPtr CreateJobObjectW(IntPtr security, string name);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool SetInformationJobObject(IntPtr job, int kind, IntPtr data, int size);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool QueryInformationJobObject(IntPtr job, int kind, IntPtr data, int size, IntPtr written);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool AssignProcessToJobObject(IntPtr job, IntPtr process);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool TerminateJobObject(IntPtr job, uint code);
    [DllImport("kernel32.dll", SetLastError = true)] static extern IntPtr CreateIoCompletionPort(IntPtr file, IntPtr port, IntPtr key, uint threads);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool GetQueuedCompletionStatus(IntPtr port, out uint message, out IntPtr key, out IntPtr data, uint milliseconds);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);

    const int Extended = 9, Rate = 15, Completion = 7, Basic = 1, List = 3;
    const uint LimitJobMemory = 0x200, LimitPriority = 0x20, KillOnClose = 0x2000, DieOnUnhandled = 0x400;
    const uint BelowNormal = 0x4000, RateEnabled = 1, RateHardCap = 4, MemoryLimitMessage = 10;
    IntPtr job, port;
    bool hit;

    public Job() {
        job = CreateJobObjectW(IntPtr.Zero, null);
        if (job == IntPtr.Zero) throw new Win32Exception();
        port = CreateIoCompletionPort(new IntPtr(-1), IntPtr.Zero, IntPtr.Zero, 1);
        Port told = new Port { Key = IntPtr.Zero, Handle = port };
        if (port != IntPtr.Zero) Set(Completion, told);
    }

    bool Set<T>(int kind, T value) where T : struct {
        int size = Marshal.SizeOf(typeof(T));
        IntPtr data = Marshal.AllocHGlobal(size);
        try { Marshal.StructureToPtr(value, data, false); return SetInformationJobObject(job, kind, data, size); }
        finally { Marshal.FreeHGlobal(data); }
    }
    T Get<T>(int kind) where T : struct {
        int size = Marshal.SizeOf(typeof(T));
        IntPtr data = Marshal.AllocHGlobal(size);
        try {
            if (!QueryInformationJobObject(job, kind, data, size, IntPtr.Zero)) throw new Win32Exception();
            return (T)Marshal.PtrToStructure(data, typeof(T));
        } finally { Marshal.FreeHGlobal(data); }
    }

    // Below normal priority always; `memory` is all its processes may commit together, 0 for no limit of its own.
    public void Limit(long memory) {
        ExtendedLimits limits = new ExtendedLimits();
        limits.Basic.LimitFlags = KillOnClose | LimitPriority | DieOnUnhandled | (memory > 0 ? LimitJobMemory : 0);
        limits.Basic.PriorityClass = BelowNormal;
        limits.JobMemoryLimit = new UIntPtr((ulong)Math.Max(0, memory));
        if (!Set(Extended, limits)) throw new Win32Exception();
    }

    // The most of all processors together it may use, in percent. False where Windows does not let this job have a limit.
    public bool LimitCpu(double percent) {
        return Set(Rate, new CpuRate { Flags = RateEnabled | RateHardCap, Rate = (uint)Math.Max(1, Math.Min(10000, percent * 100)) });
    }

    public IntPtr Handle { get { return job; } }
    public void Add(Process process) { if (!AssignProcessToJobObject(job, process.Handle)) throw new Win32Exception(); }
    public void Stop() { TerminateJobObject(job, 1); }

    // Windows counts what it refused in the peaks too: no more than the limit was ever committed.
    public JobUsage Usage() {
        ExtendedLimits limits = Get<ExtendedLimits>(Extended);
        Accounting used = Get<Accounting>(Basic);
        ulong most = (limits.Basic.LimitFlags & LimitJobMemory) != 0 ? limits.JobMemoryLimit.ToUInt64() : (ulong)long.MaxValue;
        uint message;
        IntPtr key, data;
        while (port != IntPtr.Zero && GetQueuedCompletionStatus(port, out message, out key, out data, 0)) hit |= message == MemoryLimitMessage;
        JobUsage usage = new JobUsage { PeakMemory = (long)Math.Min(most, limits.PeakJobMemoryUsed.ToUInt64()), PeakProcess = (long)Math.Min(most, limits.PeakProcessMemoryUsed.ToUInt64()), CpuSeconds = (used.UserTime + used.KernelTime) / 1e7, Processes = (int)used.ActiveProcesses, Started = (int)used.TotalProcesses, HitMemoryLimit = hit };
        foreach (int id in Members()) usage.Memory += Machine.PrivateMemory(id);
        return usage;
    }

    public int[] Members() {
        const int most = 512;
        int size = 8 + most * IntPtr.Size;
        IntPtr data = Marshal.AllocHGlobal(size);
        try {
            if (!QueryInformationJobObject(job, List, data, size, IntPtr.Zero)) return new int[0];
            int[] ids = new int[Marshal.ReadInt32(data, 4)];
            for (int i = 0; i < ids.Length; ++i) ids[i] = (int)Marshal.ReadIntPtr(data, 8 + i * IntPtr.Size);
            return ids;
        } finally { Marshal.FreeHGlobal(data); }
    }

    // "NAME PID MEGABYTES" of its largest processes.
    public string[] Largest(int most) {
        List<KeyValuePair<long, string>> all = new List<KeyValuePair<long, string>>();
        foreach (int id in Members()) {
            try {
                using (Process process = Process.GetProcessById(id)) {
                    long size = process.PrivateMemorySize64;
                    all.Add(new KeyValuePair<long, string>(size, process.ProcessName + " " + id + " " + size / 1048576));
                }
            } catch (Exception) { } // it ended meanwhile
        }
        all.Sort((a, b) => b.Key.CompareTo(a.Key));
        string[] lines = new string[Math.Min(most, all.Count)];
        for (int i = 0; i < lines.Length; ++i) lines[i] = all[i].Value;
        return lines;
    }

    public void Dispose() {
        if (job != IntPtr.Zero) CloseHandle(job);
        if (port != IntPtr.Zero) CloseHandle(port);
        job = port = IntPtr.Zero;
    }
}

// A program started inside its job, with both streams in one file and none of the runner's own handles.
public sealed class Work : IDisposable {
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct StartupInfo {
        public int Size;
        public string Reserved, Desktop, Title;
        public int X, Y, XSize, YSize, XCount, YCount, Fill, Flags;
        public short Show, ReservedSize;
        public IntPtr ReservedData, Input, Output, Error;
    }
    [StructLayout(LayoutKind.Sequential)] struct StartupInfoEx { public StartupInfo Info; public IntPtr Attributes; }
    [StructLayout(LayoutKind.Sequential)] struct ProcessInfo { public IntPtr Process, Thread; public int ProcessId, ThreadId; }
    [StructLayout(LayoutKind.Sequential)] struct Security { public int Size; public IntPtr Descriptor; public int Inherit; }

    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern bool CreateProcessW(string program, StringBuilder command, IntPtr process, IntPtr thread, bool inherit, uint flags, IntPtr environment, string folder, ref StartupInfoEx startup, out ProcessInfo info);
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern IntPtr CreateFileW(string path, uint access, uint share, ref Security security, uint creation, uint flags, IntPtr template);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool InitializeProcThreadAttributeList(IntPtr list, int count, int flags, ref IntPtr size);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool UpdateProcThreadAttribute(IntPtr list, uint flags, IntPtr attribute, IntPtr value, IntPtr size, IntPtr previous, IntPtr returned);
    [DllImport("kernel32.dll")] static extern void DeleteProcThreadAttributeList(IntPtr list);
    [DllImport("kernel32.dll")] static extern uint WaitForSingleObject(IntPtr handle, uint milliseconds);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool GetExitCodeProcess(IntPtr process, out int code);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);

    const uint NoWindow = 0x08000000, Extended = 0x00080000, Read = 0x80000000, Append = 0x4, ShareAll = 7, CreateAlways = 2, OpenExisting = 3;
    const int HandleList = 0x20002, JobList = 0x2000D, UseHandles = 0x100;
    IntPtr process;
    public int Id { get; private set; }

    public static Work Start(string command, string folder, string output, Job job) {
        Security inherited = new Security { Size = Marshal.SizeOf(typeof(Security)), Inherit = 1 };
        IntPtr file = CreateFileW(output, Append, ShareAll, ref inherited, CreateAlways, 0x80, IntPtr.Zero);
        if (file == new IntPtr(-1)) throw new Win32Exception();
        IntPtr nothing = CreateFileW("NUL", Read, ShareAll, ref inherited, OpenExisting, 0, IntPtr.Zero);
        IntPtr size = IntPtr.Zero;
        InitializeProcThreadAttributeList(IntPtr.Zero, 2, 0, ref size);
        IntPtr list = Marshal.AllocHGlobal(size), handles = Marshal.AllocHGlobal(3 * IntPtr.Size);
        try {
            Marshal.WriteIntPtr(handles, 0, file);
            Marshal.WriteIntPtr(handles, IntPtr.Size, nothing);
            Marshal.WriteIntPtr(handles, 2 * IntPtr.Size, job.Handle);
            if (!InitializeProcThreadAttributeList(list, 2, 0, ref size)) throw new Win32Exception();
            if (!UpdateProcThreadAttribute(list, 0, new IntPtr(HandleList), handles, new IntPtr(2 * IntPtr.Size), IntPtr.Zero, IntPtr.Zero) ||
                !UpdateProcThreadAttribute(list, 0, new IntPtr(JobList), IntPtr.Add(handles, 2 * IntPtr.Size), new IntPtr(IntPtr.Size), IntPtr.Zero, IntPtr.Zero)) throw new Win32Exception();
            StartupInfoEx startup = new StartupInfoEx();
            startup.Info.Size = Marshal.SizeOf(typeof(StartupInfoEx));
            startup.Info.Flags = UseHandles;
            startup.Info.Input = nothing;
            startup.Info.Output = startup.Info.Error = file;
            startup.Attributes = list;
            ProcessInfo info;
            if (!CreateProcessW(null, new StringBuilder(command), IntPtr.Zero, IntPtr.Zero, true, NoWindow | Extended, IntPtr.Zero, folder, ref startup, out info)) throw new Win32Exception();
            CloseHandle(info.Thread);
            return new Work { process = info.Process, Id = info.ProcessId };
        } finally {
            DeleteProcThreadAttributeList(list);
            Marshal.FreeHGlobal(list);
            Marshal.FreeHGlobal(handles);
            CloseHandle(file);
            CloseHandle(nothing);
        }
    }

    public bool WaitForExit(int milliseconds) { return WaitForSingleObject(process, (uint)milliseconds) == 0; }
    public bool HasExited { get { return WaitForExit(0); } }
    public int ExitCode {
        get {
            int code;
            if (!GetExitCodeProcess(process, out code)) throw new Win32Exception();
            return code;
        }
    }
    public void Dispose() {
        if (process != IntPtr.Zero) CloseHandle(process);
        process = IntPtr.Zero;
    }
}

public static class Machine {
    [StructLayout(LayoutKind.Sequential)]
    struct MemoryStatus {
        public uint Length, Load;
        public ulong Total, Available, TotalPageFile, AvailablePageFile, TotalVirtual, AvailableVirtual, AvailableExtended;
    }
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool GlobalMemoryStatusEx(ref MemoryStatus status);

    static MemoryStatus Status() {
        MemoryStatus status = new MemoryStatus();
        status.Length = (uint)Marshal.SizeOf(typeof(MemoryStatus));
        if (!GlobalMemoryStatusEx(ref status)) throw new Win32Exception();
        return status;
    }
    public static long AvailableMemory() { return (long)Status().Available; }
    public static long TotalMemory() { return (long)Status().Total; }

    [StructLayout(LayoutKind.Sequential)]
    struct Performance {
        public uint Size;
        public UIntPtr CommitTotal, CommitLimit, CommitPeak, PhysicalTotal, PhysicalAvailable, SystemCache, KernelTotal, KernelPaged, KernelNonpaged, PageSize;
        public uint Handles, Processes, Threads;
    }
    [DllImport("psapi.dll", SetLastError = true)] static extern bool GetPerformanceInfo(out Performance performance, uint size);

    // Of the whole system: MemoryStatus tells a process in a job what is left of its own.
    public static long AvailableCommit() {
        Performance performance;
        if (!GetPerformanceInfo(out performance, (uint)Marshal.SizeOf(typeof(Performance)))) throw new Win32Exception();
        return ((long)performance.CommitLimit.ToUInt64() - (long)performance.CommitTotal.ToUInt64()) * (long)performance.PageSize.ToUInt64();
    }
    public static long PrivateMemory(int id) {
        try { using (Process process = Process.GetProcessById(id)) return process.PrivateMemorySize64; } catch (Exception) { return 0; }
    }

    // Appends one whole line and has it on the disk before it returns.
    public static void AppendLine(string path, string line) {
        byte[] bytes = new UTF8Encoding(false).GetBytes(line + "\n");
        using (FileStream stream = new FileStream(path, FileMode.Append, FileAccess.Write, FileShare.Read)) {
            stream.Write(bytes, 0, bytes.Length);
            stream.Flush(true);
        }
    }
}

}
