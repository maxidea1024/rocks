using System.Text;
using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>
/// 액션 하나의 선언 입력 key들이다. Listing은 include 디렉터리의 헤더 이름 목록을 담고, Precise는 담지 않는다(include 결과는
/// <see cref="IncludeCheck"/>가 따로 확인한다 — Docs/Design/BuildReuse 10장). Modules는 다른 모듈의 API 매크로와 include 디렉터리도 담지 않는다
/// (<see cref="ModuleCheck"/>가 확인한다 — 11장). 그 판정을 쓰지 않는 액션에서는 null이다.
/// </summary>
internal readonly record struct ActionKeys(string Listing, string? Precise = null, string? Modules = null);

// Inputs는 내용이 key에 들어가는 파일(번역 단위의 소스, archive·link의 object·라이브러리)이고, HeaderDirectories는 헤더 이름 목록이 Listing key에
// 들어가는 디렉터리(include 디렉터리와 소스 디렉터리)다. DependencyRecord는 이 action의 의존 기록 파일이다(compile action — Outputs의
// 하나이고, 컴파일러가 연 헤더의 내용은 key가 아니라 이 기록으로 검증한다). Arguments의 {DEPFILE}은 실행 때 임시 depfile 경로가 된다.
internal sealed record NativeAction(string Id, string Module, string Kind, string Tool,
    IReadOnlyList<string> Arguments, IReadOnlyList<string> Outputs, IReadOnlyList<string> Inputs,
    IReadOnlyList<string> HeaderDirectories, IReadOnlyList<string> DeclaredInputs,
    IReadOnlyList<string> Dependencies, IReadOnlyList<string> Identity, string? Source = null, string? FailureNote = null,
    string? DependencyRecord = null, IReadOnlyList<string>? Members = null, Lazy<string?>? PreRun = null,
    bool StageWorkingDirectory = false, DependencyFileFormat DependencyFormat = DependencyFileFormat.Make,
    string? Definitions = null)
{
    // StageWorkingDirectory면 도구를 action 임시 디렉터리에서 실행하고 {OUTPUTn}·{DEPFILE}을 그 안의 파일 이름(상대 경로)으로 펼친다
    // (Ispc — ISPC는 -h 경로를 생성 헤더 주석에 적으므로 실행마다 다른 임시 경로가 헤더 byte를 바꾼다, Docs/Design/BuildTargets 3.12절
    // BD47). 그때 의존 파일의 상대 경로도 임시 디렉터리 기준이다. DependencyFormat은 의존 파일 문법이다(Make — clang, Lines — ISPC -MMM).
    // PreRun은 실행 직전에 한 번 평가하는 검사다(공유 PCH 사용 검사 — 선행 action의 산출물이 있어야 계산할 수 있다). 오류 문구를 돌려주면
    // 이 action은 도구를 실행하지 않고 실패한다. cache hit인 action은 평가하지 않는다(입력이 통과한 실행과 같다).
    // Definitions는 compile action이 강제 include하는 정의 헤더다(Inputs의 하나 — 공유 PCH를 쓰면 추가 정의 헤더). PCH의 앞부분으로만 들어가면 null이다.
    // Source는 compile action이 컴파일러에 넘기는 파일이다(단독 번역 단위면 그 소스, 묶음이면 묶음 파일). Members는 이 번역 단위를
    // 이루는 원본 소스다(단독이면 null — Source 하나).
    public IReadOnlyList<string> SourceMembers => Members ?? (Source is null ? [] : [Source]);

    // 실행 때 컴파일러가 depfile을 쓸 경로로 바뀌는 인자 자리 표시다(Executor — action 임시 디렉터리 안이라 key에 들지 않는다).
    public const string DepfilePlaceholder = "{DEPFILE}";

    /// <summary>
    /// 선언 입력 key다(Docs/Design/UnityBuildPch.ko.md 4.1절 2단 key의 첫 단). 이전 실행 결과에 의존하지 않는다: 툴체인 key, action 인자,
    /// TU 구성(Identity), 입력 파일 내용, 선언 추가 입력 내용, include·소스 디렉터리의 헤더 이름 목록을 담는다. 헤더 내용은 담지 않는다 —
    /// 컴파일러가 실제로 연 헤더는 의존 기록(<see cref="DependencyRecord"/>)이 검증한다(IncrementalStore.IsCurrent). FailureNote는 표시
    /// 전용이라 넣지 않는다.
    /// </summary>
    public string Key(string toolchain, BuildInputs inputs) => Key(toolchain, inputs, true);

    /// <summary>모든 key다. 새 판정을 쓰는 빌드의 컴파일 액션만 Precise와 Modules가 있다.</summary>
    public ActionKeys Keys(string toolchain, BuildInputs inputs) =>
        new(Key(toolchain, inputs, true), inputs.Includes is not null && IncludeCheck.Applies(this) ? Key(toolchain, inputs, false) : null,
            inputs.Includes?.Modules is ModuleCheck modules && modules.Covers(this) ? modules.Key(this, toolchain, inputs) : null);

    private string Key(string toolchain, BuildInputs inputs, bool listing)
    {
        var tokens = new List<string> { toolchain, Id, Tool };
        foreach (string input in Inputs)
        {
            if (!PathProbe.IsFile(input))
            {
                throw new FileNotFoundException($"Declared build input does not exist: {input}", input);
            }

            tokens.Add(input);
            tokens.Add(inputs.Content(input));
        }

        tokens.Add(listing ? "header-directories" : "include-check 1");
        foreach (string directory in listing ? HeaderDirectories.Distinct(NativeToolchains.PathComparer) : [])
        {
            tokens.Add(directory);
            tokens.Add(inputs.Listing(directory));
        }

        tokens.Add("declared-inputs");
        foreach (string declared in DeclaredInputs.Distinct(NativeToolchains.PathComparer))
        {
            tokens.Add(declared);
            tokens.Add(inputs.Declared(declared));
        }

        tokens.Add("identity");
        tokens.AddRange(Identity);
        tokens.Add("arguments");
        tokens.AddRange(Arguments);
        return Fingerprints.Strings(tokens);
    }

    /// <summary>메모 없이 계산한 선언 입력 key다(action 하나만 보는 시험용 — 빌드는 <see cref="Key(string, BuildInputs)"/>를 쓴다).</summary>
    public string Key(string toolchain, string outputRoot, string root) => Key(toolchain, new BuildInputs(root, outputRoot, null));

    public string[] ResolveArguments(IReadOnlyList<string> outputs, string? depfile = null) =>
        Resolve(Arguments, outputs, depfile);

    internal static string[] Resolve(IReadOnlyList<string> arguments, IReadOnlyList<string> outputs, string? depfile = null)
    {
        return arguments.Select(argument =>
        {
            for (int index = 0; index < outputs.Count; ++index)
            {
                argument = argument.Replace($"{{OUTPUT{index}}}", outputs[index], StringComparison.Ordinal);
            }

            return depfile is null ? argument : argument.Replace(DepfilePlaceholder, depfile, StringComparison.Ordinal);
        }).ToArray();
    }
}

/// <summary>
/// 원본 소스 하나의 논리 compile 명령이다(Docs/Design/UnityBuildPch.ko.md 8.6절). compile_commands.json과 BuildInfo manifest는 물리
/// action이 아니라 이것으로 만든다 — depfile 인자 같은 실행 전용 인자가 없고, 소스 하나에 명령 하나다. Arguments의 {OUTPUT0}은
/// <see cref="Object"/>다. Action은 이 소스를 실제로 컴파일하는 물리 action의 Id다.
/// </summary>
/// ForcedIncludes는 이 명령이 강제 include하는 생성 헤더(정의 헤더)와 PCH 헤더다 — 도구 빌드 ID의 입력이다.
/// PchHeader는 이 명령이 강제 include하는 PCH 헤더다(PCH를 쓰지 않으면 null — IDE IntelliSense의 PCH 경계, Docs/Design/ProjectFiles.ko.md 8.4절).
internal sealed record LogicalCompile(string Module, string Source, string Tool, IReadOnlyList<string> Arguments, string Object, string Action,
    IReadOnlyList<string> ForcedIncludes, string? PchHeader = null);

/// <summary>엔진이 action을 돌리기 전에 쓰는 생성 파일이다(정의 헤더, PCH stub 소스). 내용이 같으면 다시 쓰지 않는다.</summary>
internal sealed record PlannedFile(string Path, string Content)
{
    /// <summary>경로가 서로 다른 files를 나란히 쓴다.</summary>
    public static void Write(IReadOnlyList<PlannedFile> files) =>
        ParallelReads.For(files.Count, index => AtomicFile.WriteIfChanged(files[index].Path, new UTF8Encoding(false).GetBytes(files[index].Content)));
}

// Closures: 계획에 든 모듈마다 도달 집합(자기 자신, 그다음 의존 순서)이다. BuildInfo가 실행 파일의 액션을 고를 때 쓴다.
// LogicalCompiles: 원본 소스마다의 논리 compile 명령이다(계획의 compile action 순서).
// UnityBatches: 이 계획의 묶음 파일이다(엔진이 action을 돌리기 전에 쓴다). UnityDefineExcluded: 첫 #include 앞의 #define 때문에 묶음에서
// 뺀 소스다. ObjectDirectories: 모듈마다 이번 변형의 object 디렉터리다(빌드 뒤 이 계획이 만들지 않은 파일을 지운다).
internal sealed record NativePlan(IReadOnlyList<NativeAction> Actions,
    IReadOnlyDictionary<string, string> ModuleOutputs, IReadOnlyDictionary<string, IReadOnlyList<string>> Closures,
    IReadOnlyList<LogicalCompile> LogicalCompiles, IReadOnlyList<UnityBatch> UnityBatches, IReadOnlyList<string> UnityDefineExcluded,
    IReadOnlyDictionary<string, string> ObjectDirectories, IReadOnlyList<PlannedFile> GeneratedFiles, IReadOnlyList<string> PchDirectories,
    int AdaptiveSeparated, IReadOnlyList<string> Notices)
{
    /// <summary>모듈마다의 계획이다. <see cref="ActionGraph.AddSources"/>가 바뀌지 않은 모듈의 것을 다시 쓴다.</summary>
    public required IReadOnlyDictionary<string, ModulePlan> Modules { get; init; }
}

/// <summary>
/// 모듈 하나의 계획이다. 계획 전체(<see cref="NativePlan"/>)는 이것을 모듈 순서대로 이은 것이다. 모듈의 계획은 요청의 공통 값, 그 모듈의 입력,
/// 의존 모듈의 설정과 출력 경로, 그리고 디스크에 있는 그 모듈의 소스와 보이는 헤더(크기, 첫 #include 앞의 #define, 존재)로 정해진다. 의존 모듈의 소스 목록에는 기대지 않는다(소스가 하나라도 있는지는 본다 —
/// <see cref="LinkTypes.HasCompiledSources"/>).
/// </summary>
internal sealed class ModulePlan
{
    // 공유 PCH를 만드는 action이다. 여러 모듈이 같은 것을 내므로 이을 때 한 번만 싣는다.
    public NativeAction? Pch { get; set; }

