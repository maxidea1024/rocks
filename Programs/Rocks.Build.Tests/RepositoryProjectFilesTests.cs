using Rocks.Build;
using Rocks.Build.Cli;
using Rocks.Build.Rules;

/// <summary>
/// 실제 저장소의 규칙으로 VS 프로젝트 모델을 만든다(Docs/Design/ProjectFiles.ko.md 6.2·8.1절). 시험용 타깃으로는 규칙 로드가 실제 타깃을 감싸거나 바꾸는
/// 것을 볼 수 없다. 모든 타깃의 정의 파일을 찾는 것은 모든 호스트에서, 모델까지 만드는 것은 Windows에서 본다(<c>projectfiles --model-only on</c>과 같다).
/// </summary>
internal static class RepositoryProjectFilesTests
{
    public static async Task RunAsync(NativeBuildRequest request, string root, string? repository, Action<string> pass)
    {
        if (repository is null)
        {
            Console.WriteLine("SKIP repository project files: the repository root was not found (--root).");
            return;
        }

        string rules = Path.Combine(AppContext.BaseDirectory, "Rocks.Engine.Rules.dll");
        IReadOnlyList<TargetRules> targets = RuleLoader.LoadAll(rules, new BuildContext(repository, Path.Combine(root, "project-files"), request.Toolchain.Platform,
            request.Toolchain.Architecture, NativeConfiguration.Debug)).Targets;
        IReadOnlyDictionary<string, (string Directory, string Name)> definitions = TargetDefinitions.Find(repository, targets);
        Check(targets.Count != 0 && targets.All(target => File.Exists(Path.Combine(definitions[target.Name].Directory, definitions[target.Name].Name + ".Target.cs"))),
            "every repository target has a definition file");
        Check(targets.Any(target => target.GetType() != target.RuleType), "the repository has a target that the rule loader wraps, so this test covers it");
        pass($"repository project files: the rule files of {targets.Count} targets");

        if (!OperatingSystem.IsWindows())
        {
            return;
        }

        int code = await ProjectFilesCommand.RunAsync(["--root", repository, "--rules", rules, "--model-only", "on"], CancellationToken.None);
        Check(code == 0, "the Visual Studio project model of the repository has mismatches (see above)");
        pass("repository project files: the Visual Studio project model of every target");
    }

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
