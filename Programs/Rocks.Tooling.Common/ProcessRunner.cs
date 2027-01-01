using System.Buffers;
using System.Diagnostics;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;

[assembly: System.Runtime.CompilerServices.InternalsVisibleTo("Rocks.ToolTests")]

namespace Rocks.Tooling.Common;

public sealed record ProcessSpec(
    string FileName,
    IReadOnlyList<string> Arguments,
    string WorkingDirectory,
    IReadOnlyDictionary<string, string?>? Environment = null,
    string? StandardInput = null,
    TimeSpan? Timeout = null,
    Encoding? StandardOutputEncoding = null,
    Encoding? StandardErrorEncoding = null,
    Encoding? StandardInputEncoding = null,
    // 끝난 프로세스의 CPU 시간과 최대 메모리를 읽어 ProcessResult.Usage에 싣는가. 측정이 필요한 호출자만 켠다(빌드의 묶음 크기 실측).
    bool MeasureUsage = false,
    // 표준 출력·오류를 줄마다 받는 콜백이다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.114절 b-D2 — StreamReader.ReadLineAsync 기준이라
    // LF, CR LF, CR 하나가 모두 줄 끝이고 줄 끝은 빼고 넘긴다. 메시지 안의 CR 하나도 줄을 나눈다). 콜백이 있는 stream은 끝까지 모으지 않고
    // 읽는 대로 넘기며 ProcessResult의 그 문자열은 빈 값이다. 두 stream의 콜백은 서로 다른 스레드에서 올 수 있다(받는 쪽이 직렬화한다).
    // 콜백이 던지면 그 뒤 줄은 넘기지 않고 EOF까지 읽어 버린 뒤(자식이 가득 찬 pipe에 막히지 않는다 — 32.117절 S1) 첫 예외로 실행이
    // 실패한다.
    Action<string>? OnOutputLine = null,
    Action<string>? OnErrorLine = null,
    // 표준 출력을 문자열이 아니라 줄 앞 공백과 줄 끝(CR·LF)을 뺀 UTF-8 byte로 받는가(ProcessResult.Utf8StdOut — StdOut은 빈 값이다).
    // 들여쓴 큰 JSON을 받는 실행만 켠다: JSON 문자열 안에는 줄 끝이 그대로 올 수 없으므로 뜻이 같다. clang -ast-dump=json은 약 70%가
    // 들여쓰기라, 문자열로 모으면 실행 하나가 메모리를 몇 GB 쓴다. OnOutputLine과 함께 쓰지 않는다.
    bool CompactUtf8Output = false,
    // 일하는 중이면 기준 시간을 넘겨도 끊지 않는 제한이다. 있으면 Timeout을 쓰지 않는다.
    ProcessTimeLimit? TimeLimit = null,
    // 이 실행이 하는 일이다(영어, 예: "finding Visual Studio"). 제한 시간을 넘긴 오류에 프로그램 이름과 함께 적는다. 같은 프로그램을 여러 일에 쓰는
    // 호출자가 어느 일이었는지 알리려고 준다.
    string? Purpose = null);

/// <summary>
/// 프로세스 하나가 쓴 자원이다. <c>CpuTime</c>은 사용자·커널 CPU 시간의 합이다. <c>PeakWorkingSetBytes</c>는 실행 중 가장 컸던
/// working set(실제로 쥔 물리 메모리 — 기기가 메모리 압박을 받으면 작게 나온다), <c>PeakCommitBytes</c>는 가장 컸던 commit(pagefile
/// 사용량 — 압박과 무관하게 요구한 양)이다. 그 프로세스가 띄운 자식 프로세스는 들어가지 않는다.
/// </summary>
public sealed record ProcessUsage(TimeSpan CpuTime, long PeakWorkingSetBytes, long PeakCommitBytes);

public sealed record ProcessResult(int ExitCode, string StdOut, string StdErr)
{
    // ProcessSpec.MeasureUsage로 청했고 호스트가 줄 수 있을 때만 있다(지금은 Windows 호스트). 그 밖에는 null이다.
    public ProcessUsage? Usage { get; init; }

    // ProcessSpec.CompactUtf8Output으로 받은 표준 출력이다. 그 밖에는 비어 있다.
    public ReadOnlyMemory<byte> Utf8StdOut { get; init; }
}