    public List<NativeAction> Actions { get; } = [];

    public List<LogicalCompile> LogicalCompiles { get; } = [];

    public List<UnityBatch> UnityBatches { get; } = [];

    public List<string> UnityDefineExcluded { get; } = [];

    public List<PlannedFile> GeneratedFiles { get; } = [];

    public List<string> Notices { get; } = [];

    public string? PchDirectory { get; set; }

    public int AdaptiveSeparated { get; set; }

    public required IReadOnlyList<string> Closure { get; init; }

    public string ObjectDirectory { get; set; } = "";

    // 소비 모듈이 링크하는 파일이다. 코드가 없는 모듈(header-only)은 null이다.
    public string? Output { get; set; }

    // Output을 만드는 action이다.
    public string? TerminalAction { get; set; }

    // Modular 공유 라이브러리의 최종 경로다(rpath).
    public string? SharedLibraryPath { get; set; }
}

internal static class ActionGraph
{
    /// <summary>
    /// Windows 실행 파일의 주 스레드 스택 예약이다(UE <c>WindowsTargetRules.DefaultStackSize</c> 12000000 byte, commit은 링커
    /// 기본 — Docs/Design/CrashHandlingAndLaunch.ko.md 7절 개정 16).
    /// </summary>
    public const string WindowsMainThreadStackArgument = "/STACK:12000000";

    /// <summary>
    /// macOS 실행 파일의 주 스레드 스택 예약이다. Windows의 12000000 byte를 16 KB page로 올림한 12009472다(ld는 page의 배수만 받는다 —
    /// Docs/Design/CrashHandlingAndLaunch.ko.md 7절 개정 17).
    /// </summary>
    public const string MacMainThreadStackArgument = "-Wl,-stack_size,0xB74000";

    /// <summary>요청의 계획을 처음부터 만든다.</summary>
    public static NativePlan Create(NativeBuildRequest request) => Create(request, null);

    /// <summary>
    /// request의 계획 plan에 생성 소스를 더한 요청과 그 계획을 돌려준다(sources는 모듈 이름 → 더할 소스). 더한 모듈만 다시 계획하고 나머지
    /// 모듈의 계획은 plan의 것을 쓴다. 다른 모듈의 계획은 이 모듈의 소스 목록에 기대지 않으므로, 결과는 더한 요청을
    /// <see cref="Create(NativeBuildRequest)"/>로 처음부터 계획한 것과 같다. 소스가 없던 모듈이면 모두 다시 계획한다 — 없던
    /// 라이브러리가 생겨 소비 모듈의 링크가 바뀌고, Modular면 소비 모듈이 보는 API 매크로(<see cref="LinkTypes.ApiDefine"/>)도 바뀐다.
    /// </summary>
    /// <exception cref="ArgumentException">계획에 없는 모듈이다.</exception>
    public static (NativeBuildRequest Request, NativePlan Plan) AddSources(NativeBuildRequest request, NativePlan plan,
        IReadOnlyDictionary<string, string> sources)
    {
        var added = new Dictionary<string, string>(sources, StringComparer.OrdinalIgnoreCase);
        if (added.Keys.FirstOrDefault(name => !plan.Modules.ContainsKey(name)) is string unknown)
        {
            throw new ArgumentException($"Module {unknown} is not in the plan, so a source cannot be added to it.");
        }

        NativeBuildRequest extended = request with
        {
            Modules = request.Modules.Select(module => added.TryGetValue(module.Name, out string? source)
                ? module with { Sources = [.. module.Sources, source] } : module).ToArray()
        };
        bool consumersChange = request.Modules.Any(module => added.ContainsKey(module.Name) &&
            (plan.Modules[module.Name].Output is null || !LinkTypes.HasCompiledSources(module)));
        return (extended, Create(extended, consumersChange ? null : plan.Modules.Where(pair => !added.ContainsKey(pair.Key))
            .ToDictionary(pair => pair.Key, pair => pair.Value, StringComparer.OrdinalIgnoreCase)));
    }

