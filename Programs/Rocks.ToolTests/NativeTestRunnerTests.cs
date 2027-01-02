using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

/// <summary>
/// 시험을 여러 프로세스로 나누는 실행기(Docs/Design/BuildTargets 3.16절)의 시험이다. 시험 실행 파일 대신 이 도구가 자식으로 뜬다. 가짜 시험은 이름의 앞부분이
/// 할 일을 정한다: Fail은 실패, Crash는 도중에 죽음, Quit은 종료 코드 0으로 도중에 끝남, Hang은 멈춤, Leak은 모두 통과한 뒤 종료 코드 1, Linger는 모두 통과한
/// 뒤 멈춤, Refuse는 첫 시험 전에 끝남, Garbage는 모르는 진행 줄이다. 나머지는 통과한다.
/// </summary>
internal static class NativeTestRunnerTests
{
    private const string FakeChild = "--fake-native-tests";

    public static void Register(TestSuite suite, Options options)
    {
        suite.Add("NativeTestRunner.SplitsEveryTestOnce", async () =>
        {
            using Fake fake = new(options, Enumerable.Range(0, 60).Select(index => $"Pass_{index}"));
            NativeTestSummary summary = await NativeTestRunner.RunAsync(fake.Run with { Jobs = 3 });
            Verify.That(summary is { Succeeded: true, Listed: 60, Selected: 60, Passed: 60 } && summary.Processes > 3, summary.ToString());
            string[] expected = [.. fake.Names.Order(StringComparer.Ordinal)];
            Verify.That(fake.Started().Order(StringComparer.Ordinal).SequenceEqual(expected), "Every test must run exactly once");
            using JsonDocument report = fake.Report();
            Verify.That(report.RootElement.GetProperty("tests").EnumerateArray().Select(test => test.GetProperty("name").GetString()!).SequenceEqual(expected),
                "The report lists the tests by name");
            Verify.Equal(0, report.RootElement.GetProperty("failures").GetInt32(), "failures");
        });
        suite.Add("NativeTestRunner.BrokenProcessesBlameOnlyTheRunningTest", async () =>
        {
            // 이름순으로 Crash, Fail, Hang, Pass, Quit이다. 죽은 시험 뒤의 것은 새 프로세스가 돈다.
            using Fake fake = new(options, ["Crash_A", "Fail_A", "Hang_A", "Pass_A", "Quit_A", "Zero_A"]);
            NativeTestSummary summary = await NativeTestRunner.RunAsync(fake.Run with { IdleLimit = TimeSpan.FromSeconds(10), StartLimit = TimeSpan.FromMinutes(5) });
            Verify.That(summary is { Succeeded: false, Passed: 2, Failed: 4, NotRun: 0, Processes: 4, ProcessFailures: 0 }, summary + "\n" + fake.Output);
            Verify.Equal(6, fake.Started().Length, "A broken process must not run a test again");
            using JsonDocument report = fake.Report();
            Dictionary<string, string?> reasons = report.RootElement.GetProperty("tests").EnumerateArray().ToDictionary(
                test => test.GetProperty("name").GetString()!, test => test.TryGetProperty("reason", out JsonElement reason) ? reason.GetString() : null);
            Verify.That(reasons["Crash_A"]!.Contains("exit code 9", StringComparison.Ordinal), reasons["Crash_A"]!);
            Verify.That(reasons["Quit_A"]!.Contains("exit code 0", StringComparison.Ordinal), reasons["Quit_A"]!);
            Verify.That(reasons["Hang_A"]!.Contains("no result for", StringComparison.Ordinal), reasons["Hang_A"]!);
            Verify.Equal(null, reasons["Pass_A"], "A passing test has no reason");
            Verify.That(fake.Output.Contains("output of Fail_A", StringComparison.Ordinal), "The log of a failed process must be shown");
        });
        suite.Add("NativeTestRunner.ProcessFailuresAreNotTestFailures", async () =>
        {
            foreach (string name in new[] { "Leak_A", "Linger_A" })
            {
                using Fake fake = new(options, [name, "Pass_A"]);
                NativeTestSummary summary = await NativeTestRunner.RunAsync(fake.Run with { EndLimit = TimeSpan.FromSeconds(2) });
                Verify.That(summary is { Succeeded: false, Passed: 2, Failed: 0, ProcessFailures: 1 }, name + ": " + summary);
                using JsonDocument report = fake.Report();
                Verify.Equal(1, report.RootElement.GetProperty("failures").GetInt32(), "A process failure counts in the report");
            }
        });
        suite.Add("NativeTestRunner.ProcessesThatNeverStartStopTheRun", async () =>
        {
            using Fake fake = new(options, ["Pass_A", "Refuse_A"]);
            NativeTestSummary summary = await NativeTestRunner.RunAsync(fake.Run);
            Verify.That(summary is { Succeeded: false, Passed: 0, Failed: 0, NotRun: 2, Processes: 3, ProcessFailures: 3 }, summary.ToString());
            Verify.That(fake.Output.Contains("Stopped: test processes do not start", StringComparison.Ordinal), fake.Output);
        });
        suite.Add("NativeTestRunner.ManyBrokenProcessesStopTheRun", async () =>
        {
            using Fake fake = new(options, Enumerable.Range(0, 30).Select(index => $"Crash_{index}"));
            NativeTestSummary summary = await NativeTestRunner.RunAsync(fake.Run);
            Verify.That(summary is { Succeeded: false, Failed: 10, NotRun: 20, Processes: 10 }, summary.ToString());
        });
        suite.Add("NativeTestRunner.TotalLimitStillWritesTheReport", async () =>
        {
            using Fake fake = new(options, ["Hang_A", "Pass_A"]);
            NativeTestSummary summary = await NativeTestRunner.RunAsync(fake.Run with { TotalLimit = TimeSpan.FromSeconds(3) });
            Verify.That(summary is { Succeeded: false, NotRun: 2 }, summary.ToString());
            using JsonDocument report = fake.Report();
            Verify.Equal("NOT RUN", report.RootElement.GetProperty("tests")[0].GetProperty("status").GetString(), "status");
        });
        suite.Add("NativeTestRunner.UnknownProgressIsAFailure", async () =>
        {
            using Fake fake = new(options, ["Garbage_A"]);
            NativeTestSummary summary = await NativeTestRunner.RunAsync(fake.Run);
            Verify.That(summary is { Succeeded: false, Failed: 1 }, summary.ToString());
        });
        suite.Add("NativeTestRunner.ResumeKeepsOnlyConfirmedPasses", async () =>
        {
            using Fake fake = new(options, ["Fail_A", "Leak_A", "Pass_A"]);
            NativeTestRun run = fake.Run with { Resume = true };
            // Pass_A만 종료 코드 0으로 끝난 프로세스에서 통과한다.
            await NativeTestRunner.RunAsync(run with { Filter = "Pass_A" });
            NativeTestSummary leaked = await NativeTestRunner.RunAsync(run with { Exclude = "Fail" });
            Verify.That(leaked is { Succeeded: false, Selected: 2, Passed: 2, Resumed: 1, ProcessFailures: 1 }, "First: " + leaked);
            NativeTestSummary again = await NativeTestRunner.RunAsync(run with { Exclude = "Fail" });
            Verify.That(again is { Succeeded: false, Resumed: 1, ProcessFailures: 1 }, "A leak must not disappear: " + again);

            // 쓰다 끊긴 줄은 이름이 아니다.
            File.AppendAllText(Path.Combine(run.ResultsDirectory, "passed.txt"), "Leak_A");
            Verify.Equal(1, (await NativeTestRunner.RunAsync(run)).Resumed, "A cut line");
            fake.SourceState = "changed";
            Verify.Equal(0, (await NativeTestRunner.RunAsync(run)).Resumed, "Changed sources");
            Verify.That(fake.Output.Contains("starting from the first test", StringComparison.Ordinal), "The restart must be announced");
            Verify.Equal(0, (await NativeTestRunner.RunAsync(run with { Resume = false })).Resumed, "Without resume");
        });
        suite.Add("NativeTestRunner.BadListsAndSelectionsAreErrors", async () =>
        {
            using (Fake cut = new(options, ["Pass_A", "not a name"]))
            {
                await Verify.ThrowsAsync<InvalidDataException>(() => NativeTestRunner.RunAsync(cut.Run));
            }

            using (Fake twice = new(options, ["Pass_A", "Pass_A"]))
            {
                await Verify.ThrowsAsync<InvalidDataException>(() => NativeTestRunner.RunAsync(twice.Run));
            }

            using Fake fake = new(options, ["Pass_A", "Pass_AB"]);
            string tests = Path.Combine(fake.Run.WorkingDirectory, "tests.txt");
            File.WriteAllText(tests, "Pass_A\r\n\r\n");
            Verify.Equal(1, (await NativeTestRunner.RunAsync(fake.Run with { TestsFile = tests })).Selected, "The list file holds exact names");
            File.WriteAllText(tests, "Pass_A\nPass_Missing\n");
            await Verify.ThrowsAsync<ArgumentException>(() => NativeTestRunner.RunAsync(fake.Run with { TestsFile = tests }));
            await Verify.ThrowsAsync<ArgumentException>(() => NativeTestRunner.RunAsync(fake.Run with { Filter = "Missing" }));
            using (new FileStream(Path.Combine(fake.Run.ResultsDirectory, "run.lock"), FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None))
            {
                await Verify.ThrowsAsync<IOException>(() => NativeTestRunner.RunAsync(fake.Run));
            }
        });
        suite.Add("NativeTestRunner.DefaultJobsFollowTestsAndMemory", () =>
        {
            const long gigabyte = 1L << 30;
            Verify.Equal(1, NativeTestRunner.ChooseJobs(8, 24, 64 * gigabyte, NativeTestRunner.SingleProcessTests), "Few tests");
            Verify.Equal(8, NativeTestRunner.ChooseJobs(8, 24, 64 * gigabyte, 42000), "Requested");
            Verify.Equal(2, NativeTestRunner.ChooseJobs(8, 3, 7 * gigabyte, 42000), "Memory");
            Verify.Equal(1, NativeTestRunner.ChooseJobs(8, 3, gigabyte, 42000), "At least one");
        });
    }

