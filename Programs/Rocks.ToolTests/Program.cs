using System.Text;
using Rocks.Tooling.Checks;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

internal static class Program
{
    private static async Task<int> Main(string[] args)
    {
        Console.OutputEncoding = new UTF8Encoding(false);
        Console.InputEncoding = new UTF8Encoding(false);
        try
        {
            if (args.Length == 0)
            {
                throw new ArgumentException("Expected self, native, meta, log-release, policy, format or scaffold");
            }

            if (args[0] == "child")
            {
                return await ChildAsync(args[1..]);
            }

            if (args[0] == "scaffold")
            {
                return Scaffold(args[1..]);
            }

            // 옛 소스로 만든 DLL로는 시험하지 않는다.
            if (SourceFreshness.StaleMessage(AppContext.BaseDirectory, "Programs/Rocks.ToolTests") is { } stale)
            {
                Console.Error.WriteLine(stale);
                return 2;
            }

            Options options = Options.Parse(args[1..]);
            string root = options.Root;
            if (!Directory.Exists(root))
            {
                throw new DirectoryNotFoundException(root);
            }

            TestSuite suite = new();
            int parallelism = 1;
            switch (args[0])
            {
                case "self":
                    SelfTests.Register(suite, options);
                    break;
                case "native":
                    NativeTests.Register(suite, options, await NativeEnvironment.CreateAsync(options.Optional("compiler")));
                    break;
                case "objects":
                    // host에서 빌드 오브젝트만 검사한다(native 실행 파일이 필요 없다 — Android 교차 빌드용).
                    NativeTests.RegisterObjectChecks(suite, options, await NativeEnvironment.CreateAsync(options.Optional("compiler")),
                        options.Required("compile-commands"));
                    break;
                case "log-release":
                    // Release LogBench 실행 파일(--native-executable)의 로그 문자열 제외 검사다(LoggingSystem 7절).
                    LogReleaseTests.Register(suite, options);
                    break;
                case "meta":
                    // meta 시험은 저마다 임시 디렉터리에서 MetaCompiler·Clang 프로세스를 띄우므로 서로 독립이다.
                    // 직렬로는 CI 러너에서 단계 제한(10분)을 넘으므로 CPU 수만큼 함께 돌린다.
                    MetaTests.Register(suite, options, await NativeEnvironment.CreateAsync(options.Required("compiler")));
                    parallelism = options.Jobs(Math.Max(1, Environment.ProcessorCount));
                    break;
                case "policy":
                    return PolicyCommand.Run(options);
                case "modular-exports":
                    // 이미 지은 Monolithic 타깃의 object에서, Modular로 지으면 링크되지 않을 export 누락을 찾는다(Docs/Design/BuildTargets
                    // 3.8절 BS8d9). 같은 기계에서 도는 빌드에 CPU를 남기려고 기본은 넷씩 읽는다.
                    return ModularExportCheck.Run(root, options.Required("output"),
                        options.Optional("rules") ?? ReleaseExclusion.DefaultRulesAssembly(root), options.Jobs(Math.Min(4, Environment.ProcessorCount)),
                        Console.Out, Console.Error);
                case "unity-audit":
                    // 유니티 묶음 충돌을 모듈의 Unity 설정과 무관하게 모든 엔진 모듈(외부 라이브러리 제외)에 대해 센다
                    // (Docs/Design/UnityBuildPch.ko.md 9.3절 — 어느 모듈을 정리해 켤 수 있는지 본다). 검사가 아니라 조사라서 종료 코드는 0이다.
                    var audit = PolicyChecks.UnityCollisions(root, options.Optional("rules") ?? ReleaseExclusion.DefaultRulesAssembly(root),
                        module => !module.ThirdParty);
                    foreach (var failure in audit)
                    {
                        Console.WriteLine(failure);
                    }

                    Console.WriteLine($"{audit.Count} unity collision(s)");
                    return 0;
                case "third-party":
                    // 외부 라이브러리 업그레이드: manifest의 files·pragmaDirectives를 원본에서 다시 계산한다.
                    // 기본은 차이만 보고(종료 코드 1), --write면 고친다. 새 지시문은 3.6 규칙으로 검토한다.
                    bool write = options.Write;
                    var refreshed = ThirdPartyManifestRefresh.Run(root, write);
                    foreach (string path in refreshed)
                    {
                        Console.WriteLine((write ? "updated " : "stale ") + path);
                    }

                    return write || refreshed.Count == 0 ? 0 : 1;
                case "unicode-tables":
                    // UCD 원본에서 Core의 Unicode 표(UnicodeTables.OutputPath)를 다시 만든다. 기본은 차이만 보고하고
                    // (종료 코드 1), --write면 고친다.
                    bool writeTables = options.Write;
                    bool tablesChanged = UnicodeTables.Run(root, writeTables);
                    if (tablesChanged)
                    {
                        Console.WriteLine((writeTables ? "updated " : "stale ") + UnicodeTables.OutputPath);
                    }

                    return writeTables || !tablesChanged ? 0 : 1;
                case "unicode-block-table":
                    // UCD 원본에서 Core의 유니코드 블록 표(UnicodeBlockTableGenerator.OutputPath)를 다시 만든다(기본은 차이만 보고,
                    // --write면 고친다).
                    bool blocksChanged = UnicodeBlockTableGenerator.Run(root, options.Write);
                    if (blocksChanged)
                    {
                        Console.WriteLine((options.Write ? "updated " : "stale ") + UnicodeBlockTableGenerator.OutputPath);
                    }

                    return options.Write || !blocksChanged ? 0 : 1;
                case "cldr-tables":
                    // CLDR 원본에서 Localization의 언어 태그 표(CldrTables.OutputPath)·언어 규칙·날짜·통화 표(CldrTables.RulesOutputPath·DatesOutputPath·CurrenciesOutputPath)와
                    // TextCatalog의 언어 이름 표(CldrTables.NamesOutputPath)를 다시 만든다(기본은 차이만 보고, --write면 고친다).
                    bool writeCldr = options.Write;
                    bool cldrChanged = CldrTables.Run(root, writeCldr);
                    if (cldrChanged)
                    {
                        Console.WriteLine((writeCldr ? "updated " : "stale ") + CldrTables.OutputPath + " / " + CldrTables.RulesOutputPath + " / " +
                            CldrTables.RuleExamplesOutputPath + " / " + CldrTables.DatesOutputPath + " / " +
                            CldrTables.CurrenciesOutputPath + " / " + CldrTables.NamesOutputPath);
                    }

                    return writeCldr || !cldrChanged ? 0 : 1;
                case "cldr-collation":
                    // CLDR 정렬 데이터에서 Localization의 언어별 정렬 표(CollationTables.OutputPath)와 시험 자료를 다시 만든다(기본은 차이만 보고,
                    // --write면 고친다).
                    bool collationChanged = CollationTables.Run(root, options.Write);
                    if (collationChanged)
                    {
                        Console.WriteLine((options.Write ? "updated " : "stale ") + CollationTables.OutputPath + " / " + CollationTables.ExamplesOutputPath);
                    }

                    return options.Write || !collationChanged ? 0 : 1;
                case "json5-unicode-tables":
                    // UCD 원본에서 C# JSON5 reader의 General_Category 구간 표(Json5UnicodeTablesGenerator.OutputPath)를 다시 만든다(기본은
                    // 차이만 보고, --write면 고친다).
                    bool writeJson5 = options.Write;
                    bool json5Changed = Json5UnicodeTablesGenerator.Run(root, writeJson5);
                    if (json5Changed)
                    {
                        Console.WriteLine((writeJson5 ? "updated " : "stale ") + Json5UnicodeTablesGenerator.OutputPath);
                    }

                    return writeJson5 || !json5Changed ? 0 : 1;
                case "math-tables":
                    // 결정적 수학 모듈의 8비트 sRGB 표와 정확도 기준값 표를 정확한 정수 계산으로 다시 만든다(기본은
                    // 차이만 보고, --write면 고친다).
                    bool writeMath = options.Write;
                    var mathChanged = MathTables.Run(root, writeMath);
                    foreach (string path in mathChanged)
                    {
                        Console.WriteLine((writeMath ? "updated " : "stale ") + path);
                    }

                    return writeMath || mathChanged.Count == 0 ? 0 : 1;
                case "number-tables":
                    // Core 10진 ↔ 2진 변환의 5의 거듭제곱 표를 BigInteger로 다시 만든다(기본은 차이만 보고, --write면 고친다).
                    bool writeNumbers = options.Write;
                    bool numbersChanged = NumberTables.Run(root, writeNumbers);
                    if (numbersChanged)
                    {
                        Console.WriteLine((writeNumbers ? "updated " : "stale ") + NumberTables.OutputPath);
                    }

                    return writeNumbers || !numbersChanged ? 0 : 1;
                case "ue-ui-parity-tables":
                    // UI의 UE 실행 기준값(Extras/UeUiParityDump/Baselines)으로 시험 헤더(UeUiParityTables.OutputPath)를 다시
                    // 만든다(기본은 차이만 보고, --write면 고친다). 장면이나 덤프 코드가 기준값 뒤에 바뀌었으면 실패한다.
                    bool writeParity = options.Write;
                    bool parityChanged = UeUiParityTables.Run(root, writeParity);
                    if (parityChanged)
                    {
                        Console.WriteLine((writeParity ? "updated " : "stale ") + UeUiParityTables.OutputPath);
                    }

                    return writeParity || !parityChanged ? 0 : 1;
                case "ue-ui-parity-dump":
                    // 설치한 UE 5.8로 UI 기준값을 다시 받는다(Docs/Design/UiToolkit/47-UeParityDump.ko.md 47.4절 — --engine,
                    // --work). 기준값과 시험 헤더를 함께 고친다.
                    return await UeUiParityDump.RunAsync(root, options.Optional("engine"), options.Optional("work"));
                case "format":
                    // C++은 clang-format 21.1.6(--formatter, 없으면 ROCKS_CLANG_FORMAT), C#은 dotnet format(--dotnet, 작업 영역
                    // FormatCheck.CSharpWorkspace)으로 검사한다. 기본은 차이만 보고(종료 코드 2), --write면 고친다.
                    await FormatCheck.CheckAsync(root, options.Optional("formatter") ??
                        Environment.GetEnvironmentVariable("ROCKS_CLANG_FORMAT") ?? "clang-format",
                        options.Optional("dotnet") ?? "dotnet", options.Write);
                    return 0;
                default:
                    throw new ArgumentException("Unknown command: " + args[0]);
            }

            // --filter <a,b,...>: 이름에 쉼표로 나눈 조각 하나라도 들어 있는 시험만 돈다(반복 중 바뀐 부분만 확인할 때). 아무것도 남지
            // 않으면 실패다. --only는 정확한 이름 목록이다(TestSuite.RunAsync).
            if (options.Optional("filter") is string filter)
            {
                string[] parts = filter.Split(',', StringSplitOptions.RemoveEmptyEntries);
                suite.Retain(name => parts.Any(part => name.Contains(part, StringComparison.Ordinal)));
            }

            return await suite.RunAsync(options.Json, options.Seed, parallelism, options.Only);
        }
        catch (Exception error) when (error is not OutOfMemoryException)
        {
            Console.Error.WriteLine(error.Message);
            return 2;
        }
    }

