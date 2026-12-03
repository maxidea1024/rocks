using Rocks.Build;
using Rocks.Build.Rules;
using Rocks.Tooling.Checks;

namespace Rocks.ToolTests;

// 정책 fixture는 규칙 어셈블리 없이 가상의 파일만 만든다. 시험마다 소유 영역을 명시한다.
internal static class PolicyTestCatalog
{
    internal static ModuleSourceCatalog ForModules(params string[] directories) =>
        new(directories.Select(directory => (directory, Path.GetFileName(directory))));

    internal static ModuleSourceCatalog ForRepository(string root)
    {
        string rulesPath = ReleaseExclusion.DefaultRulesAssembly(root);
        var context = new BuildContext(root, Path.Combine(root, "out", "policy-test"), NativePlatform.Windows,
            NativeArchitecture.X64, NativeConfiguration.Debug);
        return ModuleSourceCatalog.FromRules(root, RuleLoader.LoadAll(rulesPath, context));
    }

}