// 호출자가 정리 실패와 원래 프로세스 실패를 구분해 후속 리소스 삭제를 보류할 수 있다.
public sealed class ProcessCleanupException(string message, Exception? innerException = null)
    : IOException(message, innerException)
{
    public bool CleanupIncomplete => true;
}

public static class ProcessRunner
{
    // 완료되지 않은 cleanup이 무한 누적되지 않게 신규 프로세스 실행 전에 용량을 확보한다.
    public const int MaximumConcurrentProcesses = 64;
    private static readonly ProcessCleanupBudget Budget = new(MaximumConcurrentProcesses);

    public static Task<ProcessResult> RunAsync(ProcessSpec spec, CancellationToken cancellationToken = default) =>
        RunAsync(spec, deadlineStart: null, cancellationToken);

    // deadlineStart를 주면 Timeout을 시작할 때가 아니라 그 작업이 끝난 때(실패·취소 포함)부터 잰다. 제한이 지난 뒤의 동작을 보는 시험이 자식의 시작
    // 시간에 기대지 않으려고 쓴다. deadlineStart가 끝나지 않으면 제한도 없으므로 부르는 쪽이 끝남을 보장한다.
    internal static async Task<ProcessResult> RunAsync(ProcessSpec spec, Task? deadlineStart, CancellationToken cancellationToken)
    {
        ArgumentNullException.ThrowIfNull(spec);
        ArgumentException.ThrowIfNullOrWhiteSpace(spec.FileName);
        ArgumentException.ThrowIfNullOrWhiteSpace(spec.WorkingDirectory);
        ArgumentNullException.ThrowIfNull(spec.Arguments);
        TimeSpan limit = spec.Timeout ?? TimeSpan.FromMinutes(5);
        // 예외가 날 수 있는 설정 검사는 child를 시작하기 전에 끝낸다.
        if (limit <= TimeSpan.Zero || limit.TotalMilliseconds > uint.MaxValue - 1)
        {
            throw new ArgumentOutOfRangeException(nameof(spec), "Timeout must be finite, positive and within the timer range.");
        }

        if (spec.TimeLimit is { } checkedLimit && (checkedLimit.Base <= TimeSpan.Zero || checkedLimit.Idle <= TimeSpan.Zero || checkedLimit.Interval <= TimeSpan.Zero ||
            checkedLimit.Maximum < checkedLimit.Base))
        {
            throw new ArgumentOutOfRangeException(nameof(spec), "TimeLimit values must be positive and Maximum must not be below Base.");
        }

        if (spec.FileName.Contains('\0') || spec.WorkingDirectory.Contains('\0') ||
            spec.Arguments.Any(value => value is null || value.Contains('\0')))
        {
            throw new ArgumentException("Process path/arguments cannot contain null characters.", nameof(spec));
        }

        if (spec.CompactUtf8Output && spec.OnOutputLine is not null)
        {
            throw new ArgumentException("CompactUtf8Output applies to collected output, not to OnOutputLine.", nameof(spec));
        }

        if (!Directory.Exists(spec.WorkingDirectory))
        {
            throw new DirectoryNotFoundException(spec.WorkingDirectory);
        }

        // TimeLimit이 있으면 WatchAsync가 취소한다(타이머는 PC가 잠든 시간도 센다).
        using var timeout = spec.TimeLimit is null && deadlineStart is null ? new CancellationTokenSource(limit) : new CancellationTokenSource();
        if (spec.TimeLimit is null && deadlineStart is not null)
        {
            _ = CancelAfterAsync(timeout, deadlineStart, limit);
        }

        using var linked = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken, timeout.Token);
        var start = new ProcessStartInfo(spec.FileName)
        {
            WorkingDirectory = spec.WorkingDirectory,
            UseShellExecute = false,
            CreateNoWindow = true,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            RedirectStandardInput = spec.StandardInput is not null,
            StandardInputEncoding = spec.StandardInput is null ? null : spec.StandardInputEncoding ?? new UTF8Encoding(false),
            StandardOutputEncoding = spec.StandardOutputEncoding ?? new UTF8Encoding(false),
            StandardErrorEncoding = spec.StandardErrorEncoding ?? new UTF8Encoding(false)
        };
        foreach (string argument in spec.Arguments)
        {
            start.ArgumentList.Add(argument);
        }

