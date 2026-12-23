using System.Text.RegularExpressions;

namespace Rocks.Tooling.Checks;

public static partial class PolicyChecks
{
    private const string ModuleTypeForwardingRule = "module-type-forwarding";

    private static readonly Regex ModuleTypeOverride = Pattern("\\boverride\\s+ModuleType\\s+ModuleType\\b");

    private static readonly Regex ConfigureOverride = Pattern("\\boverride\\s+NativeModuleInput\\s+Configure\\s*\\(");

    private static readonly Regex ModuleTypeForwarded = Pattern("\\bbase\\s*\\.\\s*Configure\\s*\\(|\\bType\\s*=\\s*ModuleType\\b");

    /// <summary>
    /// 규칙이 선언한 모듈 종류가 빌드 입력까지 가는지 본다(rule id module-type-forwarding, BuildTargets 3.7절 BS7a). <c>ModuleType</c>을
    /// 재정의한 규칙이 <c>Configure</c>에서 입력을 새로 만들면서 <c>Type</c>을 넣지 않으면 조용히 <c>Runtime</c>이 되어, 이를테면
    /// <c>ClientOnly</c> 모듈이 Server 타깃에 링크된다. <c>base.Configure</c>에서 시작하거나 <c>Type = ModuleType</c>을 적어야 한다.
    /// 주석·문자열을 지운 텍스트에서 찾는다.
    /// </summary>
    public static IReadOnlyList<CheckFailure> ModuleTypeForwarding(string root)
    {
        List<CheckFailure> failures = [];
        foreach (string path in Files(root, ["Core", "Engine", "Programs"]).Where(path => path.EndsWith(".Build.cs", StringComparison.Ordinal)))
        {
            string code = WithoutCommentsAndLiterals(File.ReadAllText(path, StrictUtf8));
            if (ModuleTypeOverride.IsMatch(code) && ConfigureOverride.IsMatch(code) && !ModuleTypeForwarded.IsMatch(code))
            {
                failures.Add(new(Relative(root, path), 0, ModuleTypeForwardingRule,
                    "these rules declare a ModuleType but build their input without it; start from base.Configure or set 'Type = ModuleType'"));
            }
        }

        return failures;
    }
}
