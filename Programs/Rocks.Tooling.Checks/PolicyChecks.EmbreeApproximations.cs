using System.Text.RegularExpressions;
using Rocks.Tooling.Common;

namespace Rocks.Tooling.Checks;

public static partial class PolicyChecks
{
    /// <summary>Embree 라이브러리 폴더의 저장소 상대 경로다.</summary>
    public const string EmbreeDirectory = "Engine/Source/ThirdParty/Embree";

    // x64 역수·역제곱근 근사 명령(모든 폭)과 Arm 대응이다.
    private static readonly Regex ApproximateReciprocal = Pattern(
        "\\b_mm(?:256|512)?_(?:mask_|maskz_)?(?:rcp|rsqrt)(?:14|28)?_[ps][sd]\\b|\\bv(?:recp|rsqrt)[es]q?_f(?:16|32|64)\\b");

    /// <summary>
    /// 들여온 Embree 원본이 근사 역수 명령을 부르지 않는지 본다(rule id <c>embree-approximation</c>, Docs/Design/Ignis 14.10.2절). 근사 명령의
    /// 결과 bit는 CPU 제조사마다 달라서 굽기 결과가 기계마다 갈린다. <c>Rocks.patch</c>가 모두 나눗셈으로 바꾸므로, 판을 올리며 다시 들어온
    /// 자리를 여기서 잡는다. SSE 명령을 NEON으로 옮기는 정의 모음(<c>common/simd/arm/</c>)은 정의일 뿐이라 보지 않는다. 그 정의를 부르는
    /// 자리는 이 검사가 이름으로 잡는다. 라이브러리 폴더가 없는 저장소(시험 fixture)는 건너뛴다.
    /// </summary>
    public static IReadOnlyList<CheckFailure> EmbreeApproximations(string root)
    {
        List<CheckFailure> failures = [];
        string library = Path.Combine(root, EmbreeDirectory);
        if (!Directory.Exists(library))
        {
            return failures;
        }

        foreach (string path in Directory.EnumerateFiles(library, "*", SearchOption.AllDirectories)
            .Where(path => Path.GetExtension(path) is ".h" or ".cpp" or ".inl")
            .Order(StringComparer.Ordinal))
        {
            string relative = Relative(root, path);
            if (relative.Contains("/common/simd/arm/", StringComparison.Ordinal))
            {
                continue;
            }

            int line = 0;
            foreach (string text in File.ReadLines(path))
            {
                ++line;
                Match match = ApproximateReciprocal.Match(text);
                if (match.Success)
                {
                    failures.Add(new(relative, line, "embree-approximation",
                        $"'{match.Value}' returns different bits on different CPUs; divide instead and record it in Rocks.patch (Docs/Design/Ignis 14.10.2)"));
                }
            }
        }

        return failures;
    }
}
