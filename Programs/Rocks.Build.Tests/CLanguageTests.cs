using Rocks.Build;
using Rocks.Tooling.Common;

/// <summary>
/// C 번역 단위 지원(외부 라이브러리 원본용)을 검사한다.
/// <list type="bullet">
/// <item>C++ 번역 단위 인자는 C 지원 이전과 byte 단위로 같다(golden). 바뀌면 모든 증분 빌드가 무효화된다.</item>
/// <item>.c는 C17로 컴파일하고 경고·FP·구성 프로필은 C++와 같으며 C++ 전용 플래그만 빠진다.</item>
/// <item>실제 toolchain으로 C 정적 라이브러리를 C++ 실행 파일에 링크해 실행한다.</item>
/// <item>다른 .c를 include하는 번역 단위(LZ4 lz4hc.c 방식)는 include된 .c가 바뀌면 다시 컴파일한다.</item>
/// <item>서드파티 모듈은 .c를 C23으로 컴파일할 수 있고(#embed), #embed로 넣은 파일이 바뀌면 다시 컴파일한다.</item>
/// </list>
/// </summary>
internal static class CLanguageTests
{
    public static async Task RunAsync(NativeBuildRequest request, string root)
    {
        NativeToolchain toolchain = request.Toolchain;
        bool windows = toolchain.Platform == NativePlatform.Windows;

        // 1. C++ golden(Debug, 기본 최적화). C 지원을 추가하며 순서·값이 하나라도 바뀌면 실패한다.
        string[] cppGolden = toolchain.Platform switch
        {
            NativePlatform.Windows =>
            [
                "/nologo", "/utf-8", "/W4", "/WX", "/GR-", "/EHs-c-", "/Zc:__cplusplus", "/clang:-std=c++23",
                "/clang:-ffp-contract=off", "/DWIN32", "/D_WINDOWS", "/DNOMINMAX", "/DWIN32_LEAN_AND_MEAN",
                "/DROCKS_PLATFORM_WINDOWS=1", "/DROCKS_BUILD_DEBUG=1", "/DROCKS_MONOLITHIC=1", "/MDd", "/Od", "/Z7"
            ],
            NativePlatform.Android =>
            [
                "-std=c++23", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-fno-rtti", "-fno-exceptions", "-ffp-contract=off",
                "-fPIC", "-DROCKS_PLATFORM_ANDROID=1", "-DROCKS_BUILD_DEBUG=1", "-DROCKS_MONOLITHIC=1", "-O0", "-g"
            ],
            _ =>
            [
                "-std=c++23", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-fno-rtti", "-fno-exceptions", "-ffp-contract=off",
                "-DROCKS_PLATFORM_MAC=1", "-DROCKS_BUILD_DEBUG=1", "-DROCKS_MONOLITHIC=1", "-O0", "-g"
            ]
        };
        string[] cpp = ActionGraph.CompileFlags(toolchain, NativeConfiguration.Debug).ToArray();
        Check(cpp.SequenceEqual(cppGolden), "C++ compile flags changed:\n" + string.Join(' ', cpp));

        // compile action 전체(toolchain 인자 + 프로필 + LTO + 정의 + include + 꼬리)도 Debug·Release에서 고정한다.
        string[] releaseProfile = toolchain.Platform switch
        {
            NativePlatform.Windows =>
            [
                "/nologo", "/utf-8", "/W4", "/WX", "/GR-", "/EHs-c-", "/Zc:__cplusplus", "/clang:-std=c++23",
                "/clang:-ffp-contract=off", "/DWIN32", "/D_WINDOWS", "/DNOMINMAX", "/DWIN32_LEAN_AND_MEAN",
                "/DROCKS_PLATFORM_WINDOWS=1", "/DROCKS_BUILD_RELEASE=1", "/DROCKS_MONOLITHIC=1", "/MD", "/O2", "/DNDEBUG", "/Z7", "-flto=thin"
            ],
            NativePlatform.Android =>
            [
                "-std=c++23", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-fno-rtti", "-fno-exceptions", "-ffp-contract=off",
                "-fPIC", "-DROCKS_PLATFORM_ANDROID=1", "-DROCKS_BUILD_RELEASE=1", "-DROCKS_MONOLITHIC=1", "-O2", "-DNDEBUG", "-g", "-flto=thin"
            ],
            _ =>
            [
                "-std=c++23", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-fno-rtti", "-fno-exceptions", "-ffp-contract=off",
                "-DROCKS_PLATFORM_MAC=1", "-DROCKS_BUILD_RELEASE=1", "-DROCKS_MONOLITHIC=1", "-O2", "-DNDEBUG", "-g", "-flto=thin"
            ]
        };
        NativeModuleInput engine = request.Modules.Single(module => module.Name == "Engine");
        string engineSource = Path.GetFullPath(engine.Sources.Single(), root);
        string headerInclude = Path.GetFullPath(request.Modules.Single(module => module.Name == "Headers").PublicIncludeDirectories.Single(), root);
        // 물리 action은 include 뒤, 번역 단위 인자 앞에 depfile 인자를 둔다(의존 기록의 원천 — Docs/Design/UnityBuildPch.ko.md 4.1절).
        // 논리 명령(compile_commands.json·BuildInfo)에는 없다.
        string[] depfile = windows ? ["/clang:-MD", "/clang:-MF{DEPFILE}"] : ["-MD", "-MF", "{DEPFILE}"];
        // 모듈 정의 헤더(이제 모든 C++ 모듈이 API 매크로를 받는다 — Docs/Design/BuildTargets 3.8절 BS8a)는 include 뒤에 강제
        // include한다.
        string definitions = ModuleDefinitions.PathOf(Path.GetFullPath(request.OutputDirectory, root), "Engine");
        string[] forced = windows ? ["/FI" + definitions] : ["-include", definitions];
        string[] logicalTail = windows
            ? ["/I" + headerInclude, .. forced, "/c", "/TP", engineSource, "/Fo{OUTPUT0}"]
            : ["-I" + headerInclude, .. forced, "-c", engineSource, "-o", "{OUTPUT0}"];
        // 물리 action은 소스를 루트 기준 상대 경로로 받는다(Windows — Docs/Design/BuildReuse 3.4.1절).
        string[] physicalUnit = windows
            ? ["/c", "/TP", Path.GetRelativePath(Path.GetFullPath(request.RootDirectory), engineSource), "/Fo{OUTPUT0}"]
            : logicalTail[(1 + forced.Length)..];
        foreach ((NativeConfiguration configuration, string[] profile) in new[] { (NativeConfiguration.Debug, cppGolden), (NativeConfiguration.Release, releaseProfile) })
        {
            NativePlan plan = ActionGraph.Create(request with { Configuration = configuration });
            NativeAction action = plan.Actions.Single(candidate => candidate.Kind == "Compile" && candidate.Module == "Engine");
            // 타깃 단위 인자(로그 컴파일 하한·소스 경로 접두 매핑)는 프로필 뒤, 모듈 정의 앞이다.
            string prefixMap = (windows ? "/clang:" : "") + "-fmacro-prefix-map=" +
                Path.TrimEndingDirectorySeparator(Path.GetFullPath(request.RootDirectory)) + Path.DirectorySeparatorChar + "=";
            string workspace = Path.TrimEndingDirectorySeparator(Path.GetFullPath(request.RootDirectory));
            string[] prefixMaps = !windows ? [prefixMap] : [prefixMap,
                "/clang:-fmacro-prefix-map=" + Path.GetFullPath(request.OutputDirectory, workspace) + @"\=out\", "/clang:-fdebug-prefix-map=" + workspace + @"\=.\",
                "/clang:-fdebug-compilation-dir=.", "/clang:-fdiagnostics-absolute-paths", "-Xclang", "-gno-codeview-command-line", "/Brepro"];
            string[] objectName = windows ? ["-Xclang", "-object-file-name=" + Path.GetFileName(action.Outputs[0])] : [];
            string[] tail = [logicalTail[0], .. forced, .. depfile, .. objectName, .. physicalUnit];
            string logMinimum = (windows ? "/D" : "-D") + "ROCKS_LOG_COMPILED_MINIMUM=" + (configuration == NativeConfiguration.Release ? "2" : "0");
            // 타깃 매크로 넷(Docs/Design/BuildTargets 3.2절 BS2a — 요청 기본은 Program 조합)은 로그 하한 바로 뒤다.
            string[] targetMacros = [.. request.Target.Defines.Select(define => (windows ? "/D" : "-D") + define)];
            // Rocks 모듈의 C++ 번역 단위는 프로필 뒤·ThinLTO 앞에 thread safety analysis 경고를 받는다(Docs/Design/Synchronization 13.1절).
            string[] module = configuration == NativeConfiguration.Release
                ? [.. profile[..^1], "-Wthread-safety", profile[^1]]
                : [.. profile, "-Wthread-safety"];
            string[] expected = [.. toolchain.CompileArguments, .. module, logMinimum, .. targetMacros, .. prefixMaps, .. tail];
            Check(action.Arguments.SequenceEqual(expected),
                $"{configuration} C++ compile action changed:\n{string.Join(' ', action.Arguments)}\nexpected:\n{string.Join(' ', expected)}");
            string[] logical = [.. toolchain.CompileArguments, .. module, logMinimum, .. targetMacros, .. prefixMaps, .. logicalTail];
            LogicalCompile logicalCompile = plan.LogicalCompiles.Single(candidate => candidate.Module == "Engine");
            Check(logicalCompile.Arguments.SequenceEqual(logical) && logicalCompile.Source == engineSource && logicalCompile.Action == action.Id &&
                logicalCompile.Object == action.Outputs[0],
                $"{configuration} C++ logical compile command changed:\n{string.Join(' ', logicalCompile.Arguments)}\nexpected:\n{string.Join(' ', logical)}");
        }

        // 번역 단위 언어·표준은 빌드 도구가 확장자로 정한다. 모듈 인자로 바꾸지 못한다.
        foreach (string argument in new[] { "-x", "-xc", "-xc++", "--language=c", "-std=c11", "/std:c++20", "/TC", "/TP", "/Tcfoo.c", "/Tpfoo.cpp" })
        {
            try
            {
                InputValidation.Validate(request with
                {
                    Modules = request.Modules.Select(module => module.Name == "Engine" ? module with { AdditionalCompileArguments = [argument] } : module).ToArray()
                });
                throw new InvalidOperationException("language-switching module argument accepted: " + argument);
            }
            catch (ArgumentException)
            {
            }
        }

        Check(ActionGraph.CompileFlags(toolchain, NativeConfiguration.Debug, CodeOptimization.Default, NativeLanguage.Cpp)
            .SequenceEqual(cppGolden), "explicit C++ language must equal the default");

        // 2. C 플래그: C17, C++ 전용 플래그 없음, 공통 경고·구성 플래그 유지.
        string[] c = ActionGraph.CompileFlags(toolchain, NativeConfiguration.Debug, CodeOptimization.Default, NativeLanguage.C).ToArray();
        string[] cppOnly = windows ? ["/GR-", "/EHs-c-", "/Zc:__cplusplus", "/clang:-std=c++23"] : ["-fno-rtti", "-fno-exceptions", "-std=c++23"];
        Check(c.Contains(windows ? "/clang:-std=c17" : "-std=c17"), "C translation units must use C17");
        Check(!c.Intersect(cppOnly).Any(), "C translation units must not receive C++-only flags: " + string.Join(' ', c));
        Check(cppGolden.Except(cppOnly).SequenceEqual(c.Where(flag => flag is not ("/clang:-std=c17" or "-std=c17"))),
            "C flags must equal the C++ profile minus C++-only flags:\n" + string.Join(' ', c));
        Check(ActionGraph.LanguageOf("a.c") == NativeLanguage.C && ActionGraph.LanguageOf("a.C") == NativeLanguage.Cpp &&
              ActionGraph.LanguageOf("a.cpp") == NativeLanguage.Cpp, "language must follow the exact lowercase .c extension");

        // 3. 실제 빌드: C 라이브러리(다른 .c를 include) + C++ 실행 파일.
        string fixture = Directory.CreateDirectory(Path.Combine(root, "c-language")).FullName;
        string libraryDirectory = Directory.CreateDirectory(Path.Combine(fixture, "clib")).FullName;
        string appDirectory = Directory.CreateDirectory(Path.Combine(fixture, "app")).FullName;
        string unity = Path.Combine(libraryDirectory, "unity.c");
        string included = Path.Combine(libraryDirectory, "impl.c");
        string main = Path.Combine(appDirectory, "main.cpp");
        File.WriteAllText(included, "static int Twice(int value) { return value * 2; }\n");
        // C 전용 문법(지정 초기화·복합 리터럴·_Static_assert)으로 실제 C 모드인지 확인한다.
        File.WriteAllText(unity,
            "#include \"impl.c\"\n" +
            "struct Pair { int first; int second; };\n" +
            "_Static_assert(sizeof(struct Pair) == 2 * sizeof(int), \"C struct layout\");\n" +
            "int RocksCValue(void) { struct Pair pair = { .second = 3, .first = 4 }; return Twice((&(struct Pair){ pair.first, pair.second })->first); }\n");
        File.WriteAllText(main, "extern \"C\" int RocksCValue(void);\nint main() { return RocksCValue() == 8 ? 0 : 3; }\n");
        NativeBuildRequest cRequest = request with
        {
            RootDirectory = root,
            OutputDirectory = Path.Combine(fixture, "out"),
            Modules =
            [
                new() { Name = "CLib", Sources = [unity], Optimization = CodeOptimization.Always },
                new() { Name = "CApp", Kind = NativeModuleKind.Executable, Sources = [main], PublicDependencies = ["CLib"] }
            ],
            Targets = ["CApp"]
        };
        NativeAction compile = ActionGraph.Create(cRequest).Actions.Single(action => action.Kind == "Compile" && action.Module == "CLib");
        if (windows)
        {
            Check(compile.Arguments.Contains("/TC") && !compile.Arguments.Contains("/TP"), "C compile must use /TC");
        }
        else
        {
            int index = compile.Arguments.ToList().IndexOf(unity);
            Check(index >= 2 && compile.Arguments[index - 2] == "-x" && compile.Arguments[index - 1] == "c",
                "POSIX C compile must place -x c before the source (clang++ driver)");
        }

        NativeAction cppCompile = ActionGraph.Create(cRequest).Actions.Single(action => action.Kind == "Compile" && action.Module == "CApp");
        Check(!cppCompile.Arguments.Contains("/TC") && !cppCompile.Arguments.Contains("-x"), "C++ compile must not switch language");

        var builder = new NativeBuildEngine();
        async Task<NativeBuildResult> Build()
        {
            var result = await builder.BuildAsync(cRequest);
            if (!result.Succeeded)
            {
                throw new InvalidOperationException("C fixture build failed: " + result.Failure + "\n" +
                    string.Join("\n", result.Actions.Select(action => action.StdOut + action.StdErr)));
            }

            return result;
        }

        var cold = await Build();
        if (toolchain.Platform != NativePlatform.Android)
        {
            var run = await ProcessRunner.RunAsync(new(cold.ModuleOutputs["CApp"], [], root, toolchain.Environment));
            Check(run.ExitCode == 0, "C fixture executable returned " + run.ExitCode);
        }

        Check((await Build()).ExecutedActions == 0, "unchanged C fixture rebuilt");

        // 4. include된 .c가 바뀌면 그 번역 단위를 다시 컴파일한다.
        File.WriteAllText(included, "static int Twice(int value) { return value + value; }\n");
        var changed = await Build();
        Check(changed.Actions.Any(action => action.Module == "CLib" && action.Kind == "Compile" && action.Executed),
            "included .c change did not rebuild the including translation unit");

        // 5. Release: C 번역 단위도 ThinLTO bitcode로 만들어 C++ 실행 파일과 링크한다.
        var release = await builder.BuildAsync(cRequest with
        {
            Configuration = NativeConfiguration.Release,
            OutputDirectory = Path.Combine(fixture, "out-release")
        });
        if (!release.Succeeded)
        {
            throw new InvalidOperationException("C fixture Release build failed: " + release.Failure + "\n" +
                string.Join("\n", release.Actions.Select(action => action.StdOut + action.StdErr)));
        }

        if (toolchain.Platform != NativePlatform.Android)
        {
            var run = await ProcessRunner.RunAsync(new(release.ModuleOutputs["CApp"], [], root, toolchain.Environment));
            Check(run.ExitCode == 0, "C fixture Release executable returned " + run.ExitCode);
        }

        await CheckC23Async(cRequest, builder, fixture, windows);
    }