    // reused에 있는 모듈은 다시 계획하지 않고 그 계획을 쓴다.
    private static NativePlan Create(NativeBuildRequest request, Dictionary<string, ModulePlan>? reused)
    {
        if (request.MaxParallelism < 1)
        {
            throw new ArgumentException("MaxParallelism must be positive.");
        }

        string root = DirectoryPath.Full(request.RootDirectory);
        string output = DirectoryPath.Full(request.OutputDirectory, root);
        bool ide = request.PlanMode == NativePlanMode.Ide;
        var workspace = new WorkspacePaths(root, output);
        string[] targetArguments = TargetCompileArguments(request, root).ToArray();
        var modules = new Dictionary<string, NativeModuleInput>(StringComparer.OrdinalIgnoreCase);
        foreach (var module in request.Modules)
        {
            if (module.Name.Length == 0 || module.Name is "." or ".." ||
                module.Name.Any(value => !char.IsAsciiLetterOrDigit(value) && value is not '_' and not '-' and not '.') ||
                !modules.TryAdd(module.Name, module))
            {
                throw new ArgumentException($"Invalid or duplicate module name: {module.Name}");
            }

            if (module.Kind == NativeModuleKind.Executable && module.Sources.Count == 0)
            {
                throw new ArgumentException($"Executable requires a source: {module.Name}");
            }
        }

        var ordered = new List<NativeModuleInput>();
        var marks = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
        void Visit(string name)
        {
            if (!modules.TryGetValue(name, out var module))
            {
                throw new ArgumentException($"Unknown module: {name}");
            }

            if (marks.TryGetValue(name, out int mark))
            {
                if (mark == 1)
                {
                    throw new ArgumentException($"Module dependency cycle at {name}");
                }

                return;
            }

            marks[name] = 1;
            foreach (string dependency in module.AllDependencies)
            {
                if (!modules.ContainsKey(dependency))
                {
                    throw new ArgumentException($"Module {module.Name}, dependencies: unknown module {dependency}.");
                }

                if (modules.TryGetValue(dependency, out var candidate) && candidate.Kind == NativeModuleKind.Executable)
                {
                    throw new ArgumentException("A module cannot depend on an executable.");
                }

                Visit(dependency);
            }

            marks[name] = 2;
            ordered.Add(module);
        }

        IEnumerable<string> targets = request.Targets.Count == 0 ? modules.Keys.Order(StringComparer.Ordinal) : request.Targets;
        foreach (string target in targets)
        {
            Visit(target);
        }

        // 실행 중 적재 모듈(DynamicModules — Docs/Design/ModuleLoader 3.8절)도 빌드한다. 링크 폐포를 다 본 뒤 따로 방문하므로 동적
        // 관계는 순환 검사의 참조 사슬이 아니다. 그 모듈을 링크하는 실행 파일은 그 archive 뒤에 계획해야 하므로 실행 파일을 끝으로 옮긴다
        // (실행 파일은 누구의 의존도 아니다). 동적 모듈이 없으면 순서가 바뀌지 않는다. 실행 파일에 링크하는 켠 플러그인 모듈
        // (PluginModules — Docs/Design/BuildTargets 3.9절 BD36)도 같은 방식으로 빌드하고 실행 파일 앞에 계획한다.
        bool anyDynamic = false;
        for (int index = 0; index < ordered.Count; ++index)
        {
            foreach (string dynamic in ordered[index].PluginModules.Concat(ordered[index].DynamicModules))
            {
                anyDynamic = true;
                Visit(dynamic);
            }
        }

        if (anyDynamic)
        {
            ordered = [.. ordered.Where(module => module.Kind != NativeModuleKind.Executable), .. ordered.Where(module => module.Kind == NativeModuleKind.Executable)];
        }

        string Absolute(string path) => DirectoryPath.Full(path, root);
        var actions = new List<NativeAction>();
        var logicalCompiles = new List<LogicalCompile>();
        var unityBatches = new List<UnityBatch>();
        var unityDefineExcluded = new List<string>();
        var generatedFiles = new List<PlannedFile>();
        var pchDirectories = new List<string>();
        var notices = new List<string>();
        int adaptiveSeparated = 0;
        IReadOnlySet<string>? working = request.Unity && request.WorkingSet is { Count: > 0 } ? request.WorkingSet : null;
        var objectDirectories = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        // object 변형이다(Docs/Design/UnityBuildPch.ko.md 6.4절): 유니티·PCH 모드 조합마다 다른 디렉터리를 써서 일반 빌드와 검증 빌드가
        // 서로의 object를 덮어쓰지 않는다.
        string variant = "u" + (request.Unity ? "1" : "0") + "p" + (request.Pch ? "1" : "0");
        // 규칙 생성 TU·모듈 표 TU가 있는 디렉터리다(BuildInfo TU의 디렉터리는 아래 buildInfo). 이 아래 소스는 묶지 않는다.
        string generatedSources = Path.TrimEndingDirectorySeparator(Path.Combine(output, GeneratedSources.DirectoryName));
        var outputs = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        var terminalActions = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        var closures = new Dictionary<string, IReadOnlyList<string>>(StringComparer.OrdinalIgnoreCase);
        // Modular 공유 라이브러리 모듈의 최종 경로다(rpath — 링크하는 라이브러리 폴더).
        var sharedLibraryPaths = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        bool windows = request.Toolchain.Platform == NativePlatform.Windows;
        // 생성 TU 디렉터리는 header 디렉터리 목록에 넣지 않는다 — 공용 디렉터리의 header 확장자 파일 하나가 모든 실행 파일 TU를
        // 다시 컴파일하게 만들지 않는다(생성 TU의 key는 cpp 내용이다).
        string buildInfo = Path.TrimEndingDirectorySeparator(BuildInfoGenerator.DirectoryOf(output));
        // 진입점 모듈(모듈 표에 드는 C++ 모듈)은 소스에 ROCKS_MODULE_NAME=<이름>을 받는다(Docs/Design/ModuleLoader 3.2절). 진입점 매크로가
        // 이 값과 매크로 인자를 static_assert로 대조한다. 모듈 표 제공 모듈이 없는 빌드(시험 fixture 등)에서는 아무 모듈도 받지 않는다.
        HashSet<string> entryModules = ModuleTables.EntryModules(modules);
        // 모듈 하나를 계획한다. 의존 모듈은 먼저 계획되어 outputs·terminalActions·sharedLibraryPaths에 있다.
        ModulePlan PlanModule(NativeModuleInput module)
        {
            // 컴파일 환경에 보이는 의존 모듈이다(공개 환경 규칙 — ModuleVisibility, Docs/Design/BuildTargets 3.5절). include·정의·
            // AdditionalInputs·공유 PCH 후보가 쓴다.
            var dependencies = ModuleVisibility.Of(module, modules).ToArray();
            // 링크 모듈은 두 목록의 도달 폐포다(실행 파일은 동적 모듈 쪽을 더한다 — LinkClosure). 도달 집합(closures — BuildInfo가 실행
            // 파일의 액션을 고른다)도 링크하는 모듈 전부다.
            // Modular 호스트 모듈(ModuleLoader 3.14절)은 동적 모듈을 링크하지 않는다 — 그 모듈은 로더가 manifest로 싣는다(호스트가 import하면
            // OS가 붙잡아 실행 중 해제할 수 없다).
            // 켠 플러그인 모듈(BD36)도 같은 까닭으로 Modular 호스트는 링크하지 않는다(ModuleLoader 3.15절 — 호스트가 import하면 플러그인을
            // 켜고 끄는 단위가 깨진다). 호스트가 직접 의존하는 플러그인 모듈은 링크 의존 폐포라 남는다.
            bool hostModule = LinkTypes.IsHostModule(module, request.LinkType, entryModules.Contains(module.Name));
            bool withDynamic = module.Kind == NativeModuleKind.Executable && !hostModule;
            NativeModuleInput[] linked = LinkClosure.Of(module.Name, modules, withDynamic, withPlugins: !hostModule)
                .Select(name => modules[name]).ToArray();
            // 빌드 정보 범위(closures)는 Modular 호스트도 Monolithic처럼 켠 플러그인 모듈을 포함한다(링크하지 않아도 그 코드가 바뀌면
            // 빌드 ID가 바뀐다 — ModuleLoader 3.15절).
            var planned = new ModulePlan
            {
                Closure = hostModule
                    ? [module.Name, .. LinkClosure.Of(module.Name, modules, withDynamic)]
                    : [module.Name, .. linked.Select(value => value.Name)]
            };
            // ISPC 원본(Docs/Design/BuildTargets 3.12절)의 생성 헤더 디렉터리는 이 모듈만의 include 디렉터리다(BD48 — 비공개). action 출력
            // 디렉터리라 header 디렉터리(key·InputSnapshot의 이름 목록)에는 넣지 않고, 생성 헤더는 C++ compile의 선언 입력이 된다. 계획 때
            // 만들어 두어 첫 빌드에서도 include 디렉터리가 있다(IDE 계획은 출력에 쓰지 않는다).
            string[] ispcSources = module.IspcSources.Select(Absolute).Order(StringComparer.Ordinal).ToArray();
            string? ispcHeaders = ispcSources.Length == 0 ? null : IspcTools.HeaderDirectory(output, module.Name);
            if (ispcHeaders is not null && !ide)
            {
                Directory.CreateDirectory(ispcHeaders);
            }

            string[] includes = module.PublicIncludeDirectories.Concat(module.PrivateIncludeDirectories)
                .Concat(dependencies.SelectMany(value => value.PublicIncludeDirectories)).Select(Absolute)
                .Concat(ispcHeaders is null ? [] : [ispcHeaders])
                .Distinct(NativeToolchains.PathComparer).ToArray();
            // 모듈 정의: 모듈 public·private 정의와 의존 모듈의 public 정의, 진입점 모듈이면 ROCKS_MODULE_NAME(ModuleDefinitions — 리플렉션 AST
            // 생성도 같은 함수로 같은 정의를 받는다).
            string[] defines = ModuleDefinitions.Of(module, dependencies, entryModules.Contains(module.Name), request.LinkType, request.Toolchain.Platform);

            // 리플렉션 생성 소스는 모듈 소스와 같은 인자로 컴파일해 같은 archive·실행 파일에 넣는다(목록만 따로다 —
            // NativeModuleInput.ReflectionSources).
            string[] reflectionSources = module.ReflectionSources.Select(Absolute).ToArray();
            var reflectionSet = new HashSet<string>(reflectionSources, NativeToolchains.PathComparer);
            string? reflectionNote = module.ReflectionSourceFailureNote.Length == 0 ? null : module.ReflectionSourceFailureNote;
            string[] sources = module.Sources.Select(Absolute).Concat(reflectionSources).Order(StringComparer.Ordinal).ToArray();
            // IDE 계획(Docs/Design/ProjectFiles.ko.md 8.1절)은 손으로 쓴 소스만 본다. 출력 아래 소스(리플렉션 생성 소스, 모듈 표·BuildInfo·
            // 규칙 생성 TU)는 생성 전에는 없고 IDE 파일 목록의 대상도 아니다.
            if (ide)
            {
                sources = sources.Where(source => !Fingerprints.IsUnder(source, output)).ToArray();
            }

            if (sources.Distinct(NativeToolchains.PathComparer).Count() != sources.Length)
            {
                throw new ArgumentException($"Duplicate source in {module.Name}");
            }

            foreach (string source in sources)
            {
                if (!PathProbe.IsFile(source))
                {
                    throw new FileNotFoundException("Source does not exist.", source);
                }
            }

            foreach (string include in ide ? [] : includes.Where(value => !NativeToolchains.PathComparer.Equals(value, ispcHeaders)))
            {
                if (!PathProbe.IsDirectory(include))
                {
                    throw new DirectoryNotFoundException(include);
                }
            }

            // 리플렉션 생성 소스의 디렉터리(<out>/Generated/<M>/Source)도 header 디렉터리가 아니다 — 생성 소스만 있고 include 루트가
            // 아니다(Docs/Design/ReflectionGeneratedSources.ko.md 6.1절). 생성 소스의 key는 cpp 내용과 include 디렉터리다.
            string[] headers = includes.Concat(module.Sources.Select(Absolute).Select(value => Path.GetDirectoryName(value)!))
                .Where(value => !NativeToolchains.PathComparer.Equals(Path.TrimEndingDirectorySeparator(value), buildInfo) &&
                    !NativeToolchains.PathComparer.Equals(value, ispcHeaders))
                .Distinct(NativeToolchains.PathComparer).ToArray();
            string[] extraInputs = module.AdditionalInputs.Concat(dependencies.SelectMany(value => value.AdditionalInputs))
                .Select(Absolute).Distinct(NativeToolchains.PathComparer).ToArray();
            var objectPaths = new List<string>();
            var compileIds = new List<string>();
            string objectDirectory = Path.Combine(output, "obj", module.Name, variant);
            planned.ObjectDirectory = objectDirectory;
            // 모듈 정의(전파된 dependency public define과 모듈 public/private define)는 명령줄이 아니라 생성 정의 헤더로 넘긴다
            // (Docs/Design/UnityBuildPch.ko.md 8.2절). 구성·플랫폼·타깃 매크로는 프로필과 타깃 인자로 명령줄에 남는다 — 타깃의 모든 번역
            // 단위에 같다. 정의가 같은 번역 단위끼리만 PCH를 공유할 수 있다.
            string? definitionsHeader = null;
            string definitionsContent = "";
            if (defines.Length != 0 && sources.Length != 0)
            {
                definitionsHeader = ModuleDefinitions.PathOf(output, module.Name);
                definitionsContent = ModuleDefinitions.Content(defines);
                planned.GeneratedFiles.Add(new(definitionsHeader, definitionsContent));
            }

            // 번역 단위 인자의 공통 부분이다(모듈 인자·프로필·타깃 인자·include). 언어마다 프로필이 다르다. 모듈·언어마다 한 번만 만들고 모든
            // 번역 단위가 같은 문자열을 함께 쓴다 — include가 수백 개라 번역 단위마다 만들면 계획을 여럿 드는 IDE 계획이 수십 GB를 쓴다.
            var commonArguments = new Dictionary<NativeLanguage, IReadOnlyList<string>>();
            IReadOnlyList<string> Common(NativeLanguage language) =>
                commonArguments.TryGetValue(language, out var made) ? made : commonArguments[language] = MakeCommon(language);
            List<string> MakeCommon(NativeLanguage language)
            {
                var arguments = new List<string>();
                arguments.AddRange(module.AdditionalCompileArguments);
                // 계측을 끈 모듈은 sanitizer 인자만 빠진다(프레임 포인터 등 나머지 Asan 프로필은 같다).
                arguments.AddRange(NativeCompileProfile.ModuleArguments(request.Toolchain, request.Configuration, module, language, request.LinkType));
                // Clang thread safety analysis(Docs/Design/Synchronization 13.1절, D20·D32): Rocks 모듈만 켜고 외부 라이브러리에는 걸지
                // 않는다. clang-cl도 같은 철자를 받는다. 경고 인자라 AST가 바뀌지 않으므로 AST 프로필(MetaCompiler 입력)에는 넣지
                // 않는다. 경고는 프로필의 /WX·-Werror로 오류다.
                if (!module.ThirdParty && language is not (NativeLanguage.C or NativeLanguage.ObjectiveC))
                {
                    arguments.Add("-Wthread-safety");
                }

                // RTTI를 켜는 서드파티(NativeModuleInput.RuntimeTypeInformation)는 프로필의 RTTI 끔 뒤에 켬을 둔다(마지막 인자가 이긴다).
                if (module.RuntimeTypeInformation && language == NativeLanguage.Cpp)
                {
                    arguments.Add(request.Toolchain.Platform == NativePlatform.Windows ? "/GR" : "-frtti");
                }

                // 예외를 켜는 서드파티(NativeModuleInput.Exceptions)도 같은 방식이다.
                if (module.Exceptions && language == NativeLanguage.Cpp)
                {
                    arguments.Add(request.Toolchain.Platform == NativePlatform.Windows ? "/EHsc" : "-fexceptions");
                }

                // C23을 쓰는 서드파티(NativeModuleInput.CStandard)도 프로필의 C17 뒤에 둔다.
                if (module.CStandard == CLanguageStandard.C23 && language == NativeLanguage.C)
                {
                    arguments.Add(request.Toolchain.Platform == NativePlatform.Windows ? "/clang:-std=c23" : "-std=c23");
                }

                // ThinLTO는 코드 생성 옵션이라 AST 프로필(NativeCompileProfile)에 넣지 않는다. 모듈이 끄면(LinkTimeOptimization)
                // Release에서도 일반 object로 남는다.
                if (module.LinkTimeOptimization && UsesThinLto(request.Configuration, module.Optimization))
                {
                    arguments.Add("-flto=thin");
                }

                // clang source-based coverage 계측(Docs/Design/AssetSystem 14.1절 — 줄·분기 coverage를 llvm-cov로 잰다)도
                // 코드 생성 옵션이라 AST 프로필에 넣지 않는다(MetaCompiler는 프로필 밖 옵션을 거부한다).
                if (request.Configuration == NativeConfiguration.Coverage)
                {
                    arguments.AddRange(["-fprofile-instr-generate", "-fcoverage-mapping"]);
                }

                // 타깃 단위 인자: 로그 컴파일 하한과 소스 경로 접두 매핑은 모든 모듈·번역 단위에 같다(모듈 인자로 바꾸지 못한다).
                arguments.AddRange(targetArguments);
                foreach (string include in includes)
                {
                    arguments.Add((windows ? "/I" : "-I") + include);
                }

                return arguments;
            }

            // 강제 include 인자다(clang-cl /FI<파일>, clang++ -include <파일>).
            string[] Forced(string? file) => file is null ? [] : windows ? ["/FI" + file] : ["-include", file];
            // macOS·Android의 compiler는 clang++ driver라서 C 소스에는 언어를 명시한다(없으면 C++로 처리하며 -Werror에서 경고가 오류가
            // 된다).
            // Objective-C++(.mm)는 Apple 대상만 받는다(입력 검증) — UE AppleToolChain과 같이 -x objective-c++로 언어를 명시한다.
            string[] TranslationUnit(string file, NativeLanguage language) =>
                windows ? ["/c", language == NativeLanguage.C ? "/TC" : "/TP", file, "/Fo{OUTPUT0}"]
                : language == NativeLanguage.C ? ["-c", "-x", "c", file, "-o", "{OUTPUT0}"]
                : language == NativeLanguage.ObjectiveCpp ? ["-c", "-x", "objective-c++", file, "-o", "{OUTPUT0}"]
                : language == NativeLanguage.ObjectiveC ? ["-c", "-x", "objective-c", file, "-o", "{OUTPUT0}"]
                : ["-c", file, "-o", "{OUTPUT0}"];
            // 물리 action은 depfile을 쓰게 한다(의존 기록의 원천 — Docs/Design/UnityBuildPch.ko.md 4.1절). 논리 명령(compile DB·
            // BuildInfo)에는 넣지 않는다. clang-cl은 -MD·-MF를 /clang:로만 받는다(실측).
            string[] depfile = windows ? ["/clang:-MD", "/clang:-MF" + NativeAction.DepfilePlaceholder]
                : ["-MD", "-MF", NativeAction.DepfilePlaceholder];
            // 물리 action은 소스를 루트 기준 상대 경로로 넘긴다(도구는 루트에서 돈다). clang은 받은 철자 그대로를 익명 namespace 이름의
            // 해시와 디버그 정보에 쓰므로, 절대 경로면 작업 사본마다 object가 다르다(Docs/Design/BuildReuse 3.4.1절).
            string[] PhysicalUnit(string file, NativeLanguage language, string objectPath) => windows
                ? ["-Xclang", "-object-file-name=" + Path.GetFileName(objectPath), .. TranslationUnit(workspace.Relative(file), language)]
                : TranslationUnit(file, language);
            // 이름은 작업 사본과 무관한 경로로 정한다. action Id도 이 이름에서 나온다.
            string ObjectOf(string file) => Path.Combine(objectDirectory, Fingerprints.Strings([workspace.Key(file)])[..20] + (windows ? ".obj" : ".o"));

            // 묶음 구성(6절). 손으로 쓴 C++ 소스와 리플렉션 생성 소스는 따로 묶는다(생성 소스는 파일 지역 이름 없이 나오므로 모듈의
            // 충돌 정리와 무관하게 묶을 수 있다 — GSD9). 묶지 않는 소스는 모두 단독 번역 단위다.
            var excluded = new HashSet<string>(module.UnityExclude.Select(Absolute), NativeToolchains.PathComparer);
            var candidates = new List<string>();
            var reflectionCandidates = new List<string>();
            var singles = new List<string>();
            // PCH를 쓰지 않는 번역 단위다: 첫 #include 앞에서 #define하는 파일(설정이 PCH에 든 헤더에 닿지 않는다), 생성 TU.
            var withoutPch = new HashSet<string>(NativeToolchains.PathComparer);
            bool unity = UnityBuild.Enabled(request, module);
            bool pchWanted = WantsPch(request, module);
            foreach (string source in sources)
            {
                bool generatedUnit = Fingerprints.IsUnder(source, buildInfo) || Fingerprints.IsUnder(source, generatedSources);
                if (generatedUnit)
                {
                    withoutPch.Add(source);
                }

                if (reflectionSet.Contains(source))
                {
                    (request.Unity && module.ReflectionUnity ? reflectionCandidates : singles).Add(source);
                }
                else if (LanguageOf(source) != NativeLanguage.Cpp || generatedUnit || (!unity && !pchWanted))
                {
                    singles.Add(source);
                }
                else if (request.Snapshot?.DefinesBeforeFirstInclude(source) ??
                    UnityBuild.DefinesBeforeFirstInclude(File.ReadAllText(source)))
                {
                    if (unity)
                    {
                        planned.UnityDefineExcluded.Add(source);
                    }

                    withoutPch.Add(source);
                    singles.Add(source);
                }
                else if (!unity || excluded.Contains(source))
                {
                    singles.Add(source);
                }
                else
                {
                    candidates.Add(source);
                }
            }

            // 작업 파일 분리(7.2절): 자신이 작업 파일인 소스와, 짝 헤더(첫 include)가 작업 파일이고 그 헤더 이름이 모듈 안에서 유일한
            // 소스를 묶음에서 뺀다. 경계는 분리 전 전체 목록으로 정하므로 그 파일이 속한 묶음 하나만 바뀐다.
            HashSet<string>? separated = null;
            if (working is not null && candidates.Count != 0)
            {
                separated = AdaptiveUnity.Separated(candidates, working, module.PublicIncludeDirectories.Concat(module.PrivateIncludeDirectories).Select(Absolute)
                    .Concat(sources.Select(value => Path.GetDirectoryName(value)!)), output, root);
                planned.AdaptiveSeparated = separated.Count;
            }

            var batches = new List<UnityBatch>();
            foreach (List<string> group in new[] { candidates, reflectionCandidates })
            {
                if (group.Count == 0)
                {
                    continue;
                }

                // 유니티 묶음은 소스 묶음 경계를 넘지 않는다(Docs/Design/BuildTargets 3.5절 BS1b — 묶음 TU의 의존 기록을 소스 묶음 하나로 판정한다).
                // 묶음 파일 이름은 첫 구성원으로 정하므로 나눈 부분끼리 겹치지 않는다.
                IEnumerable<List<string>> parts = module.SourceGroups.Count == 0 ? [group]
                    : group.GroupBy(source => SourceGroups.Of(module, source, root)?.Directory ?? "").Select(part => part.ToList());
                foreach (List<string> part in parts)
                {
                    UnityGroupPlan grouped = UnityBuild.Plan(module.Name, part, root, output, module.UnityAnchorFiles, module.UnityBatchBytes,
                        source => request.Snapshot?.Length(source) ?? new FileInfo(source).Length, ReferenceEquals(group, candidates) ? separated : null);
                    batches.AddRange(grouped.Batches);
                    singles.AddRange(grouped.Singles);
                }
            }

            planned.UnityBatches.AddRange(batches);
            // 번역 단위: 컴파일러에 넘기는 파일, 구성원, 묶음 TU 전용 include 루트. object 순서가 구성과 무관하게 정해지도록 첫 구성원
            // 경로 순으로 둔다.
            var units = singles.Select(source => (File: source, Members: new[] { source }, Roots: Array.Empty<string>()))
                .Concat(batches.Select(batch => (batch.File, Members: batch.Members.ToArray(), Roots: batch.IncludeRoots.ToArray())))
                .OrderBy(unit => unit.Members[0], StringComparer.Ordinal).ToArray();
            // PCH를 쓸 수 있는 번역 단위다(C++, 6.1의 제외 파일 없음). 논리 명령은 이것만으로 정한다 — 유니티·작업 파일 분리와 무관하다
            // (Docs/Design/UnityBuildPch.ko.md 8.6절). 물리 action은 분리된 번역 단위에 AdaptivePch를 더 적용한다(7.2절).
            bool PchEligible((string File, string[] Members, string[] Roots) unit) =>
                LanguageOf(unit.File) == NativeLanguage.Cpp && !unit.Members.Any(withoutPch.Contains);
            bool UsesPch((string File, string[] Members, string[] Roots) unit) =>
                PchEligible(unit) && (module.AdaptivePch || separated is null || !unit.Members.Any(separated.Contains));

            // PCH(8절): 모듈 PCH가 있으면 그것을, 없으면 쓸 수 있는 공유 PCH를 쓴다. 소스는 PCH 헤더를 include하지 않는다 — 빌드가 강제
            // include한다. 강제 include 순서는 [PCH 앞부분: 정의 헤더] → [PCH 헤더] → [소비 모듈 추가 정의 헤더]이고 PCH 앞부분은
            // 생성과 사용에서 같은 파일이다(clang-cl /Yu는 through header 앞의 /FI를 검증 없이 건너뛴다).
            PchPlan? pch = null;
            // 모듈 PCH 하한은 번역 단위가 아니라 손으로 쓴 원본 소스로 센다(8.1절). 번역 단위로 세면 유니티 설정에 따라, 리플렉션 생성
            // 소스까지 세면 생성 소스가 없는 IDE 계획(Docs/Design/ProjectFiles.ko.md 8.1절)과 PCH 유무가 갈라진다.
            int pchUsers = units.Where(PchEligible).Sum(unit => unit.Members.Count(member => !reflectionSet.Contains(member)));
            if (pchWanted && pchUsers != 0)
            {
                pch = PchBuild.Plan(request, module, dependencies, includes, defines, Common(NativeLanguage.Cpp), definitionsHeader, definitionsContent,
                    pchUsers, depfile, headers, extraInputs, Absolute, output, planned.Notices, name => ModuleVisibility.PublicClosure(name, modules),
                    name => modules[name]);
            }

            if (pch is not null)
            {
                planned.GeneratedFiles.AddRange(pch.Files);
                planned.PchDirectory = pch.Directory;
                planned.Pch = pch.Action;
            }

            // ISPC action(BD47): 원본마다 object·생성 헤더·의존 기록을 낸다. 인자는 고정이다(IspcTools.Arguments — 아키텍처당 타깃 하나,
            // FMA·fast-math 끔). ISPC는 stage 디렉터리에서 돌아 생성 헤더 주석에 상대 이름만 적는다(NativeAction.StageWorkingDirectory). -I는
            // 이 모듈 ISPC 원본의 디렉터리만이고, include한 .isph는 -MMM 의존 기록이 검증한다(BD49). C++ compile은 모든 Ispc action 뒤에
            // 돌고 생성 헤더를 선언 입력으로 받는다(BD48).
            var ispcActions = new List<string>();
            var ispcHeaderFiles = new List<string>();
            if (ispcSources.Length != 0 && !ide)
            {
                IspcTool tool = request.Ispc ?? throw new ArgumentException($"Module {module.Name} has ISPC sources, but the request has no ISPC " +
                    "compiler (NativeBuildRequest.Ispc — the build engine finds it with IspcTools.DiscoverAsync).");
                // 경고는 서드파티 원본이면 끄고(--woff) 엔진 원본이면 오류로 다룬다(--werror — C++ 경고 정책과 같다). 출력 byte와 무관한 진단
                // 인자라 ISPC 신원(IspcTools.Identity)에는 넣지 않는다.
                IReadOnlyList<string> ispcArguments = [.. IspcTools.Arguments(request.Toolchain.Platform, request.Toolchain.Architecture, module.Ispc),
                    module.ThirdParty ? "--woff" : "--werror"];
                string[] ispcIncludes = ispcSources.Select(value => Path.GetDirectoryName(value)!).Distinct(NativeToolchains.PathComparer).ToArray();
                // Windows ISPC는 비 ASCII 경로를 열지 못하므로 실행 때 넘기는 철자(stage 기준 상대 경로 — Executor)가 ASCII여야 한다. 실행 때
                // 알 수 없는 ISPC 오류 대신 계획 때 알린다.
                if (windows)
                {
                    foreach (string path in ispcSources.Concat(ispcIncludes))
                    {
                        string spelled = IspcTools.StageRelative(output, path);
                        if (!System.Text.Ascii.IsValid(spelled))
                        {
                            throw new ArgumentException($"Module {module.Name}: ISPC on Windows cannot open the non-ASCII path '{spelled}' (relative to " +
                                "the build output). Keep ISPC sources and the output directory under one folder whose path below the common " +
                                "ancestor is ASCII (Docs/Design/BuildTargets section 3.12).");
                        }
                    }
                }

                foreach (string source in ispcSources)
                {
                    string objectPath = ObjectOf(source);
                    string header = Path.Combine(ispcHeaders!, IspcTools.HeaderName(source));
                    string recordPath = objectPath + DependencyRecord.Extension;
                    string id = module.Name + ":ispc:" + variant + ":" + Path.GetFileNameWithoutExtension(objectPath);
                    planned.Actions.Add(new(id, module.Name, "Ispc", tool.Path,
                        [.. ispcArguments, .. ispcIncludes.SelectMany(directory => new[] { "-I", directory }), source,
                            "-o", "{OUTPUT0}", "-h", "{OUTPUT1}", "-MMM", NativeAction.DepfilePlaceholder],
                        [objectPath, header, recordPath], [source], ispcIncludes, [], [], ["ispc", tool.Version, tool.Digest], source,
                        DependencyRecord: recordPath, StageWorkingDirectory: true, DependencyFormat: DependencyFileFormat.Lines));
                    objectPaths.Add(objectPath);
                    compileIds.Add(id);
                    ispcActions.Add(id);
                    ispcHeaderFiles.Add(header);
                }
            }

            foreach (var unit in units)
            {
                bool batch = unit.Members.Length != 1 || !NativeToolchains.PathComparer.Equals(unit.File, unit.Members[0]);
                NativeLanguage language = LanguageOf(unit.File);
                IReadOnlyList<string> arguments = Common(language);
                string objectPath = ObjectOf(unit.File);
                // Id에 변형을 넣는다: 증분 기록은 Id로 찾으므로, 넣지 않으면 일반 빌드와 검증 빌드를 번갈아 돌릴 때 서로의 기록을 덮어써
                // 매번 전부 다시 컴파일한다.
                string id = module.Name + ":compile:" + variant + ":" + Path.GetFileNameWithoutExtension(objectPath);
                string recordPath = objectPath + DependencyRecord.Extension;
                // 묶음 TU에만 구성원 철자(루트 기준 경로)를 푸는 include 루트를 맨 뒤에 붙인다(6.3절). 구성원 안의 include는 기존
                // 목록에서 먼저 풀리고, 맨 뒤 루트는 다른 곳에서 못 찾는 철자에만 걸린다.
                string[] roots = unit.Roots.Select(directory => (windows ? "/I" : "-I") + directory).ToArray();
                bool usesPch = pch is not null && UsesPch(unit);
                // 물리 인자: PCH를 쓰면 PCH 바이너리를, 아니면 정의 헤더를 강제 include한다. 논리 인자: PCH 바이너리 대신 PCH 앞부분·PCH
                // 헤더·추가 정의 헤더를 같은 순서로 강제 include한다(8.6절 — clangd와 정책 감사가 실제 컴파일과 같은 매크로·include를 본다).
                string[] forced = usesPch ? pch!.UseArguments : Forced(definitionsHeader);
                bool logicalPch = pch is not null && PchEligible(unit);
                string[] logicalForced = logicalPch ? pch!.LogicalArguments : Forced(definitionsHeader);
                string[] forcedFiles = logicalPch ? pch!.LogicalFiles : definitionsHeader is null ? [] : [definitionsHeader];
                string[] unitInputs = [.. batch ? [unit.File, .. unit.Members] : new[] { unit.File },
                    .. usesPch ? pch!.ConsumerInputs : definitionsHeader is null ? [] : [definitionsHeader]];
                // identity는 이 번역 단위의 구성(단독 TU면 소스 하나, 묶음이면 구성원 목록)이다. 모듈의 전체 소스 목록은 넣지 않는다 —
                // 소스 하나를 더하거나 지워도 다른 번역 단위는 다시 컴파일하지 않는다(4.2절. 소스 옆 header가 생기거나 사라지는 변화는
                // 소스 디렉터리의 헤더 이름 목록이 잡는다).
                string? note = unit.Members.Any(reflectionSet.Contains) ? reflectionNote : null;
                // --timing: clang -ftime-trace 결과를 출력으로 받아 빌드 끝에 집계한다(12절).
                string[] timing = request.Timing ? [(windows ? "/clang:" : "") + "-ftime-trace={OUTPUT2}"] : [];
                planned.Actions.Add(new(id, module.Name, "Compile", request.Toolchain.CompilerPath,
                    [.. arguments, .. roots, .. forced, .. timing, .. depfile, .. PhysicalUnit(unit.File, language, objectPath)],
                    request.Timing ? [objectPath, recordPath, objectPath + TimingReport.TraceExtension] : [objectPath, recordPath],
                    unitInputs, headers, [.. extraInputs, .. ispcHeaderFiles], [.. usesPch ? new[] { pch!.Action.Id } : [], .. ispcActions],
                    [request.ContextFingerprint, request.Configuration.ToString(), module.Optimization.ToString(), .. unit.Members], unit.File,
                    FailureNote: note, DependencyRecord: recordPath, Members: batch ? unit.Members : null, PreRun: usesPch ? pch!.Check : null,
                    Definitions: usesPch ? pch!.Extra : definitionsHeader));
                foreach (string member in unit.Members)
                {
                    // 논리 명령은 묶음과 무관하게 원본 소스 하나의 단독 컴파일이다(8.6절). 출력은 그 소스가 단독 TU일 때의 object 경로다.
                    planned.LogicalCompiles.Add(new(module.Name, member, request.Toolchain.CompilerPath,
                        new SharedArguments(batch ? Common(LanguageOf(member)) : arguments, [.. logicalForced, .. TranslationUnit(member, LanguageOf(member))]),
                        batch ? ObjectOf(member) : objectPath, id, forcedFiles, logicalPch ? pch!.Action.Source : null));
                }

                objectPaths.Add(objectPath);
                compileIds.Add(id);
            }

            // Base/MetaSchema 같은 header-only 모듈은 설정만 전파하고 가짜 빈 archive를 만들지 않는다. 리플렉션 생성 소스만 있는
            // 모듈은 그 object로 archive를 만든다.
            if (sources.Length == 0 && objectPaths.Count == 0)
            {
                return planned;
            }

            // Modular(Docs/Design/BuildTargets 3.8절 BS8a): 서드파티가 아닌 라이브러리 모듈은 공유 라이브러리가 된다. 서드파티는
            // 정적 라이브러리로 남아 소비 모듈에 들어간다. 공유 라이브러리는 실행 파일과 같은 bin 폴더에 두고, 플러그인 모듈은 플러그인
            // binaries 폴더에 둔다(LinkTypes.SharedLibraryDirectory — ModuleLoader 3.15절). Windows import 라이브러리는 lib 폴더다. 모듈 표 제공 모듈에 닿는 Modular 실행 파일의 모듈은 호스트 모듈이다 — 공유 라이브러리로 링크하고, 실행 파일은
            // 생성 진입 TU와 Launch만 링크한다(Docs/Design/ModuleLoader 3.14절 ML4b).
            bool entryModule = entryModules.Contains(module.Name);
            bool host = LinkTypes.IsHostModule(module, request.LinkType, entryModule);
            bool sharedLibrary = LinkTypes.CompilesAsSharedLibrary(module, request.LinkType, entryModule);
            bool archive = module.Kind == NativeModuleKind.StaticLibrary && !sharedLibrary;
            bool mac = request.Toolchain.Platform == NativePlatform.MacOS;
            string sharedStem = sharedLibrary
                ? LinkTypes.SharedLibraryStem(request.TargetName ?? request.Targets[0], module.Name, request.Toolchain.Platform, request.Configuration)
                : "";
            string sharedFile = sharedStem + LinkTypes.SharedLibraryExtension(request.Toolchain.Platform);
            // Android APK 실행 파일은 NativeActivity가 싣는 공유 라이브러리다(Docs/Design/AndroidPlatform.ko.md 3절).
            string executablePath = module.AndroidPackage is not null
                ? Path.Combine(output, "bin", AndroidPackage.LibraryFileName(module.Name))
                : Path.Combine(output, "bin", (module.ExecutableName ?? module.Name) + (windows ? ".exe" : ""));
            string finalPath = archive ? Path.Combine(output, "lib", module.Name + (windows ? ".lib" : ".a"))
                : sharedLibrary ? Path.Combine(LinkTypes.SharedLibraryDirectory(output, module, request.Toolchain.Platform), sharedFile)
                : executablePath;
            string? importLibrary = sharedLibrary && windows ? Path.Combine(output, "lib", sharedStem + ".lib") : null;
            if (ide)
            {
                // IDE 계획은 archive·link를 세우지 않고 출력 경로만 적는다(prebuilt·ASan 런타임 존재 확인도 하지 않는다).
                planned.Output = host ? executablePath : importLibrary ?? finalPath;
                return planned;
            }

            if (sharedLibrary)
            {
                planned.SharedLibraryPath = finalPath;
            }

            PlanFinal(module.Name + (archive ? ":archive" : ":link"), archive, sharedLibrary, finalPath, importLibrary, objectPaths, compileIds,
                linked.Reverse().ToArray(), new[] { module }.Concat(linked.Reverse()).ToArray(), sharedLibrary && entryModule ? module.Name : null);
            // 소비 모듈이 링크하는 파일이다(Windows 공유 라이브러리는 import 라이브러리).
            planned.Output = importLibrary ?? finalPath;
            planned.TerminalAction = module.Name + (archive ? ":archive" : ":link");
            if (host)
            {
                // 진입 TU를 그 모듈의 compile 인자로 컴파일하고(include·정의 헤더 없이 — 헤더를 쓰지 않는다) object와 Launch 공유
                // 라이브러리만 실행 파일로 링크한다. 실행 파일 링크 인자(subsystem·PDB·sanitizer·coverage 런타임)는 같다. 그래서 실행 파일이
                // import하는 것은 Launch와 그 링크 폐포(부트 모듈)뿐이다.
                NativeModuleInput launch = linked.SingleOrDefault(value => value.ProvidesLaunch)
                    ?? throw new InvalidOperationException($"Internal error: Modular host module {module.Name} does not reach Launch.");
                string launcherSource = Path.Combine(generatedSources, module.Name + ModuleTables.LauncherSuffix);
                planned.GeneratedFiles.Add(new(launcherSource, ModuleTables.LauncherSource(module.Name,
                    ModuleManifests.FileName(request.TargetName ?? request.Targets[0], request.Toolchain.Platform, request.Configuration),
                    request.Toolchain.Platform, module.WindowsSubsystem)));
                string launcherObject = Path.Combine(objectDirectory, "Launcher" + (windows ? ".obj" : ".o"));
                string launcherId = module.Name + ":compile:" + variant + ":Launcher";
                string launcherRecord = launcherObject + DependencyRecord.Extension;
                planned.Actions.Add(new(launcherId, module.Name, "Compile", request.Toolchain.CompilerPath,
                    [.. Common(NativeLanguage.Cpp), .. depfile, .. TranslationUnit(launcherSource, NativeLanguage.Cpp)],
                    [launcherObject, launcherRecord], [launcherSource], [], extraInputs, [],
                    [request.ContextFingerprint, request.Configuration.ToString(), module.Optimization.ToString(), launcherSource], launcherSource,
                    DependencyRecord: launcherRecord));
                string launcherLink = module.Name + ":launcher";
                PlanFinal(launcherLink, false, false, executablePath, null, [launcherObject], [launcherId], [launch], [], null);
                // 실행 파일 경로다(시험 실행·BuildInfo가 찾는다). 호스트 공유 라이브러리는 manifest가 싣는다.
                planned.Output = executablePath;
                planned.TerminalAction = launcherLink;
            }

            return planned;

            // archive·공유 라이브러리·실행 파일 링크 action을 하나 더한다. objects·objectIds는 링크할 object와 그 compile action,
            // linkModules는 링크 입력 모듈(의존하는 쪽 먼저), settingModules는 prebuilt·시스템 라이브러리·framework·추가 링크 인자를 모을
            // 모듈, anchor는 강제 참조할 진입점 모듈 이름(공유 라이브러리 진입점 모듈만)이다.
            void PlanFinal(string terminalId, bool archive, bool sharedLibrary, string finalPath, string? importLibrary,
                IReadOnlyList<string> objects, IReadOnlyList<string> objectIds, IReadOnlyList<NativeModuleInput> linkModules,
                IReadOnlyList<NativeModuleInput> settingModules, string? anchor)
            {
                var finalArguments = new List<string>();
                var finalOutputs = new List<string> { finalPath };
                var finalInputs = new List<string>(objects);
                var predecessors = new List<string>(objectIds);
                string tool;
                if (archive)
                {
                    tool = request.Toolchain.ArchiverPath;
                    finalArguments.AddRange(windows ? ["/nologo", "/out:{OUTPUT0}"] : ["rcs", "{OUTPUT0}"]);
                    finalArguments.AddRange(objects);
                }
                else
                {
                    tool = request.Toolchain.CompilerPath;
                    finalArguments.AddRange(request.Toolchain.LinkArguments);
                    finalArguments.AddRange(LinkDriverFlags(request));
                    finalArguments.AddRange(objects);
                    // 정적 라이브러리는 의존하는 쪽을 먼저 둔다. diamond에서도 각 archive는 한 번만 쓴다.
                    foreach (var dependency in linkModules)
                    {
                        if (outputs.TryGetValue(dependency.Name, out string? library))
                        {
                            finalArguments.Add(library);
                            finalInputs.Add(library);
                            predecessors.Add(terminalActions[dependency.Name]);
                        }
                        else if (dependency.Sources.Count != 0 || dependency.GeneratedSources.Count != 0 || dependency.ReflectionSources.Count != 0 ||
                            dependency.IspcSources.Count != 0)
                        {
                            // 코드가 있는 모듈은 이 실행 파일보다 먼저 계획되어 archive가 있어야 한다(계획 순서가 깨지면 조용히 빠진 링크가 된다).
                            throw new InvalidOperationException($"Internal error: module {dependency.Name} linked by {module.Name} has no planned archive.");
                        }
                    }

                    foreach (string library in settingModules
                        .SelectMany(value => value.PrebuiltLibraries).Select(Absolute).Distinct(NativeToolchains.PathComparer))
                    {
                        if (!PathProbe.IsFile(library))
                        {
                            throw new FileNotFoundException("Prebuilt library does not exist.", library);
                        }

                        finalArguments.Add(library);
                        finalInputs.Add(library);
                    }

                    finalArguments.AddRange(settingModules
                        .SelectMany(value => value.AdditionalLinkArguments));
                    // Mach-O 링커는 명령줄의 공유 라이브러리를 기호를 쓰지 않아도 모두 import로 적는다. Modular는 링크 폐포를 모두 넘기므로, 쓰지
                    // 않는 엔진 모듈은 뺀다(Windows import 라이브러리와 같다). 규칙이 선언한 시스템 라이브러리·framework는 적재 자체가 뜻일 수 있어
                    // (Objective-C 클래스 등록 등) 쓰지 않아도 남긴다.
                    bool keepsUnused = mac && request.LinkType == NativeLinkType.Modular;
                    if (keepsUnused)
                    {
                        finalArguments.Add("-Wl,-dead_strip_dylibs");
                    }

                    // 시스템 라이브러리·framework는 이 모듈과 모든 의존 모듈의 선언을 모아 한 번씩 넣는다.
                    finalArguments.AddRange(settingModules
                        .SelectMany(value => value.SystemLibraries).Distinct(StringComparer.Ordinal)
                        .Select(name => windows ? name + ".lib" : keepsUnused ? "-Wl,-needed-l" + name : "-l" + name));
                    foreach (string framework in settingModules
                        .SelectMany(value => value.Frameworks).Distinct(StringComparer.Ordinal))
                    {
                        finalArguments.AddRange(keepsUnused ? ["-Wl,-needed_framework," + framework] : ["-framework", framework]);
                    }

                    if (windows)
                    {
                        string? asanThunk = null;
                        if (request.Configuration == NativeConfiguration.Asan)
                        {
                            if (request.Toolchain.RuntimeFiles.Count != 1)
                            {
                                throw new ArgumentException($"Module {module.Name}: Windows ASan requires exactly one x64 runtime DLL.");
                            }

                            string directory = Path.GetDirectoryName(request.Toolchain.RuntimeFiles[0])!;
                            string asanLibrary = Path.ChangeExtension(request.Toolchain.RuntimeFiles[0], ".lib");
                            asanThunk = Directory.EnumerateFiles(directory, "clang_rt.asan_dynamic_runtime_thunk*.lib").SingleOrDefault();
                            if (!PathProbe.IsFile(asanLibrary) || asanThunk == null)
                            {
                                throw new FileNotFoundException($"Module {module.Name}: matching ASan import/thunk libraries are missing in {directory}.");
                            }

                            finalArguments.Add(asanLibrary);
                            finalInputs.AddRange([asanLibrary, asanThunk]);
                        }

                        if (request.Configuration == NativeConfiguration.Coverage)
                        {
                            // driver가 고르는 triple 디렉터리(x86_64-pc-windows-msvc)와 배포판의 디렉터리 이름(Swift 툴체인은
                            // x86_64-unknown-windows-msvc)이 달라 driver의 자동 링크를 믿지 않고 compiler의 resource 디렉터리에서
                            // profile 런타임을 찾아 넘긴다(Asan import·thunk와 같은 방식).
                            string profileLibrary = CoverageRuntimeLibrary(request.Toolchain.CompilerPath, module.Name);
                            finalArguments.Add(profileLibrary);
                            finalInputs.Add(profileLibrary);
                        }

                        if (sharedLibrary)
                        {
                            finalArguments.AddRange(["/Fe{OUTPUT0}", "/link", "/DLL", "/INCREMENTAL:NO"]);
                            // 진입점 모듈은 export 진입점을 강제 참조한다(매크로가 빠지면 링크 오류 — BuildTargets BS8d1).
                            if (anchor is not null)
                            {
                                finalArguments.Add("/INCLUDE:" + ModuleTables.EntryAnchorPrefix + anchor);
                            }
                        }
                        else
                        {
                            string subsystem = module.WindowsSubsystem == WindowsSubsystem.Windows ? "/SUBSYSTEM:WINDOWS" : "/SUBSYSTEM:CONSOLE";
                            // 주 스레드 스택 예약은 UE WindowsTargetRules.DefaultStackSize(12000000)다 — 링커 기본 1 MiB는 Debug
                            // 빌드의 큰 프레임이 넘는다(Docs/Design/CrashHandlingAndLaunch.ko.md 7절 개정 16).
                            finalArguments.AddRange(["/Fe{OUTPUT0}", "/link", "/INCREMENTAL:NO", subsystem, "/MANIFEST:EMBED", WindowsMainThreadStackArgument]);
                        }

                        if (asanThunk != null)
                        {
                            finalArguments.AddRange(["/INCLUDE:__asan_seh_interceptor", "/WHOLEARCHIVE:" + asanThunk]);
                        }
                        // 모든 구성이 PDB를 남긴다. Release PDB는 배포 파일과 분리해 크래시 분석용으로 보관한다.
                        finalOutputs.Add(Path.ChangeExtension(finalPath, ".pdb"));
                        // CodeView 레코드에는 PDB 파일 이름만 남긴다(/PDBALTPATH:%_PDB%, lld-link가 %_PDB%를 PDB 파일 이름으로 바꾼다).
                        // 링크 임시 폴더 경로가 배포 실행 파일에 새지 않고, 디버거는 기호 경로에서 이름·GUID·age로 찾는다
                        // (Docs/Design/CrashHandlingAndLaunch.ko.md 14.4절 D16).
                        finalArguments.AddRange(["/DEBUG:FULL", "/PDB:{OUTPUT1}", "/PDBALTPATH:%_PDB%"]);
                        // object의 디버그 정보는 루트 기준 상대 경로다. 링크하는 작업 사본의 절대 경로를 PDB에 적어 디버거가 소스를 찾게 한다
                        // (Docs/Design/BuildReuse 3.4.1절).
                        finalArguments.Add("/pdbsourcepath:" + workspace.Root);
                        if (importLibrary is not null)
                        {
                            // 소비 모듈·실행 파일이 링크하는 import 라이브러리다.
                            finalOutputs.Add(importLibrary);
                            finalArguments.Add("/IMPLIB:{OUTPUT2}");
                        }

                        finalArguments.AddRange(new[] { "kernel32", "user32", "gdi32", "winspool", "shell32", "ole32", "oleaut32", "uuid", "comdlg32", "advapi32" }
                            .Select(value => "/DEFAULTLIB:" + value + ".lib"));
                    }
                    else
                    {
                        if (sharedLibrary)
                        {
                            // install name·soname은 파일 이름만 담는다(실행 중 탐색은 rpath — 같은 폴더).
                            finalArguments.AddRange(mac ? ["-dynamiclib", "-install_name", "@rpath/" + Path.GetFileName(finalPath)] : ["-shared", "-Wl,-soname," + Path.GetFileName(finalPath)]);
                            // 진입점 모듈은 export 진입점을 강제 참조한다(Mach-O 기호는 앞에 밑줄이 붙는다 — BuildTargets BS8d1). ELF -shared 링크는
                            // 미해결 기호를 허용하므로 Linux(BS6)는 -Wl,-z,defs를 함께 넣어야 이 참조가 링크 오류가 된다.
                            if (anchor is not null)
                            {
                                finalArguments.Add("-Wl,-u," + (mac ? "_" : "") + ModuleTables.EntryAnchorPrefix + anchor);
                            }
                        }

                        if (mac && !sharedLibrary)
                        {
                            // 실행 파일의 LC_MAIN에만 뜻이 있다. OS 기본 8 MiB는 Debug 빌드의 깊은 재귀가 넘는다.
                            finalArguments.Add(MacMainThreadStackArgument);
                        }

                        if (module.AndroidPackage is not null)
                        {
                            // APK 실행 파일: 공유 라이브러리로 링크하고 액티비티 진입 기호를 강제 참조한다(Launch Private/Android가 정의). 16 KB
                            // 페이지 기기(Android 15)에서 .so를 APK에서 바로 mmap하려고 페이지 정렬을 16 KB로 둔다. -z defs가 없으면 빠진 정의가
                            // 링크를 지나 기기에서 앱이 뜰 때에야 UnsatisfiedLinkError로 드러난다.
                            finalArguments.AddRange(["-shared", "-Wl,-soname," + Path.GetFileName(finalPath),
                                "-Wl,-u," + AndroidPackage.EntrySymbol, "-Wl,-z,max-page-size=16384", "-Wl,-z,defs"]);
                        }

                        if (request.LinkType == NativeLinkType.Modular)
                        {
                            // 같은 폴더의 공유 라이브러리를 찾는다(UE MacToolChain.cs:578-584 — @loader_path·@executable_path 둘 다).
                            finalArguments.AddRange(mac ? ["-Wl,-rpath,@loader_path/", "-Wl,-rpath,@executable_path/"] : ["-Wl,-rpath,$ORIGIN"]);
                            // 링크하는 공유 라이브러리가 다른 폴더(플러그인 binaries 폴더 — ModuleLoader 3.15절)에 있으면 이 바이너리 폴더 기준 상대
                            // 경로를 rpath로 더한다(UE MacToolChain.cs:365 — 링크하는 라이브러리 폴더마다 @loader_path/<상대 경로>).
                            string here = Path.GetDirectoryName(finalPath)!;
                            foreach (string folder in linkModules.Where(value => sharedLibraryPaths.ContainsKey(value.Name))
                                .Select(value => Path.GetDirectoryName(sharedLibraryPaths[value.Name])!)
                                .Where(folder => !NativeToolchains.PathComparer.Equals(folder, here)).Distinct(NativeToolchains.PathComparer))
                            {
                                string relative = Path.GetRelativePath(here, folder).Replace('\\', '/');
                                finalArguments.Add("-Wl,-rpath," + (mac ? "@loader_path/" : "$ORIGIN/") + relative);
                            }
                        }

                        finalArguments.AddRange(["-o", "{OUTPUT0}"]);
                    }
                }

                planned.Actions.Add(new(terminalId, module.Name, archive ? "Archive" : "Link",
                    tool, finalArguments, finalOutputs, finalInputs, [], extraInputs, predecessors,
                    [request.ContextFingerprint, request.Configuration.ToString()]));
            }
        }

        var modulePlans = new Dictionary<string, ModulePlan>(StringComparer.OrdinalIgnoreCase);
        var generatedContents = new Dictionary<string, string>(NativeToolchains.PathComparer);
        var pchActions = new HashSet<string>(StringComparer.Ordinal);
        foreach (NativeModuleInput module in ordered)
        {
            ModulePlan planned = reused is not null && reused.TryGetValue(module.Name, out ModulePlan? known) ? known : PlanModule(module);
            modulePlans.Add(module.Name, planned);
            closures[module.Name] = planned.Closure;
            objectDirectories[module.Name] = planned.ObjectDirectory;
            // 공유 PCH의 action과 그 생성 파일(공유 정의 헤더·stub 소스)은 같은 PCH를 쓰는 모듈들이 함께 낸다. 한 번만 싣는다.
            if (planned.Pch is NativeAction pch && pchActions.Add(pch.Id))
            {
                actions.Add(pch);
            }

            actions.AddRange(planned.Actions);
            foreach (PlannedFile file in planned.GeneratedFiles)
            {
                if (generatedContents.TryAdd(file.Path, file.Content))
                {
                    generatedFiles.Add(file);
                }
                else if (generatedContents[file.Path] != file.Content)
                {
                    throw new ArgumentException($"Module {module.Name}: the generated file {file.Path} has another content in another module. Rename one of the modules.");
                }
            }

            if (planned.PchDirectory is not null)
            {
                pchDirectories.Add(planned.PchDirectory);
            }

            logicalCompiles.AddRange(planned.LogicalCompiles);
            unityBatches.AddRange(planned.UnityBatches);
            unityDefineExcluded.AddRange(planned.UnityDefineExcluded);
            notices.AddRange(planned.Notices);
            adaptiveSeparated += planned.AdaptiveSeparated;
            if (planned.Output is not null)
            {
                outputs[module.Name] = planned.Output;
            }

            if (planned.TerminalAction is not null)
            {
                terminalActions[module.Name] = planned.TerminalAction;
            }

            if (planned.SharedLibraryPath is not null)
            {
                sharedLibraryPaths[module.Name] = planned.SharedLibraryPath;
            }
        }

        if (request.Configuration == NativeConfiguration.Asan && actions.Any(value => value.Kind == "Link"))
        {
            foreach (string runtime in request.Toolchain.RuntimeFiles.Distinct(NativeToolchains.PathComparer))
            {
                string destination = Path.Combine(output, "bin", Path.GetFileName(runtime));
                actions.Add(new("runtime:" + Path.GetFileName(runtime), "Runtime", "Copy", "", [],
                    [destination], [runtime], [], [], [], [request.ContextFingerprint]));
            }
        }

        // 재배포 파일(서드파티 redist — 예: nvngx_dlss.dll, Cef/libcef.dll)은 실행 파일 폴더에 복사한다. 링크가 없는 빌드(라이브러리만)는
        // 복사하지 않는다. 다른 원본이 같은 이름으로 오면 아래 출력 중복 검사가 막는다.
        if (actions.Any(value => value.Kind == "Link"))
        {
            foreach ((string redist, string name) in ordered
                .SelectMany(module => module.RedistributableFiles.Select(file => (File: Absolute(file), Name: module.RedistributableRoot is { } folder
                    ? Path.GetRelativePath(Absolute(folder), Absolute(file)).Replace('\\', '/')
                    : Path.GetFileName(file))))
                .DistinctBy(value => value.File, NativeToolchains.PathComparer))
            {
                if (!PathProbe.IsFile(redist))
                {
                    throw new FileNotFoundException("Redistributable file does not exist (run the third-party bootstrap).", redist);
                }

                string destination = Path.GetFullPath(Path.Combine(output, "bin", name));
                actions.Add(new("redist:" + name, "Redist", "Copy", "", [],
                    [destination], [redist], [], [], [], [request.ContextFingerprint]));
            }
        }

        if (actions.SelectMany(value => value.Outputs).Distinct(NativeToolchains.PathComparer).Count() != actions.Sum(value => value.Outputs.Count))
        {
            throw new ArgumentException("More than one action produces the same output.");
        }

        var generated = actions.SelectMany(value => value.Outputs).ToHashSet(NativeToolchains.PathComparer);
        foreach (var module in ordered)
        {
            foreach (string input in module.Sources.Concat(module.ReflectionSources).Concat(module.IspcSources).Concat(module.AdditionalInputs)
                .Concat(module.PrebuiltLibraries).Select(Absolute))
            {
                if (generated.Contains(input))
                {
                    throw new ArgumentException($"Module {module.Name}: output overlaps declared input {input}.");
                }
            }
        }

        unityDefineExcluded.Sort(StringComparer.Ordinal);
        return new(actions, outputs, closures, logicalCompiles, unityBatches, unityDefineExcluded, objectDirectories, generatedFiles, pchDirectories,
            adaptiveSeparated, notices)
        {
            Modules = modulePlans
        };
    }

