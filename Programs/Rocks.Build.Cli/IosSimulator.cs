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

    /// <summary>
    /// 앱 번들을 시뮬레이터에 설치하고 띄운다(Docs/Design/IosPlatform.ko.md 9절 run-ios). <paramref name="device"/>가 이름·UDID면 먼저 부팅하고
    /// (이미 켜져 있으면 그대로 둔다), 없으면 켜진 시뮬레이터다. 앱의 stdout·stderr를 이 콘솔로 이어 받고(<c>--console-pty</c>) 앱이 끝날 때까지
    /// 기다린다. 앞 실행이 남아 있으면 끝내고 다시 띄운다.
    /// </summary>
    public static async Task<int> InstallAndLaunchAsync(string root, string bundle, string bundleIdentifier, string? device,
        IReadOnlyList<string> arguments, IReadOnlyDictionary<string, string?> environment, CancellationToken cancellationToken)
    {
        string target = string.IsNullOrWhiteSpace(device) ? DefaultDevice : device;
        if (target != DefaultDevice)
        {
            // 이미 부팅된 기기면 simctl boot가 실패(Unable to boot device in current state: Booted)하므로 결과를 보지 않고, 설치가 실패를 알린다.
            var boot = await ProcessRunner.RunAsync(new("xcrun", ["simctl", "boot", target], root, environment, Timeout: LaunchTimeout),
                cancellationToken);
            if (boot.ExitCode != 0 && !boot.StdErr.Contains("current state: Booted", StringComparison.Ordinal))
            {
                Console.Error.Write(boot.StdErr);
                return boot.ExitCode;
            }
        }

        var install = await ProcessRunner.RunAsync(new("xcrun", ["simctl", "install", target, Path.GetFullPath(bundle)], root, environment,
            Timeout: LaunchTimeout), cancellationToken);
        if (install.ExitCode != 0)
        {
            Console.Error.Write(install.StdErr);
            Console.Error.WriteLine("simctl install failed (is a simulator booted? pass --ios-device).");
            return install.ExitCode;
        }

        var start = new System.Diagnostics.ProcessStartInfo("xcrun")
        {
            UseShellExecute = false,
            WorkingDirectory = root,
            RedirectStandardOutput = true,
            RedirectStandardError = true
        };
        foreach (string argument in new[] { "simctl", "launch", "--console-pty", "--terminate-running-process", target, bundleIdentifier }
                     .Concat(arguments))
        {
            start.ArgumentList.Add(argument);
        }

        foreach ((string key, string? value) in environment)
        {
            start.Environment[key] = value;
        }

        // simctl launch는 앱 종료 코드를 돌려주지 않는다(IosPlatform R4). iOS 호스트가 끝내기 직전 남기는 줄(ExitCodePrefix)을 읽어 그 값을
        // 돌려준다. 그 줄이 없으면(앱이 강제로 끝났거나 크래시) 실패다.
        int? appExitCode = null;
        void Forward(string? line, TextWriter writer)
        {
            if (line is null)
            {
                return;
            }

            writer.WriteLine(line);
            string trimmed = line.Trim();
            if (trimmed.StartsWith(ExitCodePrefix, StringComparison.Ordinal) &&
                int.TryParse(trimmed.AsSpan(ExitCodePrefix.Length), System.Globalization.NumberStyles.AllowLeadingSign,
                    System.Globalization.CultureInfo.InvariantCulture, out int code))
            {
                appExitCode = code;
            }
        }

        using var process = new System.Diagnostics.Process { StartInfo = start };
        process.OutputDataReceived += (_, data) => Forward(data.Data, Console.Out);
        process.ErrorDataReceived += (_, data) => Forward(data.Data, Console.Error);
        if (!process.Start())
        {
            throw new InvalidOperationException("Could not start xcrun simctl launch.");
        }

        process.BeginOutputReadLine();
        process.BeginErrorReadLine();
        try
        {
            await process.WaitForExitAsync(cancellationToken);
        }
        catch (OperationCanceledException)
        {
            process.Kill(entireProcessTree: true);
            throw;
        }

        if (process.ExitCode != 0)
        {
            return process.ExitCode;
        }

        if (appExitCode is not int exitCode)
        {
            Console.Error.WriteLine($"The app ended without '{ExitCodePrefix} <n>' (it was killed or crashed; see the simulator crash reports).");
            return 1;
        }

        return exitCode;
    }

    /// <summary>iOS 호스트(PlatformWindow IOSMainThread.mm)가 프로세스를 끝내기 직전 stderr에 남기는 줄의 앞부분이다.</summary>
    public const string ExitCodePrefix = "Rocks process exit code: ";

    private static readonly TimeSpan LaunchTimeout = TimeSpan.FromMinutes(5);
}
