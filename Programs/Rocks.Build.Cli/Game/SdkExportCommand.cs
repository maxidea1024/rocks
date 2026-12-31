namespace Rocks.Build.Cli;

/// <summary>
/// <c>sdk --configurations &lt;목록&gt; --destination &lt;새 디렉터리&gt;</c>: 구성마다 엔진을 빌드해 설치 SDK 하나로 조립한다(Docs/Design/ProjectFiles.ko.md
/// 10.3절). 목록은 <c>+</c>·쉼표·세미콜론으로 나누고 기본은 Debug·Development·Release다(Asan·Coverage는 적을 때만). MSBuild <c>-p:</c>는 쉼표와
/// 세미콜론을 속성 구분자로 읽으므로 <c>Rocks.proj</c>에서는 <c>-p:SdkConfigurations=Debug+Release</c>로 쓴다. 구성 빌드는 각자의 기본 출력
/// (<c>out/dotnet-&lt;platform&gt;-&lt;target&gt;-&lt;구성&gt;</c>)과 증거를 쓴다. <c>--output</c>은 구성이 하나일 때만 받는다. 하나라도 실패하면 SDK를
/// 만들지 않는다. <c>--register on</c>이면 게시한 뒤 등록한다(기본 off, 10.2절). <c>--variants Game+Editor</c>면 구성마다 Editor 타깃
/// (<c>--editor-target</c>, 기본 RocksStrata)도 빌드해 Editor 변형으로 싣는다(Docs/Design/RocksStrata 30.4절 1, 기본은 Game만). <c>+Server</c>면
/// Server 타깃(<c>--server-target</c>, 기본 EngineServer)을 빌드해 Server 변형으로 싣는다(Docs/Design/BuildTargets 3.7절 BS7b). <c>--header-checks</c>를
/// 비롯한 빌드 옵션은 모든 구성과 변형의 빌드에 그대로 넘긴다.
/// </summary>
internal static class SdkExportCommand
{
    // SDK 변형 목록 옵션이다(Docs/Design/RocksStrata 30.4절 1 — STD122). Game은 늘 싣고 Editor·Server는 고를 때만 싣는다.
    internal const string VariantsOption = "variants";

    // Editor 변형을 만드는 Editor 타깃 이름 옵션이다(기본 RocksStrata).
    internal const string EditorTargetOption = "editor-target";

    // Server 변형을 만드는 Server 타깃 이름 옵션이다(기본 EngineServer).
    internal const string ServerTargetOption = "server-target";

    internal const string DefaultEditorTarget = "RocksStrata";

    internal const string DefaultServerTarget = "EngineServer";

    // Editor 변형을 싣는 구성이다(UE 에디터에도 Shipping 구성이 없다 — Release 구성의 SDK 항목은 Editor가 null이다).
    internal static readonly NativeConfiguration[] EditorConfigurations = [NativeConfiguration.Debug, NativeConfiguration.Development];

    /// <summary>이 명령만 쓰는 옵션이다(공통 파서가 받는 이름 목록에 더한다).</summary>
    internal static readonly string[] Options = ["configurations", VariantsOption, EditorTargetOption, ServerTargetOption];

    // 변형 빌드에 넘기지 않는 sdk 옵션이다(타깃·출력은 따로 정하고 나머지는 SDK 전용이다).
    private static readonly HashSet<string> SdkOnlyOptions = new(["target", "configurations", "register", "destination", "output", VariantsOption,
        EditorTargetOption, ServerTargetOption], StringComparer.Ordinal);

    /// <summary>
    /// 변형 목록(<c>+</c>·쉼표·세미콜론, 이름은 대소문자까지 정확히)을 읽는다. Game은 반드시 있어야 한다(도구·템플릿·
    /// 라이선스와 게임 빌드 모듈 선언을 싣는다). 모르는 이름·중복·Game 없음은 오류다.
    /// </summary>
    internal static IReadOnlySet<SdkVariant> ParseVariants(string list)
    {
        string[] names = list.Split(['+', ',', ';'], StringSplitOptions.TrimEntries);
        var variants = new SortedSet<SdkVariant>();
        if (names.Any(name => !Enum.GetNames<SdkVariant>().Contains(name, StringComparer.Ordinal) || !variants.Add(Enum.Parse<SdkVariant>(name))) ||
            !variants.Contains(SdkVariant.Game))
        {
            throw new ArgumentException($"--{VariantsOption} '{list}': list {SdkVariant.Game} and optionally {SdkVariant.Editor} and " +
                $"{SdkVariant.Server}, each once (for example {SdkVariant.Game}+{SdkVariant.Editor}+{SdkVariant.Server}).");
        }

        return variants;
    }

    // 변형을 만드는 타깃의 빌드 명령줄이다. --output이 있으면 Game 빌드 출력과 겹치지 않게 "-<타깃 소문자>" 형제 디렉터리다(선행 타깃 출력과 같은 규칙).
    internal static string[] VariantBuildArguments(Dictionary<string, string> options, string target, NativeConfiguration configuration) =>
    [
        "build", .. options.Where(pair => !SdkOnlyOptions.Contains(pair.Key)).SelectMany(pair => new[] { "--" + pair.Key, pair.Value }),
        "--target", target, "--configuration", configuration.ToString(),
        .. options.TryGetValue("output", out string? output) ? new[] { "--output", ToolOutput(output, target) } : []
    ];