    /// <summary>
    /// Windows Coverage 링크에 넣을 clang profile 런타임(<c>clang_rt.profile*.lib</c>, x86_64)을 compiler의 resource 디렉터리
    /// (<c>&lt;bin&gt;/../lib/clang/&lt;version&gt;/lib/&lt;triple&gt;</c>)에서 찾는다. 하나가 아니면 FileNotFoundException이다.
    /// </summary>
    internal static string CoverageRuntimeLibrary(string compilerPath, string module)
    {
        string resource = DirectoryPath.Full(Path.Combine(Path.GetDirectoryName(compilerPath)!, "..", "lib", "clang"));
        string[] candidates = PathProbe.IsDirectory(resource)
            ? Directory.EnumerateFiles(resource, "clang_rt.profile*.lib", SearchOption.AllDirectories)
                .Where(path => path.Contains("x86_64", StringComparison.OrdinalIgnoreCase) && !path.Contains("i686", StringComparison.OrdinalIgnoreCase))
                .Order(StringComparer.Ordinal).ToArray()
            : [];
        if (candidates.Length != 1)
        {
            throw new FileNotFoundException($"Module {module}: expected exactly one x86_64 clang_rt.profile library under {resource}, found {candidates.Length}.");
        }

        return candidates[0];
    }

