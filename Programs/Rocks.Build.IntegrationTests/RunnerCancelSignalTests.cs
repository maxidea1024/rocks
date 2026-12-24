using System.Diagnostics;
using System.Reflection;
using Rocks.Build;
using Rocks.Build.Cli;

namespace Rocks.Build.IntegrationTests;

// 러너 정상 취소 신호의 끝까지 시험이다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.123절 S1). 이 시험 프로그램을 러너 자식으로 띄우고
// (입력 pipe), 러너는 SparksCli 대신 이 프로그램의 도구 대역을 돈다. 대역은 잠금 파일을 쥐고 해제 표시를 기다린다. 부모가 입력을 닫으면 러너
// 토큰이 취소되지만(취소 표시) 대역은 계속 돌고, 부모가 해제 표시를 쓴 뒤에야 대역이 잠금을 지우고 끝난다. 러너는 그 뒤 종료 130이다. 순서는
// 모두 표시 파일 gate로 맞춘다(시간 운이 없다 — 기한은 실패를 알리는 상한이다).
internal static class RunnerCancelSignalTests
{
    /// <summary>러너 자식 모드 인자다.</summary>
    public const string RunnerChildOption = "--cancel-runner-child";

    /// <summary>도구 대역의 gate 폴더 환경 변수다(러너 자식이 물려받아 대역에 넘긴다).</summary>
    public const string GateVariable = "ROCKS_TEST_CANCEL_GATE";

    // 표시 파일 이름이다.
    private const string ToolStarted = "tool-started";
    private const string ToolFinished = "tool-finished";
    private const string ToolLock = "tool.lock";
    private const string Release = "release";
    private const string RunnerCancelled = "runner-cancelled";

    // gate를 기다리는 상한과 확인 간격이다(상한은 실패를 알릴 때만 닿는다).
    private static readonly TimeSpan GateTimeout = TimeSpan.FromSeconds(60);
    private static readonly TimeSpan GatePoll = TimeSpan.FromMilliseconds(10);

    // 취소로 끝난 러너의 종료 코드다(Rocks.Build.Cli Program — ROCKS-BUILD-CANCELLED).
    private const int CancelledExitCode = CancelSignal.CancelledExitCode;

    public static async Task RunAsync(string root)
    {
        string project = Path.Combine(root, "Game");
        string sdk = Path.Combine(root, "Sdk");
        string output = GameProjectLayout.DefaultOutput(project, "Game", NativeConfiguration.Development);
        string schema = Path.Combine(sdk, "Configurations", "Development", "Sparks", "Schema");
        string gate = Path.Combine(root, "gate");
        Directory.CreateDirectory(Path.Combine(project, "Scripts"));
        File.WriteAllText(Path.Combine(project, "Game.rocksproject"), "{\n  \"fileVersion\": 1,\n  \"engineVersion\": \"0.1\"\n}\n");
        File.WriteAllText(Path.Combine(project, "Scripts", "SparksPackage.json5"), "{ name: \"Game\", sparks: 1, profile: \"full\" }\n");
        Directory.CreateDirectory(schema);
        Directory.CreateDirectory(gate);

        string assembly = Assembly.GetExecutingAssembly().Location;
        // 도구 대역은 이 프로그램의 실행 파일(apphost)이다 — 러너는 도구를 실행 파일로 띄운다.
        string tool = Path.ChangeExtension(assembly, OperatingSystem.IsWindows() ? ".exe" : null);
        Require(File.Exists(tool), $"the test program has no executable at {tool}");

        var info = new ProcessStartInfo("dotnet")
        {
            RedirectStandardInput = true,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            UseShellExecute = false,
        };
        foreach (string argument in new[] { assembly, RunnerChildOption, project, output, sdk, tool, schema, gate })
        {
            info.ArgumentList.Add(argument);
        }

        info.Environment[GateVariable] = gate;
        using Process child = Process.Start(info) ?? throw new InvalidOperationException("The runner child could not start.");
        Task<string> stdout = child.StandardOutput.ReadToEndAsync();
        Task<string> stderr = child.StandardError.ReadToEndAsync();
        try
        {
            await WaitForFileAsync(Path.Combine(gate, ToolStarted), "the tool stand-in to start");
            Require(File.Exists(Path.Combine(gate, ToolLock)), "the tool stand-in holds its lock");
            Require(!File.Exists(Path.Combine(gate, RunnerCancelled)), "the runner is not cancelled before its input ends");

            // 편집기의 Cancel이다: 입력 pipe를 닫는다.
            child.StandardInput.Close();
            await WaitForFileAsync(Path.Combine(gate, RunnerCancelled), "the runner to see the end of its input");
            Require(File.Exists(Path.Combine(gate, ToolLock)) && !File.Exists(Path.Combine(gate, ToolFinished)),
                "the cancelled runner does not kill the tool");

            File.WriteAllText(Path.Combine(gate, Release), "");
            using var deadline = new CancellationTokenSource(GateTimeout);
            await child.WaitForExitAsync(deadline.Token);
        }
        finally
        {
            if (!child.HasExited)
            {
                child.Kill(entireProcessTree: true);
            }
        }

        string printed = await stdout + await stderr;
        Require(child.ExitCode == CancelledExitCode, $"the cancelled runner exits {CancelledExitCode}, not {child.ExitCode}: {printed}");
        Require(File.Exists(Path.Combine(gate, ToolFinished)), "the tool stand-in ran to its end");
        Require(!File.Exists(Path.Combine(gate, ToolLock)), "no lock file is left behind");
        Console.WriteLine("PASS runner cancel signal (stdin end cancels and waits for the tool)");
    }

