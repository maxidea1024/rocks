using System.ComponentModel;
using System.Diagnostics;
using System.Globalization;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace Rocks.Tooling.Common;

/// <summary>
/// 네이티브 시험 실행 파일 하나의 시험을 여러 프로세스로 나눠 돌린다(Docs/Design/BuildTargets 3.16절). 결과는 프로세스마다의 진행 파일로만
/// 정한다. 도중에 죽거나 멈춘 프로세스는 돌던 시험만 실패로 적고 나머지를 다시 나눠 준다.
/// </summary>
public sealed class NativeTestRunner
{
    /// <summary>이보다 적은 시험은 기본으로 프로세스 하나가 모두 돈다.</summary>
    public const int SingleProcessTests = 5000;

    private const int MaximumBatch = 200;
    private const int MaximumStartFailures = 3;
    private const int MaximumBrokenProcesses = 10;
    private const int MaximumJobs = 32;
    // 실패한 시험이 있으면 네이티브 실행기가 돌려주는 값이다.
    private const int TestsFailedExitCode = 1;
    private const int LogTailLines = 200;
    private const long BytesPerProcess = 3L << 30;
    private const string Seed = "7351";
    private static readonly Regex TestName = new(@"^[A-Za-z_]\w*$", RegexOptions.CultureInvariant, RegexLimits.MatchTimeout);
    private static readonly TimeSpan PollInterval = TimeSpan.FromMilliseconds(200);

    private readonly NativeTestRun run;
    private readonly Lock gate = new();
    private readonly LinkedList<string> pending = new();
    private readonly SortedDictionary<string, TestOutcome> outcomes = new(StringComparer.Ordinal);
    private readonly List<BatchOutcome> batches = [];
    private readonly CancellationTokenSource stopping = new();
    private readonly string batchDirectory;
    private readonly string passedPath;
    private int jobs;
    private int started;
    private int active;
    private int startFailures;
    private int brokenProcesses;
    private bool single;
    private string? stopReason;

    private NativeTestRunner(NativeTestRun run)
    {
        this.run = run;
        batchDirectory = Path.Combine(run.ResultsDirectory, "batches");
        passedPath = Path.Combine(run.ResultsDirectory, "passed.txt");
    }

    private enum TestStatus
    {
        Pass,
        Fail,
        NotRun
    }

    private sealed record TestOutcome(TestStatus Status, long Nanoseconds = 0, long Failures = 0, string? Reason = null, bool Resumed = false);

    private sealed record BatchOutcome(int Number, string TestsPath, string LogPath, int? ExitCode, int Started, TimeSpan Elapsed, string? Failure, bool HasFailures,
        bool IsProcessFailure);

    /// <summary>
    /// 시험을 돌리고 보고서를 쓴다. 시험의 실패는 결과로 알린다. 목록을 얻지 못했거나 고른 시험이 없거나 이름을 모르거나 같은 결과 폴더를 다른 실행이
    /// 쓰고 있으면 예외다. 취소하면 시험 프로세스를 끊고 <see cref="OperationCanceledException"/>을 던진다.
    /// </summary>
    public static async Task<NativeTestSummary> RunAsync(NativeTestRun run, CancellationToken cancellationToken = default)
    {
        ArgumentNullException.ThrowIfNull(run);
        if (run.Jobs is < 1 or > MaximumJobs || run.DefaultJobs < 1)
        {
            throw new ArgumentOutOfRangeException(nameof(run), $"The number of test processes must be between 1 and {MaximumJobs}.");
        }

        if (run.IdleLimit <= TimeSpan.Zero || run.TotalLimit <= TimeSpan.Zero)
        {
            throw new ArgumentOutOfRangeException(nameof(run), "Test time limits must be positive.");
        }

        Directory.CreateDirectory(run.ResultsDirectory);
        using FileStream owner = Own(Path.Combine(run.ResultsDirectory, "run.lock"));
        var runner = new NativeTestRunner(run);
        using (runner.stopping)
        {
            return await runner.RunAllAsync(cancellationToken);
        }
    }

