using System.Text;

namespace Rocks.MetaCompiler;

/// <summary>
/// 리플렉션 헤더를 C++ 전처리 토큰으로 나눈다(Docs/Design/ReflectionHeaderParser.ko.md 7절 — 번역 단계 1–3).
/// <list type="bullet">
/// <item>줄 이음(<c>\</c> + 줄바꿈)은 읽는 쪽에서 건너뛴다. raw string 안에서는 건너뛰지 않는다(C++ 규칙 — 단계 2가 되돌려진다).</item>
/// <item>주석은 공백이다. <c>//</c> 주석도 줄 이음으로 다음 줄까지 이어진다.</item>
/// <item>문자열·문자 리터럴은 접두(<c>L</c>·<c>u8</c>·<c>u</c>·<c>U</c>)와 raw(<c>R"delim( … )delim"</c>)를 인식하고 철자를 그대로 둔다.</item>
/// <item>숫자는 전처리 숫자 규칙(숫자 구분자 <c>'</c>, 지수 부호)을 따른다 — <c>1'000</c>은 문자 리터럴이 아니다.</item>
/// <item><c>&gt;</c>는 늘 한 글자다. 그 밖의 다중 글자 구두점은 가장 긴 것을 고른다.</item>
/// <item>닫히지 않은 주석·리터럴, raw string 구분자 오류, C++ 토큰이 될 수 없는 글자는 RMC2000이다(추정 없는 해석 — 같은 문서 3절 원칙 3).</item>
/// </list>
/// 사용 예: <c>IReadOnlyList&lt;CppToken&gt; tokens = CppTokenizer.Tokenize(path, File.ReadAllText(path));</c>
/// </summary>
internal static class CppTokenizer
{
    // 길이 내림차순 — 가장 긴 구두점을 먼저 고른다. '>'로 시작하는 것은 넣지 않는다(템플릿 닫기).
    private static readonly string[] Punctuators =
    [
        "<=>", "<<=", "...", "->*",
        "::", "->", "<<", "<=", "==", "!=", "&&", "||", "++", "--", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "##", ".*",
        "{", "}", "[", "]", "(", ")", ";", ":", ",", ".", "?", "~", "!", "+", "-", "*", "/", "%", "^", "&", "|", "=", "<", ">", "#"
    ];

    // raw string 구분자의 최대 길이다(C++ 표준 [lex.string]).
    private const int MaximumRawDelimiter = 16;

    /// <summary>text를 토큰으로 나눈다. file은 진단 위치다.</summary>
    /// <exception cref="MetadataException">닫히지 않은 주석·리터럴, 잘못된 raw string 구분자, 알 수 없는 글자(RMC2000).</exception>
    public static IReadOnlyList<CppToken> Tokenize(string file, string text)
    {
        var reader = new Reader(text);
        var tokens = new List<CppToken>();
        bool leadingSpace = false;
        bool startOfLine = true;
        while (true)
        {
            reader.SkipSplices();
            if (reader.AtEnd)
            {
                return tokens;
            }

            char current = reader.Peek();
            if (current == '\n')
            {
                reader.Advance();
                startOfLine = true;
                leadingSpace = false;
                continue;
            }

            if (current is ' ' or '\t' or '\r' or '\f' or '\v')
            {
                reader.Advance();
                leadingSpace = true;
                continue;
            }

            int line = reader.Line;
            if (current == '/' && reader.Peek(1) == '/')
            {
                // 줄 주석은 논리 줄 끝까지다(줄 이음이면 다음 물리 줄도 주석이다). 줄바꿈 자체는 남긴다.
                while (!reader.AtEnd && reader.Peek() != '\n')
                {
                    reader.Advance();
                }

                leadingSpace = true;
                continue;
            }

            if (current == '/' && reader.Peek(1) == '*')
            {
                reader.Advance();
                reader.Advance();
                bool closed = false;
                while (!reader.AtEnd)
                {
                    if (reader.Peek() == '*' && reader.Peek(1) == '/')
                    {
                        reader.Advance();
                        reader.Advance();
                        closed = true;
                        break;
                    }

                    reader.Advance();
                }

                if (!closed)
                {
                    throw Error(file, line, "unterminated block comment");
                }

                leadingSpace = true;
                continue;
            }

            CppToken token = ReadToken(file, reader, line, leadingSpace, startOfLine);
            tokens.Add(token);
            leadingSpace = false;
            startOfLine = false;
        }
    }

