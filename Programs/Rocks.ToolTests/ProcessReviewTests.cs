using System.Diagnostics;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

internal static class ProcessReviewTests
{
    // --review-lines 자식이 부모의 표시 파일을 기다리는 기한과 확인 간격이다.
    private static readonly TimeSpan ReviewLinesDeadline = TimeSpan.FromSeconds(30);
    private static readonly TimeSpan ReviewLinesPoll = TimeSpan.FromMilliseconds(10);

    // --review-flood 자식의 출력(줄 수 × 길이 — 8 MiB, pipe 버퍼보다 크다)과 실행 기한이다.
    private const int ReviewFloodLines = 8192;
    private const int ReviewFloodLineLength = 1023;
    private static readonly TimeSpan ReviewFloodDeadline = TimeSpan.FromSeconds(60);

    public static void Register(TestSuite suite, Options options)
    {
        suite.Add("process-review-invalid-timeout-cannot-start-child", async () =>
        {
            using TemporaryDirectory temporary = new();
            string marker = temporary.FilePath("started.txt");
            foreach (TimeSpan invalid in new[] { TimeSpan.Zero, TimeSpan.FromMilliseconds(-2), TimeSpan.MaxValue })
            {
                await Verify.ThrowsAsync<ArgumentOutOfRangeException>(() => ProcessRunner.RunAsync(
                    SelfProcess.Command(["child", "--review-marker", marker], options.Root, invalid)));
            }

            await Task.Delay(300);
            Verify.That(!File.Exists(marker), "Rejected timeout launched a child");
        });
        suite.Add("process-review-cancelled-before-start-cannot-create-marker", async () =>
        {
            using TemporaryDirectory temporary = new();
            string marker = temporary.FilePath("started.txt");
            using CancellationTokenSource cancellation = new();
            cancellation.Cancel();
            await Verify.ThrowsAsync<OperationCanceledException>(() => ProcessRunner.RunAsync(
                SelfProcess.Command(["child", "--review-marker", marker], options.Root), cancellation.Token));
            Verify.That(!File.Exists(marker), "Pre-cancelled call launched a child");
        });
        // 들여쓰기를 뺀 byte 출력(ProcessSpec.CompactUtf8Output)은 줄 앞 공백과 줄 끝만 버린다: 줄 안의 공백, 여러 byte 글자, 읽기 버퍼 경계를
        // 걸친 긴 줄과 긴 들여쓰기가 그대로다. 문자열 출력은 비고, 줄 콜백과 함께 쓰면 거부한다.
        suite.Add("process-review-compact-output-drops-only-indentation", async () =>
        {
            ProcessSpec command = SelfProcess.Command(["child", "--review-indented"], options.Root) with { CompactUtf8Output = true };
            ProcessResult result = await ProcessRunner.RunAsync(command);
            Verify.Equal(0, result.ExitCode, "Exit code");
            Verify.Equal("", result.StdOut, "Compact stdout string");
            string expected = string.Concat(ReviewIndentedLines().Select(line => line.TrimStart(' ')));
            Verify.Equal(expected, System.Text.Encoding.UTF8.GetString(result.Utf8StdOut.Span), "Compact stdout bytes");
            Verify.Throws<ArgumentException>(() => ProcessRunner.RunAsync(command with { OnOutputLine = _ => { } }).GetAwaiter().GetResult());
        });
        // 줄 콜백은 줄이 오는 대로 불린다(ScriptRuntime 36-EI6f4.ko.md 32.114절 b-D2): 자식은 첫 줄을 쓴 뒤 부모 콜백이 만드는 표시 파일을
        // 기다리므로, 끝에 모아 부르면 자식이 자기 기한에 실패한다(명시 gate — 시간 운이 없다).
        suite.Add("process-review-line-callbacks-stream", async () =>
        {
            using TemporaryDirectory temporary = new();
            string marker = temporary.FilePath("seen-first.txt");
            var gate = new Lock();
            var output = new List<string>();
            var errors = new List<string>();
            ProcessSpec command = SelfProcess.Command(["child", "--review-lines", marker], options.Root) with
            {
                OnOutputLine = line =>
                {
                    lock (gate)
                    {
                        output.Add(line);
                    }

                    if (line == "first")
                    {
                        File.WriteAllText(marker, "seen");
                    }
                },
                OnErrorLine = line =>
                {
                    lock (gate)
                    {
                        errors.Add(line);
                    }
                }
            };
            ProcessResult result = await ProcessRunner.RunAsync(command);
            Verify.Equal(0, result.ExitCode, "Exit code");
            Verify.Equal("", result.StdOut, "Streamed stdout string");
            Verify.Equal("", result.StdErr, "Streamed stderr string");
            Verify.That(output.SequenceEqual(["first", "second"]), "Output lines: " + string.Join("|", output));
            Verify.That(errors.SequenceEqual(["problem"]), "Error lines: " + string.Join("|", errors));
        });
        // 콜백이 던지면 남은 줄을 읽어 버려 자식이 가득 찬 pipe에 막히지 않고, 실행은 그 예외로 끝난다(32.117절 S1). 자식은 pipe 버퍼보다 큰 출력을
        // 쓰므로 읽어 버리지 않으면 끝나지 않고 기한(TimeoutException)에 걸린다.
        suite.Add("process-review-line-callback-failure-drains", async () =>
        {
            ProcessSpec command = SelfProcess.Command(["child", "--review-flood"], options.Root, ReviewFloodDeadline) with
            {
                OnOutputLine = _ => throw new InvalidOperationException("callback failed")
            };
            Exception? caught = null;
            try
            {
                await ProcessRunner.RunAsync(command);
            }
            catch (Exception error)
            {
                caught = error;
            }

            // 감싼 정리 예외(파생 형)가 아니라 콜백의 그 예외다(32.118절 N4).
            Verify.That(caught?.GetType() == typeof(InvalidOperationException) && caught.Message == "callback failed",
                "Callback failure: " + caught);
        });
        suite.Add("process-review-running-cancellation-drains", async () =>
        {
            using CancellationTokenSource cancellation = new(TimeSpan.FromMilliseconds(300));
            long started = Stopwatch.GetTimestamp();
            await Verify.ThrowsAsync<OperationCanceledException>(() => ProcessRunner.RunAsync(
                SelfProcess.Command(["child", "--hang"], options.Root), cancellation.Token));
            Verify.That(Stopwatch.GetElapsedTime(started) < TimeSpan.FromSeconds(10), "Cancellation cleanup was not bounded");
        });
        suite.Add("process-review-exited-parent-open-child-pipe-has-deadline", async () =>
        {
            using TemporaryDirectory temporary = new();
            string childId = temporary.FilePath("child.pid");
            long ready = 0;
            try
            {
                bool rejected = false;
                try
                {
                    await SelfProcess.RunWithDeadlineAfterReadyAsync(["child", "--review-fork-pipe", childId], options.Root,
                        TimeSpan.FromSeconds(1), onReady: () => ready = Stopwatch.GetTimestamp());
                }
                catch (TimeoutException)
                {
                    rejected = true;
                }
                catch (IOException error)
                {
                    Verify.Contains("Process cleanup incomplete:", error.Message, "Expected explicit incomplete pipe cleanup");
                    rejected = true;
                }

                Verify.That(rejected, "An open descendant pipe was reported as successful completion");
                Verify.That(ready != 0 && File.Exists(childId), "Fixture never spawned the pipe-holding child");
                Verify.That(Stopwatch.GetElapsedTime(ready) < TimeSpan.FromSeconds(9), "Pipe drain ignored its deadline");
            }
            finally
            {
                // 부모 종료 후 분리된 후손까지 Common이 격리한다고 주장하지 않는다. fixture owner가 회수한다.
                if (File.Exists(childId))
                {
                    try
                    {
                        using Process descendant = Process.GetProcessById(int.Parse(File.ReadAllText(childId), System.Globalization.CultureInfo.InvariantCulture));
                        if (!descendant.HasExited)
                        {
                            descendant.Kill(entireProcessTree: true);
                        }

                        await descendant.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(5));
                    }
                    catch (ArgumentException) { }
                }
            }
        });
        suite.Add("process-review-vs-environment-unicode-roundtrip", async () =>
        {
            // 빌드 환경은 허용 목록만 넘긴다. 허용 목록의 변수(SOURCE_DATE_EPOCH)로 Visual Studio 환경 출력의 Unicode·'=' 왕복을 보고,
            // 목록 밖 변수는 빠지는지 확인한다.
            const string key = "SOURCE_DATE_EPOCH";
            const string outside = "ROCKS_ENV_REVIEW_VALUE";
            const string expected = "한글 경로🎮=표시값";
            string? oldValue = Environment.GetEnvironmentVariable(key);
            string? oldOutside = Environment.GetEnvironmentVariable(outside);
            string? oldVc = Environment.GetEnvironmentVariable("VCToolsInstallDir");
            string? oldInclude = Environment.GetEnvironmentVariable("INCLUDE");
            try
            {
                Environment.SetEnvironmentVariable(key, expected);
                Environment.SetEnvironmentVariable(outside, expected);
                if (OperatingSystem.IsWindows())
                {
                    Environment.SetEnvironmentVariable("VCToolsInstallDir", null);
                    Environment.SetEnvironmentVariable("INCLUDE", expected);
                }

                NativeEnvironmentResult reported = await NativeEnvironment.CreateReportedAsync();
                Dictionary<string, string?> environment = reported.Variables;
                if (OperatingSystem.IsWindows())
                {
                    // 셸에 남은 검색 경로는 빌드에 들어가지 않고, 버렸다고 알린다(Docs/Design/WindowsBuildEnvironment.ko.md 4.3절).
                    Verify.That(!environment["INCLUDE"]!.Contains(expected, StringComparison.Ordinal), "An inherited INCLUDE reached the build");
                    Verify.That(reported.Removed.Contains("INCLUDE"), "A dropped INCLUDE was not reported");
                }

                Verify.Equal(expected, environment[key], "Native environment corrupted Unicode or equals in value");
                Verify.That(!environment.ContainsKey(outside), "Native environment passed a variable outside the allowlist");
            }
            finally
            {
                Environment.SetEnvironmentVariable(key, oldValue);
                Environment.SetEnvironmentVariable(outside, oldOutside);
                Environment.SetEnvironmentVariable("VCToolsInstallDir", oldVc);
                Environment.SetEnvironmentVariable("INCLUDE", oldInclude);
            }
        });
    }

    // --review-indented 자식이 쓰는 줄이다. 긴 줄과 긴 들여쓰기는 ProcessRunner의 읽기 버퍼(64 KiB)보다 크다.
    private static string[] ReviewIndentedLines() =>
        ["{", "  \"name\": \"가 나  다\",", "", new string(' ', 70_000) + "\"deep\": 1,", "    \"long\": \"" + string.Concat(Enumerable.Repeat("가 b", 30_000)) + "\"", "}"];

    // Program.ChildAsync에서 기존 child mode보다 먼저 호출한다. shell/Python 없이 스스로를 실행한다.
    public static async Task<int?> TryRunChildAsync(string[] arguments)
    {
        if (arguments.Length == 2 && arguments[0] == "--review-marker")
        {
            await File.WriteAllTextAsync(arguments[1], "started");
            return 0;
        }

        if (arguments.Length == 2 && arguments[0] == "--review-lines")
        {
            Console.Out.WriteLine("first");
            Console.Out.Flush();
            // 부모가 첫 줄을 받았다는 표시를 기다린다. 부모가 줄을 모아 끝에 넘기면 오지 않으므로 기한 뒤 실패한다.
            DateTime deadline = DateTime.UtcNow + ReviewLinesDeadline;
            while (!File.Exists(arguments[1]))
            {
                if (DateTime.UtcNow > deadline)
                {
                    await Console.Error.WriteLineAsync("the parent did not see the first line");
                    return 2;
                }

                await Task.Delay(ReviewLinesPoll);
            }

            Console.Out.WriteLine("second");
            Console.Error.WriteLine("problem");
            return 0;
        }

        if (arguments.SequenceEqual(new[] { "--review-indented" }))
        {
            using Stream output = Console.OpenStandardOutput();
            foreach (string line in ReviewIndentedLines())
            {
                await output.WriteAsync(System.Text.Encoding.UTF8.GetBytes(line + Environment.NewLine));
            }

            return 0;
        }

        if (arguments.SequenceEqual(new[] { "--review-flood" }))
        {
            string line = new('x', ReviewFloodLineLength);
            for (int index = 0; index < ReviewFloodLines; ++index)
            {
                Console.Out.WriteLine(line);
            }

            return 0;
        }

        if (arguments.SequenceEqual(new[] { "--review-hold-pipe" }))
        {
            await Task.Delay(TimeSpan.FromSeconds(30));
            return 0;
        }

        if (arguments.Length == 2 && arguments[0] == "--review-fork-pipe")
        {
            ProcessSpec command = SelfProcess.Command(["child", "--review-hold-pipe"], Directory.GetCurrentDirectory());
            ProcessStartInfo start = new(command.FileName) { UseShellExecute = false, CreateNoWindow = true };
            foreach (string argument in command.Arguments)
            {
                start.ArgumentList.Add(argument);
            }

            using Process child = Process.Start(start) ?? throw new InvalidOperationException("Could not start child fixture");
            await File.WriteAllTextAsync(arguments[1], child.Id.ToString(System.Globalization.CultureInfo.InvariantCulture));
            SelfProcess.ReportReady();
            return 0;
        }

        return null;
    }
}