        if (spec.Environment is not null)
        {
            start.Environment.Clear();
            foreach (var pair in spec.Environment)
            {
                start.Environment[pair.Key] = pair.Value;
            }
        }

        linked.Token.ThrowIfCancellationRequested();
        var process = new Process { StartInfo = start };
        var reservation = Budget.TryReserve();
        if (reservation is null)
        {
            process.Dispose();
            throw new InvalidOperationException("Process execution capacity exhausted: 64 running or not-yet-cleaned operations. Retry after cleanup completes.");
        }

        Task? cleanupTask = null;
        ArrayBufferWriter<byte> compact = new();
        Task<string> stdout = Task.FromResult("");
        Task<string> stderr = Task.FromResult("");
        bool started = false;
        Task? inputClose = null;
        using var stopWatching = new CancellationTokenSource();
        // 결과는 제한 때문에 끊었으면 그 까닭이다(ProcessSpec.TimeLimit).
        Task<string?> watching = Task.FromResult<string?>(null);
        try
        {
            process.Start();
            started = true;
            if (spec.TimeLimit is not null)
            {
                watching = WatchAsync(process, spec.TimeLimit, timeout, stopWatching.Token);
            }

            // 양쪽 pipe를 동시에 비운다. parent 종료뿐 아니라 EOF 수신에도 같은 deadline을 적용한다.
            stdout = spec.CompactUtf8Output ? ReadCompactAsync(process.StandardOutput.BaseStream, compact, linked.Token)
                : spec.OnOutputLine is null ? process.StandardOutput.ReadToEndAsync(linked.Token)
                : PumpLinesAsync(process.StandardOutput, spec.OnOutputLine, linked.Token);
            stderr = spec.OnErrorLine is null ? process.StandardError.ReadToEndAsync(linked.Token)
                : PumpLinesAsync(process.StandardError, spec.OnErrorLine, linked.Token);
            if (spec.StandardInput is not null)
            {
                await process.StandardInput.WriteAsync(spec.StandardInput.AsMemory(), linked.Token);
                await process.StandardInput.FlushAsync(linked.Token);
                // flush 후에도 OS handle close가 지연될 수 있으므로 호출자의 deadline에 포함한다.
                inputClose = Task.Run(process.StandardInput.Close);
                await inputClose.WaitAsync(linked.Token);
            }

            await process.WaitForExitAsync(linked.Token);
            await Task.WhenAll(stdout, stderr).WaitAsync(linked.Token);
            stopWatching.Cancel();
            await watching;
            var result = new ProcessResult(process.ExitCode, stdout.Result, stderr.Result)
            {
                Usage = spec.MeasureUsage ? ProcessUsageReader.Read(process) : null,
                Utf8StdOut = compact.WrittenMemory
            };
            // child가 끝났고 두 pipe의 EOF까지 읽었으므로 결과는 확정이다. 남은 handle 정리가 늦어도(바쁜
            // CI 러너에서 3초를 넘긴 적이 있다) 결과를 버리지 않는다 — 정리는 예약을 쥔 채 끝까지 진행하고
            // (finally의 ReleaseAfter), 끝나지 않은 정리가 쌓이면 다음 실행이 용량 부족으로 거부된다.
            cleanupTask = StartBackgroundCleanup([process.StandardOutput, process.StandardError], process);
            _ = await CompletesWithinAsync(cleanupTask, TimeSpan.FromSeconds(3));
            if (cleanupTask.IsFaulted)
            {
                throw new ProcessCleanupException("Process cleanup incomplete: resource disposal failed", cleanupTask.Exception!.GetBaseException());
            }

            return result;
        }
        catch (Exception error)
        {
            // broken pipe 등 원래 실패가 취소로 바뀌지 않도록 상태를 취소 전에 보관한다.
            bool timedOut = timeout.IsCancellationRequested;
            bool cancelled = cancellationToken.IsCancellationRequested;
            linked.Cancel();
            // 정리가 process를 버리기 전에 감시를 끝낸다.
            stopWatching.Cancel();
            string purpose = spec.Purpose is null ? "" : $" while {spec.Purpose}";
            string allowed = spec.TimeLimit is null ? string.Create(CultureInfo.InvariantCulture, $" ({limit.TotalSeconds:0.###} s)") : "";
            string deadline = $"Process/pipe deadline expired: {Path.GetFileName(spec.FileName)}{purpose}{allowed}" + (await watching is { } reason ? $" ({reason})" : "");
            if (cleanupTask is not null)
            {
                throw; // 성공 경로의 cleanup이 실패·시간 초과한 경우 이미 정리 작업을 소유한다.
            }

            if (started)
            {
                var outcome = await CleanupAsync(process, stdout, stderr, start.RedirectStandardInput, inputClose);
                cleanupTask = outcome.Completion;
                if (outcome.Details.Length != 0)
                {
                    Exception original = cancelled
                        ? new OperationCanceledException("Process execution cancelled.", error, cancellationToken)
                        : timedOut
                            ? new TimeoutException(deadline, error)
                            : error;
                    throw new ProcessCleanupException("Process cleanup incomplete: " + outcome.Details, original);
                }
            }
            else
            {
                process.Dispose();
            }

            if (timedOut && !cancelled)
            {
                throw new TimeoutException(deadline, error);
            }

            if (cancelled)
            {
                throw new OperationCanceledException("Process execution cancelled.", error, cancellationToken);
            }

            throw;
        }
        finally
        {
            // timeout 이후에도 실제 정리가 끝날 때까지 예약을 보유한다. 미완료 상태를 재사용하지 않는다.
            reservation.ReleaseAfter(cleanupTask ?? Task.CompletedTask);
        }
    }

    private static async Task CancelAfterAsync(CancellationTokenSource timeout, Task deadlineStart, TimeSpan limit)
    {
        await deadlineStart.ConfigureAwait(ConfigureAwaitOptions.SuppressThrowing | ConfigureAwaitOptions.ForceYielding);
        try
        {
            timeout.CancelAfter(limit);
        }
        catch (ObjectDisposedException) { } // 실행이 먼저 끝났다.
    }

    // 기준 시간이 지나면 process와 자손의 자원 사용을 보고, 끊어야 하면 timeout을 취소하고 그 까닭을 돌려준다. stop이 취소되면 null로 끝난다.
    private static async Task<string?> WatchAsync(Process process, ProcessTimeLimit limit, CancellationTokenSource timeout, CancellationToken stop)
    {
        var watch = new ProcessWatch(limit);
        try
        {
            await Task.Delay(limit.Base, stop);
            TimeSpan ran = limit.Base;
            for (bool first = true; ; first = false)
            {
                ProcessTreeUsage? usage = ProcessTreeReader.Read(process);
                if (watch.Check(ran, usage) is { } reason)
                {
                    await timeout.CancelAsync();
                    return reason;
                }

                if (first)
                {
                    limit.Extended?.Invoke(usage!.Value.CpuTime);
                }

                long before = Stopwatch.GetTimestamp();
                await Task.Delay(limit.Interval, stop);
                // 간격보다 훨씬 길었으면 PC가 잠들었던 것이다. 그 시간에는 프로세스도 돌지 않았다.
                TimeSpan passed = Stopwatch.GetElapsedTime(before);
                ran += passed < limit.Interval * 2 ? passed : limit.Interval;
            }
        }
        catch (OperationCanceledException) when (stop.IsCancellationRequested)
        {
            return null;
        }
        catch (Exception error)
        {
            // 감시 없이 두면 멈춘 프로세스를 끊을 것이 없다.
            await timeout.CancelAsync();
            return "its time limit could not be watched: " + error.Message;
        }
    }

    // stream을 EOF까지 읽되 줄 앞의 공백과 CR·LF를 버리고 output에 모은다(ProcessSpec.CompactUtf8Output). 결과 문자열은 빈 값이다.
    private static async Task<string> ReadCompactAsync(Stream stream, ArrayBufferWriter<byte> output, CancellationToken cancellationToken)
    {
        byte[] buffer = new byte[64 * 1024];
        bool lineStart = true;
        int count;
        while ((count = await stream.ReadAsync(buffer, cancellationToken)) != 0)
        {
            AppendCompact(output, buffer.AsSpan(0, count), ref lineStart);
        }

        return "";
    }

    // part를 output에 잇는다. lineStart는 지금 자리가 줄 앞(아직 공백만 나온 곳)인지이고 조각 사이에 이어진다.
    private static void AppendCompact(ArrayBufferWriter<byte> output, ReadOnlySpan<byte> part, ref bool lineStart)
    {
        while (!part.IsEmpty)
        {
            if (lineStart)
            {
                int content = part.IndexOfAnyExcept(" \r\n"u8);
                if (content < 0)
                {
                    return;
                }

                part = part[content..];
                lineStart = false;
            }

            int end = part.IndexOfAny((byte)'\r', (byte)'\n');
            if (end < 0)
            {
                output.Write(part);
                return;
            }

            output.Write(part[..end]);
            part = part[(end + 1)..];
            lineStart = true;
        }
    }

    // stream을 줄마다 읽어 콜백에 넘긴다(EOF까지). 결과 문자열은 빈 값이다(ProcessSpec.OnOutputLine). 콜백이 던지면 남은 줄을 읽어 버리고
    // EOF 뒤 그 예외를 다시 던진다.
    private static async Task<string> PumpLinesAsync(StreamReader reader, Action<string> onLine, CancellationToken cancellationToken)
    {
        System.Runtime.ExceptionServices.ExceptionDispatchInfo? failure = null;
        while (await reader.ReadLineAsync(cancellationToken) is { } line)
        {
            if (failure is not null)
            {
                continue;
            }

            try
            {
                onLine(line);
            }
            catch (Exception error)
            {
                failure = System.Runtime.ExceptionServices.ExceptionDispatchInfo.Capture(error);
            }
        }

        failure?.Throw();
        return "";
    }

    // 완료되지 않는 Dispose가 caller를 묶지 못하도록 전용 worker로 이전한다.
    // process는 모든 stream Dispose 작업이 끝난 뒤 정리한다. 각 worker는 백그라운드이므로
    // 프로세스가 종료한 후에도 상속 파이프를 붙잡는 자식은 별도 OS 격리 계층의 책임이다.
    internal static Task StartBackgroundCleanup(IReadOnlyList<IDisposable> resources, IDisposable owner, Task? termination = null)
    {
        // Dispose는 OS read 완료를 동기적으로 기다릴 수 있으므로 스레드 풀이 아닌 전용 스레드에서 한다
        // (병렬 compile로 스레드 풀이 밀리면 정리 시작 자체가 늦어진다).
        var streams = resources.Select(resource => Task.Factory.StartNew(resource.Dispose, CancellationToken.None,
            TaskCreationOptions.LongRunning, TaskScheduler.Default)).ToArray();
        return FinishAsync();

        async Task FinishAsync()
        {
            try
            {
                await Task.WhenAll(streams);
            }
            finally
            {
                // 종료 작업이 아직 Process 객체를 사용하는 동안 owner를 파괴하지 않는다.
                try
                {
                    if (termination is not null)
                    {
                        await termination;
                    }
                }
                finally
                {
                    await Task.Factory.StartNew(owner.Dispose, CancellationToken.None, TaskCreationOptions.LongRunning,
                        TaskScheduler.Default);
                }
            }
        }
    }

    internal static async Task<bool> CompletesWithinAsync(Task task, TimeSpan timeout)
    {
        try
        {
            await task.WaitAsync(timeout);
            return true;
        }
        catch (TimeoutException)
        {
            return false;
        }
        catch (Exception) when (task.IsFaulted)
        {
            return true;
        }
    }

    private sealed record CleanupOutcome(string Details, Task Completion);

    private static async Task<CleanupOutcome> CleanupAsync(Process process, Task<string> stdout, Task<string> stderr, bool hasInput, Task? inputClose)
    {
        List<string> failures = [];
        // Kill(entireProcessTree)도 OS 프로세스 열거·종료에 시간이 걸릴 수 있어 caller가 직접
        // 동기 호출하지 않는다. 제한 시간을 넘기면 정리 대기 중임을 명시하고 호출에서 복귀한다.
        Task termination = Task.Run(async () =>
        {
            if (!process.HasExited)
            {
                process.Kill(entireProcessTree: true);
            }

            await process.WaitForExitAsync();
        });
        if (!await CompletesWithinAsync(termination, TimeSpan.FromSeconds(3)))
        {
            failures.Add("native termination exceeded deadline; background cleanup remains pending");
        }
        else if (termination.IsFaulted)
        {
            failures.Add("native termination: " + termination.Exception!.GetBaseException().Message);
        }
        // 이미 종료한 parent의 분리된 descendants를 OS job/process-group 없이 모두 찾는다고 주장하지
        // 않는다. 남은 pipe는 닫고 bounded 복귀한다. 완전한 subtree 격리는 별도 Host 기능이다.
        // StreamReader.Dispose는 진행 중인 OS read를 동기적으로 기다릴 수 있다. 호출자 스레드에서
        // 직접 실행하지 않는다. 실제 Dispose 완료 전에는 Process도 파괴하지 않으며, 무기한 대기를
        // 호출자에게 성공으로 숨기지 않고 별도 실패로 보고한다.
        var resources = new List<IDisposable>();
        if (hasInput && inputClose is null)
        {
            resources.Add(process.StandardInput);
        }

        resources.Add(process.StandardOutput);
        resources.Add(process.StandardError);
        Task prerequisites = inputClose is null ? termination : Task.WhenAll(termination, inputClose);
        Task cleanup = StartBackgroundCleanup(resources, process, prerequisites);
        if (!await CompletesWithinAsync(cleanup, TimeSpan.FromSeconds(3)))
        {
            failures.Add("pipe closure exceeded deadline; background cleanup remains pending");
        }
        else if (cleanup.IsFaulted)
        {
            failures.Add("resource disposal: " + cleanup.Exception!.GetBaseException().Message);
        }
        // timeout 이후에도 나중에 fault한 pipe task의 예외는 관찰한다.
        foreach (Task task in new Task[] { stdout, stderr, termination, prerequisites, cleanup })
        {
            _ = task.ContinueWith(completed => { _ = completed.Exception; }, CancellationToken.None,
                TaskContinuationOptions.OnlyOnFaulted | TaskContinuationOptions.ExecuteSynchronously, TaskScheduler.Default);
        }

        return new CleanupOutcome(string.Join("; ", failures), cleanup);
    }
}