    private static CppToken ReadToken(string file, Reader reader, int line, bool leadingSpace, bool startOfLine)
    {
        char current = reader.Peek();
        if (IsIdentifierStart(current))
        {
            var spelling = new StringBuilder();
            while (!reader.AtEnd && IsIdentifierPart(reader.Peek()))
            {
                spelling.Append(reader.Advance());
                reader.SkipSplices();
            }

            string identifier = spelling.ToString();
            // 리터럴 접두: 식별자 바로 뒤에 따옴표가 오면 접두가 붙은 리터럴이다(L"…", u8R"(…)" …).
            if (!reader.AtEnd && reader.Peek() is '"' or '\'' && IsLiteralPrefix(identifier, reader.Peek()))
            {
                return reader.Peek() == '"'
                    ? ReadString(file, reader, line, leadingSpace, startOfLine, identifier)
                    : ReadCharacter(file, reader, line, leadingSpace, startOfLine, identifier);
            }

            return new(CppTokenKind.Identifier, identifier, line, leadingSpace, startOfLine);
        }

        if (char.IsAsciiDigit(current) || (current == '.' && char.IsAsciiDigit(reader.Peek(1))))
        {
            return ReadNumber(reader, line, leadingSpace, startOfLine);
        }

        if (current == '"')
        {
            return ReadString(file, reader, line, leadingSpace, startOfLine, "");
        }

        if (current == '\'')
        {
            return ReadCharacter(file, reader, line, leadingSpace, startOfLine, "");
        }

        foreach (string punctuator in Punctuators)
        {
            if (reader.Matches(punctuator))
            {
                for (int index = 0; index < punctuator.Length; ++index)
                {
                    reader.Advance();
                    reader.SkipSplices();
                }

                return new(CppTokenKind.Punctuator, punctuator, line, leadingSpace, startOfLine);
            }
        }

        throw Error(file, line, $"character U+{(int)current:X4} cannot start a C++ token");
    }

    // 전처리 숫자: 숫자(또는 . 숫자)로 시작하고 [0-9A-Za-z_.]·숫자 구분자 '·지수 부호 e+ e- p+ p-가 이어진다.
    private static CppToken ReadNumber(Reader reader, int line, bool leadingSpace, bool startOfLine)
    {
        var spelling = new StringBuilder();
        while (!reader.AtEnd)
        {
            char current = reader.Peek();
            if (current is 'e' or 'E' or 'p' or 'P' && reader.Peek(1) is '+' or '-')
            {
                spelling.Append(reader.Advance());
                spelling.Append(reader.Advance());
            }
            else if (current == '\'' && IsIdentifierPart(reader.Peek(1)))
            {
                spelling.Append(reader.Advance());
            }
            else if (IsIdentifierPart(current) || current == '.')
            {
                spelling.Append(reader.Advance());
            }
            else
            {
                break;
            }

            reader.SkipSplices();
        }

        return new(CppTokenKind.Number, spelling.ToString(), line, leadingSpace, startOfLine);
    }

    private static CppToken ReadString(string file, Reader reader, int line, bool leadingSpace, bool startOfLine, string prefix)
    {
        var spelling = new StringBuilder(prefix);
        if (prefix.EndsWith('R'))
        {
            // raw string: 단계 2의 줄 이음을 되돌린다 — 원문 글자를 그대로 읽는다.
            spelling.Append(reader.AdvanceRaw());
            var delimiter = new StringBuilder();
            while (!reader.AtEnd && reader.PeekRaw() != '(')
            {
                char part = reader.PeekRaw();
                if (part is ' ' or ')' or '\\' or '\t' or '\v' or '\f' or '\n' || delimiter.Length == MaximumRawDelimiter)
                {
                    throw Error(file, line, "invalid raw string delimiter");
                }

                delimiter.Append(reader.AdvanceRaw());
            }

            if (reader.AtEnd)
            {
                throw Error(file, line, "unterminated raw string literal");
            }

            spelling.Append(delimiter).Append(reader.AdvanceRaw());
            string closing = ")" + delimiter + "\"";
            while (!reader.AtEnd)
            {
                if (reader.MatchesRaw(closing))
                {
                    foreach (char _ in closing)
                    {
                        spelling.Append(reader.AdvanceRaw());
                    }

                    ReadSuffix(reader, spelling);
                    return new(CppTokenKind.String, spelling.ToString(), line, leadingSpace, startOfLine);
                }

                spelling.Append(reader.AdvanceRaw());
            }

            throw Error(file, line, "unterminated raw string literal");
        }

        ReadQuoted(file, reader, line, '"', spelling, "string");
        ReadSuffix(reader, spelling);
        return new(CppTokenKind.String, spelling.ToString(), line, leadingSpace, startOfLine);
    }

    private static CppToken ReadCharacter(string file, Reader reader, int line, bool leadingSpace, bool startOfLine, string prefix)
    {
        var spelling = new StringBuilder(prefix);
        ReadQuoted(file, reader, line, '\'', spelling, "character");
        ReadSuffix(reader, spelling);
        return new(CppTokenKind.Character, spelling.ToString(), line, leadingSpace, startOfLine);
    }

