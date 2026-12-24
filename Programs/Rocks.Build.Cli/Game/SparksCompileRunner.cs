using System.Diagnostics;
using System.Globalization;
using System.Text;
using System.Text.Json;
using Rocks.Build.Rules;
using Rocks.Tooling.Common;

namespace Rocks.Build.Cli;

/// <summary>
/// Sparks compile action이다(Docs/Design/ScriptRuntime/33-EI6d.ko.md 32.83절 d-D1, 32.86절). 게임 프로젝트의 Sparks 패키지를 SparksCli 관리 출력
/// 모드(<c>build --program</c>)로 컴파일해 <c>&lt;출력&gt;/Sparks/</c>에 모듈과 프로그램 목록을 쓴다. <c>game</c> 빌드는 게시 뒤에, 편집기 저장
/// 경로는 <c>sparks</c> 명령으로 이 단계만 돈다.
/// </summary>
internal static class SparksCompileRunner
{
    /// <summary>Sparks 패키지 뿌리 표시 파일 이름이다.</summary>
    public const string PackageManifestName = "SparksPackage.json5";

    // 게임 출력 아래 Sparks 폴더와 그 안의 이름이다.
    private const string SparksDirectory = "Sparks";
    private const string ModulesDirectory = "Modules";

    // 프로젝트의 Intermediate 폴더 이름이다(ProjectLayout::IntermediateDirectory — Strata가 사전을 그 아래 Sparks/에 쓴다).
    private const string IntermediateDirectory = "Intermediate";
    private const string ProgramFileName = "Program.sparkprogram.json";

    // 게임 출력 아래 게임 모듈 binding schema 폴더다(메타 단계 출력).
    private const string MetadataDirectory = "Metadata";

    // SDK 안 도구와 schema 폴더 이름이다(EI6d3이 싣는다).
    private const string ToolDirectory = "SparksCli";
    private const string ToolName = "SparksCli";
    private const string SchemaDirectory = "Schema";

    // 도구 실행 제한 시간이다. 도구는 잠금을 쥐므로 중간에 죽이지 않는다(32.83절 d-D5 — 취소는 끝을 기다린다). 멈춘 도구만 하루 뒤에 끊고, 그
    // 잠금은 사람이 지운다(비정상 종료와 같다).
    private static readonly TimeSpan ToolTimeout = TimeSpan.FromDays(1);

    // 도구 요약 줄의 앞·뒤 글자다(SparksTools 7.5절).
    private const string WrotePrefix = "wrote ";
    private const string WroteSuffix = " modules";
    private const string ProgramPrefix = "program ";

    /// <summary>관리 출력 모듈 폴더(<c>--out</c>)다.</summary>
    public static string ModulesFolder(string output) => Path.Combine(output, SparksDirectory, ModulesDirectory);

    /// <summary>프로그램 목록 파일(<c>--program</c>)이다.</summary>
    public static string ProgramFile(string output) => Path.Combine(output, SparksDirectory, ProgramFileName);

    /// <summary>
    /// Strata가 프로젝트 리터럴 사전(<c>Project.sparkdict.json</c>)을 쓰는 폴더다(<c>&lt;프로젝트&gt;/Intermediate/Sparks/</c> — RocksStrata 34장 STD171,
    /// 32.89절 f3-D1).
    /// </summary>
    public static string DictionaryFolder(string project) => Path.Combine(project, IntermediateDirectory, SparksDirectory);

    /// <summary>게임 모듈 binding schema 폴더다.</summary>
    public static string GameSchemaFolder(string output) => Path.Combine(output, MetadataDirectory);

    /// <summary>설치 SDK의 SparksCli 실행 파일이다(<c>Tools/SparksCli/</c>).</summary>
    public static string SdkTool(string sdk) =>
        Path.Combine(sdk, "Tools", ToolDirectory, OperatingSystem.IsWindows() ? ToolName + ".exe" : ToolName);