    /// <summary>구성과 모듈 재정의로 최적화 여부를 정한다. Debug·Asan·Coverage는 끄고 Development·Release는 켠다.</summary>
    internal static bool Optimizes(NativeConfiguration configuration, CodeOptimization optimization) => optimization switch
    {
        CodeOptimization.Always => true,
        CodeOptimization.Never => false,
        CodeOptimization.Default => configuration is NativeConfiguration.Development or NativeConfiguration.Release,
        _ => throw new ArgumentException($"Invalid code optimization: {optimization}")
    };

    /// <summary>
    /// 타깃의 모든 compile action이 같은 값으로 받는 인자다(Docs/Design/LoggingSystem.ko.md 6.4절).
    /// <list type="bullet">
    /// <item><c>ROCKS_LOG_COMPILED_MINIMUM=n</c>: 로그 컴파일 하한(<see cref="LogCompiledMinimums"/>). 타깃 재정의가 없으면 구성 기본값.</item>
    /// <item><c>ROCKS_WITH_EDITOR</c>·<c>_EDITOR_DATA</c>·<c>_SERVER_CODE</c>·<c>_CLIENT_CODE</c>: 타깃 매크로(<see cref="TargetKind"/>).</item>
    /// <item><c>-fmacro-prefix-map=&lt;루트&gt;&lt;구분자&gt;=</c>: <c>__FILE__</c>·<c>__builtin_FILE()</c>을 루트 기준 상대 경로로 남긴다
    /// (로그 호출 위치·assert 위치가 빌드 장소를 담지 않는다). 루트는 소스 루트와, 설치 SDK 게임 빌드면 SDK 루트다. 디버그 정보 경로는
    /// 바꾸지 않으므로 <c>-ffile-prefix-map</c>이 아니다. clang-cl은 이 옵션을 직접 받지 않아 <c>/clang:</c>로 넘긴다. clang은
    /// Windows에서 접두를 구분자·대소문자 무관하게 맞춘다(clang-cl 21.1.6로 확인).</item>
    /// <item>Windows: object가 작업 사본 경로를 담지 않게 하는 인자(<see cref="WorkspaceIndependentArguments"/>).</item>
    /// </list>
    /// </summary>
    internal static IEnumerable<string> TargetCompileArguments(NativeBuildRequest request, string root)
    {
        bool windows = request.Toolchain.Platform == NativePlatform.Windows;
        yield return (windows ? "/D" : "-D") + LogCompiledMinimums.Macro(request.Configuration, request.LogCompiledMinimum);
        // 타깃 매크로 넷(Docs/Design/BuildTargets 3.2절 BS2a — 타깃 전체에 같은 값, Base/Compiler.h가 검사한다).
        foreach (string define in request.Target.Defines)
        {
            yield return (windows ? "/D" : "-D") + define;
        }

        var prefixes = new List<string> { root };
        if (request.SdkDirectory is not null)
        {
            prefixes.Add(DirectoryPath.Full(request.SdkDirectory));
        }

        // 경로는 host 철자다(Windows host의 Android 교차 빌드도 '\'). 대상이 아니라 host 구분자를 붙인다.
        char separator = Path.DirectorySeparatorChar;
        foreach (string prefix in prefixes.Distinct(NativeToolchains.PathComparer))
        {
            string directory = Path.TrimEndingDirectorySeparator(prefix);
            // 드라이브·파일 시스템 루트(C:\, /)는 이미 구분자로 끝난다.
            string mapped = directory.EndsWith(separator) ? directory : directory + separator;
            yield return (windows ? "/clang:" : "") + "-fmacro-prefix-map=" + mapped + "=";
        }

        if (windows)
        {
            foreach (string argument in WorkspaceIndependentArguments(root, DirectoryPath.Full(request.OutputDirectory, root)))
            {
                yield return argument;
            }
        }
    }

