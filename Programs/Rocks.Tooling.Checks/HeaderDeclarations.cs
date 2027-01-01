namespace Rocks.Tooling.Checks;

/// <summary>헤더에 적은 선언 하나다.</summary>
/// <param name="Name">네임스페이스와 클래스를 붙인 이름(<c>rocks::net::NetHost::Start</c>). 생성자는 클래스 이름, 소멸자는 <c>~클래스</c>, 연산자는 <c>operator</c>다.</param>
/// <param name="Line">이름이 있는 줄.</param>
/// <param name="Exported">선언에 모듈 API 매크로(<c>ROCKS_&lt;M&gt;_API</c>)가 있는가다.</param>
/// <param name="IsType">클래스, struct, union이면 참이다. 거짓이면 함수나 변수다.</param>
public sealed record HeaderDeclaration(string Name, int Line, bool Exported, bool IsType);

/// <summary>
/// C++ 헤더에서 선언의 이름과 모듈 API 매크로를 읽는다(어휘 검사). 전처리하지 않으므로 <c>#if</c>의 모든 갈래를 읽고, 매크로가 펼친 선언은 보지
/// 못한다. 템플릿 특수화의 멤버는 이름에 <c>&lt;&gt;</c>가 붙는다. 본문이 있거나 <c>= delete</c>, <c>= default</c>인
/// 선언은 내지 않는다.
/// </summary>
public static class HeaderDeclarations
{
    private readonly record struct Token(string Text, int Line)
    {
        public bool IsName => Text is { Length: > 0 } && (char.IsAsciiLetter(Text[0]) || Text[0] == '_');
    }

    // Name이 null이면 본문이나 초기값이라 안을 읽지 않는다. 빈 문자열은 extern "C" 블록이다.
    private readonly record struct Scope(string? Name, bool IsType);

    // 괄호가 뒤따라도 함수의 이름이 아니다.
    private static readonly HashSet<string> Specifiers = new(StringComparer.Ordinal)
    {
        "alignas", "decltype", "explicit", "noexcept", "requires", "__attribute__", "__declspec"
    };

    /// <summary>text의 선언을 적힌 차례로 읽는다.</summary>
    /// <param name="text">헤더의 내용.</param>
    public static IReadOnlyList<HeaderDeclaration> Read(string text)
    {
        List<Token> tokens = Tokenize(text);
        var found = new List<HeaderDeclaration>();
        var scopes = new List<Scope>();
        var statement = new List<Token>();
        int parentheses = 0;
        for (int index = 0; index < tokens.Count; ++index)
        {
            Token token = tokens[index];
            switch (token.Text)
            {
                case "{" when parentheses > 0:
                    // 기본 인자의 초기값이다.
                    index = SkipGroup(tokens, index, "{", "}") - 1;
                    break;
                case "{":
                    Scope scope = Open(statement, scopes, found);
                    statement.Clear();
                    if (scope.Name is null)
                    {
                        index = SkipGroup(tokens, index, "{", "}") - 1;
                    }
                    else
                    {
                        scopes.Add(scope);
                    }

                    break;
                case "}":
                    statement.Clear();
                    parentheses = 0;
                    if (scopes.Count != 0)
                    {
                        scopes.RemoveAt(scopes.Count - 1);
                    }

                    break;
                case ";" when parentheses == 0:
                    Declare(statement, scopes, found);
                    statement.Clear();
                    break;
                default:
                    parentheses += token.Text == "(" ? 1 : token.Text == ")" ? -1 : 0;
                    parentheses = Math.Max(parentheses, 0);
                    statement.Add(token);
                    break;
            }
        }

        return found;
    }

    /// <summary>주석, 문자열, 전처리 지시문 밖에 있는 이름을 모두 읽는다.</summary>
    /// <param name="text">C++ 파일의 내용.</param>
    public static HashSet<string> Names(string text) => [.. Tokenize(text).Where(token => token.IsName).Select(token => token.Text)];

    // 중괄호 앞의 글이 여는 범위다.
    private static Scope Open(List<Token> statement, List<Scope> scopes, List<HeaderDeclaration> found)
    {
        if (statement.Count == 2 && statement[0].Text == "extern" && statement[1].Text == "\"")
        {
            return new("", false);
        }

        int at = SkipPrefix(statement, 0);
        if (at < statement.Count && statement[at].Text == "inline")
        {
            ++at;
        }

        if (at < statement.Count && statement[at].Text == "namespace")
        {
            string name = string.Concat(statement.Skip(SkipAttributes(statement, at + 1)).Select(token => token.Text));
            return new(name.Length == 0 ? null : name, false);
        }

        return ReadType(statement, at, scopes, found);
    }