    // 6. C23(ThirdParty.json cStandard — Docs/Design/Compression.ko.md 3.3절): 고른 모듈의 .c만 C17 뒤에 C23을 받고, C17과 C++23에서 확장
    // 경고가 나는 #embed가 경고 없이 컴파일된다. 넣은 파일은 의존이라 바뀌면 다시 컴파일한다. Release(ThinLTO)에서도 링크된다.
    private static async Task CheckC23Async(NativeBuildRequest cRequest, NativeBuildEngine builder, string fixture, bool windows)
    {
        string directory = Directory.CreateDirectory(Path.Combine(fixture, "c23")).FullName;
        string data = Path.Combine(directory, "data.bin");
        string source = Path.Combine(directory, "data.c");
        string cpp = Path.Combine(directory, "other.cpp");
        string main = Path.Combine(directory, "main.cpp");
        File.WriteAllText(cpp, "#ifndef __cplusplus\n#error C++ only\n#endif\nint RocksOther() { return 0; }\n");
        File.WriteAllBytes(data, [40, 2]);
        File.WriteAllText(source, "alignas(64) const unsigned char RocksEmbedded[2] = {\n#embed \"data.bin\"\n};\n");
        File.WriteAllText(main, "extern \"C\" const unsigned char RocksEmbedded[2];\nint main() { return RocksEmbedded[0] + RocksEmbedded[1]; }\n");
        NativeModuleInput library = new() { Name = "C23Lib", Sources = [source, cpp], ThirdParty = true, CStandard = CLanguageStandard.C23 };
        NativeBuildRequest request = cRequest with
        {
            OutputDirectory = Path.Combine(directory, "out"),
            Modules = [library, new() { Name = "C23App", Kind = NativeModuleKind.Executable, Sources = [main], PublicDependencies = ["C23Lib"] }],
            Targets = ["C23App"]
        };
        string c17 = windows ? "/clang:-std=c17" : "-std=c17";
        string c23 = windows ? "/clang:-std=c23" : "-std=c23";
        List<string> Compile(NativeBuildRequest from, string module, string file) =>
            ActionGraph.Create(from).Actions.Single(action => action.Kind == "Compile" && action.Module == module && action.Arguments.Contains(file)).Arguments.ToList();
        List<string> chosen = Compile(request, "C23Lib", source);
        Check(chosen.IndexOf(c17) >= 0 && chosen.IndexOf(c23) > chosen.IndexOf(c17), "C23 must follow the C17 of the profile: " + string.Join(' ', chosen));
        Check(!Compile(request, "C23Lib", cpp).Contains(c23), "C++ translation units of the same module must not receive the C standard");
        Check(!Compile(cRequest, "CLib", cRequest.Modules[0].Sources[0]).Contains(c23), "a module that does not choose C23 keeps C17");
        try
        {
            InputValidation.Validate(request with { Modules = [library with { ThirdParty = false }, request.Modules[1]] });
            Check(false, "CStandard on a non-third-party module must be rejected");
        }
        catch (ArgumentException error)
        {
            Check(error.Message.Contains("CStandard is only for a third-party module", StringComparison.Ordinal),
                "unexpected message for CStandard on an engine module: " + error.Message);
        }

        NativeBuildResult c17Build = await builder.BuildAsync(request with
        {
            OutputDirectory = Path.Combine(directory, "out-c17"),
            Modules = [library with { CStandard = CLanguageStandard.C17 }, request.Modules[1]]
        });
        Check(!c17Build.Succeeded && c17Build.Actions.Any(action => (action.StdOut + action.StdErr).Contains("-Wc23-extensions", StringComparison.Ordinal)),
            "#embed in C17 must fail with the extension warning");

        async Task Build(NativeBuildRequest from, int expected)
        {
            NativeBuildResult result = await builder.BuildAsync(from);
            Check(result.Succeeded, "C23 fixture build failed: " + result.Failure + "\n" +
                string.Join("\n", result.Actions.Select(action => action.StdOut + action.StdErr)));
            if (from.Toolchain.Platform != NativePlatform.Android)
            {
                var run = await ProcessRunner.RunAsync(new(result.ModuleOutputs["C23App"], [], from.RootDirectory, from.Toolchain.Environment));
                Check(run.ExitCode == expected, $"C23 fixture executable returned {run.ExitCode}, expected {expected}");
            }
        }

        await Build(request, 42);
        File.WriteAllBytes(data, [40, 3]);
        await Build(request, 43);
        await Build(request with { Configuration = NativeConfiguration.Release, OutputDirectory = Path.Combine(directory, "out-release") }, 43);
    }

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