    /// <summary>
    /// 설치 SDK의 엔진 binding schema 폴더다. Game 변형은 <c>Configurations/&lt;구성&gt;/Sparks/Schema/</c>, 그 밖은
    /// <c>Configurations/&lt;구성&gt;/&lt;변형&gt;/Sparks/Schema/</c>다(32.86절 — SDK 변형 배치와 같다).
    /// </summary>
    public static string SdkSchemaFolder(string sdk, NativeConfiguration configuration, SdkVariant variant)
    {
        string root = Path.Combine(sdk, SdkAssembly.ConfigurationsDirectory, configuration.ToString());
        string directory = variant switch
        {
            SdkVariant.Editor => Path.Combine(root, InstalledSdk.EditorDirectory),
            SdkVariant.Server => Path.Combine(root, InstalledSdk.ServerDirectory),
            _ => root
        };
        return Path.Combine(directory, SparksDirectory, SchemaDirectory);
    }

    /// <summary>구성이 발급 대기 ID를 발급하는가다. 출시 구성(Release)만 발급하지 않는다(대기면 실패 — 32.83절 d-D4).</summary>
    public static bool IssuesIds(NativeConfiguration configuration) => configuration != NativeConfiguration.Release;

    /// <summary>
    /// 구성이 지역 변수를 블록 끝까지 남기는가다(<c>--keep-locals</c> — Docs/Design/SparksDebugger.ko.md 3절). 디버거가 붙을 수 없는 Release만
    /// 남기지 않는다.
    /// </summary>
    public static bool KeepsLocals(NativeConfiguration configuration) => configuration != NativeConfiguration.Release;

    /// <summary>
    /// 편집기 저장 경로가 선언 묶음을 쓰는가다. 이 경로는 규칙을 컴파일하지 않아 타깃의 ScriptEval 정책을 모른다. 그래서 game 빌드가 쓴 목록을
    /// 따른다: 목록에 <c>declarations</c>가 있으면 쓴다. 목록이 아직 없으면 정책의 기본(DevOnly)이다.
    /// </summary>
    public static bool KeepsDeclarations(string output, NativeConfiguration configuration)
    {
        string list = ProgramFile(output);
        if (!File.Exists(list))
        {
            return ScriptPolicies.Default.AllowsEval(configuration);
        }

        try
        {
            using JsonDocument document = JsonDocument.Parse(File.ReadAllBytes(list));
            return document.RootElement.ValueKind == JsonValueKind.Object && document.RootElement.TryGetProperty("declarations", out _);
        }
        catch (JsonException)
        {
            // 깨진 목록은 도구가 알리고 새로 쓴다.
            return ScriptPolicies.Default.AllowsEval(configuration);
        }
    }

    /// <summary>
    /// 타깃 종류에서 뺄 코드다(<c>--strip</c> 값 — Docs/Design/SparksLanguage 14.7절). Client는 서버 코드, Server는 클라이언트 코드를 빼고
    /// 나머지는 빼지 않는다(null).
    /// </summary>
    public static string? StripSide(TargetType kind) => kind switch
    {
        TargetType.Client => "server",
        TargetType.Server => "client",
        _ => null
    };

    /// <summary>
    /// 프로젝트 아래 Sparks 패키지 뿌리(<c>SparksPackage.json5</c>가 있는 폴더)다. 빼는 곳(<see cref="GameProjectLayout.IsExcluded"/>)과 출력·SDK
    /// 아래로는 내려가지 않고, 뿌리 아래로도 내려가지 않는다(패키지 안은 도구가 훑는다). 링크는 따라가지 않고 거부한다. 프로젝트 뿌리 자체가
    /// 패키지면 오류다. 서수 순으로 정렬해 돌려준다.
    /// </summary>
    public static IReadOnlyList<string> PackageRoots(string project, string output, string sdk)
    {
        string top = Path.GetFullPath(project);
        if (File.Exists(Path.Combine(top, PackageManifestName)))
        {
            throw new ArgumentException($"{top}: the project root is a Sparks package; put the Sparks packages in folders below the project, such as Scripts/.");
        }

        var roots = new List<string>();
        var pending = new Stack<string>([top]);
        while (pending.Count != 0)
        {
            string directory = pending.Pop();
            foreach (string child in Directory.EnumerateDirectories(directory))
            {
                if (GameProjectLayout.IsExcluded(top, child) || DirectoryPath.IsAtOrUnder(child, output) || DirectoryPath.IsAtOrUnder(child, sdk))
                {
                    continue;
                }

                if (FileLinks.IsLink(child))
                {
                    throw new IOException("Sparks package discovery cannot follow links: " + child);
                }

                string manifest = Path.Combine(child, PackageManifestName);
                if (File.Exists(manifest))
                {
                    // 링크인 manifest도 거부한다(입력 snapshot과 같다).
                    if (FileLinks.IsLink(manifest))
                    {
                        throw new IOException("Sparks package discovery cannot follow links: " + manifest);
                    }

                    roots.Add(child);
                }
                else
                {
                    pending.Push(child);
                }
            }
        }

        return [.. roots.Order(StringComparer.Ordinal)];
    }

