using Rocks.Build.Descriptors;

namespace Rocks.Build.Cli;

/// <summary>
/// <c>sparks</c> 명령이다(Docs/Design/ScriptRuntime/33-EI6d.ko.md 32.86절 e2-D9): 편집기 저장 경로가 게임 프로젝트의 Sparks 단계만 돈다. native
/// 빌드·규칙 컴파일·메타 단계를 하지 않는다. 출력은 <c>game</c>과 같은 기본 출력이고, 그 게임 schema 폴더(<c>Metadata</c>)가 있어야 한다.
/// <code>Rocks.Build.Cli sparks --project &lt;폴더&gt; [--sdk &lt;폴더&gt;] [--target &lt;이름&gt;] [--configuration &lt;구성&gt;] [--format text|json]
///     [--retire-ids &lt;kind&gt;:&lt;키&gt;[,&lt;kind&gt;:&lt;키&gt;...]]</code>
/// <c>--format json</c>이면 표준 출력이 JSON Lines다(36-EI6f4.ko.md 32.114절 b-D3 — 처리되지 않은 예외도 <c>log</c> error 한 줄과 종료 1).
/// <c>--retire-ids</c>는 compile 앞에 그 안정 ID를 은퇴한다(b-D4).
/// </summary>
internal static class SparksCommand
{
    public const string Name = "sparks";

    /// <summary>받는 옵션이다.</summary>
    public static readonly HashSet<string> Options = new(["sdk", "project", "target", "configuration", FormatOption, RetireIdsOption], StringComparer.Ordinal);

    private const string FormatOption = "format";
    private const string RetireIdsOption = "retire-ids";
    private const string TextFormat = "text";
    private const string JsonFormat = "json";

    // 은퇴 항목의 kind다(SparksTools 7.6절 — manifest 항목 종류).
    private static readonly string[] RetireKinds = ["type", "field", "subobject", "enumCase"];

    public static async Task<int> RunAsync(Dictionary<string, string> options, CancellationToken cancellationToken)
    {
        bool json = Format(options);
        if (!json)
        {
            return await RunBodyAsync(options, json, cancellationToken);
        }

        try
        {
            return await RunBodyAsync(options, json, cancellationToken);
        }
        catch (OperationCanceledException)
        {
            throw;
        }
        catch (Exception error)
        {
            // 편집기는 stderr를 stdout에 합쳐 받으므로 JSON 모드의 실패도 JSON 한 줄이다(b-D3).
            Console.WriteLine(SparksRunOutput.LogLine("error", error.Message));
            return 1;
        }
    }

    /// <summary><c>--format</c> 값이 json인가다. text·json이 아니면 인자 오류다.</summary>
    public static bool Format(IReadOnlyDictionary<string, string> options)
    {
        string format = options.GetValueOrDefault(FormatOption) ?? TextFormat;
        return format switch
        {
            TextFormat => false,
            JsonFormat => true,
            _ => throw new ArgumentException($"Option --{FormatOption} takes {TextFormat} or {JsonFormat}, not '{format}'.")
        };
    }

    /// <summary>
    /// <c>--retire-ids</c> 값을 항목으로 나눈다(쉼표 구분 — b-D1). 빈 항목, <c>&lt;kind&gt;:&lt;키&gt;</c> 모양이 아니거나 kind가
    /// type·field·subobject·enumCase가 아닌 항목, 같은 항목 두 번은 인자 오류다. 옵션이 없으면 빈 목록이다.
    /// </summary>
    public static IReadOnlyList<string> RetireIds(IReadOnlyDictionary<string, string> options)
    {
        if (!options.TryGetValue(RetireIdsOption, out string? value))
        {
            return [];
        }

        var entries = new List<string>();
        var seen = new HashSet<string>(StringComparer.Ordinal);
        foreach (string entry in value.Split(','))
        {
            int colon = entry.IndexOf(':', StringComparison.Ordinal);
            if (colon <= 0 || colon == entry.Length - 1 || !RetireKinds.Contains(entry[..colon], StringComparer.Ordinal))
            {
                throw new ArgumentException($"Option --{RetireIdsOption} takes <kind>:<key> entries separated by commas, where the kind is " +
                    $"{string.Join(", ", RetireKinds)}; '{entry}' is not one.");
            }

            if (!seen.Add(entry))
            {
                throw new ArgumentException($"Option --{RetireIdsOption} names {entry} twice.");
            }

            entries.Add(entry);
        }

        return entries;
    }

