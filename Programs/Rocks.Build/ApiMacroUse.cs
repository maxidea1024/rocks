using System.Text.RegularExpressions;
using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>
/// 파일 하나가 모듈 API 매크로(<c>ROCKS_&lt;모듈&gt;_API</c>)를 쓰는 방식이다(Docs/Design/BuildReuse 11.3절). 전처리하지 않고 읽으므로 거짓인 조건이나
/// 주석 안의 이름, <c>#ifdef</c>로 묻기만 하는 이름도 든다. 사용 예:
/// <code>
/// ApiMacroUse use = ApiMacroUse.Read("#define API(m) ROCKS_##m##_API\nvoid ROCKS_CORE_API F();");
/// // use.Names: ROCKS_CORE_API    use.Pieces: *_API, ROCKS_*
/// </code>
/// </summary>
/// <param name="Names">글자 그대로 적힌 API 매크로의 이름이다.</param>
/// <param name="Pieces">
/// 이어 붙여(<c>##</c>) API 매크로의 이름이 될 수 있는 조각이다. <c>*ORE_API</c>는 그렇게 끝나는 이름을, <c>ROCKS_CO*</c>는 그렇게 시작하는 이름을 만들 수 있다.
/// </param>
internal sealed partial record ApiMacroUse(IReadOnlyList<string> Names, IReadOnlyList<string> Pieces)
{
    private const string Prefix = "ROCKS_";

    private const string Suffix = "_API";

    public static readonly ApiMacroUse None = new([], []);

    public static ApiMacroUse Read(string text)
    {
        // 줄 이음은 이름의 가운데에도 올 수 있다. 컴파일러처럼 먼저 잇는다.
        string joined = text.Contains('\\', StringComparison.Ordinal) ? LineSplice().Replace(text, "") : text;
        if (!joined.Contains("API", StringComparison.Ordinal) && !joined.Contains(Prefix, StringComparison.Ordinal))
        {
            return None;
        }

        var names = new SortedSet<string>(StringComparer.Ordinal);
        // 이름과 ## 사이에는 주석이 올 수 있다. 여기서는 자세히 읽을 파일인지만 본다.
        bool pieced = joined.Contains("##", StringComparison.Ordinal) || joined.Contains("%:%:", StringComparison.Ordinal);
        foreach (Range word in Words(joined))
        {
            ReadOnlySpan<char> name = joined.AsSpan(word);
            if (IsName(name))
            {
                names.Add(name.ToString());
            }

            pieced |= Piece(joined, word) is not null;
        }

        // 주석의 글에는 API라는 낱말이 흔하다. 조각은 코드에서만 찾는다.
        var pieces = new SortedSet<string>(StringComparer.Ordinal);
        if (pieced)
        {
            string code = CppSourceText.WithoutCommentsAndLiterals(joined);
            foreach (Range word in Words(code))
            {
                if (Piece(code, word) is string piece)
                {
                    pieces.Add(piece);
                }
            }
        }

        return names.Count == 0 && pieces.Count == 0 ? None : new([.. names], [.. pieces]);
    }

    /// <summary>조각으로 이 이름을 만들 수 있는가다.</summary>
    public static bool CanMake(string piece, string name) => piece[0] == '*' ? name.EndsWith(piece[1..], StringComparison.Ordinal)
        : name.StartsWith(piece[..^1], StringComparison.Ordinal);

    private static bool IsName(ReadOnlySpan<char> word) => word.Length > Prefix.Length + Suffix.Length - 1 && word.StartsWith(Prefix) && word.EndsWith(Suffix) &&
        LinkTypes.IsApiMacro(word.ToString());

    // 이름은 앞 조각과 뒤 조각으로 나뉜다. 뒤 조각은 API까지 들거나(ORE_API, _API, API), API의 가운데에서 잘렸으면 앞 조각이 _, _A, _AP로 끝난다.
    private static string? Piece(string code, Range range)
    {
        ReadOnlySpan<char> word = code.AsSpan(range);
        if (word is "API" || (word.EndsWith(Suffix) && !IsName(word)))
        {
            return "*" + word.ToString();
        }

        return word.StartsWith(Prefix) && (word.EndsWith("_") || word.EndsWith("_A") || word.EndsWith("_AP") || Pastes(code.AsSpan(range.End.Value)))
            ? word.ToString() + "*" : null;
    }

    private static bool Pastes(ReadOnlySpan<char> rest)
    {
        rest = rest.TrimStart(" \t\r\f\v");
        return rest.StartsWith("##") || rest.StartsWith("%:%:");
    }

    // 글자, 숫자, 밑줄이 이어진 것이다. 이어 붙일 뒤 조각은 숫자로 시작할 수 있다(3D_API).
    private static IEnumerable<Range> Words(string text)
    {
        for (int index = 0; index < text.Length; ++index)
        {
            if (!IsWord(text[index]))
            {
                continue;
            }

            int start = index;
            while (index < text.Length && IsWord(text[index]))
            {
                ++index;
            }

            yield return start..index;
        }
    }

    private static bool IsWord(char value) => char.IsAsciiLetterOrDigit(value) || value == '_';

    [GeneratedRegex(@"\\[ \t\f\v]*\r?\n")]
    private static partial Regex LineSplice();
}
