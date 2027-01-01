using System.Text.RegularExpressions;
using Rocks.Tooling.Common;

namespace Rocks.Tooling.Checks;

// 시험용 소프트웨어 장치(WARP)를 쓰는 곳을 정하는 정책이다(Docs/Design/PinnedWarp.ko.md 5절).
public static partial class PolicyChecks
{
    // 고정한 WARP를 올리는 모듈의 폴더와, 그 모듈에 의존해도 되는 시험 프로그램이다.
    private const string PinnedWarpModule = "Engine/Source/Developer/PinnedWarp/";

    private static readonly string[] PinnedWarpUsers = [PinnedWarpModule, "Programs/FoundationTests/", "Programs/Sandbox/"];

    // Developer 모듈의 Tests 폴더다. 시험 프로그램(EngineTests)에만 들어간다.
    private static readonly Regex DeveloperTests = Pattern("^Engine/Source/Developer/[^/]+/Tests/");

    private static readonly Regex PinnedWarpInclude = Pattern("#\\s*include\\s*[<\"]PinnedWarp/");

    /// <summary>
    /// 정책 <c>pinned-warp-use</c>다. 고정한 WARP는 시험만 쓰고 게임과 SDK 결과물에 들어가지 않는다. 다음을 거부한다.
    /// <list type="bullet">
    /// <item>시험 프로그램(Programs/FoundationTests·Programs/Sandbox)이 아닌 규칙이 모듈 <c>"PinnedWarp"</c>에 의존.</item>
    /// <item>PinnedWarp 모듈이 아닌 규칙이 외부 라이브러리 <c>"Direct3DWarp"</c>를 이름으로 참조(예: 재배포 목록에 파일을 더함).</item>
    /// <item>시험 프로그램과 Developer 모듈의 Tests 폴더 밖에서 <c>&lt;PinnedWarp/...&gt;</c>를 include.</item>
    /// </list>
    /// 주석은 보지 않는다. 파일이 실행 파일 옆에 복사되는 길은 manifest의 역할 <c>test</c>가 막는다(<see cref="ThirdPartyFileRole.Test"/>).
    /// </summary>
    public static IReadOnlyList<CheckFailure> PinnedWarpUse(string root)
    {
        List<CheckFailure> failures = [];
        foreach (string path in Files(root, OwnedSourceRoots).Where(path => path.EndsWith(".Build.cs", StringComparison.Ordinal)))
        {
            string relative = Relative(root, path);
            string text = WithoutComments(File.ReadAllText(path, StrictUtf8));
            if (!UnderAny(relative, PinnedWarpUsers) && text.Contains("\"PinnedWarp\"", StringComparison.Ordinal))
            {
                failures.Add(new(relative, LineOf(text, "\"PinnedWarp\""), "pinned-warp-use",
                    "only the test programs EngineTests and Sandbox may depend on PinnedWarp; games and the SDK use the WARP of Windows"));
            }

            const string library = "\"" + PinnedWarpSource.Library + "\"";
            if (!relative.StartsWith(PinnedWarpModule, StringComparison.Ordinal) && text.Contains(library, StringComparison.Ordinal))
            {
                failures.Add(new(relative, LineOf(text, library), "pinned-warp-use",
                    $"only the module PinnedWarp may name {PinnedWarpSource.Library}; its file is for tests and is never packaged"));
            }
        }

        foreach (string path in NativeSources(root, OwnedSourceRoots))
        {
            string relative = Relative(root, path);
            if (!UnderAny(relative, PinnedWarpUsers) && !DeveloperTests.IsMatch(relative))
            {
                AddMatches(relative, WithoutComments(File.ReadAllText(path, StrictUtf8)), PinnedWarpInclude, "pinned-warp-use",
                    "only the test programs and the Tests folders of Developer modules may load the pinned WARP", failures);
            }
        }

        return failures;
    }
}
