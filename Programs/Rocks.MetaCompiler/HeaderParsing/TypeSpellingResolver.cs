using System.Text;

namespace Rocks.MetaCompiler;

/// <summary>
/// 리플렉션 헤더에 쓴 형식 토큰을 clang 앞단이 내던 정규 철자로 바꾼다(Docs/Design/ReflectionHeaderParser.ko.md 5절 — UHT식 이름 해석).
/// <list type="bullet">
/// <item>이름은 선언 자리의 찾기 범위(자기·base·바깥 클래스, 안쪽부터 바깥 namespace, 전역) 순서로 알려진 이름 표에서 찾는다. 알려진 이름은 리플렉션 타입,
/// Binds 실제 타입(템플릿 이름 포함), Core 키워드 표(<see cref="CoreKeywordTable"/>)다.</item>
/// <item>정규 철자 형식은 clang 출력과 같다: 한정 이름(앞 <c>::</c> 없음), 내장 형식은 풀린 이름(<c>unsigned int</c>), 템플릿 인자는 <c>, </c>로 잇고 닫기는
/// <c>&gt;&gt;</c>로 붙이며 기본값과 같은 끝 인자는 뺀다, 수식자는 <c>const T &amp;</c>·<c>T *</c>.</item>
/// <item>모르는 이름·지원하지 않는 구성은 실패다(<see cref="TryResolve"/>가 이유를 돌려준다 — 추정하지 않는다).</item>
/// </list>
/// </summary>
internal sealed class TypeSpellingResolver(IReadOnlySet<string> knownTypes, IReadOnlySet<string> knownTemplates, CoreKeywordTable.DataModel dataModel,
    IReadOnlyDictionary<string, string>? usingDeclarations = null)
{
    // namespace 범위 using 선언(그 namespace 안 한정 이름 → 대상 철자 — 5절). 대상은 C++처럼 선언한 namespace부터 바깥으로, 마지막에 전역에서 찾는다.
    private readonly IReadOnlyDictionary<string, string> usings = usingDeclarations ?? new Dictionary<string, string>(StringComparer.Ordinal);

    private static readonly HashSet<string> BuiltinWords = new(StringComparer.Ordinal)
    {
        "unsigned", "signed", "short", "long", "int", "char", "bool", "float", "double", "void", "wchar_t", "char8_t", "char16_t", "char32_t"
    };

    private readonly IReadOnlyDictionary<string, string> aliases = CoreKeywordTable.Aliases(dataModel);

    /// <summary>
    /// tokens(형식 철자 — 선언 지정자 <c>mutable</c> 등은 뺀 것)를 정규 철자로 바꾼다. scopes는 찾기 범위 접두다(안쪽부터, 마지막은 빈 문자열 = 전역).
    /// </summary>
    public bool TryResolve(IReadOnlyList<CppToken> tokens, IReadOnlyList<string> scopes, out string spelling, out string? error)
    {
        var cursor = new Cursor(tokens);
        try
        {
            spelling = Type(cursor, scopes);
            if (!cursor.AtEnd)
            {
                throw new FormatException($"unexpected '{cursor.Current.Text}' in type");
            }

            error = null;
            return true;
        }
        catch (FormatException failure)
        {
            spelling = string.Join(" ", tokens.Select(token => token.Text));
            error = failure.Message;
            return false;
        }
    }

    // [const] 단순형 [const] (* [const])* [&|&&]
    private string Type(Cursor cursor, IReadOnlyList<string> scopes)
    {
        bool isConst = false;
        while (cursor.Is("const") || cursor.Is("volatile") || cursor.Is("typename") || cursor.Is("struct") || cursor.Is("class") || cursor.Is("enum"))
        {
            isConst |= cursor.Current.Text == "const";
            if (cursor.Current.Text == "volatile")
            {
                throw new FormatException("volatile is not supported in reflected types");
            }

            cursor.Next();
        }

        string simple = Simple(cursor, scopes);
        while (cursor.Is("const"))
        {
            isConst = true;
            cursor.Next();
        }

        var text = new StringBuilder((isConst ? "const " : "") + simple);
        bool pointer = false;
        while (cursor.IsPunctuator("*"))
        {
            text.Append(pointer ? "*" : " *");
            pointer = true;
            cursor.Next();
            if (cursor.Is("const"))
            {
                text.Append("const");
                cursor.Next();
            }
        }

        if (cursor.IsPunctuator("&") || cursor.IsPunctuator("&&"))
        {
            text.Append(pointer ? "" : " ").Append(cursor.Current.Text);
            cursor.Next();
        }

        return text.ToString();
    }

    private string Simple(Cursor cursor, IReadOnlyList<string> scopes)
    {
        if (cursor.AtEnd)
        {
            throw new FormatException("missing type");
        }

        if (cursor.Current.Kind == CppTokenKind.Identifier && BuiltinWords.Contains(cursor.Current.Text))
        {
            var words = new List<string>();
            while (!cursor.AtEnd && cursor.Current.Kind == CppTokenKind.Identifier && BuiltinWords.Contains(cursor.Current.Text))
            {
                words.Add(cursor.Current.Text);
                cursor.Next();
            }

            return Builtin(words);
        }

        bool global = false;
        if (cursor.IsPunctuator("::"))
        {
            global = true;
            cursor.Next();
        }

        var parts = new List<string>();
        List<string>? arguments = null;
        while (true)
        {
            if (cursor.AtEnd || cursor.Current.Kind != CppTokenKind.Identifier)
            {
                throw new FormatException("expected a type name");
            }

            parts.Add(cursor.Current.Text);
            cursor.Next();
            if (cursor.IsPunctuator("<"))
            {
                arguments = TemplateArguments(cursor, scopes);
            }

            if (cursor.IsPunctuator("::") && arguments is null)
            {
                cursor.Next();
                continue;
            }

            if (cursor.IsPunctuator("::"))
            {
                throw new FormatException("member types of template instances are not supported in reflected types");
            }

            break;
        }

        string written = string.Join("::", parts);
        IReadOnlyList<string> searched = global ? [""] : scopes;
        string qualified = Lookup(written, searched, arguments is not null)
            ?? (arguments is not null && Lookup(written, searched, false) is not null
                ? throw new FormatException($"'{written}' is not a template")
                : throw new FormatException($"unknown type name '{written}'"));
        if (aliases.TryGetValue(qualified, out string? target))
        {
            if (arguments is not null)
            {
                throw new FormatException($"'{written}' is not a template");
            }

            return target;
        }

        if (arguments is null)
        {
            return qualified;
        }

        if (CoreKeywordTable.Templates.TryGetValue(qualified, out string?[]? defaults) && !CoreKeywordTable.Variadic.Contains(qualified))
        {
            // 기본 인자를 채운 뒤(쓰지 않은 끝 인자), 기본값과 같은 끝 인자를 뺀다 — clang 출력과 같다.
            // {0}은 첫 인자의 정규 철자다(SeededHash<K>).
            var full = new List<string>(arguments);
            string first = full.Count != 0 ? full[0] : "";
            for (int index = full.Count; index < defaults.Length && defaults[index] is string fill; ++index)
            {
                full.Add(string.Format(System.Globalization.CultureInfo.InvariantCulture, fill, first));
            }

            while (full.Count != 0 && full.Count <= defaults.Length && defaults[full.Count - 1] is string last &&
                   string.Format(System.Globalization.CultureInfo.InvariantCulture, last, first) == full[^1])
            {
                full.RemoveAt(full.Count - 1);
            }

            arguments = full;
        }

        return qualified + "<" + string.Join(", ", arguments) + ">";
    }

    // '<' … '>' — 인자는 형식 또는 정수 상수(토큰 철자 그대로)다. 빈 목록도 받는다.
    private List<string> TemplateArguments(Cursor cursor, IReadOnlyList<string> scopes)
    {
        cursor.Next();
        var arguments = new List<string>();
        if (cursor.IsPunctuator(">"))
        {
            cursor.Next();
            return arguments;
        }

        while (true)
        {
            if (!cursor.AtEnd && cursor.Current.Kind == CppTokenKind.Number)
            {
                arguments.Add(cursor.Current.Text);
                cursor.Next();
            }
            else
            {
                arguments.Add(Type(cursor, scopes));
            }

            if (cursor.IsPunctuator(","))
            {
                cursor.Next();
                continue;
            }

            if (cursor.IsPunctuator(">"))
            {
                cursor.Next();
                return arguments;
            }

            throw new FormatException("unterminated template argument list");
        }
    }

    // 찾기 범위마다 접두 + 이름을 알려진 이름 표·Core 표에서 찾는다(처음 찾은 것). template은 템플릿 이름 표에서 찾는다.
    private string? Lookup(string written, IReadOnlyList<string> scopes, bool template, int depth = 0)
    {
        foreach (string scope in scopes)
        {
            string candidate = scope.Length == 0 ? written : scope + "::" + written;
            bool found = template
                ? knownTemplates.Contains(candidate) || CoreKeywordTable.Templates.ContainsKey(candidate)
                : knownTypes.Contains(candidate) || aliases.ContainsKey(candidate) || CoreKeywordTable.Values.Contains(candidate);
            if (found)
            {
                return candidate;
            }

            // using X::Y; 가 이 범위에 Y를 더한다(C++ 이름 찾기 — 같은 범위에서 멈춘다).
            if (depth < MaxUsingDepth && usings.TryGetValue(candidate, out string? target))
            {
                List<string> targetScopes = [];
                for (string prefix = scope; prefix.Length != 0; prefix = prefix.Contains("::", StringComparison.Ordinal) ? prefix[..prefix.LastIndexOf("::", StringComparison.Ordinal)] : "")
                {
                    targetScopes.Add(prefix);
                }

                targetScopes.Add("");

                if (Lookup(target, targetScopes, template, depth + 1) is string resolved)
                {
                    return resolved;
                }
            }
        }

        return null;
    }

    // using 선언이 다른 using 선언을 가리킬 때 따라가는 깊이 상한이다(순환을 끊는다).
    private const int MaxUsingDepth = 8;

    // 내장 형식 낱말 조합 → clang 정규 이름이다(순서 무관 — C++ 규칙).
    private static string Builtin(List<string> words)
    {
        int longs = words.Count(word => word == "long");
        bool unsigned = words.Contains("unsigned");
        bool signed = words.Contains("signed");
        List<string> rest = [.. words.Where(word => word is not ("unsigned" or "signed" or "long" or "short" or "int"))];
        bool isShort = words.Contains("short");
        if (rest.Count > 1 || (rest.Count == 1 && (longs != 0 || isShort || ((unsigned || signed) && rest[0] != "char"))))
        {
            if (!(rest.Count == 1 && rest[0] == "double" && longs == 1 && !unsigned && !signed && !isShort))
            {
                throw new FormatException("invalid combination of builtin type words: " + string.Join(" ", words));
            }

            return "long double";
        }

        if (rest.Count == 1)
        {
            return rest[0] == "char" ? (unsigned ? "unsigned char" : signed ? "signed char" : "char") : rest[0];
        }

        string core = isShort ? "short" : longs == 2 ? "long long" : longs == 1 ? "long" : "int";
        return unsigned ? "unsigned " + core : core;
    }

    private sealed class Cursor(IReadOnlyList<CppToken> tokens)
    {
        private int index;

        public bool AtEnd => index >= tokens.Count;

        public CppToken Current => tokens[index];

        public void Next() => ++index;

        public bool Is(string identifier) => !AtEnd && tokens[index].IsIdentifier(identifier);

        public bool IsPunctuator(string punctuator) => !AtEnd && tokens[index].IsPunctuator(punctuator);
    }
}