    /// <summary>
    /// SparksCli 인자다: <c>build</c>, (json이면) <c>--json</c>, schema 폴더마다 <c>--schema</c>, <c>--out</c>, <c>--program</c>, (뺄 코드가
    /// 있으면) <c>--strip</c>, (keepLocals면) <c>--keep-locals</c>, (declarations면) <c>--declarations</c>, (issueIds면) <c>--issue-ids</c>, 패키지 뿌리.
    /// </summary>
    public static IReadOnlyList<string> Arguments(string output, IReadOnlyList<string> schemas, bool issueIds, IReadOnlyList<string> roots,
        bool json = false, string? strip = null, bool keepLocals = false, bool declarations = false)
    {
        var arguments = new List<string> { "build" };
        if (json)
        {
            arguments.Add("--json");
        }

        foreach (string schema in schemas)
        {
            arguments.AddRange(["--schema", schema]);
        }

        arguments.AddRange(["--out", ModulesFolder(output), "--program", ProgramFile(output)]);
        if (strip is not null)
        {
            arguments.AddRange(["--strip", strip]);
        }

        if (keepLocals)
        {
            arguments.Add("--keep-locals");
        }

        if (declarations)
        {
            arguments.Add("--declarations");
        }

        if (issueIds)
        {
            arguments.Add("--issue-ids");
        }

        arguments.AddRange(roots);
        return arguments;
    }

    /// <summary>
    /// SparksCli 은퇴 인자다(32.114절 b-D4, 32.116절 M2): <c>ids --json</c>(출력 형식과 상관없이 — 러너가 result로 판정한다), 항목마다
    /// <c>--retire</c>, schema 폴더마다 <c>--schema</c>, 패키지 뿌리. <c>--out</c>은 없다(ids는 모듈을 쓰지 않는다).
    /// </summary>
    public static IReadOnlyList<string> RetireArguments(IReadOnlyList<string> schemas, IReadOnlyList<string> entries, IReadOnlyList<string> roots)
    {
        var arguments = new List<string> { "ids", "--json" };
        foreach (string entry in entries)
        {
            arguments.AddRange(["--retire", entry]);
        }

        foreach (string schema in schemas)
        {
            arguments.AddRange(["--schema", schema]);
        }

        arguments.AddRange(roots);
        return arguments;
    }

