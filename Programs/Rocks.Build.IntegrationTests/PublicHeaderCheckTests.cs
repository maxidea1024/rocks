using Rocks.Build;
using Rocks.Build.Cli;

namespace Rocks.Build.IntegrationTests;

// 모듈별 공개 헤더 검사(Docs/Design/BuildTargets 3.5절 BD9·BS1a)의 실제 컴파일 검사다. 픽스처: Alpha(공개 헤더 Alpha.h), Beta(Alpha에
// 의존하고 공개 헤더가 Alpha.h를 include), Gamma(의존 없이 공개 헤더가 Alpha.h를 include), 실행 파일 App(Beta·Gamma에 의존). 예전 검사 모듈
// 하나(도달한 모든 라이브러리를 공개 의존으로 둠)는 Gamma의 빠진 의존을 Alpha로 메웠다.
internal static class PublicHeaderCheckTests
{
    internal static async Task RunAsync(NativeToolchain toolchain, string fixture)
    {
        string root = Directory.CreateDirectory(Path.GetFullPath(fixture)).FullName;
        string Write(string relative, string content)
        {
            string path = Path.Combine(root, relative);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path, content.Replace("\r\n", "\n", StringComparison.Ordinal));
            return path;
        }

        Write("alpha/include/Alpha/Alpha.h", "#pragma once\nint AlphaValue() noexcept;\n");
        Write("beta/include/Beta/Beta.h", "#pragma once\n#include <Alpha/Alpha.h>\ninline int BetaValue() noexcept { return AlphaValue() + 1; }\n");
        Write("gamma/include/Gamma/Gamma.h", "#pragma once\n#include <Alpha/Alpha.h>\ninline int GammaValue() noexcept { return AlphaValue() + 2; }\n");
        string alphaSource = Write("alpha/alpha.cpp", "#include <Alpha/Alpha.h>\nint AlphaValue() noexcept { return 1; }\n");
        string betaSource = Write("beta/beta.cpp", "#include <Beta/Beta.h>\nint BetaTwice() noexcept { return BetaValue() * 2; }\n");
        string gammaSource = Write("gamma/gamma.cpp", "#include <Alpha/Alpha.h>\n#include <Gamma/Gamma.h>\nint GammaTwice() noexcept { return GammaValue() * 2; }\n");
        string appSource = Write("app/main.cpp", "#include <Beta/Beta.h>\n#include <Gamma/Gamma.h>\nint main() { return BetaValue() + GammaValue() == 5 ? 0 : 1; }\n");
        NativeModuleInput Library(string name, string source, params string[] dependencies) => new()
        {
            Name = name,
            Sources = [source],
            PublicIncludeDirectories = [Path.Combine(root, name.ToLowerInvariant(), "include")],
            PublicDependencies = dependencies
        };

        // Gamma는 Alpha에 의존하지 않는다(소스는 App의 include 경로로 Alpha를 연다 — 공개 헤더 검사만 잡는다).
        List<NativeModuleInput> Modules(params string[] gammaDependencies) =>
        [
            Library("Alpha", alphaSource),
            Library("Beta", betaSource, "Alpha"),
            Library("Gamma", gammaSource, gammaDependencies) with
            {
                PrivateIncludeDirectories = [Path.Combine(root, "alpha", "include")]
            },
            new() { Name = "App", Kind = NativeModuleKind.Executable, Sources = [appSource], PublicDependencies = ["Beta", "Gamma", "Alpha"] }
        ];

        string output = Path.Combine(root, "out");
        List<NativeModuleInput> missing = Modules();
        List<string> targets = ["App"];
        IReadOnlyList<string> checks = PublicHeaderChecks.Add(missing, targets, output, toolchain);
        Require(checks.SequenceEqual(["PublicHeaderChecks_Alpha", "PublicHeaderChecks_Beta", "PublicHeaderChecks_Gamma"]),
            "one check module per library module with public headers: " + string.Join(", ", checks));
        NativeModuleInput gammaCheck = missing.Single(module => module.Name == "PublicHeaderChecks_Gamma");
        Require(gammaCheck.PublicDependencies.SequenceEqual(["Gamma"]) && gammaCheck.Sources.Count == 1 &&
            gammaCheck.Unity == UnityMode.Off && gammaCheck.PchUsage == PchUsage.Off,
            "a check module depends only on its module and compiles each header alone without unity or PCH");

        // Public 폴더가 없는 모듈(공개 헤더 없음 — git은 빈 폴더를 두지 않는다)은 검사 모듈이 없고 오류도 아니다.
        string deltaSource = Write("delta/delta.cpp", "int DeltaValue() noexcept { return 4; }\n");
        List<NativeModuleInput> withoutPublic =
        [
            Library("Delta", deltaSource),
            new() { Name = "DeltaApp", Kind = NativeModuleKind.Executable, Sources = [appSource], PublicDependencies = ["Delta"] }
        ];
        IReadOnlyList<string> deltaChecks = PublicHeaderChecks.Add(withoutPublic, ["DeltaApp"], Path.Combine(root, "out-delta"), toolchain);
        Require(deltaChecks.Count == 0, "a module without a Public folder gets no check module: " + string.Join(", ", deltaChecks));