    /// <summary>
    /// 엔진 schema 변형이다. Editor 타깃(<c>&lt;프로젝트&gt;Editor</c> — game이 이름을 강제한다)이면 Editor, 게임 타깃이면 Game이다. 이 명령은 규칙을
    /// 컴파일하지 않아 다른 타깃의 종류를 모르므로 인자 오류로 거부한다(Client·Server 출력을 다시 컴파일하면 뺀 코드가 되살아난다 —
    /// Docs/Design/BuildTargets 3.7절).
    /// </summary>
    public static SdkVariant Variant(string target, string gameTarget, string editorTarget) =>
        string.Equals(target, editorTarget, StringComparison.Ordinal) ? SdkVariant.Editor
        : string.Equals(target, gameTarget, StringComparison.Ordinal) ? SdkVariant.Game
        : throw new ArgumentException($"The {Name} command compiles for the game target {gameTarget} or the editor target {editorTarget}, not {target}. " +
            "Build other targets with the game command.");

    private static async Task<int> RunBodyAsync(Dictionary<string, string> options, bool json, CancellationToken cancellationToken)
    {
        IReadOnlyList<string> retireIds = RetireIds(options);
        // --sdk가 없으면 game처럼 .rocksproject의 SDK 연결로 고른다(편집기는 자기 SDK 뿌리를 준다).
        await InstalledSdk.ResolveSdkOptionAsync(options, cancellationToken);
        string sdk = PathSpelling.OnDisk(Path.GetFullPath(options["sdk"]));
        string project = PathSpelling.OnDisk(Path.GetFullPath(options["project"]));
        NativeConfiguration configuration = BuildCommand.Configuration(options);
        string target = options.GetValueOrDefault("target") ?? GameProjectLayout.DefaultTarget(project);
        string output = Path.GetFullPath(GameProjectLayout.DefaultOutput(project, target, configuration));
        SdkVariant variant = Variant(target, GameProjectLayout.DefaultTarget(project), GamePlanning.EditorTargetName(ReadDescriptor(project)));
        // 같은 출력을 쓰는 다른 호출(game 빌드의 메타 게시, clean)과 겹치지 않게 출력 호출 잠금을 잡는다. 기다리지 않는다: 잡혀 있으면 이번 저장은
        // 실패하고 다음 저장이 다시 돈다(32.88절). 은퇴도 같은 잠금 안에서 compile 앞에 돈다(b-D4).
        SparksCompileRunner.RequireGameSchema(output);
        await using FileStream held = OutputInvocationLock.TryAcquire(output) ??
            throw new IOException($"{output}: another build or clean is using the game output; save again after it finishes.");
        return await SparksCompileRunner.RunAsync(new(project, output, sdk, SparksCompileRunner.SdkTool(sdk),
            SparksCompileRunner.SdkSchemaFolder(sdk, configuration, variant), EditorSave: true, SparksCompileRunner.IssuesIds(configuration),
            SparksCompileRunner.KeepsLocals(configuration), json,
            retireIds, Declarations: SparksCompileRunner.KeepsDeclarations(output, configuration)), cancellationToken);
    }

    private static ProjectDescriptor ReadDescriptor(string project)
    {
        string[] files = Directory.GetFiles(project, "*" + DescriptorReader.ProjectExtension, SearchOption.TopDirectoryOnly);
        return files.Length == 1 ? DescriptorReader.ReadProject(files[0])
            : throw new ArgumentException($"The game project root must contain exactly one {DescriptorReader.ProjectExtension} file (found {files.Length}).");
    }
}
