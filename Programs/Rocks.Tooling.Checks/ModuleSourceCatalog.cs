using Rocks.Build.Rules;

namespace Rocks.Tooling.Checks;

internal enum PluginPathKind { Unknown, Source, Other }

/// <summary>검증된 모듈 경로를 기준으로 소스 파일의 소유자와 모듈 직속 영역을 찾는다.</summary>
public sealed class ModuleSourceCatalog
{
    private readonly Dictionary<string, string> modules;
    private readonly HashSet<string> pluginRoots;

    /// <summary>저장소 상대 모듈 디렉터리와 모듈 이름으로 불변 색인을 만든다.</summary>
    public ModuleSourceCatalog(IEnumerable<(string Directory, string Module)> entries, IEnumerable<string>? pluginDirectories = null)
    {
        modules = new Dictionary<string, string>(OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);
        pluginRoots = new HashSet<string>(OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);
        if (pluginDirectories is not null)
        {
            foreach (string directory in pluginDirectories)
            {
                pluginRoots.Add(directory.Replace('\\', '/').TrimEnd('/'));
            }
        }

        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach ((string directory, string module) in entries)
        {
            string path = directory.Replace('\\', '/');
            if (string.IsNullOrWhiteSpace(path) || string.IsNullOrWhiteSpace(module) || Path.IsPathRooted(path) ||
                path.Split('/').Any(part => part is "" or "." or ".."))
            {
                throw new ArgumentException($"Invalid module source entry: '{directory}', '{module}'.");
            }

            if (!names.Add(module) || !modules.TryAdd(path, module))
            {
                throw new ArgumentException($"Duplicate module name or source directory: '{module}', '{path}'.");
            }
        }
    }

    /// <summary>규칙 로더의 모듈과 플러그인 기술자에서 정책 대상 영역을 구성한다.</summary>
    public static ModuleSourceCatalog FromRules(string root, LoadedRuleSet rules)
    {
        var catalog = new ModuleSourceCatalog(rules.Modules
            .Where(input => !input.ThirdParty && input.ModuleDirectory is not null && IsModuleDirectory(input.ModuleDirectory))
            .Select(input => (input.ModuleDirectory!, input.Name)),
            rules.Plugins.Select(plugin => Path.GetRelativePath(root, plugin.RootDirectory)));
        // TestSupport는 빌드 모듈이 아니지만 기존 정책에서 공개·비공개 영역을 검사한다.
        catalog.modules.TryAdd("Core/Source/Developer/TestSupport", "TestSupport");
        return catalog;
    }

    internal PluginPathKind PluginPath(string relative)
    {
        string path = relative.Replace('\\', '/');
        int end = path.LastIndexOf('/');
        while (end >= 0)
        {
            string directory = path[..end];
            if (pluginRoots.Contains(directory))
            {
                StringComparison comparison = OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
                return path.StartsWith(directory + "/Source/", comparison) ? PluginPathKind.Source : PluginPathKind.Other;
            }

            end = directory.LastIndexOf('/');
        }

        return PluginPathKind.Unknown;
    }

    /// <summary>파일을 소유하는 가장 가까운 모듈과 그 모듈 바로 아래의 폴더를 반환한다.</summary>
    public (string Module, string Folder)? Find(string relative)
    {
        var location = Locate(relative);
        return location is null ? null : (location.Value.Module, location.Value.Folder);
    }

    /// <summary>소유 모듈, 직속 영역과 모듈 디렉터리를 반환한다.</summary>
    public (string Module, string Folder, string Directory)? Locate(string relative)
    {
        string path = relative.Replace('\\', '/');
        if (Path.IsPathRooted(path) || path.Split('/').Any(part => part is "" or "." or ".."))
        {
            return null;
        }

        int end = path.LastIndexOf('/');
        while (end >= 0)
        {
            string directory = path[..end];
            if (modules.TryGetValue(directory, out string? module))
            {
                int next = path.IndexOf('/', end + 1);
                string folder = next < 0 ? path[(end + 1)..] : path[(end + 1)..next];
                if (OperatingSystem.IsWindows())
                {
                    folder = folder.Equals("Public", StringComparison.OrdinalIgnoreCase) ? "Public" :
                        folder.Equals("Private", StringComparison.OrdinalIgnoreCase) ? "Private" :
                        folder.Equals("Tests", StringComparison.OrdinalIgnoreCase) ? "Tests" : folder;
                }

                return (module, folder, directory);
            }

            end = directory.LastIndexOf('/');
        }

        return null;
    }

    private static bool IsModuleDirectory(string directory)
    {
        string path = directory.Replace('\\', '/');
        return path.StartsWith("Core/Source/", StringComparison.Ordinal) || path.StartsWith("Engine/Source/", StringComparison.Ordinal) ||
            path.StartsWith("Engine/Plugins/", StringComparison.Ordinal);
    }
}
