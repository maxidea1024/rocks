using System.Diagnostics;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

/// <summary>
/// 일하는 중인 프로세스를 끊지 않는 시간 제한(Docs/Design/UnityBuildPch.ko.md 13.1절)의 시험이다. 판단은 값을 넣어 보고, 실제 프로세스는 멈춘 것과 손자가
/// 일하는 것 둘만 본다. 어느 쪽도 얼마나 빨리 끝나는지에는 기대지 않는다.
/// </summary>
internal static class ProcessTimeLimitTests
{
    private const string BusyChild = "--time-limit-busy";

    private const string BusyParent = "--time-limit-busy-parent";

    public static void Register(TestSuite suite, Options options)
    {
        suite.Add("ProcessTimeLimit.WatchKeepsWorkingProcessesAndStopsTheRest", () =>
        {
            var limit = new ProcessTimeLimit(TimeSpan.FromMinutes(5), Idle: TimeSpan.FromMinutes(5), Maximum: TimeSpan.FromMinutes(30), Cpu: TimeSpan.FromMinutes(5));
            static TimeSpan At(double minutes) => TimeSpan.FromMinutes(minutes);
            static ProcessTreeUsage Used(double cpuSeconds, long io) => new(TimeSpan.FromSeconds(cpuSeconds), io);

            // CPU만, 입출력만 늘어도 일하는 중이다. 자식이 끝나 합이 줄어도 그렇다.
            var working = new ProcessWatch(limit);
            Verify.Equal(null, working.Check(At(5), Used(10, 100)), "The first look must not stop a process");
            Verify.Equal(null, working.Check(At(9.9), Used(10.01, 100)), "CPU time is progress");
            Verify.Equal(null, working.Check(At(14.8), Used(10.01, 101)), "I/O is progress");
            Verify.Equal(null, working.Check(At(19.7), Used(2, 50)), "A finished child is progress");
            Verify.Equal(null, working.Check(At(24.6), Used(2, 50)), "Less than the idle time must not stop a process");
            Verify.Equal("it used no CPU time and no I/O for 5 minutes", working.Check(At(24.7), Used(2, 50)), "An idle process");

            Verify.Equal("it was still running after 30 minutes", new ProcessWatch(limit).Check(At(30), Used(1, 1)), "The maximum");
            Verify.Equal("it used 5 minutes of CPU time", new ProcessWatch(limit).Check(At(6), Used(300, 1)), "The CPU limit");
            Verify.Equal(null, new ProcessWatch(limit with { Cpu = null }).Check(At(6), Used(4000, 1)), "Without a CPU limit the sum is not looked at");
            Verify.Equal("it exceeded its time limit of 5 minutes", new ProcessWatch(limit).Check(At(5), null), "A host that cannot measure keeps the base limit");
        });
        suite.Add("ProcessTimeLimit.InvalidLimitsAreRejectedBeforeStart", async () =>
        {
            using TemporaryDirectory temporary = new();
            string marker = temporary.FilePath("started.txt");
            TimeSpan second = TimeSpan.FromSeconds(1);
            foreach (ProcessTimeLimit invalid in new ProcessTimeLimit[]
                { new(TimeSpan.Zero, second, second), new(second, TimeSpan.Zero, second), new(second * 2, second, second), new(second, second, second) { Interval = TimeSpan.Zero } })
            {
                await Verify.ThrowsAsync<ArgumentOutOfRangeException>(() => ProcessRunner.RunAsync(
                    SelfProcess.Command(["child", "--review-marker", marker], options.Root) with { TimeLimit = invalid }));
            }

            Verify.That(!File.Exists(marker), "A rejected limit launched a child");
        });
        suite.Add("ProcessTimeLimit.FinishedProcessKeepsItsResult", async () =>
        {
            ProcessResult result = await ProcessRunner.RunAsync(SelfProcess.Command(["child", "--exit-code", "7"], options.Root) with
            {
                TimeLimit = new(TimeSpan.FromMinutes(5), TimeSpan.FromMinutes(5), TimeSpan.FromMinutes(30))
            });
            Verify.Equal(7, result.ExitCode, "Exit code");
        });
        suite.Add("ProcessTimeLimit.HungProcessIsStopped", async () =>
        {
            int extended = 0;
            string message = await StopAsync(options, "--hang", new(TimeSpan.FromMilliseconds(1), Idle: TimeSpan.FromSeconds(1), Maximum: TimeSpan.FromMinutes(2),
                Extended: _ => ++extended)
            { Interval = TimeSpan.FromMilliseconds(50) });
            bool measured = OperatingSystem.IsWindows();
            Verify.That(message.Contains(measured ? "(it used no CPU time and no I/O for 1 s)" : "(it exceeded its time limit of 0.001 s)", StringComparison.Ordinal), message);
            Verify.Equal(measured ? 1 : 0, extended, "The extension must be announced once");
        });
        suite.Add("ProcessTimeLimit.ExpiredDeadlineNamesTheWork", async () =>
        {
            string message = await StopAsync(SelfProcess.Command(["child", "--hang"], options.Root) with
            {
                Timeout = TimeSpan.FromMilliseconds(500),
                Purpose = "asking for a value"
            });
            Verify.Contains(" while asking for a value (0.5 s)", message, "what the process was doing and its limit");
        });
        if (OperatingSystem.IsWindows())
        {
            // 띄운 프로세스는 기다리기만 하고 손자가 계산한다. 자손을 세지 않으면 이 CPU 시간에 닿지 못하고 멈춘 것으로 끊긴다.
            suite.Add("ProcessTimeLimit.DescendantsAreCounted", async () =>
            {
                string message = await StopAsync(options, BusyParent, new(TimeSpan.FromMilliseconds(1), Idle: TimeSpan.FromMinutes(1), Maximum: TimeSpan.FromMinutes(2),
                    Cpu: TimeSpan.FromSeconds(3))
                { Interval = TimeSpan.FromMilliseconds(50) });
                Verify.That(message.Contains("(it used 3 s of CPU time)", StringComparison.Ordinal), message);
            });
        }
    }

    public static async Task<int?> TryRunChildAsync(string[] arguments)
    {
        if (arguments.SequenceEqual([BusyChild]))
        {
            // 부모가 끊지 못해도 남지 않게 끝을 둔다.
            for (long started = Stopwatch.GetTimestamp(); Stopwatch.GetElapsedTime(started) < TimeSpan.FromMinutes(2);)
            {
                Thread.SpinWait(1000);
            }

            return 0;
        }

        if (arguments.SequenceEqual([BusyParent]))
        {
            ProcessSpec command = SelfProcess.Command(["child", BusyChild], Directory.GetCurrentDirectory());
            using Process child = Process.Start(new ProcessStartInfo(command.FileName, command.Arguments) { UseShellExecute = false, CreateNoWindow = true })
                ?? throw new InvalidOperationException("Could not start child fixture");
            await child.WaitForExitAsync();
            return 0;
        }

        return null;
    }

    private static Task<string> StopAsync(Options options, string child, ProcessTimeLimit limit) =>
        StopAsync(SelfProcess.Command(["child", child], options.Root) with { TimeLimit = limit });

    private static async Task<string> StopAsync(ProcessSpec spec)
    {
        try
        {
            await ProcessRunner.RunAsync(spec);
        }
        catch (TimeoutException error)
        {
            return error.Message;
        }

        throw new InvalidOperationException("The process was not stopped");
    }
}
