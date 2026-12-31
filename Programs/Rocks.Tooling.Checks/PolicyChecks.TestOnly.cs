using Rocks.Build;
using Rocks.Build.Rules;

namespace Rocks.Tooling.Checks;

public static partial class PolicyChecks
{
    /// <summary>시험 전용 선언 정책의 rule id다.</summary>
    public const string TestOnlyDeclarationRule = "test-only-declaration";

    // 이름이 이렇게 끝나는 모듈은 시험 전용이어야 한다.
    private const string TestFixtureModuleSuffix = "TestFixtures";

    /// <summary>
    /// 시험 전용 모듈의 선언을 검사한다(rule id test-only-declaration, Docs/Design/BuildTargets 3.3절 BD62). 규칙을 평가할 수 없는 도구
    /// (<c>text-sync</c>, 소스 정책 검사)는 <c>Build.cs</c>를 소스로 읽으므로, 저장소 규칙을 평가한 값과 소스로 읽은 값이 같아야 한다. 이름이
    /// <c>TestFixtures</c>로 끝나는 모듈은 시험 전용을 선언해야 한다. 사용 예:
    /// <c>PolicyChecks.TestOnlyDeclarations(root, ReleaseExclusion.DefaultRulesAssembly(root))</c>.
    /// </summary>
    /// <param name="root">저장소 루트.</param>
    /// <param name="rulesAssembly">규칙 어셈블리의 경로.</param>
    /// <returns>위반마다 한 항목.</returns>
    /// <exception cref="FileNotFoundException">규칙 어셈블리가 없다(먼저 <c>dotnet build Programs/Rocks.Tools.csproj</c>).</exception>
    public static IReadOnlyList<CheckFailure> TestOnlyDeclarations(string root, string rulesAssembly)
    {
        root = Path.GetFullPath(root);
        if (!File.Exists(rulesAssembly))
        {
            throw new FileNotFoundException($"rules assembly {rulesAssembly} is missing; build Programs/Rocks.Tools.csproj first", rulesAssembly);
        }

        // 선언은 규칙 클래스의 속성이라 플랫폼과 구성에 따라 달라지지 않는다.
        var context = new BuildContext(root, Path.Combine(root, "out", "policy-test-only"), NativePlatform.Windows, NativeArchitecture.X64,
            NativeConfiguration.Debug);
        return TestOnlyDeclarationFailures(root, RuleLoader.LoadAll(rulesAssembly, context).Modules);
    }

    /// <summary>
    /// 평가한 모듈들의 시험 전용 값을 규칙 소스와 견준다. 규칙 어셈블리와 떨어진 함수다(음성 대조 시험이 직접 부른다). 모듈 폴더가 없는
    /// 모듈(서드파티)은 이름만 본다.
    /// </summary>
    /// <param name="root">저장소 루트.</param>
    /// <param name="modules">규칙을 평가한 모듈들.</param>
    /// <returns>위반마다 한 항목.</returns>
    public static IReadOnlyList<CheckFailure> TestOnlyDeclarationFailures(string root, IEnumerable<NativeModuleInput> modules)
    {
        root = Path.GetFullPath(root);
        TestOnlyModules sources = new(root);
        List<CheckFailure> failures = [];
        foreach (NativeModuleInput module in modules)
        {
            string? folder = module.ModuleDirectory is string directory ? Relative(root, Path.GetFullPath(directory, root)) : null;
            string path = folder is null ? $"module {module.Name}" : $"{folder}/{Path.GetFileName(folder)}.Build.cs";
            if (folder is not null && sources.ContainsFolder(folder) != module.TestOnly)
            {
                failures.Add(new(path, 0, TestOnlyDeclarationRule, module.TestOnly
                    ? $"module {module.Name} is test only, but its rules do not say so on one line; write '{TestOnlyModules.Declaration}'"
                    : $"module {module.Name} is not test only, but its rules contain the line '{TestOnlyModules.Declaration}'"));
            }

            if (!module.TestOnly && module.Name.EndsWith(TestFixtureModuleSuffix, StringComparison.Ordinal))
            {
                failures.Add(new(path, 0, TestOnlyDeclarationRule,
                    $"module {module.Name} is named like a test fixture; declare '{TestOnlyModules.Declaration}' or rename it"));
            }
        }

        return failures;
    }
}
