using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>
/// 파일 하나의 include 철자에서 정밀 include 검증(Docs/Design/BuildReuse 10.4절)이 알아야 할 것이다. 전처리하지 않고 읽으므로 거짓인 조건
/// 안의 것도 든다. 사용 예:
/// <code>
/// IncludeFeatures features = IncludeFeatures.Read(File.ReadAllText(path));
/// if (features.Unpredictable is null) { /* 이름이 겹치는 파일만 보면 된다 */ }
/// </code>
/// </summary>
/// <param name="ParentSteps">철자 맨 앞에 이어진 <c>..</c>의 최댓값이다(<c>"../../a.h"</c>는 2).</param>
/// <param name="Asked"><c>__has_include</c>로 물은 이름이다(글자 그대로인 것만, 중복 없음).</param>
/// <param name="Unpredictable">철자만으로 찾는 자리를 알 수 없는 첫 이유다(<c>#include_next</c> 등). 없으면 null이다.</param>
internal sealed record IncludeFeatures(int ParentSteps, IReadOnlyList<string> Asked, string? Unpredictable)
{
    private const string AskPrefix = "__has_";

    public static readonly IncludeFeatures None = new(0, [], null);

    public static IncludeFeatures Read(string text)
    {
        // 거의 모든 헤더가 여기서 끝난다. 주석과 문자열을 지우는 것이 훨씬 느리다.
        if (IsPlain(text))
        {
            return None;
        }

        // 지운 텍스트는 원문과 길이가 같다. 자리는 지운 텍스트에서 찾고 철자는 원문에서 읽는다(IncludeDirectives와 같다).
        string code = CppSourceText.WithoutCommentsAndLiterals(text);
        int steps = 0;
        string? reason = null;
        var asked = new SortedSet<string>(StringComparer.Ordinal);
        int start = 0;
        while (start < code.Length)
        {
            int newline = code.IndexOf('\n', start);
            int end = newline < 0 ? code.Length : newline;
            int index = SkipBlanks(code, start, end);
            // %: 는 #의 다른 철자다.
            int mark = index < end && code[index] == '#' ? 1 : code.AsSpan(index, end - index).StartsWith("%:") ? 2 : 0;
            string directive = "";
            if (mark != 0)
            {
                index = SkipBlanks(code, index + mark, end);
                int nameEnd = index;
                while (nameEnd < end && (char.IsAsciiLetter(code[nameEnd]) || code[nameEnd] == '_'))
                {
                    ++nameEnd;
                }

                directive = code[index..nameEnd];
                if (nameEnd < end && code[nameEnd] == '\\')
                {
                    reason ??= "a directive name split across lines";
                }

                switch (directive)
                {
                    case "include":
                        // 이유가 이미 있어도 단계 수는 센다(??=의 오른쪽에 적으면 세지 않는다).
                        string? unclear = Spelling(text, code, nameEnd, end) is string spelling ? Steps(spelling, ref steps) : "an #include that names a macro";
                        reason ??= unclear;
                        break;
                    case "include_next" or "import" or "embed":
                        reason ??= "#" + directive;
                        break;
                    case "pragma" when code.IndexOf("include_alias", nameEnd, end - nameEnd, StringComparison.Ordinal) >= 0:
                        reason ??= "#pragma include_alias";
                        break;
                }
            }

            for (int at = code.IndexOf(AskPrefix, start, end - start, StringComparison.Ordinal); at >= 0;
                 at = code.IndexOf(AskPrefix, at + 1, end - at - 1, StringComparison.Ordinal))
            {
                string? unclear = Ask(text, code, at, end, directive, asked, ref steps);
                reason ??= unclear;
            }

            start = end + 1;
        }

        return steps == 0 && asked.Count == 0 && reason is null ? None : new(steps, [.. asked], reason);
    }

