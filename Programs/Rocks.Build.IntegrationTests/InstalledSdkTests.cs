using System.Diagnostics;
using System.Globalization;
using Rocks.Build.Cli;
using Rocks.Tooling.Common;

namespace Rocks.Build.IntegrationTests;

/// <summary>
/// 엔진 런타임을 모두 담은 설치 SDK의 시험이다(Docs/Design/BuildTargets 3.14절 BS14a). 엔진 전체를 Development로 짓고 변형 하나를 내보낸 뒤, 그 SDK로 시험
/// 게임(<c>Programs/SdkGame</c>)을 짓고 실행한다. 엔진 전체 빌드가 들어 있어 오래 걸리므로 전체 실행에는 없고, CI의 <c>sdk</c> 작업이 부른다. 사용 예:
/// <code>
/// dotnet run --project Programs/Rocks.Build.IntegrationTests -- --root . --installed-sdk Game
/// </code>
/// </summary>
internal static class InstalledSdkTests
{
    /// <summary>내보낼 변형을 고르는 옵션이다(<c>Game</c> 또는 <c>Server</c>).</summary>
    public const string Option = "--installed-sdk";

    /// <summary>
    /// 내보내기의 공개 헤더 검사를 끄는 옵션이다(<c>on</c> 또는 <c>off</c>, 없으면 켠다). 엔진 전체의 검사는 타깃마다 8,500개쯤이라, 링크와 실행만 볼 때 끈다. CI는
    /// 켜고 돈다.
    /// </summary>
    public const string HeaderChecksOption = "--" + PublicHeaderChecks.Option;

    // 시험 게임이 도는 프레임 수다. 월드를 열고 액터를 만든 뒤 몇 번 틱한다.
    private const int Frames = 30;

    // 작업 하나의 제한(6시간)보다 짧게 두어, 멈춘 빌드의 로그를 남기고 끝난다.
    private static readonly TimeSpan BuildLimit = TimeSpan.FromHours(5);

    private static readonly TimeSpan RunLimit = TimeSpan.FromMinutes(5);

