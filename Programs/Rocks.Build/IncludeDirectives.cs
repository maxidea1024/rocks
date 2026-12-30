using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>
/// <c>#include</c> 하나다. Spelling은 꺾쇠나 따옴표 안의 철자, Quoted는 따옴표인가, Conditional은 전처리 조건(<c>#if</c>…<c>#endif</c>) 안에
/// 있는가다.
/// </summary>
internal readonly record struct IncludeDirective(string Spelling, bool Quoted, bool Conditional);

/// <summary>
/// C++ 원문의 <c>#include</c>를 전처리 없이 읽는다(include 사전 검사 — Docs/Design/BuildTargets 3.5절 BS1c). 주석·문자열·raw string 안의
/// 철자는 지시문이 아니고(<see cref="CppSourceText"/>), 매크로로 적은 include(<c>#include NAME</c>)는 돌려주지 않는다. 사용 예:
/// <code>
/// IncludeDirective[] includes = IncludeDirectives.Read(File.ReadAllText(path));   // 적힌 순서
/// </code>
/// </summary>
internal static class IncludeDirectives
{
    public static IncludeDirective[] Read(string text)
    {
        if (!text.Contains("include", StringComparison.Ordinal))
        {
            return [];
        }

        // 지운 텍스트는 원문과 길이가 같다. 지시문의 자리는 지운 텍스트에서 찾고 철자는 원문에서 읽는다(따옴표 철자는 리터럴이라 지워진다).
        string code = CppSourceText.WithoutCommentsAndLiterals(text);
        var found = new List<IncludeDirective>();
        int depth = 0;
        int start = 0;
        while (start < code.Length)
        {
            int newline = code.IndexOf('\n', start);
            int end = newline < 0 ? code.Length : newline;
            int index = SkipBlanks(code, start, end);
            if (index < end && code[index] == '#')
            {
                index = SkipBlanks(code, index + 1, end);
                int nameEnd = index;
                while (nameEnd < end && char.IsAsciiLetter(code[nameEnd]))
                {
                    ++nameEnd;
                }

                switch (code.AsSpan(index, nameEnd - index))
                {
                    case "if" or "ifdef" or "ifndef":
                        ++depth;
                        break;
                    case "endif":
                        depth = Math.Max(0, depth - 1);
                        break;
                    case "include":
                        int open = SkipBlanks(code, nameEnd, end);
                        if (open < end && code[open] is '<' or '"')
                        {
                            int close = text.IndexOf(code[open] == '<' ? '>' : '"', open + 1, end - open - 1);
                            if (close > open + 1)
                            {
                                found.Add(new(text[(open + 1)..close], code[open] == '"', depth != 0));
                            }
                        }

                        break;
                }
            }

            start = end + 1;
        }

        return [.. found];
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