    /// <summary>
    /// 같은 입력의 object가 어느 작업 사본에서나 같은 byte인가(WorkspaceIndependenceTests가 지키는 목록이다). Coverage는 소스의 절대 경로를
    /// 커버리지 기록에 담고, Windows 밖의 플랫폼은 아직 확인하지 않았다(Docs/Design/BuildReuse 3.4.1절).
    /// </summary>
    internal static bool MakesWorkspaceIndependentObjects(NativePlatform platform, NativeConfiguration configuration) =>
        platform == NativePlatform.Windows && configuration != NativeConfiguration.Coverage;

    // 작업 사본 경로와 컴파일한 시각을 object에 남기지 않는 인자다(Docs/Design/BuildReuse 3.4.1절). 매핑이 여럿 맞으면 clang은 마지막에 준
    // 것을 고르므로 출력 폴더의 매크로 매핑이 루트 매핑 뒤에 와야 한다. 진단은 소스를 상대 경로로 넘겨도 절대 경로로 낸다.
    private static string[] WorkspaceIndependentArguments(string root, string output)
    {
        static string Folder(string path) => Path.EndsInDirectorySeparator(path) ? path : path + Path.DirectorySeparatorChar;
        return
        [
            "/clang:-fmacro-prefix-map=" + Folder(output) + "=out" + Path.DirectorySeparatorChar,
            "/clang:-fdebug-prefix-map=" + Folder(root) + "=." + Path.DirectorySeparatorChar,
            "/clang:-fdebug-compilation-dir=.",
            "/clang:-fdiagnostics-absolute-paths",
            "-Xclang", "-gno-codeview-command-line",
            "/Brepro"
        ];
    }

