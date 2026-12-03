namespace Rocks.Tooling.Checks;

public static partial class PolicyChecks
{
    private static readonly string[] SourceModuleRoots =
    [
        "Core/Source", "Engine/Source", "Engine/Plugins"
    ];

    /// <summary>모듈 소스 경로에서 소유 모듈을 찾지 못하면 정책 검사가 빠지지 않도록 오류를 낸다.</summary>
    public static IReadOnlyList<CheckFailure> ModuleSourceOwnership(string root, ModuleSourceCatalog catalog)
    {
        List<CheckFailure> failures = [];
        foreach (string path in NativeSources(root, SourceModuleRoots))
        {
            string relative = Relative(root, path);
            PluginPathKind pluginPath = relative.StartsWith("Engine/Plugins/", StringComparison.Ordinal)
                ? catalog.PluginPath(relative) : PluginPathKind.Unknown;
            if ((relative.StartsWith("Core/Source/ThirdParty/", StringComparison.Ordinal) ||
                 relative.StartsWith("Engine/Source/ThirdParty/", StringComparison.Ordinal)) ||
                (relative.StartsWith("Engine/Plugins/", StringComparison.Ordinal) && pluginPath != PluginPathKind.Source &&
                 (pluginPath == PluginPathKind.Other || !LooksLikePluginModuleSource(relative))))
            {
                continue;
            }

            // TestSupport는 모듈이 아니라 시험 실행 파일에 편입되는 기존 지원 코드다.
            if (relative.StartsWith("Core/Source/Developer/TestSupport/", StringComparison.Ordinal))
            {
                continue;
            }

            if (catalog.Find(relative) is null)
            {
                failures.Add(new(relative, 0, "module-source-owner", "source file has no owning module in the validated rule catalog"));
            }
        }

        return failures;
    }

    private static bool LooksLikePluginModuleSource(string relative)
    {
        string[] parts = relative.Split('/');
        for (int index = 2; index + 2 < parts.Length; ++index)
        {
            if (parts[index] == "Source")
            {
                return true;
            }
        }

        return false;
    }
}
