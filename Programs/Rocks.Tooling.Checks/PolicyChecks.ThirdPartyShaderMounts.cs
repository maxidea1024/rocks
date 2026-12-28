using System.Text.RegularExpressions;
using Rocks.Tooling.Common;

namespace Rocks.Tooling.Checks;

public static partial class PolicyChecks
{
    /// <summary>C++ 서드파티 셰이더 mount 표(<c>EngineThirdPartyShaderDirectories</c>)가 있는 헤더의 저장소 상대 경로다.</summary>
    public const string ShaderSourceTreeHeader = "Engine/Source/Developer/ShaderCompiler/Public/ShaderCompiler/ShaderSourceTree.h";

    // 표 항목 {"/ThirdParty/<이름>", "<엔진 폴더 기준 디렉터리>"}이다. 긴 경로는 clang-format이 이어진 문자열로 나누므로
    // 둘째 자리는 이어진 문자열을 모두 받아 합친다(C++의 문자열 이어 붙이기와 같다).
    private static readonly Regex ThirdPartyShaderMountEntry = Pattern("\\{\\s*\"(/ThirdParty/[^\"]*)\"\\s*,\\s*(?:\"([^\"]*)\"\\s*)+\\}");

    /// <summary>
    /// 엔진 서드파티 셰이더 mount 표(<see cref="ShaderSourceTreeHeader"/>의 <c>EngineThirdPartyShaderDirectories</c>)가 패키징 목록
    /// <see cref="EngineThirdPartyShaderSources.Directories"/>와 같은 순서·같은 경로인지 본다(rule id <c>third-party</c>,
    /// Docs/Design/ShaderSystem 11절 SC2). 항목마다 가상 루트 이름이 디렉터리의 라이브러리 폴더 이름
    /// (<c>Source/ThirdParty/&lt;이름&gt;/…</c>)과 같고, 디렉터리가 엔진 폴더 아래에 있어야 한다. 헤더가 없는 저장소(시험 fixture)는 건너뛴다.
    /// </summary>
    private static void CheckThirdPartyShaderMounts(string root, List<CheckFailure> failures)
    {
        string header = Path.Combine(root, ShaderSourceTreeHeader);
        if (!File.Exists(header))
        {
            return;
        }

        string text = File.ReadAllText(header);
        List<(string VirtualRoot, string Directory, int Line)> entries = [];
        foreach (Match match in ThirdPartyShaderMountEntry.Matches(text))
        {
            entries.Add((match.Groups[1].Value, string.Concat(match.Groups[2].Captures.Select(part => part.Value)), 1 + text.AsSpan(0, match.Index).Count('\n')));
        }

        IReadOnlyList<string> packaged = EngineThirdPartyShaderSources.Directories;
        if (!entries.Select(entry => entry.Directory).SequenceEqual(packaged, StringComparer.Ordinal))
        {
            failures.Add(new(ShaderSourceTreeHeader, 0, "third-party",
                "EngineThirdPartyShaderDirectories must list the same directories in the same order as " +
                $"EngineThirdPartyShaderSources.Directories (header: [{string.Join(", ", entries.Select(entry => entry.Directory))}], " +
                $"packaging: [{string.Join(", ", packaged)}])"));
        }

        const string libraryPrefix = "Source/ThirdParty/";
        foreach ((string virtualRoot, string directory, int line) in entries)
        {
            string name = virtualRoot["/ThirdParty/".Length..];
            if (!directory.StartsWith(libraryPrefix + name + "/", StringComparison.Ordinal))
            {
                failures.Add(new(ShaderSourceTreeHeader, line, "third-party",
                    $"'{virtualRoot}' must mount a directory of the library {libraryPrefix}{name} (found '{directory}')"));
            }
            else if (!Directory.Exists(Path.Combine(root, "Engine", directory)))
            {
                failures.Add(new(ShaderSourceTreeHeader, line, "third-party", $"'{virtualRoot}' mounts a missing directory Engine/{directory}"));
            }
        }
    }
}