    private static int Scaffold(string[] args)
    {
        if (args.Length == 0)
        {
            throw new ArgumentException("Expected scaffold plan/apply/validate");
        }

        Dictionary<string, string> values = new(StringComparer.Ordinal);
        for (int index = 1; index < args.Length; index += 2)
        {
            if (index + 1 >= args.Length || !args[index].StartsWith("--", StringComparison.Ordinal) ||
                !values.TryAdd(args[index][2..], args[index + 1]))
            {
                throw new ArgumentException("Invalid scaffold option");
            }
        }

        string Get(string key) => values.TryGetValue(key, out string? value) ? value : throw new ArgumentException("Missing --" + key);
        switch (args[0])
        {
            case "plan":
                if (values.Keys.Any(key => key is not ("root" or "name" or "output" or "plan")))
                {
                    throw new ArgumentException("Unknown plan option");
                }

                ScaffoldService.PlanModule(Get("root"), Get("name"), Get("output"), Get("plan"));
                break;
            case "apply":
                if (values.Count != 1)
                {
                    throw new ArgumentException("Expected only --plan");
                }

                ScaffoldService.Apply(Get("plan"));
                break;
            case "validate":
                if (values.Count != 1)
                {
                    throw new ArgumentException("Expected only --plan");
                }

                ScaffoldService.ValidateOutput(Get("plan"));
                break;
            default:
                throw new ArgumentException("Unknown scaffold operation");
        }

        return 0;
    }

