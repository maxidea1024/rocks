using System.Text.RegularExpressions;
using Rocks.Tooling.Common;

namespace Rocks.Tooling.Checks;

public static partial class PolicyChecks
{
    private const string DiagnosticCodeListRule = "diagnostic-code-list";

    // 진단 코드의 목록만 담은 헤더다. 목록을 두는 이 헤더 자신은 보지 않는다.
    private const string DiagnosticCodeListHeader = "AssetRuntime/AssetDiagnosticCode.h";
    private const string DiagnosticCodeListPath = "Engine/Source/Runtime/AssetRuntime/Public/" + DiagnosticCodeListHeader;

    private static readonly Regex DiagnosticCodeName = new(@"\bAssetDiagnosticCode\s*::\s*(?<name>\w+)", RegexOptions.CultureInvariant,
        RegexLimits.MatchTimeout);

    // 이름을 다른 표기로 들여오는 선언이다: using C = AssetDiagnosticCode; 와 using enum AssetDiagnosticCode;
    private static readonly Regex DiagnosticCodeAlias = new(@"\busing\s+(?:enum\b|\w+\s*=)\s*(?:::\s*)?(?:\w+\s*::\s*)*AssetDiagnosticCode\s*;",
        RegexOptions.CultureInvariant, RegexLimits.MatchTimeout);

    // 공개 헤더에서는 따옴표 include도 본다. 그 밖의 파일은 꺾쇠로 직접 include해야 한다.
    private static readonly Regex DiagnosticCodeListInclude = new(
        @"^[ \t]*#[ \t]*include[ \t]*(?:<" + Regex.Escape(DiagnosticCodeListHeader) + @">|(?<quoted>""[^""\n]*\bAssetDiagnosticCode\.h""))",
        RegexOptions.CultureInvariant | RegexOptions.Multiline, RegexLimits.MatchTimeout);

    /// <summary>
    /// 에셋 진단 코드의 목록 헤더(<c>AssetRuntime/AssetDiagnosticCode.h</c>)를 쓰는 규칙을 본다(Docs/Design/AssetSystem 4.6.1절, 규칙
    /// <c>diagnostic-code-list</c>). 코드 하나를 더할 때 다시 컴파일되는 파일을 코드의 이름을 쓰는 파일로 묶어 두려는 것이다.
    /// 공개 헤더는 목록을 include하지 않고 코드의 이름과 별칭도 쓰지 않는다("진단 없음"은 <c>{}</c>로 쓴다). 그 밖의 파일이 이름을 쓰면
    /// 목록 헤더를 직접 include한다(유니티 묶음은 빠진 include를 가린다). 주석·리터럴은 보지 않는다.
    /// 사용 예: <c>PolicyChecks.DiagnosticCodeList(root)</c>.
    /// </summary>
    public static IReadOnlyList<CheckFailure> DiagnosticCodeList(string root)
    {
        List<CheckFailure> failures = [];
        foreach (string path in NativeSources(root, OwnedSourceRoots))
        {
            string relative = Relative(root, path);
            if (relative == DiagnosticCodeListPath)
            {
                continue;
            }

            string text = File.ReadAllText(path, StrictUtf8);
            if (!text.Contains("AssetDiagnosticCode", StringComparison.Ordinal))
            {
                continue;
            }

            string code = WithoutCommentsAndLiterals(text);
            // 따옴표 include는 리터럴과 함께 지워지므로 주석만 지운 글에서 찾는다(줄은 같다).
            string withLiterals = WithoutComments(text);
            Match include = DiagnosticCodeListInclude.Match(withLiterals);
            if (IsPublicModuleHeader(relative))
            {
                if (include.Success)
                {
                    failures.Add(new(relative, LineOf(withLiterals, include.Index), DiagnosticCodeListRule,
                        $"a public header must not include <{DiagnosticCodeListHeader}>: every file that reads it would be recompiled for each " +
                        "new code. Include <AssetRuntime/AssetDiagnostic.h> and use the names in a .cpp"));
                }

                foreach (Match use in DiagnosticCodeName.Matches(code))
                {
                    failures.Add(new(relative, LineOf(code, use.Index), DiagnosticCodeListRule,
                        $"a public header must not name AssetDiagnosticCode::{use.Groups["name"].Value}: write {{}} for no diagnostic, or move " +
                        "the body to a .cpp"));
                }

                foreach (Match alias in DiagnosticCodeAlias.Matches(code))
                {
                    failures.Add(new(relative, LineOf(code, alias.Index), DiagnosticCodeListRule,
                        "a public header must not give AssetDiagnosticCode another name: the names it lets through are not checked"));
                }

                continue;
            }

            Match name = DiagnosticCodeName.Match(code);
            Match first = name.Success ? name : DiagnosticCodeAlias.Match(code);
            if (first.Success && !DiagnosticCodeListInclude.Matches(withLiterals).Any(match => !match.Groups["quoted"].Success))
            {
                failures.Add(new(relative, LineOf(code, first.Index), DiagnosticCodeListRule,
                    $"this file names an asset diagnostic code but does not include <{DiagnosticCodeListHeader}> itself"));
            }
        }

        return failures;

        static int LineOf(string code, int index) => 1 + code.AsSpan(0, index).Count('\n');
    }
}