    /// <summary>Release의 최적화된 모듈만 ThinLTO bitcode로 만든다. 최적화를 끈 모듈은 일반 object로 남는다.</summary>
    internal static bool UsesThinLto(NativeConfiguration configuration, CodeOptimization optimization) =>
        configuration == NativeConfiguration.Release && Optimizes(configuration, optimization);

    /// <summary>
    /// 확장자가 정확히 소문자 <c>.c</c>인 소스만 C이고 소문자 <c>.mm</c>은 Objective-C++, 소문자 <c>.m</c>은 Objective-C다. 대문자 <c>.C</c>는 관례상 C++이므로 C로 보지
    /// 않는다.
    /// </summary>
    /// <summary>계획이 모듈의 손으로 쓴 C++ 소스를 열어 첫 #include 앞의 정의를 보는가(유니티나 PCH를 쓸 수 있는 모듈이다).</summary>
    internal static bool ScansSources(NativeBuildRequest request, NativeModuleInput module) => UnityBuild.Enabled(request, module) || WantsPch(request, module);

    private static bool WantsPch(NativeBuildRequest request, NativeModuleInput module) =>
        request.Pch && !module.ThirdParty && module.PchUsage != PchUsage.Off;

    internal static NativeLanguage LanguageOf(string source) => Path.GetExtension(source) switch
    {
        ".c" => NativeLanguage.C,
        ".mm" => NativeLanguage.ObjectiveCpp,
        ".m" => NativeLanguage.ObjectiveC,
        _ => NativeLanguage.Cpp,
    };