    /// <summary>기본 프로세스 수다. 시험이 적으면 하나, 아니면 요청, CPU 수, 물리 메모리로 정한 수 가운데 가장 작은 값이다.</summary>
    internal static int ChooseJobs(int requested, int processors, long memoryBytes, int tests) => tests <= SingleProcessTests
        ? 1
        : (int)Math.Clamp(Math.Min(Math.Min(requested, processors), memoryBytes / BytesPerProcess), 1, MaximumJobs);

    private static FileStream Own(string path)
    {
        try
        {
            return new FileStream(path, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
        }
        catch (IOException error)
        {
            throw new IOException($"Another test run is using the results directory {Path.GetDirectoryName(path)}.", error);
        }
    }

    private async Task<NativeTestSummary> RunAllAsync(CancellationToken cancellationToken)
    {
        long start = Stopwatch.GetTimestamp();
        List<string> listed = await ListAsync(cancellationToken);
        List<string> selected = Select(listed, out int excluded);
        Directory.CreateDirectory(batchDirectory);
        foreach (string old in Directory.EnumerateFiles(batchDirectory))
        {
            SharingRetry.Run(old, () => File.Delete(old));
        }

        string fingerprint = await FingerprintAsync(cancellationToken);
        int resumed = RestorePassed(fingerprint, selected);
        foreach (string name in selected.Where(name => !outcomes.ContainsKey(name)))
        {
            pending.AddLast(name);
        }

        jobs = run.Jobs ?? ChooseJobs(run.DefaultJobs, Environment.ProcessorCount, GC.GetGCMemoryInfo().TotalAvailableMemoryBytes, pending.Count);
        single = jobs == 1 && pending.Count <= SingleProcessTests;
        if (run.TotalLimit is { } total)
        {
            stopping.CancelAfter(total);
        }

        await Task.WhenAll(Enumerable.Range(0, jobs).Select(_ => WorkAsync(cancellationToken)));
        cancellationToken.ThrowIfCancellationRequested();
        if (stopping.IsCancellationRequested)
        {
            stopReason ??= $"the tests took longer than {run.TotalLimit?.TotalMinutes:0} minutes";
        }

        foreach (string name in selected)
        {
            outcomes.TryAdd(name, new(TestStatus.NotRun, Reason: stopReason ?? "no result"));
        }

        NativeTestSummary summary = new(listed.Count, selected.Count, Count(TestStatus.Pass), Count(TestStatus.Fail), Count(TestStatus.NotRun), resumed, batches.Count,
            batches.Count(batch => batch.IsProcessFailure));
        WriteReport(summary);
        WriteSummary(summary, excluded, Stopwatch.GetElapsedTime(start));
        return summary;
    }

    private int Count(TestStatus status) => outcomes.Values.Count(outcome => outcome.Status == status);

    private async Task<List<string>> ListAsync(CancellationToken cancellationToken)
    {
        ProcessResult listing = await ProcessRunner.RunAsync(new(run.Executable, [.. run.LeadingArguments, "--list"], run.WorkingDirectory, run.Environment,
            Timeout: TimeSpan.FromMinutes(5), Purpose: "listing the tests"), cancellationToken);
        if (listing.ExitCode != 0)
        {
            throw new InvalidOperationException($"Listing the tests failed with exit code {listing.ExitCode}.\n{listing.StdErr}");
        }

        // 잘린 목록이나 섞인 로그를 시험 목록으로 보지 않는다.
        List<string> names = [];
        HashSet<string> seen = new(StringComparer.Ordinal);
        foreach (string line in listing.StdOut.Split('\n', StringSplitOptions.RemoveEmptyEntries))
        {
            string name = line.TrimEnd('\r');
            if (!TestName.IsMatch(name))
            {
                throw new InvalidDataException($"The test list has a line that is not a test name: {name}");
            }

            if (!seen.Add(name))
            {
                throw new InvalidDataException($"The test list has {name} twice.");
            }

            names.Add(name);
        }

        names.Sort(StringComparer.Ordinal);
        return names;
    }

    private List<string> Select(List<string> listed, out int excluded)
    {
        IEnumerable<string> chosen = listed;
        if (run.TestsFile is not null)
        {
            HashSet<string> wanted = File.ReadLines(run.TestsFile).Select(line => line.Trim()).Where(line => line.Length != 0).ToHashSet(StringComparer.Ordinal);
            string[] unknown = wanted.Except(listed, StringComparer.Ordinal).Order(StringComparer.Ordinal).ToArray();
            if (unknown.Length != 0)
            {
                throw new ArgumentException($"{unknown.Length} test(s) of {run.TestsFile} are not in the executable: {string.Join(", ", unknown.Take(20))}");
            }

            chosen = chosen.Where(wanted.Contains);
        }

        string[] filters = Parts(run.Filter);
        string[] exclusions = Parts(run.Exclude);
        List<string> matched = chosen.Where(name => filters.Length == 0 || filters.Any(part => name.Contains(part, StringComparison.Ordinal))).ToList();
        List<string> selected = matched.Where(name => !exclusions.Any(part => name.Contains(part, StringComparison.Ordinal))).ToList();
        excluded = matched.Count - selected.Count;
        return selected.Count != 0 ? selected : throw new ArgumentException("No test matches the selection.");
    }

    private static string[] Parts(string text) => text.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);