    /// <summary>가짜 시험 실행 파일로 뜬 자식이면 그 일을 하고 종료 코드를 준다.</summary>
    public static async Task<int?> TryRunChildAsync(string[] args)
    {
        if (args.Length < 3 || args[0] != FakeChild)
        {
            return null;
        }

        if (args[2] == "--list")
        {
            Console.Write(File.ReadAllText(Path.Combine(args[1], "list.txt")));
            return 0;
        }

        string[] names = File.ReadAllLines(args[Array.IndexOf(args, "--tests") + 1]);
        string progressPath = args[Array.IndexOf(args, "--progress") + 1];
        if (names.Any(name => name.StartsWith("Refuse", StringComparison.Ordinal)))
        {
            return 3;
        }

        await using StreamWriter progress = new(progressPath) { AutoFlush = true, NewLine = "\n" };
        int failed = 0;
        foreach (string name in names)
        {
            progress.WriteLine("START " + name);
            File.WriteAllText(Path.Combine(args[1], "started", Guid.NewGuid().ToString("N")), name);
            Console.WriteLine("output of " + name);
            switch (name.Split('_')[0])
            {
                case "Crash":
                    return 9;
                case "Quit":
                    return 0;
                case "Hang":
                    await Task.Delay(Timeout.InfiniteTimeSpan);
                    break;
                case "Garbage":
                    progress.WriteLine("SKIP " + name);
                    await Task.Delay(Timeout.InfiniteTimeSpan);
                    break;
                case "Fail":
                    ++failed;
                    progress.WriteLine($"FAIL {name} 5 1");
                    continue;
            }

            progress.WriteLine($"PASS {name} 5");
        }

        progress.WriteLine($"END {failed} {failed}");
        if (names.Any(name => name.StartsWith("Linger", StringComparison.Ordinal)))
        {
            await Task.Delay(Timeout.InfiniteTimeSpan);
        }

        return failed != 0 || names.Any(name => name.StartsWith("Leak", StringComparison.Ordinal)) ? 1 : 0;
    }