// 끝난 프로세스의 자원 사용량을 읽는다. Windows는 종료한 프로세스도 handle이 살아 있는 동안 CPU 시간과 메모리 계수를 준다. 다른
// 호스트는 종료 뒤에 읽을 수 있는 프로세스별 값이 없어 null을 돌려준다(시간에 맞춰 표본을 뜨는 방식은 쓰지 않는다).
internal static class ProcessUsageReader
{
    public static ProcessUsage? Read(Process process)
    {
        if (!OperatingSystem.IsWindows())
        {
            return null;
        }

        try
        {
            TimeSpan cpu = process.TotalProcessorTime;
            return GetProcessMemoryInfo(process.SafeHandle, out MemoryCounters counters, (uint)Marshal.SizeOf<MemoryCounters>())
                ? new(cpu, checked((long)counters.PeakWorkingSetSize), checked((long)counters.PeakPagefileUsage))
                : null;
        }
        catch (Exception error) when (error is InvalidOperationException or System.ComponentModel.Win32Exception or NotSupportedException)
        {
            return null;
        }
    }

    // PROCESS_MEMORY_COUNTERS(psapi.h)다. 필드 순서와 크기가 OS 구조체와 같아야 한다.
    [StructLayout(LayoutKind.Sequential)]
    private struct MemoryCounters
    {
        public uint Size;
        public uint PageFaultCount;
        public nuint PeakWorkingSetSize;
        public nuint WorkingSetSize;
        public nuint QuotaPeakPagedPoolUsage;
        public nuint QuotaPagedPoolUsage;
        public nuint QuotaPeakNonPagedPoolUsage;
        public nuint QuotaNonPagedPoolUsage;
        public nuint PagefileUsage;
        public nuint PeakPagefileUsage;
    }

    [DllImport("kernel32.dll", EntryPoint = "K32GetProcessMemoryInfo", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetProcessMemoryInfo(SafeProcessHandle process, out MemoryCounters counters, uint size);
}
