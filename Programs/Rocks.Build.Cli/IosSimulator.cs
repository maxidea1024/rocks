using Rocks.Tooling.Common;

namespace Rocks.Build.Cli;

/// <summary>
/// <c>xcrun simctl spawn</c>으로 iOS 시뮬레이터에서 테스트 실행 파일을 돌린다(Docs/Design/IosPlatform.ko.md 9절).
/// 시뮬레이터 프로세스는 host 파일 시스템을 그대로 보므로 실행 파일·data 라이브러리를 옮기지 않고, 보고서도 host 경로에
/// 바로 쓴다. simctl spawn은 작업 디렉터리를 정할 수 없으므로(launchd가 "/"에서 띄운다) 시험 실행 파일에
/// <c>--working-directory</c>로 저장소 루트를 넘긴다. 기기는 <c>--ios-device</c>(이름 또는 UDID)로 고르며 기본은
/// 부팅된 시뮬레이터(<c>booted</c>)다. 부팅된 시뮬레이터가 없으면 simctl이 실패를 알린다.
/// </summary>
internal static class IosSimulator
{
    public const string DefaultDevice = "booted";

    public static async Task<int> RunTestsAsync(string root, string executable, string report, string? device,
        IReadOnlyDictionary<string, string?> environment, CancellationToken cancellationToken)
    {
        string target = string.IsNullOrWhiteSpace(device) ? DefaultDevice : device;
        if (File.Exists(report))
        {
            File.Delete(report);
        }

        var run = await ProcessRunner.RunAsync(new("xcrun",
            ["simctl", "spawn", target, Path.GetFullPath(executable), "--seed", "7351", "--working-directory", Path.GetFullPath(root),
                "--json", Path.GetFullPath(report)],
            root, environment, Timeout: TimeSpan.FromMinutes(30)), cancellationToken);
        Console.Write(run.StdOut);
        Console.Error.Write(run.StdErr);
        if (run.ExitCode != 0 && !File.Exists(report))
        {
            Console.Error.WriteLine("simctl spawn failed before the tests wrote a report (is a simulator booted? pass --ios-device).");
        }

        return run.ExitCode;
    }
}
