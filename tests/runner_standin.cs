// Stands in for ninja, llvm-nm, wsl and every test program in the runner's own tests (tests\runner_lab.ps1), by the name it is
// started under. The folder FAKE_DATA says what each does and keeps what was called and what ran beside what. C# 5 only.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;

static class StandIn {
    static readonly string Data = Environment.GetEnvironmentVariable("FAKE_DATA") ?? "";
    static readonly object Lock = new object();

    [DllImport("kernel32.dll")] static extern IntPtr VirtualAlloc(IntPtr address, UIntPtr size, uint type, uint protection);
    static bool Commit(string megabytes) { return VirtualAlloc(IntPtr.Zero, new UIntPtr(ulong.Parse(megabytes) << 20), 0x3000, 4) != IntPtr.Zero; }

    static string Setting(string name, string otherwise) {
        string value = Environment.GetEnvironmentVariable(name);
        return string.IsNullOrEmpty(value) ? otherwise : value;
    }

    static void Append(string file, string line) {
        for (int i = 0; ; ++i) {
            try { using (FileStream stream = new FileStream(Path.Combine(Data, file), FileMode.Append, FileAccess.Write, FileShare.Read)) { byte[] bytes = new UTF8Encoding(false).GetBytes(line + "\n"); stream.Write(bytes, 0, bytes.Length); return; } }
            catch (IOException) { if (i == 500) throw; Thread.Sleep(10); }
        }
    }
    static void Note(string sign, string platform, string name) { Append("events.txt", sign + " " + platform + " " + name); }