    // 클래스의 머리면 그 범위를 돌려주고 found에 더한다. 아니면 Name이 null이다.
    private static Scope ReadType(List<Token> statement, int at, List<Scope> scopes, List<HeaderDeclaration> found)
    {
        if (at >= statement.Count || statement[at].Text is not ("class" or "struct" or "union"))
        {
            return default;
        }

        bool exported = false;
        for (++at; ; ++at)
        {
            at = SkipAttributes(statement, at);
            if (at >= statement.Count || !statement[at].IsName)
            {
                return default;
            }

            if (IsApiMacro(statement[at].Text))
            {
                exported = true;
            }
            else if (Specifiers.Contains(statement[at].Text))
            {
                at = SkipGroup(statement, at + 1, "(", ")") - 1;
            }
            else
            {
                break;
            }
        }

        int line = statement[at].Line;
        string name = statement[at++].Text;
        while (at + 1 < statement.Count && statement[at].Text == "::")
        {
            name += "::" + statement[at + 1].Text;
            at += 2;
        }

        if (at < statement.Count && statement[at].Text == "<")
        {
            name += "<>";
        }
        else if (at < statement.Count && statement[at].Text is not (":" or "final"))
        {
            // struct를 돌려주는 함수나 변수다.
            return default;
        }

        found.Add(new(Qualify(scopes, name, scopes.Count), line, exported, true));
        return new(name, true);
    }

    private static void Declare(List<Token> statement, List<Scope> scopes, List<HeaderDeclaration> found)
    {
        int at = SkipPrefix(statement, 0);
        if (at >= statement.Count || statement[at].Text is "using" or "typedef" or "static_assert" or "namespace" or "enum")
        {
            return;
        }

        if (ReadType(statement, at, scopes, found).Name is not null)
        {
            return;
        }

        // friend로 선언한 함수는 클래스 밖의 것이다.
        int depth = scopes.Count;
        if (statement[at].Text == "friend")
        {
            while (depth > 0 && scopes[depth - 1].IsType)
            {
                --depth;
            }

            if (statement.Count > at + 1 && statement[at + 1].Text is "class" or "struct" or "union")
            {
                return;
            }
        }

        bool exported = false;
        Token name = default;
        Token last = default;
        int angles = 0;
        for (; at < statement.Count; ++at)
        {
            Token token = statement[at];
            if (token.Text == "operator")
            {
                name = token;
                break;
            }

            if (token.Text == "<" && (angles > 0 || last.IsName))
            {
                ++angles;
            }
            else if (token.Text == ">" && angles > 0)
            {
                --angles;
            }
            else if (angles > 0)
            {
                continue;
            }
            else if (token.Text == "[" && at + 1 < statement.Count && statement[at + 1].Text == "[")
            {
                at = SkipGroup(statement, at, "[", "]") - 1;
                continue;
            }
            else if (token.Text == "(" && Specifiers.Contains(last.Text ?? ""))
            {
                at = SkipGroup(statement, at, "(", ")") - 1;
                continue;
            }
            else if (token.Text is "(" or "=" or "[" or ":")
            {
                name = last;
                break;
            }
            else if (IsApiMacro(token.Text))
            {
                exported = true;
            }

            last = token.Text == "~" || last.Text != "~" ? token : token with { Text = "~" + token.Text };
        }

        name = name.Text is null ? last : name;
        // = delete와 = default는 다른 모듈이 정의하는 심볼이 아니다.
        if (statement.Count > 2 && statement[^2].Text == "=" && statement[^1].Text is "delete" or "default")
        {
            return;
        }

        if (name.Text is null || !(name.IsName || name.Text.StartsWith('~')))
        {
            return;
        }

        found.Add(new(Qualify(scopes, name.Text, depth), name.Line, exported || statement.Any(token => IsApiMacro(token.Text)), false));
    }

    private static string Qualify(List<Scope> scopes, string name, int depth) =>
        string.Join("::", scopes.Take(depth).Select(scope => scope.Name).Where(scope => scope is { Length: > 0 }).Append(name));

    private static bool IsApiMacro(string text) =>
        text.Length > "ROCKS__API".Length && text.StartsWith("ROCKS_", StringComparison.Ordinal) && text.EndsWith("_API", StringComparison.Ordinal);

    // 선언 앞의 접근 지정(public:), template<…>, [[…]], 인자를 받는 매크로(ROCKS_PROPERTY(…))를 건너뛴다.
    private static int SkipPrefix(List<Token> statement, int at)
    {
        while (at < statement.Count)
        {
            int next = SkipAttributes(statement, at);
            string text = next < statement.Count ? statement[next].Text : "";
            string after = next + 1 < statement.Count ? statement[next + 1].Text : "";
            if (text is "public" or "protected" or "private" && after == ":")
            {
                next += 2;
            }
            else if (text == "template" && after == "<")
            {
                next = SkipGroup(statement, next + 1, "<", ">");
            }
            else if (after == "(" && text.Contains('_', StringComparison.Ordinal) && !Specifiers.Contains(text) &&
                text.All(letter => char.IsAsciiLetterUpper(letter) || char.IsAsciiDigit(letter) || letter == '_'))
            {
                next = SkipGroup(statement, next + 1, "(", ")");
            }

            if (next == at)
            {
                return at;
            }

            at = next;
        }

        return at;
    }