    public static async Task<int> RunAsync(string root, string variantName, NativeToolchain toolchain, IReadOnlyList<string> jobs, string headerChecks)
    {
        if (variantName is not (nameof(SdkVariant.Game) or nameof(SdkVariant.Server)))
        {
            throw new ArgumentException($"{Option} takes {nameof(SdkVariant.Game)} or {nameof(SdkVariant.Server)}, not '{variantName}'.");
        }

        bool server = variantName == nameof(SdkVariant.Server);
        string cli = Path.Combine(root, "out/dotnet/bin/Rocks.Build.Cli/Debug/net10.0/Rocks.Build.Cli.dll");
        // SDK와 게임은 저장소 밖에 둔다. 저장소의 파일을 찾아 우연히 되는 일이 없게 한다.
        string work = Path.Combine(Path.GetTempPath(), "Rocks installed SDK " + Guid.NewGuid().ToString("N"));
        string sdk = Path.Combine(work, "sdk");
        string game = Path.Combine(work, "SdkGame");
        string target = server ? "SdkGameServer" : "SdkGame";
        var environment = new Dictionary<string, string?>(toolchain.Environment, OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal)
        {
            [SdkRegistries.OverrideVariable] = Path.Combine(work, "registry", "Sdks.json")
        };

        // CI는 Rocks.proj와 같은 환경 변수로 검증한 컴파일러만 받게 한다(Build/Toolchain.json).
        string[] verified = Environment.GetEnvironmentVariable("RequireVerifiedToolchain") is { Length: > 0 } required
            ? ["--" + ToolchainCheck.RequireVerifiedOption, required] : [];

        async Task Cli(string name, params string[] arguments)
        {
            Console.WriteLine($"{name}: {string.Join(' ', arguments)}");
            var timer = Stopwatch.StartNew();
            // 몇 시간 걸릴 수 있어 출력을 모으지 않고 바로 보인다.
            ProcessResult result = await ProcessRunner.RunAsync(new("dotnet", [cli, .. arguments, "--compiler", toolchain.CompilerPath, .. verified, .. jobs], root, environment,
                Timeout: BuildLimit, OnOutputLine: Console.WriteLine, OnErrorLine: Console.Error.WriteLine));
            Console.WriteLine($"{name}: exit code {result.ExitCode}, {timer.Elapsed.TotalMinutes:F1} min, {FreeSpace(root, work)}");
            if (result.ExitCode != 0)
            {
                throw new InvalidOperationException($"{name} failed with exit code {result.ExitCode}.");
            }
        }

        Directory.CreateDirectory(work);
        try
        {
            Console.WriteLine($"Installed SDK {variantName} variant: {FreeSpace(root, work)}");
            // SDK는 Game 변형을 늘 담는다. Server를 볼 때는 Game 쪽을 작은 타깃으로 두어 디스크와 시간을 아낀다.
            string[] variant = server
                ? ["--target", "SdkProbe", "--variants", "Game+Server", "--server-target", "EngineServer"]
                : ["--target", "Engine", "--variants", "Game"];
            await Cli("export", ["sdk", "--root", root, "--configurations", "Development", "--destination", sdk, HeaderChecksOption, headerChecks, .. variant]);
            Console.WriteLine($"Repository output size: {Megabytes(Path.Combine(root, "out"))} MB, SDK size: {Megabytes(sdk)} MB");

            Copy(Path.Combine(root, "Programs", "SdkGame"), game);
            // 묶은 게임처럼 엔진 설정을 게임 위쪽의 Engine 폴더에 둔다. Game과 Server만 내보낸 SDK에는 아직 엔진 데이터가 없다(3.14절 BS14c).
            Copy(Path.Combine(root, "Engine", "Config"), Path.Combine(work, "Engine", "Config"));
            await Cli("game", "game", "--sdk", sdk, "--project", game, "--target", target, "--configuration", "Development");
            string output = GameProjectLayout.DefaultOutput(game, target, NativeConfiguration.Development);
            Console.WriteLine($"Game output size: {Megabytes(output)} MB");

            // 포트 0은 OS가 고른다. 같은 컴퓨터에서 도는 다른 서버와 겹치지 않는다.
            string executable = Path.Combine(output, "bin", target + (OperatingSystem.IsWindows() ? ".exe" : ""));
            ProcessResult run = await ProcessRunner.RunAsync(new(executable, ["--frames", Frames.ToString(CultureInfo.InvariantCulture),
                "--set=net.server.port=0"], game, toolchain.Environment, Timeout: RunLimit));
            if (run.ExitCode != 0)
            {
                throw new InvalidOperationException($"{target} exited with code {run.ExitCode}.\n{run.StdOut}\n{run.StdErr}");
            }

            Console.WriteLine($"[PASS] installed-sdk-{variantName.ToLowerInvariant()}");
            return 0;
        }
        finally
        {
            try
            {
                Directory.Delete(work, recursive: true);
            }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException)
            {
                // 지우지 못한 까닭이 시험의 실패를 가리지 않게 한다.
                Console.Error.WriteLine($"The work folder {work} could not be deleted: {error.Message}");
            }
        }
    }

    // 저장소의 출력과 임시 폴더는 다른 드라이브에 있을 수 있다(GitHub의 Windows 실행기).
    private static string FreeSpace(params string[] paths) => string.Join(", ", paths.Select(path => Path.GetPathRoot(Path.GetFullPath(path))!)
        .Distinct(StringComparer.OrdinalIgnoreCase).Select(drive => $"{new DriveInfo(drive).AvailableFreeSpace / (1024 * 1024)} MB free on {drive}"));

    private static long Megabytes(string directory) =>
        Directory.EnumerateFiles(directory, "*", SearchOption.AllDirectories).Sum(file => new FileInfo(file).Length) / (1024 * 1024);

    private static void Copy(string source, string destination)
    {
        foreach (string file in Directory.EnumerateFiles(source, "*", SearchOption.AllDirectories))
        {
            string target = Path.Combine(destination, Path.GetRelativePath(source, file));
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            File.Copy(file, target);
        }
    }
}