    /// <summary>
    /// 단계를 돈다. 반환값은 0(성공 — 패키지가 없고 목록도 없으면 도구 없이 성공) 또는 1(도구 실패 — 도구 출력을 그대로 냈다)이다. 도구·SDK
    /// schema가 없거나 편집기 저장 경로의 게임 schema 폴더가 없으면 예외다(건너뛰지 않는다). 은퇴 항목이 있으면 compile 앞에 은퇴를 돈다.
    /// compile은 은퇴 결과와 무관하게 돌아 최종 진단 목록을 정하고, 은퇴가 실패했으면 반환은 1이다(32.116절 M2).
    /// </summary>
    public static async Task<int> RunAsync(SparksCompileRequest request, CancellationToken cancellationToken)
    {
        var output = new SparksRunOutput(request.Json);
        IReadOnlyList<string> retireIds = request.RetireIds ?? [];
        if (retireIds.Count != 0 && !request.IssueIds)
        {
            // ids는 발급 대기도 처리하므로 발급하지 않는 구성에서는 돌지 않는다(e2-D6).
            throw new InvalidOperationException("Retiring stable IDs needs a configuration that issues IDs (not Release).");
        }

        string gameSchema = GameSchemaFolder(request.Output);
        if (request.EditorSave)
        {
            RequireGameSchema(request.Output);
        }

        long discoveryStart = Stopwatch.GetTimestamp();
        IReadOnlyList<string> roots = PackageRoots(request.Project, request.Output, request.Sdk);
        long discovery = (long)Stopwatch.GetElapsedTime(discoveryStart).TotalMilliseconds;
        var schemas = new List<string>();
        if (roots.Count == 0)
        {
            if (retireIds.Count != 0)
            {
                throw new InvalidOperationException("There are no Sparks packages to retire IDs in.");
            }

            output.Info($"Sparks: no packages in {request.Project}");
            // Sparks를 쓴 적 없는 프로젝트는 도구·schema가 필요 없다. 목록이 있으면 빈 프로그램으로 비운다(32.86절 e2-D3).
            if (!File.Exists(ProgramFile(request.Output)))
            {
                return 0;
            }

            RequireTool(request.Tool);
            return await RunToolAsync(request, output, Arguments(request.Output, schemas, false, roots, request.Json, StripSide(request.Kind),
                request.KeepLocals, request.Declarations), discovery, cancellationToken);
        }

        RequireTool(request.Tool);
        if (!Directory.Exists(request.EngineSchema))
        {
            throw new InvalidOperationException($"The installed SDK carries no Sparks schema folder at {request.EngineSchema}; export the SDK again.");
        }

        schemas.Add(request.EngineSchema);
        // game 빌드는 메타 단계가 방금 돌았으므로 폴더가 없으면 게임 schema가 없는 것이다(e2-D5).
        if (Directory.Exists(gameSchema))
        {
            schemas.Add(gameSchema);
        }

        string dictionary = DictionaryFolder(request.Project);
        if (request.EditorSave && Directory.Exists(dictionary))
        {
            schemas.Add(dictionary);
        }
        else
        {
            // 대조 시점이 링크로 옮는다는 것을 알린다(EI5-D3 — 조용한 대체가 아니다).
            output.Info("Sparks: no literal dictionary; Tag, Action, CVar and Asset literals are checked when the module links");
        }

        bool retired = retireIds.Count == 0 || await RetireAsync(request, output, RetireArguments(schemas, retireIds, roots), retireIds.Count,
            cancellationToken);
        int compiled = await RunToolAsync(request, output, Arguments(request.Output, schemas, request.IssueIds, roots, request.Json,
            StripSide(request.Kind), request.KeepLocals, request.Declarations), discovery, cancellationToken);
        return retired ? compiled : 1;
    }

    /// <summary>
    /// 편집기 저장 경로의 게임 schema 폴더가 있는지 본다(없으면 예외 — 게임 타깃을 먼저 빌드해야 한다). <c>sparks</c> 명령은 기본 출력만 보므로
    /// <c>game --output</c>으로 빌드한 출력은 찾지 않는다(32.88절).
    /// </summary>
    public static void RequireGameSchema(string output)
    {
        string gameSchema = GameSchemaFolder(output);
        if (!Directory.Exists(gameSchema))
        {
            throw new InvalidOperationException($"{gameSchema} does not exist; build the game target first (the sparks command reads the default " +
                "game output, not one given with --output).");
        }
    }

    private static void RequireTool(string tool)
    {
        if (!File.Exists(tool))
        {
            throw new InvalidOperationException($"The installed SDK carries no Sparks compiler at {tool}; export the SDK again.");
        }
    }