    // 통과를 이어받아도 되는지 정하는 값이다. 시험은 저장소의 자료를 읽으므로 실행 파일만으로는 모자란다.
    private async Task<string> FingerprintAsync(CancellationToken cancellationToken)
    {
        StringBuilder text = new();
        AppendFile(text, run.Executable);
        string report = Path.Combine(Path.GetDirectoryName(Path.GetDirectoryName(Path.GetFullPath(run.Executable))) ?? "", "action-report.json");
        text.Append(File.Exists(report) ? Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(report))) : "no build report").Append('\n');
        text.Append(run.SourceState is null ? await GitStateAsync(cancellationToken) : await run.SourceState(cancellationToken));
        return Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes(text.ToString())));
    }

    private async Task<string> GitStateAsync(CancellationToken cancellationToken)
    {
        StringBuilder text = new();
        foreach (string[] arguments in new string[][] { ["rev-parse", "HEAD"], ["status", "--porcelain=v1", "-z"] })
        {
            ProcessResult result = await ProcessRunner.RunAsync(new("git", arguments, run.WorkingDirectory, Purpose: "reading the source state of the tests"),
                cancellationToken);
            if (result.ExitCode != 0)
            {
                throw new InvalidOperationException($"git {arguments[0]} failed with exit code {result.ExitCode}.\n{result.StdErr}");
            }

            text.Append(result.StdOut).Append('\n');
            if (arguments[0] == "status")
            {
                foreach (GitStatusEntry entry in GitStatus.Parse(result.StdOut))
                {
                    AppendFile(text, Path.Combine(run.WorkingDirectory, entry.Path));
                }
            }
        }

        return text.ToString();
    }

    private static void AppendFile(StringBuilder text, string path)
    {
        FileInfo file = new(path);
        text.Append(path).Append(' ');
        text.Append(CultureInfo.InvariantCulture, $"{(file.Exists ? file.Length : -1)} {(file.Exists ? file.LastWriteTimeUtc.Ticks : 0)}\n");
    }

    // 지문이 같으면 확정된 통과를 이어받고, 아니면 새 기록을 시작한다.
    private int RestorePassed(string fingerprint, List<string> selected)
    {
        if (run.Resume && File.Exists(passedPath))
        {
            string text = File.ReadAllText(passedPath);
            // 쓰다 끊긴 마지막 줄은 버린다.
            string[] lines = text[..(text.LastIndexOf('\n') + 1)].Split('\n', StringSplitOptions.RemoveEmptyEntries);
            if (lines.Length != 0 && lines[0] == fingerprint)
            {
                HashSet<string> passed = lines.Skip(1).ToHashSet(StringComparer.Ordinal);
                foreach (string name in selected.Where(passed.Contains))
                {
                    outcomes.Add(name, new(TestStatus.Pass, Resumed: true));
                }

                File.WriteAllText(passedPath, string.Concat(lines.Select(line => line + "\n")));
                return outcomes.Count;
            }

            run.WriteLine("The executable or the sources changed since the last run; starting from the first test.");
        }

        File.WriteAllText(passedPath, fingerprint + "\n");
        return 0;
    }

    private async Task WorkAsync(CancellationToken cancellationToken)
    {
        while (!cancellationToken.IsCancellationRequested && !stopping.IsCancellationRequested)
        {
            if (Take() is not var (number, names))
            {
                lock (gate)
                {
                    if (active == 0 && pending.Count == 0)
                    {
                        return;
                    }
                }

                // 도는 프로세스가 죽으면 그 나머지가 다시 들어온다.
                await Task.Delay(PollInterval, CancellationToken.None);
                continue;
            }

            try
            {
                await RunBatchAsync(number, names, cancellationToken);
            }
            finally
            {
                lock (gate)
                {
                    --active;
                }
            }
        }
    }

    private (int Number, List<string> Names)? Take()
    {
        lock (gate)
        {
            if (pending.Count == 0)
            {
                return null;
            }

            int size = single ? pending.Count : Math.Clamp(pending.Count / (jobs * 4), 1, MaximumBatch);
            List<string> names = new(size);
            for (int index = 0; index < size; ++index)
            {
                names.Add(pending.First!.Value);
                pending.RemoveFirst();
            }

            ++active;
            return (++started, names);
        }
    }

    private async Task RunBatchAsync(int number, List<string> names, CancellationToken cancellationToken)
    {
        string path = Path.Combine(batchDirectory, number.ToString("00000", CultureInfo.InvariantCulture));
        string testsPath = path + ".tests";
        string logPath = path + ".log";
        File.WriteAllText(testsPath, string.Concat(names.Select(name => name + "\n")));
        HashSet<string> left = names.ToHashSet(StringComparer.Ordinal);
        List<string> passed = [];
        string? running = null;
        string? interruption = null;
        string? error = null;
        bool isProgressReadable = true;
        bool ended = false;
        bool hasFailures = false;
        int? exitCode = null;
        long start = Stopwatch.GetTimestamp();

        void Consume(NativeTestProgressLine line)
        {
            if (line.Event == NativeTestEvent.End)
            {
                ended = true;
                return;
            }

            if (line.Event == NativeTestEvent.Start ? running is not null || !left.Remove(line.Name) : running != line.Name)
            {
                throw new InvalidDataException($"The test progress file reports {line.Name} out of order.");
            }

            if (line.Event == NativeTestEvent.Start)
            {
                running = line.Name;
                return;
            }

            running = null;
            bool pass = line.Event == NativeTestEvent.Pass;
            if (pass)
            {
                passed.Add(line.Name);
            }

            hasFailures |= !pass;
            Record(line.Name, new(pass ? TestStatus.Pass : TestStatus.Fail, line.Nanoseconds, line.Failures));
        }

        await using (StreamWriter log = new(logPath, append: false, new UTF8Encoding(false)))
        {
            void Log(string line)
            {
                lock (log)
                {
                    log.WriteLine(line);
                }
            }

            using var reader = new NativeTestProgressReader(path + ".progress");
            using var stop = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken, stopping.Token);
            Task<ProcessResult> process = ProcessRunner.RunAsync(new(run.Executable,
                [.. run.LeadingArguments, "--seed", Seed, "--tests", testsPath, "--progress", path + ".progress"], run.WorkingDirectory, run.Environment,
                // 제한은 아래에서 진행 파일로 잰다.
                Timeout: TimeSpan.FromDays(40), OnOutputLine: Log, OnErrorLine: Log), stop.Token);
            try
            {
                TimeSpan idle = TimeSpan.Zero;
                long last = Stopwatch.GetTimestamp();
                while (!process.IsCompleted)
                {
                    await Task.WhenAny(process, Task.Delay(PollInterval, CancellationToken.None));
                    bool moved = false;
                    foreach (NativeTestProgressLine line in reader.Read())
                    {
                        moved = true;
                        Consume(line);
                    }

                    // PC가 잠든 시간은 세지 않는다.
                    TimeSpan passedTime = Stopwatch.GetElapsedTime(last);
                    last = Stopwatch.GetTimestamp();
                    idle = moved ? TimeSpan.Zero : idle + (passedTime < TimeSpan.FromSeconds(5) ? passedTime : PollInterval);
                    TimeSpan limit = ended ? run.EndLimit : left.Count == names.Count ? run.StartLimit ?? run.IdleLimit : run.IdleLimit;
                    if (idle > limit && !process.IsCompleted)
                    {
                        interruption = ended
                            ? "its output stayed open after the last test"
                            : string.Create(CultureInfo.InvariantCulture, $"no result for {limit.TotalMinutes:0.##} minutes");
                        break;
                    }
                }
            }
            catch (Exception failure) when (failure is IOException or InvalidDataException or UnauthorizedAccessException)
            {
                interruption = failure.Message;
                isProgressReadable = false;
            }

            if (interruption is not null)
            {
                await stop.CancelAsync();
            }

            try
            {
                exitCode = (await process).ExitCode;
            }
            catch (Exception failure) when (failure is OperationCanceledException or IOException or Win32Exception or InvalidOperationException)
            {
                // 우리가 끊었으면 까닭은 이미 있다.
                error = interruption is null ? failure.Message : null;
                Log(failure.Message);
            }

            if (isProgressReadable)
            {
                try
                {
                    foreach (NativeTestProgressLine line in reader.Read())
                    {
                        Consume(line);
                    }
                }
                catch (Exception failure) when (failure is IOException or InvalidDataException)
                {
                    interruption ??= failure.Message;
                }
            }
        }

        cancellationToken.ThrowIfCancellationRequested();
        bool stopped = stopping.IsCancellationRequested && !ended && interruption is null;
        Finish(new(number, testsPath, logPath, exitCode, names.Count - left.Count, Stopwatch.GetElapsedTime(start), null, hasFailures, false), passed, running, left,
            ended, stopped, interruption ?? error);
    }

    // 끝난 프로세스를 판정한다. 돌던 시험은 실패로 적고 시작하지 않은 시험은 다시 나눠 준다.
    private void Finish(BatchOutcome batch, List<string> passed, string? running, HashSet<string> left, bool ended, bool stopped, string? cause)
    {
        string exit = batch.ExitCode is { } code ? string.Create(CultureInfo.InvariantCulture, $"exit code {code}") : "no exit code";
        string reason = cause ?? exit;
        string? failure = null;
        bool processFailure = false;
        lock (gate)
        {
            if (stopped)
            {
                failure = "stopped";
            }
            else if (ended && left.Count == 0 && running is null)
            {
                if (batch.ExitCode == 0)
                {
                    File.AppendAllText(passedPath, string.Concat(passed.Select(name => name + "\n")));
                }
                else if (!batch.HasFailures || batch.ExitCode != TestsFailedExitCode)
                {
                    processFailure = true;
                    failure = $"the process failed after its last test ({reason})";
                }
            }
            else if (batch.Started == 0)
            {
                processFailure = true;
                failure = $"the process ended before its first test ({reason})";
                if (++startFailures >= MaximumStartFailures)
                {
                    Stop("test processes do not start");
                }
            }
            else
            {
                failure = running is null ? $"the process ended between tests ({reason})" : $"the process ended during {running} ({reason})";
                processFailure = running is null;
                if (++brokenProcesses >= MaximumBrokenProcesses)
                {
                    Stop($"{MaximumBrokenProcesses} test processes ended early");
                }
            }

            if (!stopped)
            {
                foreach (string name in left.OrderDescending(StringComparer.Ordinal))
                {
                    pending.AddFirst(name);
                }
            }

            batches.Add(batch with { Failure = failure, IsProcessFailure = processFailure });
        }

        if (running is not null && !stopped)
        {
            Record(running, new(TestStatus.Fail, Failures: 1, Reason: $"the process ended during this test ({reason})"));
        }
    }

    private void Stop(string reason)
    {
        stopReason ??= reason;
        stopping.Cancel();
    }

    private void Record(string name, TestOutcome outcome)
    {
        lock (gate)
        {
            outcomes[name] = outcome;
            string time = outcome.Reason ?? string.Create(CultureInfo.InvariantCulture, $"{outcome.Nanoseconds} ns");
            run.WriteLine($"[{(outcome.Status == TestStatus.Pass ? "PASS" : "FAIL")}] {name} ({time})");
        }
    }

    private void WriteReport(NativeTestSummary summary)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(run.ReportPath))!);
        using FileStream file = File.Create(run.ReportPath);
        using Utf8JsonWriter json = new(file);
        json.WriteStartObject();
        json.WriteNumber("schema", 1);
        json.WriteNumber("seed", int.Parse(Seed, CultureInfo.InvariantCulture));
        json.WriteNumber("repeat", 1);
        json.WriteStartArray("tests");
        foreach ((string name, TestOutcome outcome) in outcomes)
        {
            json.WriteStartObject();
            json.WriteString("name", name);
            json.WriteString("status", outcome.Status switch { TestStatus.Pass => "PASS", TestStatus.Fail => "FAIL", _ => "NOT RUN" });
            json.WriteNumber("failures", outcome.Failures);
            json.WriteNumber("duration_ns", outcome.Nanoseconds);
            if (outcome.Reason is not null)
            {
                json.WriteString("reason", outcome.Reason);
            }

            if (outcome.Resumed)
            {
                json.WriteBoolean("resumed", true);
            }

            json.WriteEndObject();
        }

        json.WriteEndArray();
        json.WriteStartArray("processes");
        foreach (BatchOutcome batch in batches.OrderBy(batch => batch.Number))
        {
            json.WriteStartObject();
            json.WriteString("tests", batch.TestsPath.Replace('\\', '/'));
            json.WriteNumber("started", batch.Started);
            json.WriteNumber("seconds", Math.Round(batch.Elapsed.TotalSeconds, 3));
            if (batch.ExitCode is { } code)
            {
                json.WriteNumber("exit_code", code);
            }

            if (batch.Failure is not null)
            {
                json.WriteString("failure", batch.Failure);
            }

            json.WriteEndObject();
        }

        json.WriteEndArray();
        json.WriteNumber("failed_tests", summary.Failed);
        json.WriteNumber("failures", outcomes.Values.Sum(outcome => outcome.Failures) + summary.ProcessFailures + summary.NotRun);
        json.WriteEndObject();
    }

    private void WriteSummary(NativeTestSummary summary, int excluded, TimeSpan elapsed)
    {
        foreach (BatchOutcome batch in batches.Where(batch => batch.HasFailures || batch.Failure is not null).OrderBy(batch => batch.Number))
        {
            run.WriteLine($"--- {batch.LogPath}{(batch.Failure is null ? "" : ": " + batch.Failure)}");
            foreach (string line in File.ReadLines(batch.LogPath).TakeLast(LogTailLines))
            {
                run.WriteLine(line);
            }
        }

        foreach ((string name, TestOutcome outcome) in outcomes.Where(pair => pair.Value.Status == TestStatus.Fail))
        {
            run.WriteLine($"FAILED {name}{(outcome.Reason is null ? "" : ": " + outcome.Reason)}");
        }

        if (stopReason is not null)
        {
            run.WriteLine($"Stopped: {stopReason}. {summary.NotRun} test(s) did not run.");
        }

        run.WriteLine(string.Create(CultureInfo.InvariantCulture,
            $"{summary.Listed} tests listed, {excluded} excluded, {summary.Selected} selected: {summary.Passed} passed ({summary.Resumed} from an earlier run), {summary.Failed} failed, {summary.NotRun} not run; {summary.Processes} processes, up to {jobs} at a time, {summary.ProcessFailures} process failures, {elapsed.TotalSeconds:0} s"));
    }
}
