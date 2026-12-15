using Rocks.Build.Descriptors;

namespace Rocks.Build.Cli;

/// <summary>
/// <c>sparks</c> 명령이다(Docs/Design/ScriptRuntime/33-EI6d.ko.md 32.86절 e2-D9): 편집기 저장 경로가 게임 프로젝트의 Sparks 단계만 돈다. native
/// 빌드·규칙 컴파일·메타 단계를 하지 않는다. 출력은 <c>game</c>과 같은 기본 출력이고, 그 게임 schema 폴더(<c>Metadata</c>)가 있어야 한다.
/// <code>Rocks.Build.Cli sparks --project &lt;폴더&gt; [--sdk &lt;폴더&gt;] [--target &lt;이름&gt;] [--configuration &lt;구성&gt;]</code>
/// </summary>
internal static class SparksCommand
{
    public const string Name = "sparks";

    /// <summary>받는 옵션이다.</summary>
    public static readonly HashSet<string> Options = new(["sdk", "project", "target", "configuration"], StringComparer.Ordinal);

    public static async Task<int> RunAsync(Dictionary<string, string> options, CancellationToken cancellationToken)
    {
        // --sdk가 없으면 game처럼 .rocksproject의 SDK 연결로 고른다(편집기는 자기 SDK 뿌리를 준다).
        await InstalledSdk.ResolveSdkOptionAsync(options, cancellationToken);
        string sdk = PathSpelling.OnDisk(Path.GetFullPath(options["sdk"]));
        string project = PathSpelling.OnDisk(Path.GetFullPath(options["project"]));
        NativeConfiguration configuration = BuildCommand.Configuration(options);
        string target = options.GetValueOrDefault("target") ?? GameProjectLayout.DefaultTarget(project);
        string output = Path.GetFullPath(GameProjectLayout.DefaultOutput(project, target, configuration));
        // 엔진 schema 변형은 Editor 타깃(<프로젝트>Editor — game이 이름을 강제한다)이면 Editor다.
        bool editor = string.Equals(target, GamePlanning.EditorTargetName(ReadDescriptor(project)), StringComparison.Ordinal);
        // 같은 출력을 쓰는 다른 호출(game 빌드의 메타 게시, clean)과 겹치지 않게 출력 호출 잠금을 잡는다. 기다리지 않는다: 잡혀 있으면 이번 저장은
        // 실패하고 다음 저장이 다시 돈다(32.88절).
        SparksCompileRunner.RequireGameSchema(output);
        await using FileStream held = OutputInvocationLock.TryAcquire(output) ??
            throw new IOException($"{output}: another build or clean is using the game output; save again after it finishes.");
        return await SparksCompileRunner.RunAsync(new(project, output, sdk, SparksCompileRunner.SdkTool(sdk),
            SparksCompileRunner.SdkSchemaFolder(sdk, configuration, editor), EditorSave: true, SparksCompileRunner.IssuesIds(configuration)), cancellationToken);
    }

    private static ProjectDescriptor ReadDescriptor(string project)
    {
        string[] files = Directory.GetFiles(project, "*" + DescriptorReader.ProjectExtension, SearchOption.TopDirectoryOnly);
        return files.Length == 1 ? DescriptorReader.ReadProject(files[0])
            : throw new ArgumentException($"The game project root must contain exactly one {DescriptorReader.ProjectExtension} file (found {files.Length}).");
    }
}