    // 따옴표로 감싼 리터럴 본문이다. escape(\x)는 두 글자를 함께 읽는다. 줄바꿈 전에 닫혀야 한다.
    private static void ReadQuoted(string file, Reader reader, int line, char quote, StringBuilder spelling, string what)
    {
        spelling.Append(reader.Advance());
        reader.SkipSplices();
        while (!reader.AtEnd)
        {
            char current = reader.Peek();
            if (current == '\n')
            {
                break;
            }

            spelling.Append(reader.Advance());
            reader.SkipSplices();
            if (current == quote)
            {
                return;
            }

            if (current == '\\' && !reader.AtEnd && reader.Peek() != '\n')
            {
                spelling.Append(reader.Advance());
                reader.SkipSplices();
            }
        }

        throw Error(file, line, $"unterminated {what} literal");
    }

    // 사용자 정의 리터럴 접미(""sv, 'a'_x)는 식별자 글자로 이어 붙인다.
    private static void ReadSuffix(Reader reader, StringBuilder spelling)
    {
        reader.SkipSplices();
        while (!reader.AtEnd && IsIdentifierPart(reader.Peek()))
        {
            spelling.Append(reader.Advance());
            reader.SkipSplices();
        }
    }

    private static bool IsLiteralPrefix(string identifier, char quote) => quote == '"'
        ? identifier is "L" or "u8" or "u" or "U" or "R" or "LR" or "u8R" or "uR" or "UR"
        : identifier is "L" or "u8" or "u" or "U";

    private static bool IsIdentifierStart(char value) => char.IsAsciiLetter(value) || value == '_' || value >= 0x80;

    private static bool IsIdentifierPart(char value) => IsIdentifierStart(value) || char.IsAsciiDigit(value);

    private static MetadataException Error(string file, int line, string message) =>
        new MetadataException("reflected header tokenizer: " + message, "RMC2000",
            "Fix the C++ source; reflected headers must be valid C++ token sequences.").At(new SourceSite(file, line));

    // 원문 글자를 읽는다. 일반 읽기(Peek·Advance)는 줄 이음을 건너뛰고, raw 읽기는 원문 그대로다. 줄 번호는 물리 줄이다(\r\n·\n).
    private sealed class Reader(string text)
    {
        private int position;

        public int Line { get; private set; } = 1;

        public bool AtEnd => position >= text.Length;

        // 지금 자리의 줄 이음(역슬래시 + 줄바꿈, 사이 공백은 받지 않는다)을 모두 건너뛴다.
        public void SkipSplices()
        {
            while (position < text.Length && text[position] == '\\')
            {
                int next = position + 1;
                if (next < text.Length && text[next] == '\r' && next + 1 < text.Length && text[next + 1] == '\n')
                {
                    position = next + 2;
                    ++Line;
                }
                else if (next < text.Length && text[next] == '\n')
                {
                    position = next + 1;
                    ++Line;
                }
                else
                {
                    return;
                }
            }
        }

        // offset만큼 앞의 글자다(줄 이음은 건너뛴다). 끝을 넘으면 '\0'이다. \r\n은 \n 하나로 보인다.
        public char Peek(int offset = 0)
        {
            int cursor = position;
            for (int step = 0; ; ++step)
            {
                cursor = SkipSplicesFrom(cursor);
                if (cursor >= text.Length)
                {
                    return '\0';
                }

                if (step == offset)
                {
                    return text[cursor] == '\r' && cursor + 1 < text.Length && text[cursor + 1] == '\n' ? '\n' : text[cursor];
                }

                cursor += text[cursor] == '\r' && cursor + 1 < text.Length && text[cursor + 1] == '\n' ? 2 : 1;
            }
        }

        public bool Matches(string spelling)
        {
            for (int index = 0; index < spelling.Length; ++index)
            {
                if (Peek(index) != spelling[index])
                {
                    return false;
                }
            }

            return true;
        }

        public char Advance()
        {
            SkipSplices();
            return AdvanceRaw();
        }

        public char PeekRaw() => text[position] == '\r' && position + 1 < text.Length && text[position + 1] == '\n' ? '\n' : text[position];

        public bool MatchesRaw(string spelling) => string.CompareOrdinal(text, position, spelling, 0, spelling.Length) == 0;

        public char AdvanceRaw()
        {
            char value = text[position];
            if (value == '\r' && position + 1 < text.Length && text[position + 1] == '\n')
            {
                position += 2;
                ++Line;
                return '\n';
            }

            ++position;
            if (value == '\n')
            {
                ++Line;
            }

            return value;
        }

        private int SkipSplicesFrom(int cursor)
        {
            while (cursor < text.Length && text[cursor] == '\\')
            {
                int next = cursor + 1;
                if (next < text.Length && text[next] == '\r' && next + 1 < text.Length && text[next + 1] == '\n')
                {
                    cursor = next + 2;
                }
                else if (next < text.Length && text[next] == '\n')
                {
                    cursor = next + 1;
                }
                else
                {
                    break;
                }
            }

            return cursor;
        }
    }
}