    // 도구 자체 실행/timeout/pipe 음성대조 전용 child다. shell과 Python을 사용하지 않는다.
    private static async Task<int> ChildAsync(string[] args)
    {
        int? hard = await ProcessHardTimeoutReviewTests.TryRunChildAsync(args);
        if (hard.HasValue)
        {
            return hard.Value;
        }

        int? reviewed = await ProcessReviewTests.TryRunChildAsync(args);
        if (reviewed.HasValue)
        {
            return reviewed.Value;
        }

        int? limited = await ProcessTimeLimitTests.TryRunChildAsync(args);
        if (limited.HasValue)
        {
            return limited.Value;
        }

        int? faked = await NativeTestRunnerTests.TryRunChildAsync(args);
        if (faked.HasValue)
        {
            return faked.Value;
        }

        if (args.SequenceEqual(new[] { "--hang" }))
        {
            Console.WriteLine("ready");
            await Task.Delay(Timeout.InfiniteTimeSpan);
        }

        if (args.SequenceEqual(new[] { "--echo-input" }))
        {
            Console.Write(await Console.In.ReadToEndAsync());
            return 0;
        }

        if (args.SequenceEqual(new[] { "--large-output" }))
        {
            string text = new('x', 256 * 1024);
            Console.Out.Write("출력🎮" + text);
            Console.Error.Write("오류🎮" + text);
            return 17;
        }

        if (args.Length == 2 && args[0] == "--exit-code")
        {
            return int.Parse(args[1], System.Globalization.CultureInfo.InvariantCulture);
        }

        throw new ArgumentException("Unknown internal child control");
    }
}
