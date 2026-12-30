using Rocks.Build;

/// <summary>
/// iOS 앱 번들 실행 파일(<see cref="NativeModuleInput.IosPackage"/>, Docs/Design/IosPlatform.ko.md 9절)의 입력 검증을 검사한다. iOS가 아닌
/// 대상·정적 라이브러리·Modular·잘못된 번들 ID·상대 자료 경로를 거부하고, iOS 대상의 Monolithic 실행 파일은 받는다. iOS SDK가 없는
/// host에서는 거부 검사만 한다.
/// </summary>
internal static class IosPackageTests
{
    public static async Task RunAsync(NativeBuildRequest request)
    {
        var package = new IosPackage("com.rocks.fixture");
        NativeBuildRequest WithPackage(NativeBuildRequest input, IosPackage value, string module = "Game") => input with
        {
            Modules = input.Modules.Select(candidate => candidate.Name == module ? candidate with { IosPackage = value } : candidate).ToArray()
        };

        if (request.Toolchain.Platform != NativePlatform.IOS)
        {
            Rejects(WithPackage(request, package), "iOS-only", "IosPackage accepted on a non-iOS toolchain");
        }

        if (!OperatingSystem.IsMacOS())
        {
            Console.WriteLine("PASS iOS app bundle validation (iOS SDK checks skipped: not a macOS host)");
            return;
        }

        NativeToolchain ios;
        try
        {
            ios = await NativeToolchains.DiscoverIosAsync(simulator: true);
        }
        catch (Exception error) when (error is InvalidOperationException or FileNotFoundException)
        {
            Console.WriteLine("PASS iOS app bundle validation (iOS SDK not installed: " + error.Message + ")");
            return;
        }

        NativeBuildRequest cross = request with { Toolchain = ios };
        Rejects(WithPackage(cross, package, "Engine"), "applies only to executables", "IosPackage accepted on a static library");
        Rejects(WithPackage(cross, package) with { LinkType = NativeLinkType.Modular }, "Monolithic", "IosPackage accepted on a Modular target");
        foreach (string name in new[] { "rocks", "com..rocks", "com.rocks_sandbox", "com.rocks.", "" })
        {
            Rejects(WithPackage(cross, new IosPackage(name)), "invalid iOS bundle identifier", $"bundle identifier '{name}' accepted");
        }

        Rejects(WithPackage(cross, new IosPackage("com.rocks.fixture", "relative/resources")), "absolute path",
            "relative resources directory accepted");
        foreach (string directory in new[] { "", "/abs/dir", "Engine/../Secrets", "Engine//Config", "./Engine" })
        {
            Rejects(WithPackage(cross, new IosPackage("com.rocks.fixture", RepositoryDirectories: [directory])), "repository directory",
                $"repository directory '{directory}' accepted");
        }

        // 묶음 문구(Docs/Design/Localization 6.6절)는 키가 있고 서식 인자·제어 문자가 없는 글자다. 빈 마이크 문구도 오류다(뺄 때는 null).
        foreach (PackageText text in new PackageText[] { new("", "Game"), new("Game.AppName", ""), new("Game.AppName", "{Name}"), new("Game.AppName", "a\nb") })
        {
            Rejects(WithPackage(cross, package with { DisplayName = text }), "needs a key and a source text", $"display name '{text}' accepted");
            Rejects(WithPackage(cross, package with { MicrophoneUsageDescription = text }), "needs a key and a source text", $"microphone text '{text}' accepted");
        }

        InputValidation.Validate(WithPackage(cross, new IosPackage("com.rocks.fixture-1",
            RepositoryDirectories: ["Engine/Source/ThirdParty/IcuData", "Programs/UiDemo/Content"])));
    }

    private static void Rejects(NativeBuildRequest request, string diagnostic, string message)
    {
        try
        {
            InputValidation.Validate(request);
        }
        catch (ArgumentException error)
        {
            if (!error.Message.Contains(diagnostic, StringComparison.Ordinal))
            {
                throw new InvalidOperationException(message + ": unexpected diagnostic " + error.Message);
            }

            return;
        }

        throw new InvalidOperationException(message);
    }
}