    static string ReadShared(string path) {
        if (!File.Exists(path)) return "";
        using (StreamReader reader = new StreamReader(new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))) return reader.ReadToEnd();
    }

    static int Main(string[] args) {
        Console.OutputEncoding = new UTF8Encoding(false);
        string name = Path.GetFileNameWithoutExtension(Process.GetCurrentProcess().MainModule.FileName).ToLowerInvariant();
        if (args.Length == 2 && args[0] == "child") { Thread.Sleep(int.Parse(args[1])); return 0; }
        Append("calls.txt", name + " " + string.Join(" ", args));
        if (name == "ninja") return Ninja(args);
        if (name == "llvm-nm") { Console.Write(ReadShared(Path.Combine(Data, "symbols.txt"))); return 0; }
        if (name == "wsl") return Wsl(args);
        bool hung;
        return RunProgram(name, "windows", Console.Out, Timeout.Infinite, out hung);
    }

    // Another program or the runner may have the file open at that moment.
    static void Put(string file, string text) {
        for (int i = 0; ; ++i) {
            try { File.WriteAllText(Path.Combine(Data, file), text); return; }
            catch (IOException) { if (i == 500) throw; Thread.Sleep(10); }
        }
    }
    // True the first time a run asks, when the setting is there.
    static bool Once(string setting, string mark) {
        if (Setting(setting, "").Length == 0 || File.Exists(Path.Combine(Data, mark))) return false;
        File.WriteAllText(Path.Combine(Data, mark), "1");
        return true;
    }

    static int Ninja(string[] args) {
        if (Array.IndexOf(args, "-t") >= 0) { Console.Write(ReadShared(Path.Combine(Data, "deps.txt"))); return 0; }
        if (args.Length == 1) return 0;
        string broken = Setting("FAKE_BROKEN", "-");
        Note("+", "windows", "build");
        bool compiling = Array.IndexOf(args, "-k") >= 0;
        string later = Setting("FAKE_BUILD_FREE", "");
        if (compiling && later.Length > 0) Put("free", later);
        Thread.Sleep(int.Parse(Setting("FAKE_BUILD_MS", "20")));
        Console.WriteLine("[1/4] Building CXX object a.cpp.obj");
        if (compiling && Once("FAKE_BUILD_OOM", "oom")) { Console.WriteLine("LLVM ERROR: out of memory"); Note("-", "windows", "build"); return 1; }
        bool fails = Array.IndexOf(args, broken) >= 0;
        if (fails) Console.WriteLine(Setting("FAKE_ROOT", "") + "\\src\\a.cpp:12:5: error: unknown type name 'x'\n   12 | x y;\nninja: build stopped: subcommand failed.");
        else Console.WriteLine("[4/4] Linking CXX executable a.exe");
        Note("-", "windows", "build");
        return fails ? 1 : 0;
    }

    // One instruction in each line of NAME.PLATFORM.txt or NAME.txt.
    static int RunProgram(string name, string platform, TextWriter output, int limit, out bool hung) {
        string script = Path.Combine(Data, name + "." + platform + ".txt");
        if (!File.Exists(script)) script = Path.Combine(Data, name + ".txt");
        string[] lines = File.Exists(script) ? ReadShared(script).Replace("\r", "").Split('\n') : new string[] { "print " + name + ": 1 checks, 0 failed" };
        hung = false;
        Note("+", platform, name);
        try {
            foreach (string line in lines) {
                string[] words = line.Split(new char[] { ' ' }, 2);
                string rest = words.Length > 1 ? words[1] : "";
                switch (words[0]) {
                    case "print": output.WriteLine(rest); output.Flush(); break;
                    case "sleep": Thread.Sleep(int.Parse(rest)); break;
                    case "flag": File.WriteAllText(Path.Combine(Data, rest), "1"); break;
                    case "set": { string[] pair = rest.Split(' '); Put(pair[0], pair[1]); break; }
                    case "wait": while (!File.Exists(Path.Combine(Data, rest))) Thread.Sleep(20); break;
                    case "hang": if (limit == Timeout.Infinite) Thread.Sleep(Timeout.Infinite); Thread.Sleep(limit); hung = true; return -1;
                    case "exit": return int.Parse(rest);
                    case "commit": if (!Commit(rest)) { output.WriteLine("FAIL no memory"); return 1; } break;
                    case "try": output.WriteLine((Commit(rest) ? "given " : "refused ") + rest); break;
                    case "held": output.WriteLine("held " + (Process.GetCurrentProcess().PrivateMemorySize64 >> 20)); break;
                    case "spin": Spin(int.Parse(rest)); break;
                    case "child": Process.Start(new ProcessStartInfo(Process.GetCurrentProcess().MainModule.FileName, "child " + rest) { UseShellExecute = false, CreateNoWindow = true }); break;
                    case "priority": output.WriteLine("priority " + Process.GetCurrentProcess().PriorityClass); break;
                }
            }
            return 0;
        } finally { Note("-", platform, name); }
    }

    static void Spin(int milliseconds) {
        Stopwatch clock = Stopwatch.StartNew();
        List<Thread> threads = new List<Thread>();
        for (int i = 0; i < Environment.ProcessorCount; ++i) { Thread thread = new Thread(() => { while (clock.ElapsedMilliseconds < milliseconds) { } }); thread.Start(); threads.Add(thread); }
        foreach (Thread thread in threads) thread.Join();
    }

    // --- UbuntuBuild, whose paths are those of Windows behind /win/

    static int Wsl(string[] args) {
        if (args[0] == "--list") { Console.WriteLine("UbuntuBuild"); return 0; }
        if (Setting("FAKE_DISTRO", "UbuntuBuild") != "UbuntuBuild") { Console.WriteLine("There is no distribution with the supplied name."); return -1; }
        string program = args[3];
        // sh gets one script. A caller that cuts it apart at its quotes hands it more arguments.
        if (program == "/bin/sh" && args.Length != 6) { Console.WriteLine("/bin/sh: Syntax error: end of file unexpected"); return 2; }
        if (program == "/bin/sh") Console.WriteLine(Setting("FAKE_RELEASE", "Linux x86_64 20.04"));
        else if (program == "/usr/bin/wslpath") Console.WriteLine("/win/" + args[args.Length - 1].Replace('\\', '/'));
        else if (program == "/bin/bash" && Array.IndexOf(args, "graph") >= 0) return CopyGraph(args);
        else if (program == "/usr/bin/env") return Serve(args);
        return 0;
    }

    static int CopyGraph(string[] args) {
        int at = Array.IndexOf(args, "graph");
        if (!File.Exists(Path.Combine(Data, "linux.ninja"))) return 9;
        string there = args[at + 2].Substring(5);
        foreach (string file in new string[] { "linux.ninja", "linux-deps.txt", "linux-symbols.txt" }) File.Copy(Path.Combine(Data, file), Path.Combine(there, file), true);
        return 0;
    }

    static void Say(string text) { lock (Lock) { Console.Write(text); Console.Out.Flush(); } }

    // tools\_linux_tests.sh, as the Windows side sees it.
    static int Serve(string[] args) {
        string stops = ReadShared(Path.Combine(Data, "linux-stops.txt"));
        if (stops.Length > 0) { Say(stops); return 1; }
        string orders = args[Array.IndexOf(args, "--serve") + 1].Substring(5);
        int limit = int.Parse(args[Array.IndexOf(args, "--test-timeout") + 1]);
        string free = Setting("FAKE_LINUX_FREE", "8000");
        Say("\n==> Mirroring the sources\nTIME mirror 1\n\n==> Toolchain clang version 20, RelWithDebInfo\nLIMITS made up\nREADY\nUSE " + free + " 100 1000000 3\n");
        int at = 0, active = 0;
        bool ended = false;
        Stopwatch heard = Stopwatch.StartNew(), told = Stopwatch.StartNew();
        while (!ended || active > 0) {
            string text = ReadShared(orders);
            int end = text.LastIndexOf('\n') + 1;
            string[] lines = end > at ? text.Substring(at, end - at).Split('\n') : new string[0];
            at = Math.Max(at, end);
            foreach (string line in lines) {
                if (line.Length > 0) heard.Restart();
                string[] words = line.Split(' ');
                if (words[0] == "END") { ended = true; continue; }
                if (words[0] == "CPU") { Append("calls.txt", "order " + line); continue; }
                if (words[0] != "BUILD" && words[0] != "RUN") continue;
                Append("calls.txt", "order " + line);
                Interlocked.Increment(ref active);
                new Thread(() => { try { if (words[0] == "BUILD") BuildThere(words); else RunThere(words[1], words[2], limit); } finally { Interlocked.Decrement(ref active); } }).Start();
            }
            if (heard.Elapsed.TotalSeconds > 30) return 1;
            if (told.Elapsed.TotalSeconds > 1) { told.Restart(); Say("USE " + free + " 100 2000000 3\n"); }
            Thread.Sleep(20);
        }
        return 0;
    }

    static void BuildThere(string[] words) {
        string broken = Setting("FAKE_LINUX_BROKEN", "-");
        Note("+", "linux", "build");
        Thread.Sleep(int.Parse(Setting("FAKE_BUILD_MS", "20")));
        Say("[1/2] a\n[2/2] b\n" + (Array.IndexOf(words, broken) > 0 ? "BROKEN " + broken + "\n" : ""));
        for (int i = 3; i < words.Length; ++i) Say("MADE " + words[i] + " 10-20\n");
        Note("-", "linux", "build");
        Say(Once("FAKE_LINUX_SHORT", "shorted") ? "SHORT 0\n" : "BUILT 0\n");
    }

    static void RunThere(string name, string megabytes, int limit) {
        StringWriter output = new StringWriter();
        output.NewLine = "\n";
        bool hung;
        Stopwatch clock = Stopwatch.StartNew();
        int code = RunProgram(name, "linux", output, 1000 * limit, out hung);
        // A program that wants more than it is given is ended by the kernel.
        int killed = int.Parse(megabytes) < int.Parse(Setting("FAKE_LINUX_NEEDS", "0")) ? 1 : 0;
        string why = killed == 1 ? "reached its memory limit of " + megabytes + " MB" : hung ? "timed out after " + limit + " s" : code != 0 ? "exit code " + code : "";
        Say("\n==> Test " + name + "\n" + output + "\nTEST-USED " + name + " 1 " + killed + (" " + Setting("FAKE_LINUX_USED", "")).TrimEnd() + "\n\nTEST-RESULT " + name + (why == "" ? " PASS " : " FAIL ") + (int)clock.Elapsed.TotalSeconds + " " + why + "\n");
    }
}
