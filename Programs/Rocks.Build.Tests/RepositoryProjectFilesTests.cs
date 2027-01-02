using Rocks.Build;
using Rocks.Build.Cli;
using Rocks.Build.Descriptors;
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
        LoadedRuleSet loaded = RuleLoader.LoadAll(rules, new BuildContext(repository, Path.Combine(root, "project-files"), request.Toolchain.Platform,
            request.Toolchain.Architecture, NativeConfiguration.Debug));
        IReadOnlyList<TargetRules> targets = loaded.Targets;
        IReadOnlyDictionary<string, (string Directory, string Name)> definitions = TargetDefinitions.Find(repository, targets);
        Check(targets.Count != 0 && targets.All(target => File.Exists(Path.Combine(definitions[target.Name].Directory, definitions[target.Name].Name + ".Target.cs"))),
            "every repository target has a definition file");
        Check(targets.Any(target => target.GetType() != target.RuleType), "the repository has a target that the rule loader wraps, so this test covers it");
        pass($"repository project files: the rule files of {targets.Count} targets");

        CheckLaunchPrograms(targets);
        pass("repository test targets: the Launch test programs");

        CheckEditorPluginModules(loaded, repository, request.Toolchain.Platform);
        pass("repository targets: the texture graph plugin is in the editor and in no game");

        if (!OperatingSystem.IsWindows())
        {
            return;
        }

        int code = await ProjectFilesCommand.RunAsync(["--root", repository, "--rules", rules, "--model-only", "on"], CancellationToken.None);
        Check(code == 0, "the Visual Studio project model of the repository has mismatches (see above)");
        pass("repository project files: the Visual Studio project model of every target");
    }

    // 시험 타깃은 Launch 시험 프로그램을 모두 만든다(Modular는 동반 타깃으로 — 내장 진입 프로그램은 없다). 빠지면 하니스가 그 시험을 등록하지
    // 않으므로(Docs/Design/BuildTargets 3.8절 BS8d7) 여기서 막는다. EditorTests만 만들지 않는다.
    private static void CheckLaunchPrograms(IReadOnlyList<TargetRules> targets)
    {
        string[] programs = ["LaunchProbe", "LaunchWindowedProbe", "LaunchEmbeddedHost"];
        string[] modularPrograms = ["LaunchProbeModular", "LaunchWindowedProbeModular"];
        TargetRules[] tests = [.. targets.Where(target => target.TestExecutable is not null)];
        Check(tests.Any(target => target.Name == "EditorTests"), "the repository has the EditorTests target");
        foreach (TargetRules target in tests)
        {
            bool modular = target.LinkType == NativeLinkType.Modular;
            int built = modular ? target.TestPrograms.Intersect(modularPrograms).Count() : target.Modules.Intersect(programs).Count();
            int expected = target.Name == "EditorTests" ? 0 : modular ? modularPrograms.Length : programs.Length;
            Check(built == expected, $"test target {target.Name} builds {built} Launch test programs, expected {expected}");
        }
    }

    // 텍스처 그래프 플러그인의 모듈은 에디터에는 모두 있고 게임과 서버에는 하나도 없다(Docs/Design/TextureGraph.ko.md 10.7절). 기본으로 켜진
    // 플러그인이라 게임 타깃도 켜지만, 에디터 데이터를 요구하거나 Editor 타입이라 빠진다.
    private static void CheckEditorPluginModules(LoadedRuleSet rules, string repository, NativePlatform platform)
    {
        string[] modules = ["EditorTextureGraph", "TextureGraph", "TextureGraphGpu", "TextureGraphTools"];
        IReadOnlyList<PluginDescriptor> plugins = PluginCatalog.Discover([Path.Combine(repository, "Engine", "Plugins")]);
        foreach ((string name, string[] expected) in new[] { ("RocksStrata", modules), ("Sandbox", []), ("SandboxServer", []) })
        {
            TargetRules target = rules.Targets.Single(candidate => candidate.Name == name);
            DescriptorModuleSet set = EngineTargetPlugins.Resolve(target, rules.Modules, plugins, repository, platform, NativeConfiguration.Debug);
            Check(set.EnabledPlugins.Any(plugin => plugin.Name == "TextureGraph"), $"target {name} enables the texture graph plugin by default");
            string[] built = [.. set.Apply(rules.Modules, target.Modules).Select(module => module.Name).Intersect(modules).Order(StringComparer.Ordinal)];
            Check(built.SequenceEqual(expected), $"target {name} builds the texture graph modules [{string.Join(", ", built)}]");
        }
    }

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