    /// <summary>SDK가 <c>Tools/</c>에 싣는 네이티브 도구 타깃이다(Sparks 컴파일러 — Docs/Design/ScriptRuntime/33-EI6d.ko.md 32.89절 f3-D3).</summary>
    internal const string SparksToolTarget = "SparksCli";

    // SDK 도구는 저장 경로 시간을 위해 Development로 싣는다(Debug 컴파일러는 느리다 — 32.83절 d-D6).
    internal const NativeConfiguration ToolConfiguration = NativeConfiguration.Development;

    // 주 명령에 --output을 주었을 때 따로 빌드하는 타깃의 형제 출력이다(SeparateTargetOutput과 같은 규칙).
    private static string ToolOutput(string output, string target) => output + "-" + target.ToLowerInvariant();

    /// <summary>SDK 도구 타깃 하나의 Development 빌드 인자다(옵션 넘기기는 변형 빌드와 같다).</summary>
    internal static string[] ToolBuildArguments(Dictionary<string, string> options, string target) => VariantBuildArguments(options, target, ToolConfiguration);

    /// <summary>SDK 도구 타깃 빌드의 출력 폴더다(<c>--output</c>이면 형제 폴더, 아니면 그 타깃의 기본 출력).</summary>
    internal static string ToolBuildOutput(Dictionary<string, string> options, string target) =>
        options.TryGetValue("output", out string? output) ? Path.GetFullPath(ToolOutput(output, target))
            : EnginePlanning.DefaultOutput(PathSpelling.OnDisk(Path.GetFullPath(options.GetValueOrDefault("root", Directory.GetCurrentDirectory()))),
                GameProjectLayout.HostPlatformName, target, ToolConfiguration);

    // 시험 hook: ROCKS_SDK_EXPORT_TEST=1과 함께 이 변수가 구성 이름이면 그 구성을 조립에 더한 바로 뒤 실패한다(앞 구성이 합쳐진 뒤의 실패에서
    // stage가 남지 않고 대상이 생기지 않음을 실제 명령으로 시험한다). 하나만 있으면 경고하고 무시한다.
    private const string TestFailAfterVariable = "ROCKS_SDK_EXPORT_TEST_FAIL_AFTER";

    private const string TestVariable = "ROCKS_SDK_EXPORT_TEST";

    /// <summary>구성 목록을 주지 않았을 때의 구성이다(게임 솔루션의 기본 구성).</summary>
    internal static readonly NativeConfiguration[] DefaultConfigurations = [NativeConfiguration.Debug, NativeConfiguration.Development, NativeConfiguration.Release];