    /// <summary>
    /// 러너 자식이다(Rocks.Build.Cli Program과 같은 취소 배선 <see cref="CancelSignal.RunAsync"/>·<see cref="CancelSignal.ReportCancelled"/>를
    /// 쓴다). 토큰이 취소되면 취소 표시를 쓴다. args: 옵션, 프로젝트, 출력, SDK, 도구, schema, gate.
    /// </summary>
    public static async Task<int> RunnerChildAsync(string[] args)
    {
        string gate = args[6];
        using var cancellation = new CancellationTokenSource();
        using CancellationTokenRegistration marked =
            cancellation.Token.Register(() => File.WriteAllText(Path.Combine(gate, RunnerCancelled), ""));
        try
        {
            return await CancelSignal.RunAsync([CancelSignal.Option, CancelSignal.StandardInput], cancellation, (_, token) =>
                SparksCompileRunner.RunAsync(new(args[1], args[2], args[3], args[4], args[5], EditorSave: false, IssueIds: false, KeepLocals: false, Json: true),
                    token));
        }
        catch (OperationCanceledException)
        {
            return CancelSignal.ReportCancelled();
        }
    }

    /// <summary>
    /// SparksCli 대역이다: 잠금 파일을 만들고 시작 표시를 쓴 뒤 해제 표시를 기다린다. 그 뒤 잠금을 지우고 끝 표시를 쓴다(도구가 잠금을 쥔 채
    /// 일하다 스스로 끝나는 모양).
    /// </summary>
    public static async Task<int> ToolStandInAsync(string gate)
    {
        File.WriteAllText(Path.Combine(gate, ToolLock), "");
        File.WriteAllText(Path.Combine(gate, ToolStarted), "");
        await WaitForFileAsync(Path.Combine(gate, Release), "the release mark");
        File.Delete(Path.Combine(gate, ToolLock));
        File.WriteAllText(Path.Combine(gate, ToolFinished), "");
        return 0;
    }

    private static async Task WaitForFileAsync(string path, string what)
    {
        var watch = Stopwatch.StartNew();
        while (!File.Exists(path))
        {
            if (watch.Elapsed > GateTimeout)
            {
                throw new TimeoutException($"Timed out waiting for {what} ({path}).");
            }

            await Task.Delay(GatePoll);
        }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
