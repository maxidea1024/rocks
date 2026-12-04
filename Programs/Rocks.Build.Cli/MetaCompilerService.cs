using System.Collections.Concurrent;
using System.Diagnostics;
using System.Text;
using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.Build.Cli;

/// <summary>
/// 빌드당 MetaCompiler 프로세스 하나(<c>serve</c>)에 명령을 보낸다(Docs/Design/ReflectionHeaderParser.ko.md HP7c). 모듈마다 dotnet 프로세스를 띄우던 기동·JIT
/// 비용을 한 번으로 줄인다. 요청은 함께 보낼 수 있고(순서·동시성은 호출자 — <see cref="MetadataModuleScheduler"/>), 결과는 단독 실행과 같은 <see cref="ProcessResult"/>다
/// (자원 사용량은 프로세스 단위라 없다).
/// <list type="bullet">
/// <item>요청이 제한 시간을 넘으면 서버를 끝내고 <see cref="TimeoutException"/>이다. 서버가 응답 없이 끝나면 대기 중인 모든 요청이
/// <see cref="InvalidOperationException"/>(종료 코드와 서버 표준 오류 포함)이다 — 조용히 넘기지 않는다.</item>
/// <item>요청 밖 서버 출력(표준 오류)은 빌드 표준 오류로 그대로 넘긴다.</item>
/// </list>
/// 사용 예: <c>await using MetaCompilerService service = MetaCompilerService.Start(tool, root, environment); ProcessResult result = await service.RunAsync(["@m.rsp"], timeout, token);</c>
/// </summary>
public sealed class MetaCompilerService : IAsyncDisposable
{
    // 서버가 남은 요청을 마치고 끝나기를 기다리는 시간이다(그 뒤에는 끝낸다).
    private static readonly TimeSpan ShutdownTimeout = TimeSpan.FromSeconds(30);

    private readonly Process process;

    private readonly ConcurrentDictionary<long, TaskCompletionSource<ProcessResult>> pending = new();

    private readonly Lock writeGate = new();

    private readonly StringBuilder serverError = new();

    private readonly Task readerTask;

    private readonly Task errorTask;

    private long nextId;

    private MetaCompilerService(Process process)
    {
        this.process = process;
        errorTask = Task.Run(ReadServerErrorAsync);
        readerTask = Task.Run(ReadResponsesAsync);
    }

    /// <summary>compilerTool(MetaCompiler dll)을 <c>serve</c>로 띄운다. 작업 디렉터리와 환경은 단독 실행과 같다.</summary>
    /// <exception cref="InvalidOperationException">프로세스를 시작하지 못했다.</exception>
    public static MetaCompilerService Start(string compilerTool, string workingDirectory, IReadOnlyDictionary<string, string?> environment)
    {
        var start = new ProcessStartInfo("dotnet")
        {
            WorkingDirectory = workingDirectory,
            RedirectStandardInput = true,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            UseShellExecute = false,
            StandardOutputEncoding = new UTF8Encoding(false),
            StandardErrorEncoding = new UTF8Encoding(false),
            StandardInputEncoding = new UTF8Encoding(false)
        };
        start.ArgumentList.Add(compilerTool);
        start.ArgumentList.Add("serve");
        start.Environment.Clear();
        foreach ((string key, string? value) in environment)
        {
            start.Environment[key] = value;
        }

        Process process = Process.Start(start) ?? throw new InvalidOperationException("could not start Rocks.MetaCompiler serve");
        return new MetaCompilerService(process);
    }

    /// <summary>arguments(단독 실행 인자 — 첫 항목은 명령이나 <c>@응답 파일</c>)를 실행하고 결과를 돌려준다.</summary>
    /// <exception cref="TimeoutException">timeout 안에 끝나지 않았다(서버를 끝낸다).</exception>
    /// <exception cref="InvalidOperationException">서버가 응답 없이 끝났다.</exception>
    public async Task<ProcessResult> RunAsync(IReadOnlyList<string> arguments, TimeSpan timeout, CancellationToken cancellationToken)
    {
        long id = Interlocked.Increment(ref nextId);
        var completion = new TaskCompletionSource<ProcessResult>(TaskCreationOptions.RunContinuationsAsynchronously);
        pending[id] = completion;
        string line = JsonSerializer.Serialize(new { id, args = arguments });
        lock (writeGate)
        {
            if (process.HasExited)
            {
                pending.TryRemove(id, out _);
                throw ServerExited();
            }

            process.StandardInput.WriteLine(line);
            process.StandardInput.Flush();
        }

        Task finished = await Task.WhenAny(completion.Task, Task.Delay(timeout, cancellationToken));
        if (finished != completion.Task)
        {
            cancellationToken.ThrowIfCancellationRequested();
            Kill();
            throw new TimeoutException($"Rocks.MetaCompiler serve did not answer within {timeout} ({string.Join(' ', arguments)}).");
        }

        return await completion.Task;
    }

    /// <summary>입력을 닫고 서버가 남은 요청을 마치기를 기다린다(넘으면 끝낸다).</summary>
    public async ValueTask DisposeAsync()
    {
        lock (writeGate)
        {
            if (!process.HasExited)
            {
                process.StandardInput.Close();
            }
        }

        using var shutdown = new CancellationTokenSource(ShutdownTimeout);
        try
        {
            await process.WaitForExitAsync(shutdown.Token);
        }
        catch (OperationCanceledException)
        {
            Kill();
        }

        await Task.WhenAll(readerTask, errorTask);
        process.Dispose();
    }

    private async Task ReadResponsesAsync()
    {
        string? line;
        while ((line = await process.StandardOutput.ReadLineAsync()) is not null)
        {
            using JsonDocument document = JsonDocument.Parse(line);
            JsonElement root = document.RootElement;
            long id = root.GetProperty("id").GetInt64();
            var result = new ProcessResult(root.GetProperty("exit").GetInt32(), root.GetProperty("stdout").GetString() ?? "", root.GetProperty("stderr").GetString() ?? "");
            if (pending.TryRemove(id, out TaskCompletionSource<ProcessResult>? completion))
            {
                completion.TrySetResult(result);
            }
        }

        // 출력이 끝났다(서버 종료). 남은 요청은 응답을 받지 못한다.
        await errorTask;
        foreach (long id in pending.Keys)
        {
            if (pending.TryRemove(id, out TaskCompletionSource<ProcessResult>? completion))
            {
                completion.TrySetException(ServerExited());
            }
        }
    }

    private async Task ReadServerErrorAsync()
    {
        string? line;
        while ((line = await process.StandardError.ReadLineAsync()) is not null)
        {
            lock (serverError)
            {
                serverError.AppendLine(line);
            }

            Console.Error.WriteLine(line);
        }
    }

    private InvalidOperationException ServerExited()
    {
        string error;
        lock (serverError)
        {
            error = serverError.ToString();
        }

        string code = process.HasExited ? process.ExitCode.ToString(System.Globalization.CultureInfo.InvariantCulture) : "(running)";
        return new InvalidOperationException($"Rocks.MetaCompiler serve ended without answering (exit {code}).{(error.Length == 0 ? "" : "\n" + error)}");
    }

    private void Kill()
    {
        try
        {
            if (!process.HasExited)
            {
                process.Kill(entireProcessTree: true);
            }
        }
        catch (InvalidOperationException)
        {
            // 이미 끝났다.
        }
    }
}