    // 원문만 보고도 남길 것이 없는 파일인가다. 지시문은 모두 '#'이나 %:에서 시작하고, 묻는 연산자는 이름이 그대로 적힌다. 주석과 문자열 안의 것을
    // 가리지 않으므로 거짓이면 자세히 읽는다.
    private static bool IsPlain(string text)
    {
        if (text.Contains("__has_include", StringComparison.Ordinal) || text.Contains("__has_embed", StringComparison.Ordinal) ||
            text.Contains("%:", StringComparison.Ordinal) || text.Contains("include_alias", StringComparison.Ordinal))
        {
            return false;
        }

        for (int mark = text.IndexOf('#'); mark >= 0; mark = text.IndexOf('#', mark + 1))
        {
            int start = SkipBlanks(text, mark + 1, text.Length);
            int end = start;
            while (end < text.Length && (char.IsAsciiLetter(text[end]) || text[end] == '_'))
            {
                ++end;
            }

            // '#'과 이름 사이나 이름 가운데에 주석이나 이어진 줄이 있으면 이름을 알 수 없다.
            if (end < text.Length && text[end] is '/' or '\\')
            {
                return false;
            }

            ReadOnlySpan<char> directive = text.AsSpan(start, end - start);
            if (directive is "include_next" or "import" or "embed" || (directive is "include" && !NamesPlainFile(text, end)))
            {
                return false;
            }
        }

        return true;
    }

    // from부터가 앞에 ..가 없는 상대 경로 철자인가다.
    private static bool NamesPlainFile(string text, int from)
    {
        int open = SkipBlanks(text, from, text.Length);
        if (open >= text.Length || text[open] is not ('<' or '"'))
        {
            return false;
        }

        ReadOnlySpan<char> rest = text.AsSpan(open + 1);
        int close = rest.IndexOfAny(text[open] == '<' ? '>' : '"', '\n');
        ReadOnlySpan<char> spelling = close > 0 && rest[close] != '\n' ? rest[..close] : [];
        return spelling.Length != 0 && spelling[0] is not ('/' or '\\') && !spelling.Contains(':') && !spelling.Contains("..", StringComparison.Ordinal);
    }

    // at의 __has_…을 읽는다. 돌려주는 값은 철자만으로 알 수 없는 이유다.
    private static string? Ask(string text, string code, int at, int end, string directive, SortedSet<string> asked, ref int steps)
    {
        int nameEnd = at;
        while (nameEnd < end && (char.IsAsciiLetterOrDigit(code[nameEnd]) || code[nameEnd] == '_'))
        {
            ++nameEnd;
        }

        string name = code[at..nameEnd];
        if ((at != 0 && (char.IsAsciiLetterOrDigit(code[at - 1]) || code[at - 1] == '_')) || name is not ("__has_include" or "__has_include_next" or "__has_embed"))
        {
            return null;
        }

        int open = SkipBlanks(code, nameEnd, end);
        if (open < end && code[open] == '\\')
        {
            return name + " split across lines";
        }

        if (open >= end || code[open] != '(')
        {
            // defined(__has_include)와 #ifdef __has_include는 이름을 묻지 않는다. 매크로 본문에 이름만 적으면 다른 철자로 물을 수 있다.
            return directive is "if" or "ifdef" or "ifndef" or "elif" or "elifdef" or "elifndef" ? null : name + " under another name";
        }

        if (name != "__has_include")
        {
            return name;
        }

        if (Spelling(text, code, open + 1, end) is not string spelling)
        {
            return "a __has_include that names a macro";
        }

        asked.Add(spelling);
        return Steps(spelling, ref steps);
    }

    // from부터의 <철자>나 "철자"다. 매크로거나 줄이 이어지면 null이다.
    private static string? Spelling(string text, string code, int from, int end)
    {
        int open = SkipBlanks(code, from, end);
        if (open >= end || code[open] is not ('<' or '"'))
        {
            return null;
        }

        int close = text.IndexOf(code[open] == '<' ? '>' : '"', open + 1, end - open - 1);
        return close > open + 1 ? text[(open + 1)..close] : null;
    }

    private static string? Steps(string spelling, ref int steps)
    {
        string[] parts = spelling.Split('/', '\\');
        if (parts[0].Length == 0 || spelling.Contains(':', StringComparison.Ordinal))
        {
            return "an absolute include path";
        }

        // 가운데의 ..는 앞의 폴더와 함께 지운다. 그 폴더가 없으면 찾지 못하는 호스트가 있어 철자만으로는 알 수 없다.
        int leading = 0;
        int depth = 0;
        bool folded = false;
        foreach (string part in parts)
        {
            if (part == ".." && depth != 0)
            {
                --depth;
                folded = true;
            }
            else if (part == "..")
            {
                ++leading;
            }
            else if (part.Length != 0 && part != ".")
            {
                ++depth;
            }
        }

        steps = Math.Max(steps, leading);
        return folded ? "an include path with '..' after a directory name" : null;
    }

    private static int SkipBlanks(string text, int index, int end)
    {
        while (index < end && text[index] is ' ' or '\t' or '\r' or '\f' or '\v')
        {
            ++index;
        }

        return index;
    }
}