        var builder = new NativeBuildEngine();
        NativeBuildRequest Request(List<NativeModuleInput> modules, IReadOnlyList<string> checkNames, string folder) => new()
        {
            RootDirectory = root,
            OutputDirectory = Path.Combine(root, folder),
            Toolchain = toolchain,
            Modules = modules,
            Targets = ["App", .. checkNames],
            MaxParallelism = 2
        };
        NativeBuildResult failed = await builder.BuildAsync(Request(missing, checks, "out"));
        Require(!failed.Succeeded && failed.Actions.Any(action => action.Module == "PublicHeaderChecks_Gamma" && action.Kind == "Compile" && !action.Succeeded) &&
            failed.Actions.Where(action => action.Module is "PublicHeaderChecks_Alpha" or "PublicHeaderChecks_Beta").All(action => action.Succeeded),
            "a public header that includes a module it does not depend on must fail only its own check: " + failed.Failure);

        List<NativeModuleInput> fixedModules = Modules("Alpha");
        IReadOnlyList<string> fixedChecks = PublicHeaderChecks.Add(fixedModules, targets, Path.Combine(root, "out-fixed"), toolchain);
        NativeBuildResult passed = await builder.BuildAsync(Request(fixedModules, fixedChecks, "out-fixed"));
        Require(passed.Succeeded, "public header checks pass once the dependency is declared: " + passed.Failure + "\n" +
            string.Join("\n", passed.Actions.Where(action => !action.Succeeded).Select(action => action.StdOut + action.StdErr)));
        Console.WriteLine("PASS public header checks: one check module per module, compiled with its public environment only");
        await ToggleAsync();

        // --header-checks on|off를 오가도(BS1d) 다른 모듈의 action은 다시 돌지 않고, 앞서 통과한 검사 결과는 다시 켰을 때 그대로 쓴다. 공유 PCH를
        // 켜서 검사 모듈이 있고 없음이 PCH 변형을 바꾸지 않는지도 본다.
        async Task ToggleAsync()
        {
            const string Folder = "out-toggle";
            List<NativeModuleInput> Precompiled() =>
                [.. Modules("Alpha").Select(module => module.Name == "Alpha" ? module with { SharedPchHeader = "Alpha/Alpha.h" } : module)];
            List<NativeModuleInput> withChecks = Precompiled();
            IReadOnlyList<string> names = PublicHeaderChecks.Add(withChecks, targets, Path.Combine(root, Folder), toolchain);
            NativeBuildRequest on = Request(withChecks, names, Folder) with { Pch = true };
            NativeBuildRequest off = Request(Precompiled(), [], Folder) with { Pch = true };

            NativeBuildResult first = await builder.BuildAsync(on);
            Require(first.Succeeded && first.PchActions != 0 && names.Count == 3, $"the first build runs the checks ({first.PchActions} PCH actions): " + first.Failure);
            NativeBuildResult skipped = await builder.BuildAsync(off);
            Require(skipped.Succeeded && skipped.ExecutedActions == 0 && skipped.PchActions == first.PchActions &&
                !skipped.Actions.Any(action => action.Module.StartsWith(PublicHeaderChecks.Prefix, StringComparison.Ordinal)),
                "turning the checks off runs nothing again: " + Executed(skipped));
            string[] others = [.. first.Actions.Where(action => !action.Module.StartsWith(PublicHeaderChecks.Prefix, StringComparison.Ordinal))
                .Select(action => action.Id)];
            Require(others.Order(StringComparer.Ordinal).SequenceEqual(skipped.Actions.Select(action => action.Id).Order(StringComparer.Ordinal)),
                "only the check modules' actions leave the plan");
            Require(IdePlanner.Fingerprint(first.IdeCompiles, null, "") == IdePlanner.Fingerprint(skipped.IdeCompiles, null, ""),
                "the Visual Studio project staleness fingerprint does not depend on the checks");
            NativeBuildResult again = await builder.BuildAsync(on);
            Require(again.Succeeded && again.ExecutedActions == 0, "turning the checks on again reuses their results: " + Executed(again));

            // 끈 채 고친 공개 헤더는 다시 켰을 때 그 검사가 돈다(끈 동안의 변경을 놓치지 않는다).
            Write("alpha/include/Alpha/Alpha.h", "#pragma once\nint AlphaValue() noexcept;\nint AlphaOther() noexcept;\n");
            NativeBuildResult edited = await builder.BuildAsync(off);
            Require(edited.Succeeded && edited.ExecutedActions != 0, "an edited header recompiles its users with the checks off: " + edited.Failure);
            NativeBuildResult caught = await builder.BuildAsync(on);
            Require(caught.Succeeded && names.All(name => caught.Actions.Any(action => action.Module == name && action.Kind == "Compile" && action.Executed)) &&
                caught.Actions.Where(action => action.Executed).All(action => action.Module.StartsWith(PublicHeaderChecks.Prefix, StringComparison.Ordinal)),
                "the checks of headers edited while they were off run when they are on again, and nothing else does: " + Executed(caught));
            Console.WriteLine("PASS public header checks: turning them off and on again reruns nothing else and misses no edited header");
        }
    }

    private static string Executed(NativeBuildResult result) =>
        result.Failure + " | " + string.Join(", ", result.Actions.Where(action => action.Executed).Select(action => $"{action.Kind} {action.Module}"));

    private static void Require(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
