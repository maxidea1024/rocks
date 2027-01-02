using Rocks.Tooling.Common;

namespace Rocks.Build.Cli;

/// <summary>
/// 리플렉션 메타 앞단 모드다(Docs/Design/ReflectionHeaderParser.ko.md HP5 — 환경 변수 <c>ROCKS_META_FRONTEND</c>).
/// <list type="bullet">
/// <item><see cref="Clang"/>: clang AST JSON과 탐침(지금까지의 앞단).</item>
/// <item><see cref="Header"/>: 리플렉션 헤더만 읽는 새 앞단(UHT식 — clang 실행 없음).</item>
/// <item><see cref="Shadow"/>: clang 앞단의 출력을 게시하고, 같은 모듈을 새 앞단으로 한 번 더 돌려 생성물·descriptor·binding schema·inventory를 byte 단위로
/// 대조한다. 다르면 빌드가 실패한다(검증 체인이 clang 검사와 두 앞단 일치를 함께 본다). <c>shadow:&lt;git 리비전&gt;</c>이면 그 리비전과 갈라진 뒤로 리플렉션 헤더나 ID 명세가
/// 바뀐 모듈만 그렇게 하고, 나머지는 <see cref="Header"/>로 돈다(HP5c).</item>
/// </list>
/// </summary>
public enum MetadataFrontEnd
{
    Clang,
    Header,
    Shadow
}

/// <summary>앞단 모드 선택과 shadow 대조다(Docs/Design/ReflectionHeaderParser.ko.md HP5).</summary>
public static class MetadataFrontEnds
{
    /// <summary>모드 환경 변수 이름이다.</summary>
    public const string Variable = "ROCKS_META_FRONTEND";

    /// <summary>
    /// 환경 변수가 없을 때의 모드다: 새 앞단(HP5b — HPD15). clang 검사는 HP4가 생성 검사로 옮길 때까지 검증 체인·CI의 shadow 빌드가 한다.
    /// </summary>
    public const MetadataFrontEnd Default = MetadataFrontEnd.Header;

    /// <summary>
    /// 검증(test 명령 — 로컬 검증 체인)의 기본 모드다: shadow(clang 검사 유지 + 두 앞단 대조 — HP5b·HPD15). 빌드는 <see cref="Default"/>다.
    /// </summary>
    public const MetadataFrontEnd VerificationDefault = MetadataFrontEnd.Shadow;

    private const string ShadowSincePrefix = "shadow:";

    /// <summary>
    /// 바뀐 모듈만 대조하라는 값(<c>shadow:&lt;git 리비전&gt;</c>)의 리비전이다. 그 형식이 아니면 null이다. 예: <c>shadow:origin/main</c>은 <c>origin/main</c>이다.
    /// </summary>
    public static string? ShadowSince(string? value) => value is not null && value.StartsWith(ShadowSincePrefix, StringComparison.Ordinal) && value.Length > ShadowSincePrefix.Length
        ? value[ShadowSincePrefix.Length..] : null;

    /// <summary>바뀐 파일에 리플렉션 헤더나 ID 명세가 든 모듈의 이름이다(modules의 순서).</summary>
    public static IReadOnlyList<string> ChangedModules(IEnumerable<MetadataModule> modules, IReadOnlySet<string> changed) =>
        [.. modules.Where(module => module.Headers.Select(header => header.Path).Append(module.Manifest).Any(path => changed.Contains(Path.GetFullPath(path))))
            .Select(module => module.Name)];

    /// <summary>
    /// changed에 들지 않으면서 그 가운데 하나에 직접 기대는 모듈의 이름이다(modules의 순서). 바뀐 타입을 자기 리플렉션 헤더에서 쓰면 출력이 달라질 수 있는 모듈이다.
    /// dependencies는 모듈의 직접 의존이다.
    /// </summary>
    public static IReadOnlyList<string> Dependents(IEnumerable<MetadataModule> modules, IReadOnlyList<string> changed, Func<string, IEnumerable<string>> dependencies)
    {
        var names = changed.ToHashSet(StringComparer.OrdinalIgnoreCase);
        return [.. modules.Select(module => module.Name).Where(name => !names.Contains(name) && dependencies(name).Any(names.Contains))];
    }