    private sealed class Fake : IDisposable
    {
        private readonly TemporaryDirectory temporary = new();
        private readonly List<string> lines = [];

        public Fake(Options options, IEnumerable<string> names)
        {
            Names = [.. names];
            File.WriteAllText(temporary.FilePath("list.txt"), string.Concat(Names.Select(name => name + "\n")));
            Directory.CreateDirectory(temporary.FilePath("started"));
            ProcessSpec command = SelfProcess.Command(["child", FakeChild, temporary.Root], options.Root);
            Run = new(command.FileName, temporary.Root, temporary.FilePath("results"), temporary.FilePath("report.json"))
            {
                LeadingArguments = command.Arguments,
                SourceState = _ => Task.FromResult(SourceState),
                WriteLine = lines.Add
            };
        }

        public string[] Names { get; }

        public NativeTestRun Run { get; }

        public string SourceState { get; set; } = "same";

        public string Output => string.Join('\n', lines);

        public string[] Started() => [.. Directory.EnumerateFiles(temporary.FilePath("started")).Select(File.ReadAllText)];

        public JsonDocument Report() => JsonDocument.Parse(File.ReadAllBytes(temporary.FilePath("report.json")));

        // 방금 끝난 프로세스가 쓴 파일을 백신 같은 프로그램이 잠깐 열고 있을 수 있다.
        public void Dispose() => SharingRetry.Run(temporary.Root, temporary.Dispose);
    }
}