    internal static IEnumerable<string> CompileFlags(NativeToolchain toolchain, NativeConfiguration configuration,
        CodeOptimization optimization = CodeOptimization.Default, NativeLanguage language = NativeLanguage.Cpp,
        NativeLinkType linkType = NativeLinkType.Monolithic)
    {
        if (!Enum.IsDefined(language))
        {
            throw new ArgumentException($"Invalid native language: {language}");
        }

        bool c = language is NativeLanguage.C or NativeLanguage.ObjectiveC;
        bool release = configuration == NativeConfiguration.Release;
        bool asan = configuration == NativeConfiguration.Asan;
        bool optimize = Optimizes(configuration, optimization);
        // 구성 매크로는 정확히 하나만 1로 정의한다(Base/Compiler.h가 확인한다). Asan은 Debug 계열이다.
        string buildMacro = NativeConfigurations.BuildMacro(configuration);
        if (toolchain.Platform == NativePlatform.Windows)
        {
            yield return "/nologo";
            yield return "/utf-8";
            yield return "/W4";
            yield return "/WX";
            if (c)
            {
                // C17. RTTI·예외·__cplusplus 보고는 C++ 전용이다. 경고 수준과 오류 처리는 C++와 같다.
                yield return "/clang:-std=c17";
            }
            else
            {
                yield return "/GR-";
                yield return "/EHs-c-";
                yield return "/Zc:__cplusplus";
                yield return "/clang:-std=c++23";
            }
            // 부동소수점 축약(FMA) 금지: ARM64처럼 FMA가 항상 있는 CPU에서만 a*b+c가 fused되어
            // 플랫폼별 결과·판정(예: 행렬 역행렬 성공 여부)이 달라지는 것을 막는다.
            yield return "/clang:-ffp-contract=off";
            yield return "/DWIN32";
            yield return "/D_WINDOWS";
            yield return "/DNOMINMAX";
            yield return "/DWIN32_LEAN_AND_MEAN";
            yield return "/D" + NativeConfigurations.PlatformMacro(NativePlatform.Windows);
            yield return "/D" + buildMacro;
            yield return "/D" + LinkTypes.MonolithicDefine(linkType);
            // 디버그 CRT는 Debug에서만 쓴다. 모듈 재정의는 CRT를 바꾸지 않는다(링크 시 CRT 불일치 방지).
            yield return configuration == NativeConfiguration.Debug ? "/MDd" : "/MD";
            yield return optimize ? "/O2" : "/Od";
            // 디버그 정보는 모든 구성에서 만든다(UE Shipping처럼 배포본 크래시 덤프를 심볼화한다).
            if (release)
            {
                yield return "/DNDEBUG";
            }

            yield return "/Z7";
            if (asan)
            {
                yield return "/fsanitize=address";
            }
        }
        else
        {
            string[] languageFlags = c
                ? ["-std=c17", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-ffp-contract=off"]
                : ["-std=c++23", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-fno-rtti", "-fno-exceptions", "-ffp-contract=off"];
            foreach (string flag in languageFlags)
            {
                yield return flag;
            }

            if (language is NativeLanguage.ObjectiveCpp or NativeLanguage.ObjectiveC)
            {
                // 수동 참조 계수(MRC)다. UE 모듈 규칙의 기본(bEnableObjCAutomaticReferenceCounting = false)과 같다(MacPlatform MD4).
                yield return "-fno-objc-arc";
            }

            if (toolchain.Platform == NativePlatform.Android)
            {
                // Android 실행 파일·공유 라이브러리는 PIE/PIC가 필수다.
                yield return "-fPIC";
            }

            yield return "-D" + NativeConfigurations.PlatformMacro(toolchain.Platform);

            yield return "-D" + buildMacro;
            yield return "-D" + LinkTypes.MonolithicDefine(linkType);
            // Modular 공유 라이브러리의 가시성(UE bHideSymbolsByDefault — Docs/Design/BuildTargets 3.8절 BD27): 함수·변수는 기본으로
            // 숨기고 타입 정보는 보인다(Android는 Modular를 거부하므로 여기에 오지 않는다).
            if (linkType == NativeLinkType.Modular)
            {
                yield return "-fvisibility-ms-compat";
                if (toolchain.Platform == NativePlatform.MacOS)
                {
                    yield return "-fvisibility-inlines-hidden";
                }
            }

            yield return optimize ? "-O2" : "-O0";
            if (release)
            {
                yield return "-DNDEBUG";
            }

            yield return "-g";
            if (asan)
            {
                yield return "-fsanitize=address";
                yield return "-fno-omit-frame-pointer";
            }
        }
    }

    private static IEnumerable<string> LinkDriverFlags(NativeBuildRequest request)
    {
        if (request.Toolchain.Platform == NativePlatform.Windows)
        {
            yield return "/nologo";
            yield return "/WX";
            yield return request.Configuration == NativeConfiguration.Debug ? "/MDd" : "/MD";
            if (request.Toolchain.LinkerPath != null && Path.GetFileNameWithoutExtension(request.Toolchain.LinkerPath).Equals("lld-link", StringComparison.OrdinalIgnoreCase))
            {
                yield return "-fuse-ld=lld";
            }
            // Windows ASan runtime 위치는 배포판별로 다르므로 위에서 검증한 import/thunk를 넘긴다.
            // /fsanitize=address는 compile에만 사용해 driver의 잘못된 triple 경로 추정을 피한다.
            // Coverage의 clang_rt.profile은 위에서 찾은 파일을 넘긴다(driver의 triple 경로 추정을 피한다).
        }
        else if (request.Configuration == NativeConfiguration.Coverage)
        {
            yield return "-fprofile-instr-generate";
        }
        else if (request.Configuration == NativeConfiguration.Asan)
        {
            yield return "-fsanitize=address";
        }
        // POSIX link driver는 bitcode object를 받으려면 LTO를 알아야 한다(ld64는 libLTO, lld는 내장).
        // Windows lld-link는 bitcode object를 자동으로 ThinLTO 처리한다.
        else if (request.Configuration == NativeConfiguration.Release)
        {
            yield return "-flto=thin";
        }
    }
}