    /// <summary>환경 변수의 모드다(없으면 fallback). 모르는 값은 조용히 넘기지 않고 거부한다.</summary>
    /// <exception cref="InvalidOperationException">값이 clang·header·shadow가 아니다.</exception>
    public static MetadataFrontEnd FromEnvironment(MetadataFrontEnd fallback = Default) => Parse(Environment.GetEnvironmentVariable(Variable), fallback);

    /// <summary>값(없거나 빈 문자열이면 fallback)의 모드다.</summary>
    /// <exception cref="InvalidOperationException">값이 clang·header·shadow가 아니다.</exception>
    public static MetadataFrontEnd Parse(string? value, MetadataFrontEnd fallback = Default) => value switch
    {
        null or "" => fallback,
        "clang" => MetadataFrontEnd.Clang,
        "header" => MetadataFrontEnd.Header,
        "shadow" => MetadataFrontEnd.Shadow,
        _ when ShadowSince(value) is not null => MetadataFrontEnd.Shadow,
        _ => throw new InvalidOperationException($"{Variable}='{value}' is not a metadata front end; use clang, header, shadow or shadow:<git revision> " +
            "(Docs/Design/ReflectionHeaderParser.ko.md HP5).")
    };

    /// <summary>
    /// clang 실행 인자(arguments — 첫 항목은 MetaCompiler 경로)에서 새 앞단 shadow 실행 인자를 만든다: 출력 네 곳을 shadow 경로로 바꾸고, 계측·의존 기록·덤프
    /// 인자를 빼고, <c>--frontend=header</c>를 붙인다.
    /// </summary>
    public static List<string> ShadowArguments(IReadOnlyList<string> arguments, string outputRoot, string descriptor, string bindingSchema, string inventory)
    {
        var shadow = new List<string> { arguments[0] };
        for (int index = 1; index < arguments.Count; ++index)
        {
            string argument = arguments[index];
            string? replacement = argument switch
            {
                "--output-root" => outputRoot,
                "--descriptor" => descriptor,
                "--binding-schema" => bindingSchema,
                "--identity-inventory" => inventory,
                _ => null
            };
            if (replacement is not null)
            {
                shadow.AddRange([argument, replacement]);
                ++index;
                continue;
            }

            if (argument is "--phase-report" or "--dependency-record" or "--frontend-dump")
            {
                ++index;
                continue;
            }

            if (argument.StartsWith("--frontend=", StringComparison.Ordinal))
            {
                continue;
            }

            shadow.Add(argument);
        }

        shadow.Add("--frontend=header");
        return shadow;
    }

    /// <summary>
    /// 두 실행의 출력을 대조해 첫 차이를 돌려준다(같으면 null). roots는 (clang 쪽, header 쪽) 디렉터리 쌍(하위 파일 전부를 상대 경로로), files는 파일 쌍이다.
    /// </summary>
    public static string? FirstDifference(IEnumerable<(string Clang, string Header)> roots, IEnumerable<(string Clang, string Header)> files)
    {
        foreach ((string clang, string header) in roots)
        {
            string[] left = Relative(clang);
            string[] right = Relative(header);
            if (left.Except(right, StringComparer.Ordinal).FirstOrDefault() is string onlyClang)
            {
                return $"{Path.Combine(clang, onlyClang)} has no header front end counterpart";
            }

            if (right.Except(left, StringComparer.Ordinal).FirstOrDefault() is string onlyHeader)
            {
                return $"{Path.Combine(header, onlyHeader)} has no clang front end counterpart";
            }

            foreach (string relative in left)
            {
                if (!File.ReadAllBytes(Path.Combine(clang, relative)).AsSpan().SequenceEqual(File.ReadAllBytes(Path.Combine(header, relative))))
                {
                    return $"{relative.Replace('\\', '/')} differs ({Path.Combine(clang, relative)} vs {Path.Combine(header, relative)})";
                }
            }
        }

        foreach ((string clang, string header) in files)
        {
            if (!File.ReadAllBytes(clang).AsSpan().SequenceEqual(File.ReadAllBytes(header)))
            {
                return $"{Path.GetFileName(clang)} differs ({clang} vs {header})";
            }
        }

        return null;
    }

    private static string[] Relative(string root) => PathProbe.IsDirectory(root)
        ? [.. Directory.EnumerateFiles(root, "*", SearchOption.AllDirectories).Select(path => Path.GetRelativePath(root, path)).Order(StringComparer.Ordinal)]
        : [];
}