    private static async Task<int> RunToolAsync(SparksCompileRequest request, SparksRunOutput output, IReadOnlyList<string> arguments, long discovery,
        CancellationToken cancellationToken)
    {
        long start = Stopwatch.GetTimestamp();
        (int exitCode, List<string> lines) = await StreamToolAsync(request, output, arguments, cancellationToken);
        long milliseconds = (long)Stopwatch.GetElapsedTime(start).TotalMilliseconds;
        if (exitCode != 0)
        {
            output.Error($"Sparks: compile failed (exit {exitCode}), {milliseconds} ms");
            return 1;
        }

        output.Info(output.Json ? StepLineFromResult(lines, milliseconds, discovery) : StepLine(string.Join('\n', lines), milliseconds, discovery));
        return 0;
    }

    // 은퇴 단계다(32.116절 M2). 성공이면 참이다. ids의 stdout(진단·진행·result)은 흘려보내지 않는다: 같은 진단을 뒤 compile이 다시 낸다.
    // 남은 진단이 있으면 은퇴에 성공해도 ids는 종료 1이므로 result의 retired를 요청 수와 맞춰 판정한다.
    private static async Task<bool> RetireAsync(SparksCompileRequest request, SparksRunOutput output, IReadOnlyList<string> arguments, int requested,
        CancellationToken cancellationToken)
    {
        (int exitCode, List<string> lines) = await StreamToolAsync(request, output, arguments, passOutput: false, cancellationToken);
        if (!RetireSucceeded(lines, requested))
        {
            output.Error($"Sparks: retiring the stable IDs failed (exit {exitCode})");
            return false;
        }

        output.Info(string.Create(CultureInfo.InvariantCulture, $"Sparks: retired {requested} stable IDs"));
        return true;
    }

    private static Task<(int ExitCode, List<string> Lines)> StreamToolAsync(SparksCompileRequest request, SparksRunOutput output,
        IReadOnlyList<string> arguments, CancellationToken cancellationToken) =>
        StreamToolAsync(request, output, arguments, passOutput: true, cancellationToken);

    // 도구를 돌며 stderr를(passOutput이면 stdout도) 줄마다 흘려보내고(b-D2) stdout 줄을 모아 돌려준다. 도구를 끝까지 기다린다: 취소 토큰을
    // 넘기지 않아 잠금을 쥔 도구를 죽이지 않고, 끝난 뒤에 취소를 알린다(d-D5).
    private static async Task<(int ExitCode, List<string> Lines)> StreamToolAsync(SparksCompileRequest request, SparksRunOutput output,
        IReadOnlyList<string> arguments, bool passOutput, CancellationToken cancellationToken)
    {
        // stdout 콜백은 한 스레드에서 차례로 오고, 목록은 프로세스가 끝난 뒤(await 뒤)에만 읽는다.
        var lines = new List<string>();
        ProcessResult result = await ProcessRunner.RunAsync(new(request.Tool, arguments, request.Project, Timeout: ToolTimeout,
            StandardOutputEncoding: new UTF8Encoding(false), StandardErrorEncoding: new UTF8Encoding(false),
            OnOutputLine: line =>
            {
                lines.Add(line);
                if (passOutput)
                {
                    output.ToolLine(line);
                }
            },
            OnErrorLine: output.ToolErrorLine), CancellationToken.None);
        cancellationToken.ThrowIfCancellationRequested();
        return (result.ExitCode, lines);
    }

    /// <summary>
    /// JSON 모드 도구 출력의 <c>build</c> result 객체로 단계 줄을 만든다(32.114절 b-D3 — 글 모드 <see cref="StepLine"/>과 같은 문장). result 줄이
    /// 없거나 <c>written</c>·<c>modules</c>·<c>program</c>이 없으면 계약 위반 예외다.
    /// </summary>
    public static string StepLineFromResult(IReadOnlyList<string> toolLines, long milliseconds, long discovery)
    {
        JsonElement result = ToolResult(toolLines, "build");
        if (!result.TryGetProperty("written", out JsonElement written) || !result.TryGetProperty("modules", out JsonElement modules) ||
            !result.TryGetProperty("program", out JsonElement program))
        {
            throw new InvalidOperationException("The Sparks compiler did not report the written modules and the program.");
        }

        return string.Create(CultureInfo.InvariantCulture,
            $"Sparks: {WrotePrefix}{written.GetInt64()} of {modules.GetInt64()}{WroteSuffix}, {ProgramPrefix}{program.GetString()}, {milliseconds} ms " +
            $"(package discovery {discovery} ms)");
    }