    private static int SkipAttributes(List<Token> tokens, int at)
    {
        while (at + 1 < tokens.Count && tokens[at].Text == "[" && tokens[at + 1].Text == "[")
        {
            at = SkipGroup(tokens, at, "[", "]");
        }

        return at;
    }

    // at의 여는 괄호와 짝이 맞는 닫는 괄호의 다음 자리다. 짝이 없으면 끝이다.
    private static int SkipGroup(List<Token> tokens, int at, string open, string close)
    {
        int depth = 0;
        for (; at < tokens.Count; ++at)
        {
            if (tokens[at].Text == open)
            {
                ++depth;
            }
            else if (tokens[at].Text == close && --depth <= 0)
            {
                return at + 1;
            }
        }

        return at;
    }

    // 이름, 숫자, "::"와 기호 한 글자다. 문자열은 따옴표 하나로 줄인다. 주석과 전처리 지시문은 없앤다.
    private static List<Token> Tokenize(string text)
    {
        var tokens = new List<Token>();
        int line = 1;
        bool lineStart = true;
        int at = 0;
        void Advance(int end)
        {
            for (; at < end && at < text.Length; ++at)
            {
                line += text[at] == '\n' ? 1 : 0;
            }
        }

        while (at < text.Length)
        {
            char c = text[at];
            char next = at + 1 < text.Length ? text[at + 1] : '\0';
            if (c == '\n')
            {
                lineStart = true;
                Advance(at + 1);
            }
            else if (char.IsWhiteSpace(c) || c == '\uFEFF')
            {
                ++at;
            }
            else if (c == '/' && next == '/')
            {
                at = LineEnd(text, at);
            }
            else if (c == '/' && next == '*')
            {
                int end = text.IndexOf("*/", at + 2, StringComparison.Ordinal);
                Advance(end < 0 ? text.Length : end + 2);
            }
            else if (c == '#' && lineStart)
            {
                // 줄 끝의 '\'는 지시문을 다음 줄로 잇는다.
                int end = LineEnd(text, at);
                while (end < text.Length && text.AsSpan(0, end).TrimEnd('\r').EndsWith("\\", StringComparison.Ordinal))
                {
                    end = LineEnd(text, end + 1);
                }

                Advance(end);
            }
            else
            {
                lineStart = false;
                int start = line;
                if (char.IsAsciiLetter(c) || c == '_')
                {
                    int end = at;
                    while (end < text.Length && (char.IsAsciiLetterOrDigit(text[end]) || text[end] == '_'))
                    {
                        ++end;
                    }

                    if (end < text.Length && text[end] == '"' && text[end - 1] == 'R')
                    {
                        int open = text.IndexOf('(', end);
                        int close = open < 0 ? -1 : text.IndexOf(")" + text[(end + 1)..open] + "\"", open, StringComparison.Ordinal);
                        Advance(close < 0 ? text.Length : close + open - end + 1);
                        tokens.Add(new("\"", start));
                        continue;
                    }

                    tokens.Add(new(text[at..end], start));
                    at = end;
                }
                else if (char.IsAsciiDigit(c))
                {
                    // 1'000의 따옴표는 글자 상수가 아니다.
                    int end = at + 1;
                    while (end < text.Length && (char.IsAsciiLetterOrDigit(text[end]) || text[end] is '.' or '_' ||
                        (text[end] == '\'' && end + 1 < text.Length && char.IsAsciiLetterOrDigit(text[end + 1]))))
                    {
                        ++end;
                    }

                    tokens.Add(new(text[at..end], start));
                    at = end;
                }
                else if (c is '"' or '\'')
                {
                    int end = at + 1;
                    while (end < text.Length && text[end] != c && text[end] != '\n')
                    {
                        end += text[end] == '\\' ? 2 : 1;
                    }

                    Advance(end + 1);
                    tokens.Add(new("\"", start));
                }
                else if (c == ':' && next == ':')
                {
                    tokens.Add(new("::", start));
                    at += 2;
                }
                else if (c == '-' && next == '>')
                {
                    // 템플릿을 닫는 괄호로 세지 않는다.
                    tokens.Add(new("->", start));
                    at += 2;
                }
                else
                {
                    tokens.Add(new(c.ToString(), start));
                    ++at;
                }
            }
        }

        return tokens;
    }

    private static int LineEnd(string text, int at)
    {
        int end = text.IndexOf('\n', at);
        return end < 0 ? text.Length : end;
    }
}
