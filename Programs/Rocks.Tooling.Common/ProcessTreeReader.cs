using System.Diagnostics;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace Rocks.Tooling.Common;

/// <summary>
/// 프로세스와 살아 있는 자손들의 CPU 시간과 입출력 양을 잰다. 링크처럼 드라이버가 다른 프로그램을 띄워 일하는 도구는 띄운 프로세스만 보면 아무 일도 하지
/// 않는 것처럼 보인다. 자손은 부모 프로세스 번호로 찾는다. 번호는 재사용되므로 부모보다 먼저 시작한 프로세스는 자손이 아니다.
/// </summary>
internal static class ProcessTreeReader
{
    /// <summary>지금 값이다. 재지 못하는 호스트이거나 프로세스를 읽지 못하면 null이다.</summary>
    public static ProcessTreeUsage? Read(Process root)
    {
        if (!OperatingSystem.IsWindows())
        {
            return null;
        }

        try
        {
            if (Measure(root.SafeHandle) is not { } own)
            {
                return null;
            }

            long cpu = own.Cpu;
            ulong io = own.Io;
            ILookup<uint, uint> children = Children();
            var pending = new Stack<(uint Id, long Started)>();
            pending.Push(((uint)root.Id, own.Started));
            var seen = new HashSet<uint> { (uint)root.Id };
            while (pending.TryPop(out (uint Id, long Started) parent))
            {
                foreach (uint child in children[parent.Id])
                {
                    if (!seen.Add(child))
                    {
                        continue;
                    }

                    using SafeProcessHandle handle = OpenProcess(QueryLimitedInformation, false, child);
                    // 그사이 끝난 프로세스는 열리지 않는다.
                    if (handle.IsInvalid || Measure(handle) is not { } usage || usage.Started < parent.Started)
                    {
                        continue;
                    }

                    cpu += usage.Cpu;
                    io += usage.Io;
                    pending.Push((child, usage.Started));
                }
            }

            return new(TimeSpan.FromTicks(cpu), unchecked((long)io));
        }
        catch (Exception error) when (error is InvalidOperationException or System.ComponentModel.Win32Exception)
        {
            return null;
        }
    }

    private static (long Started, long Cpu, ulong Io)? Measure(SafeProcessHandle process) =>
        GetProcessTimes(process, out long started, out _, out long kernel, out long user) && GetProcessIoCounters(process, out IoCounters io)
            ? (started, kernel + user, io.ReadBytes + io.WriteBytes + io.OtherBytes) : null;

    // 부모 번호마다 자식 번호들이다.
    private static ILookup<uint, uint> Children()
    {
        var pairs = new List<(uint Parent, uint Id)>();
        using SafeFileHandle snapshot = CreateToolhelp32Snapshot(SnapshotProcesses, 0);
        var entry = new ProcessEntry { Size = (uint)Marshal.SizeOf<ProcessEntry>() };
        for (bool found = !snapshot.IsInvalid && Process32First(snapshot, ref entry); found; found = Process32Next(snapshot, ref entry))
        {
            pairs.Add((entry.ParentId, entry.Id));
        }

        return pairs.ToLookup(pair => pair.Parent, pair => pair.Id);
    }

    private const uint QueryLimitedInformation = 0x1000;

    private const uint SnapshotProcesses = 0x2;

    // IO_COUNTERS다(winnt.h).
    [StructLayout(LayoutKind.Sequential)]
    private struct IoCounters
    {
        public ulong ReadOperations;
        public ulong WriteOperations;
        public ulong OtherOperations;
        public ulong ReadBytes;
        public ulong WriteBytes;
        public ulong OtherBytes;
    }

    // PROCESSENTRY32W다(tlhelp32.h).
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct ProcessEntry
    {
        public uint Size;
        public uint Usage;
        public uint Id;
        public nuint DefaultHeap;
        public uint Module;
        public uint Threads;
        public uint ParentId;
        public int BasePriority;
        public uint Flags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)]
        public string Name;
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetProcessTimes(SafeProcessHandle process, out long creation, out long exit, out long kernel, out long user);

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetProcessIoCounters(SafeProcessHandle process, out IoCounters counters);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern SafeProcessHandle OpenProcess(uint access, [MarshalAs(UnmanagedType.Bool)] bool inherit, uint id);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern SafeFileHandle CreateToolhelp32Snapshot(uint flags, uint process);

    [DllImport("kernel32.dll", EntryPoint = "Process32FirstW", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool Process32First(SafeFileHandle snapshot, ref ProcessEntry entry);

    [DllImport("kernel32.dll", EntryPoint = "Process32NextW", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool Process32Next(SafeFileHandle snapshot, ref ProcessEntry entry);
}
