using System.Diagnostics;
using System.Globalization;
using System.Text;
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
    /// 설치 SDK의 엔진 binding schema 폴더다. Game 변형은 <c>Configurations/&lt;구성&gt;/Sparks/Schema/</c>, Editor 변형은
    /// <c>Configurations/&lt;구성&gt;/Editor/Sparks/Schema/</c>다(32.86절 — SDK 변형 배치와 같다).
    /// </summary>
    public static string SdkSchemaFolder(string sdk, NativeConfiguration configuration, bool editor)
    {
        string root = Path.Combine(sdk, SdkAssembly.ConfigurationsDirectory, configuration.ToString());
        return editor ? Path.Combine(root, InstalledSdk.EditorDirectory, SparksDirectory, SchemaDirectory) : Path.Combine(root, SparksDirectory, SchemaDirectory);
    }

    /// <summary>구성이 발급 대기 ID를 발급하는가다. 출시 구성(Release)만 발급하지 않는다(대기면 실패 — 32.83절 d-D4).</summary>
    public static bool IssuesIds(NativeConfiguration configuration) => configuration != NativeConfiguration.Release;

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
    /// SparksCli 인자다: <c>build</c>, schema 폴더마다 <c>--schema</c>, <c>--out</c>, <c>--program</c>, (issueIds면) <c>--issue-ids</c>, 패키지 뿌리.
    /// </summary>
    public static IReadOnlyList<string> Arguments(string output, IReadOnlyList<string> schemas, bool issueIds, IReadOnlyList<string> roots)
    {
        var arguments = new List<string> { "build" };
        foreach (string schema in schemas)
        {
            arguments.AddRange(["--schema", schema]);
        }

        arguments.AddRange(["--out", ModulesFolder(output), "--program", ProgramFile(output)]);
        if (issueIds)
        {
            arguments.Add("--issue-ids");
        }

        arguments.AddRange(roots);
        return arguments;
    }

    /// <summary>
    /// 단계를 돈다. 반환값은 0(성공 — 패키지가 없고 목록도 없으면 도구 없이 성공) 또는 1(도구 실패 — 도구 출력을 그대로 냈다)이다. 도구·SDK
    /// schema가 없거나 편집기 저장 경로의 게임 schema 폴더가 없으면 예외다(건너뛰지 않는다).
    /// </summary>
    public static async Task<int> RunAsync(SparksCompileRequest request, CancellationToken cancellationToken)
    {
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
            Console.WriteLine($"Sparks: no packages in {request.Project}");
            // Sparks를 쓴 적 없는 프로젝트는 도구·schema가 필요 없다. 목록이 있으면 빈 프로그램으로 비운다(32.86절 e2-D3).
            if (!File.Exists(ProgramFile(request.Output)))
            {
                return 0;
            }

            RequireTool(request.Tool);
            return await RunToolAsync(request, Arguments(request.Output, schemas, false, roots), discovery, cancellationToken);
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
            Console.WriteLine("Sparks: no literal dictionary; Tag, Action, CVar and Asset literals are checked when the module links");
        }

        return await RunToolAsync(request, Arguments(request.Output, schemas, request.IssueIds, roots), discovery, cancellationToken);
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
            throw new InvalidOperationException($"The Sparks compiler was not found at {tool}; build the SparksCli target (Development).");
        }
    }

    // 도구를 끝까지 기다린다: 취소 토큰을 넘기지 않아 잠금을 쥔 도구를 죽이지 않고, 끝난 뒤에 취소를 알린다(d-D5).
    private static async Task<int> RunToolAsync(SparksCompileRequest request, IReadOnlyList<string> arguments, long discovery,
        CancellationToken cancellationToken)
    {
        long start = Stopwatch.GetTimestamp();
        ProcessResult result = await ProcessRunner.RunAsync(new(request.Tool, arguments, request.Project, Timeout: ToolTimeout,
            StandardOutputEncoding: new UTF8Encoding(false), StandardErrorEncoding: new UTF8Encoding(false)), CancellationToken.None);
        long milliseconds = (long)Stopwatch.GetElapsedTime(start).TotalMilliseconds;
        Console.Write(result.StdOut);
        Console.Error.Write(result.StdErr);
        cancellationToken.ThrowIfCancellationRequested();
        if (result.ExitCode != 0)
        {
            Console.WriteLine($"Sparks: compile failed (exit {result.ExitCode}), {milliseconds} ms");
            return 1;
        }

        Console.WriteLine(StepLine(result.StdOut, milliseconds, discovery));
        return 0;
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