    public static async Task<int> RunAsync(string[] args, Dictionary<string, string> options, CancellationToken cancellationToken)
    {
        if (options.ContainsKey("configuration"))
        {
            throw new ArgumentException("sdk takes --configurations <list> (for example Debug,Development,Release), not --configuration.");
        }

        NativeConfiguration[] configurations = options.TryGetValue("configurations", out string? list) ? Parse(list) : DefaultConfigurations;
        if (configurations.Length > 1 && options.ContainsKey("output"))
        {
            throw new ArgumentException("--output names one build output; it is accepted only with a single SDK configuration.");
        }

        string register = options.GetValueOrDefault("register", "off");
        if (register is not ("on" or "off"))
        {
            throw new ArgumentException("register must be on or off.");
        }

        string? failAfter = Environment.GetEnvironmentVariable(TestFailAfterVariable);
        if (failAfter is not null && Environment.GetEnvironmentVariable(TestVariable) != "1")
        {
            Console.WriteLine($"warning: {TestFailAfterVariable} is ignored without {TestVariable}=1.");
            failAfter = null;
        }

        IReadOnlySet<SdkVariant> variants = ParseVariants(options.GetValueOrDefault(VariantsOption, nameof(SdkVariant.Game)));
        bool editor = variants.Contains(SdkVariant.Editor);
        bool server = variants.Contains(SdkVariant.Server);
        string editorTarget = options.GetValueOrDefault(EditorTargetOption, DefaultEditorTarget);
        string serverTarget = options.GetValueOrDefault(ServerTargetOption, DefaultServerTarget);
        if (!editor && options.ContainsKey(EditorTargetOption))
        {
            throw new ArgumentException($"--{EditorTargetOption} names the Editor variant target; add Editor to --{VariantsOption}.");
        }

        if (!server && options.ContainsKey(ServerTargetOption))
        {
            throw new ArgumentException($"--{ServerTargetOption} names the Server variant target; add Server to --{VariantsOption}.");
        }

        if (editor && !(OperatingSystem.IsWindows() || OperatingSystem.IsMacOS()))
        {
            throw new ArgumentException("The SDK Editor variant is exported on Windows and macOS hosts only.");
        }

        // 서버 플랫폼은 Windows·Linux이고 Linux 빌드는 BS6 뒤다(Docs/Design/BuildTargets 3.7절 — RuleLoader의 플랫폼 표와 같다).
        if (server && !OperatingSystem.IsWindows())
        {
            throw new ArgumentException("The SDK Server variant is exported on Windows hosts only.");
        }

        using var assembly = new SdkAssembly(options["destination"]);
        // Sparks 컴파일러를 구성 빌드 전에 한 번 Development로 빌드해 Tools/에 싣는다(구성과 무관한 한 벌 — 32.89절 f3-D3).
        Console.WriteLine($"SDK tool {SparksToolTarget} ({ToolConfiguration}):");
        int built = await BuildCommand.RunAsync(ToolBuildArguments(options, SparksToolTarget), cancellationToken);
        if (built != 0)
        {
            return built;
        }

        assembly.AddTool(SparksToolTarget, Path.Combine(ToolBuildOutput(options, SparksToolTarget), "bin"));
        foreach (NativeConfiguration configuration in configurations)
        {
            Console.WriteLine($"SDK configuration {configuration}:");
            int code = await BuildCommand.RunAsync([.. Without(args, "configurations", "register", VariantsOption, EditorTargetOption, ServerTargetOption),
                "--configuration", configuration.ToString()], cancellationToken, null, assembly);
            if (code != 0)
            {
                return code;
            }

            // Editor 변형은 같은 구성의 Editor 타깃 보통 빌드다(선행 타깃 ShaderCompileWorker 포함 — Docs/Design/RocksStrata 30.4절 1). 빌드가 끝나면
            // BuildCommand가 조립에 그 변형을 더한다.
            if (editor && EditorConfigurations.Contains(configuration))
            {
                Console.WriteLine($"SDK configuration {configuration} Editor variant ({editorTarget}):");
                code = await BuildCommand.RunAsync(VariantBuildArguments(options, editorTarget, configuration), cancellationToken, null, assembly,
                    sdkVariant: SdkVariant.Editor);
                if (code != 0)
                {
                    return code;
                }
            }

            // Server 변형은 구성마다 있다(전용 서버도 Release로 출시한다 — Docs/Design/BuildTargets 3.7절 BS7b).
            if (server)
            {
                Console.WriteLine($"SDK configuration {configuration} Server variant ({serverTarget}):");
                code = await BuildCommand.RunAsync(VariantBuildArguments(options, serverTarget, configuration), cancellationToken, null, assembly,
                    sdkVariant: SdkVariant.Server);
                if (code != 0)
                {
                    return code;
                }
            }

            if (failAfter == configuration.ToString())
            {
                throw new InvalidOperationException($"Test failure after the {configuration} SDK configuration ({TestFailAfterVariable}).");
            }
        }

        assembly.Publish(options.GetValueOrDefault("root", Directory.GetCurrentDirectory()));
        Console.WriteLine($"Installed SDK: {assembly.Destination} ({string.Join(", ", configurations)}{(editor ? ", Editor variant" : "")}" +
            $"{(server ? ", Server variant" : "")})");
        // 등록은 명시적으로만 한다(기본 off — 시험·CI·임시 SDK가 사용자 등록부에 쌓이지 않게, 10.2절). 게시한 뒤라 등록이 실패해도 SDK는
        // 그대로 두고 다시 등록하는 방법을 알린다.
        if (register == "on")
        {
            try
            {
                Console.WriteLine($"Registered {assembly.Destination} as {SdkRegistries.Default().Register(assembly.Destination)}.");
            }
            catch (Exception error) when (error is IOException or InvalidDataException or UnauthorizedAccessException or System.Security.SecurityException)
            {
                throw new InvalidOperationException($"SDK at {assembly.Destination} was published; registration failed: {error.Message} " +
                    $"Run sdk-register --sdk \"{assembly.Destination}\" after fixing the registry.", error);
            }
        }

        return 0;
    }

    /// <summary>구성 목록을 읽는다(<c>+</c>·쉼표·세미콜론, 이름은 대소문자까지 정확히, 중복·빈 목록 거부). 결과는 구성 순서다.</summary>
    internal static NativeConfiguration[] Parse(string list)
    {
        string[] names = list.Split(['+', ',', ';'], StringSplitOptions.TrimEntries);
        var configurations = new SortedSet<NativeConfiguration>();
        foreach (string name in names)
        {
            if (!Enum.GetNames<NativeConfiguration>().Contains(name, StringComparer.Ordinal) || !configurations.Add(Enum.Parse<NativeConfiguration>(name)))
            {
                throw new ArgumentException($"--configurations '{list}': each entry must be one of {string.Join(", ", Enum.GetNames<NativeConfiguration>())}, " +
                    "listed once.");
            }
        }

        return [.. configurations];
    }

    // 명령줄에서 그 옵션(이름과 값)을 뺀다.
    private static IEnumerable<string> Without(string[] args, params string[] names)
    {
        yield return args[0];
        for (int index = 1; index + 1 < args.Length; index += 2)
        {
            if (!names.Contains(args[index].TrimStart('-'), StringComparer.Ordinal))
            {
                yield return args[index];
                yield return args[index + 1];
            }
        }
    }
}
