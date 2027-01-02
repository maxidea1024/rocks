using System.Globalization;
using Rocks.Tooling.Common;

namespace Rocks.Build.Cli;

/// <summary>
/// <c>run-tests</c> 명령이다(Docs/Design/BuildTargets 3.16절). 이미 지은 시험 실행 파일의 시험을 여러 프로세스로 나눠 돌린다. 빌드하지 않는다.
/// 사용 예: <c>Rocks.Build.Cli run-tests --executable out/…/EngineTests.exe --tests names.txt --jobs 6 --results out/test-run --resume on</c>.
/// <list type="bullet">
/// <item><c>--executable</c>(필수): 시험 실행 파일이다.</item>
/// <item><c>--tests</c>: 돌릴 이름을 한 줄에 하나씩 적은 파일이다. <c>--filter</c>·<c>--exclude</c>: 고르거나 뺄 이름의 일부다(쉼표로 여럿).</item>
/// <item><c>--jobs</c>: 함께 도는 프로세스 수다. 없으면 CPU와 메모리로 정한다.</item>
/// <item><c>--idle-minutes</c>: 시험 하나의 결과를 기다리는 시간이다(기본 30).</item>
/// <item><c>--results</c>: 로그와 보고서(<c>report.json</c>)를 두는 폴더다. 기본은 실행 파일의 출력 폴더 아래 <c>test-run</c>이다.</item>
/// <item><c>--resume on</c>: 그 폴더에 통과로 확정된 시험을 다시 돌리지 않는다.</item>
/// <item><c>--root</c>: 저장소다. 시험의 현재 폴더가 된다. 기본은 지금 폴더다.</item>
/// </list>
/// 모두 통과하면 0, 실패했거나 돌지 않은 시험이 있으면 1이다.
/// </summary>
internal static class RunTestsCommand
{
    public const string Name = "run-tests";

    private const int FailedExitCode = 1;

    /// <summary>이 명령이 받는 옵션이다.</summary>
    public static readonly string[] Options = ["executable", "tests", "filter", "exclude", "idle-minutes", "results", "resume"];

    public static async Task<int> RunAsync(Dictionary<string, string> options, CancellationToken cancellationToken)
    {
        if (!options.TryGetValue("executable", out string? executable) || !File.Exists(executable))
        {
            throw new ArgumentException($"Command '{Name}' requires --executable <an existing test executable>.");
        }

        executable = Path.GetFullPath(executable);
        string results = Path.GetFullPath(options.GetValueOrDefault("results") ??
            Path.Combine(Path.GetDirectoryName(Path.GetDirectoryName(executable)) ?? ".", "test-run"));
        NativeTestRun run = new(executable, Path.GetFullPath(options.GetValueOrDefault("root", ".")), results, Path.Combine(results, "report.json"))
        {
            TestsFile = options.GetValueOrDefault("tests"),
            Filter = options.GetValueOrDefault("filter", ""),
            Exclude = options.GetValueOrDefault("exclude", ""),
            Jobs = Jobs(options, "jobs"),
            IdleLimit = TimeSpan.FromMinutes(Positive(options, "idle-minutes") ?? 30),
            Resume = options.GetValueOrDefault("resume", "off") switch
            {
                "on" => true,
                "off" => false,
                _ => throw new ArgumentException("--resume must be on or off.")
            }
        };
        NativeTestSummary summary = await NativeTestRunner.RunAsync(run, cancellationToken);
        return summary.Succeeded ? 0 : FailedExitCode;
    }

    /// <summary>프로세스 수 옵션을 읽는다. 없으면 null이다. 상한은 실행기가 본다.</summary>
    public static int? Jobs(Dictionary<string, string> options, string name) => Positive(options, name);

    private static int? Positive(Dictionary<string, string> options, string name) => !options.TryGetValue(name, out string? text)
        ? null
        : int.TryParse(text, NumberStyles.None, CultureInfo.InvariantCulture, out int value) && value > 0
            ? value
            : throw new ArgumentException($"--{name} must be a positive integer.");
}