    /// <summary>
    /// 은퇴가 성공했는가다(32.116절 M2): <c>ids --json</c> result가 있고 그 <c>retired</c>가 요청한 항목 수와 같아야 한다. 남은 진단으로 종료가
    /// 1이어도 성공일 수 있고, result가 없거나(거부·입출력) 일부 패키지만 쓰였으면(retired가 모자람) 실패다.
    /// </summary>
    public static bool RetireSucceeded(IReadOnlyList<string> toolLines, int requested) => RetiredCountOrNull(toolLines) == requested;

    /// <summary>
    /// <c>ids --json</c> result 객체의 <c>retired</c>다. result 줄이 없으면(항목 거부·사용법·입출력 오류 — 32.116절 M2) null이다. result가 있는데
    /// 값이 없으면 계약 위반 예외다.
    /// </summary>
    public static long? RetiredCountOrNull(IReadOnlyList<string> toolLines)
    {
        if (FindToolResult(toolLines, "ids") is not { } result)
        {
            return null;
        }

        return result.TryGetProperty("retired", out JsonElement retired) ? retired.GetInt64()
            : throw new InvalidOperationException("The Sparks compiler did not report the retired IDs.");
    }

    // 마지막 result 줄이다. 없으면 계약 위반 예외다.
    private static JsonElement ToolResult(IReadOnlyList<string> toolLines, string command) =>
        FindToolResult(toolLines, command) ?? throw new InvalidOperationException($"The Sparks compiler did not write the {command} result line.");

    // 마지막 result 줄이다(SparksTools 7.6절 — result는 끝 줄 하나다). 다른 명령의 result이거나 없으면 null이다.
    private static JsonElement? FindToolResult(IReadOnlyList<string> toolLines, string command)
    {
        for (int index = toolLines.Count - 1; index >= 0; --index)
        {
            string line = toolLines[index];
            if (line.Length == 0 || line[0] != '{')
            {
                continue;
            }

            using JsonDocument document = JsonDocument.Parse(line);
            JsonElement root = document.RootElement;
            if (root.TryGetProperty("kind", out JsonElement kind) && kind.GetString() == "result")
            {
                if (!root.TryGetProperty("command", out JsonElement named) || named.GetString() != command)
                {
                    return null;
                }

                return root.Clone();
            }
        }

        return null;
    }

    /// <summary>
    /// 성공한 도구 출력의 <c>wrote K of M modules</c>·<c>program changed|unchanged</c> 줄로 단계 줄을 만든다(32.83절 d-D8). milliseconds는 도구
    /// 시간, discovery는 패키지 뿌리 찾기 시간이다(2 s 측정의 구간 — 32.88절). 두 줄이 없으면 계약 위반 예외다.
    /// </summary>
    public static string StepLine(string toolOutput, long milliseconds, long discovery)
    {
        string? wrote = null;
        string? program = null;
        foreach (string raw in toolOutput.Split('\n'))
        {
            string line = raw.TrimEnd('\r');
            if (line.StartsWith(WrotePrefix, StringComparison.Ordinal) && line.EndsWith(WroteSuffix, StringComparison.Ordinal))
            {
                wrote = line;
            }
            else if (line is ProgramPrefix + "changed" or ProgramPrefix + "unchanged")
            {
                program = line;
            }
        }

        if (wrote is null || program is null)
        {
            throw new InvalidOperationException("The Sparks compiler did not report the written modules and the program.");
        }

        return string.Create(CultureInfo.InvariantCulture, $"Sparks: {wrote}, {program}, {milliseconds} ms (package discovery {discovery} ms)");
    }
}
