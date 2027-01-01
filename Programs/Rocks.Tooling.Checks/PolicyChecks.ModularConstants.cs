using System.Text;
using System.Text.RegularExpressions;

namespace Rocks.Tooling.Checks;

// 다른 모듈 함수의 주소를 담은 상수 초기값(Docs/Design/BuildTargets/03-Design/03.08-LinkType.ko.md BS8d8). Modular의 Windows에서 그 함수는
// dllimport라 주소가 상수식이 아니고, 한 이미지로 링크하는 타깃은 같은 소스를 컴파일한다. 그래서 Modular를 빌드하기 전에는 드러나지 않는다.
public static partial class PolicyChecks
{
    private const string ModularConstantRule = "modular-constant-address";

    // 시험 소스는 모듈이 달라도 시험 실행 파일 이미지 하나에 들어간다.
    private const string TestImage = "Tests";

    // 타입의 생성 코드가 모듈 밖으로 내보내는 함수의 주소다. 헤더에 본문이 있는 함수(Id 등)는 쓰는 모듈에 사본이 있어 대상이 아니다.
    private static readonly Regex GeneratedFunctionAddress = Pattern(
        "\\bGeneratedType\\s*<\\s*(?<type>(?:::\\s*)?\\w+(?:\\s*::\\s*\\w+)*)(?<arguments>\\s*<[^<>;]*>)?\\s*>\\s*::\\s*" +
        "(?<function>Schema|NativeKey|Settings|Ops|Register|CopyValue|ValidateSelf|ValidateTree|VerifyGenerated)\\b(?!\\s*\\()");

    private static readonly string[] ReflectionMacros = ["ROCKS_CLASS", "ROCKS_STRUCT", "ROCKS_ENUM", "ROCKS_INTERFACE"];

    private static readonly Regex ReflectedDeclaration = Pattern("\\bROCKS_(?:CLASS|STRUCT|ENUM|INTERFACE)\\s*\\(");

    // 선언 매크로 바로 뒤의 타입 머리다(예: struct [[nodiscard]] ROCKS_CORE_API Name).
    private static readonly Regex ReflectedTypeName = Pattern(
        "\\G\\s*(?:enum\\s+class|enum\\s+struct|enum|class|struct)\\s+(?:\\[\\[[^\\]]*\\]\\]\\s*|alignas\\s*\\([^)]*\\)\\s*|ROCKS_\\w+_API\\s+)*" +
        "(?<name>\\w+)");

    private static readonly Regex BoundTypeName = Pattern("\\bBinds\\s*=\\s*\"(?:[^\"<]*::)?(?<name>\\w+)(?:<[^\"]*>)?\"");

    private static readonly Regex ConstantSpecifier = Pattern("\\b(?:constexpr|constinit)\\b");

    // 문장의 머리에서 닫힌 괄호와, 식을 둘러싼 괄호의 자리에 남기는 표시다.
    private const char ClosedGroup = '\u0001';
    private const char OpenGroup = '\u0002';

    // 선언의 이름까지다. 그 뒤(초기값)에 나오는 constexpr는 람다의 지정자다.
    private static readonly Regex DeclaratorEnd = Pattern("[=\\u0002]");

    private static readonly Regex ConstexprIf = Pattern("\\bif\\s+constexpr\\b");

    // constexpr 생성자의 초기화 목록이다(H() : f(…)). 상수로 쓰는 자리가 아니면 오류가 아니다.
    private static readonly Regex ConstructorInitializers = Pattern("\\u0001\\s*(?:noexcept\\s*\\u0001?\\s*)?:(?!:)");

    private static readonly Regex DefaultArgument = Pattern("(?<![=!<>])=(?!=)");

    // 중괄호 앞의 글이 함수·제어문의 본문을 여는 모양이다(초기값 목록이 아니다).
    private static readonly Regex FunctionBodyHead = Pattern(
        "(?:\\)\\s*(?:(?:const|noexcept|override|final|mutable|constexpr|&&?)\\s*)*(?:->[^;{}()=]*)?|\\)[^;{}=]*\\brequires\\b(?![^;{}]*\\bconstexpr\\b)[^;{}]*|\\b(?:else|do|try)\\s*)$");

    private static readonly Regex LambdaHead = Pattern(
        "(?:^|[^\\w\\s\\])]|\\breturn)\\s*\\[[^\\[\\]]*\\]\\s*(?:<[^<>]*>\\s*)?(?:\\([^()]*(?:\\([^()]*\\)[^()]*)*\\)\\s*)?" +
        "(?:(?:noexcept\\s*(?:\\([^()]*\\))?|mutable|constexpr|consteval|static)\\s*)*(?:->[^;{}()=]*)?$");

    private static readonly Regex TypeBodyHead = Pattern(
        "(?:^|[\\s)>])(?:struct|class|union|enum|namespace)\\b[^=]*$|\\bextern\\s*$");

    private static readonly Regex TemplateHead = Pattern("\\btemplate\\s*<[^<>]*(?:<[^<>]*>[^<>]*)*>");

    /// <summary>
    /// 상수 초기값(<c>constexpr</c>·<c>constinit</c> 변수)에 다른 모듈의 생성 함수 주소(<c>&amp;GeneratedType&lt;X&gt;::Schema</c> 등)를
    /// 담으면 거부한다(규칙 <c>modular-constant-address</c>).
    /// <list type="bullet">
    /// <item>모듈은 파일에서 가장 가까운 <c>.Build.cs</c>의 폴더이고, 타입의 모듈은 <c>ROCKS_STRUCT</c> 등으로 선언한 파일의 모듈이다.
    /// 모듈 <c>Tests/</c>는 시험 실행 파일에 들어가므로 그 모듈과 다르고, 시험끼리는 같다.</item>
    /// <item>같은 모듈의 타입은 허용한다. 공개 헤더는 다른 모듈도 컴파일하므로 자기 모듈의 타입이어도 거부한다.</item>
    /// <item>함수 본문 안의 식은 그 문장이 상수 변수의 선언일 때만 본다. 바로 부르는 람다(<c>[] { … }()</c>)의 본문은 그 결과를 받는
    /// 변수의 초기값으로 본다.</item>
    /// </list>
    /// 알려진 lexical 한계: 매크로나 타입 별칭(<c>using G = GeneratedType&lt;X&gt;</c>) 너머의 주소, 템플릿 인자에 따라 정해지는 타입, 이름이 같은
    /// 타입이 자기 모듈에도 있는 경우, 시험이 include하는 비공개 헤더의 상수, <c>constexpr</c> 함수가 돌려주거나 다른 함수에 넘긴 람다가 돌려준
    /// 주소, 이름 없는 struct의 변수는 보지 못한다.
    /// </summary>
    public static IReadOnlyList<CheckFailure> ModularConstantAddresses(string root)
    {
        HashSet<string> modules = Files(root, OwnedSourceRoots).Where(path => path.EndsWith(".Build.cs", StringComparison.Ordinal))
            .Select(path => ParentFolder(Relative(root, path))).ToHashSet(StringComparer.Ordinal);
        Dictionary<string, HashSet<string>> owners = new(StringComparer.Ordinal);
        List<(string Relative, string Code)> users = [];
        foreach (string path in NativeSources(root, OwnedSourceRoots))
        {
            string text = File.ReadAllText(path, StrictUtf8);
            bool uses = text.Contains("GeneratedType", StringComparison.Ordinal);
            bool declares = ReflectionMacros.Any(macro => text.Contains(macro, StringComparison.Ordinal));
            if (!uses && !declares)
            {
                continue;
            }

            string relative = Relative(root, path);
            string code = WithoutPreprocessorLines(WithoutCommentsAndLiterals(text));
            if (declares && ImageOf(relative, modules) is string image)
            {
                AddReflectedTypes(text.Contains("Binds", StringComparison.Ordinal) ? WithoutComments(text) : code, code, image, owners);
            }

            if (uses)
            {
                users.Add((relative, code));
            }
        }

        List<CheckFailure> failures = [];
        foreach ((string relative, string code) in users)
        {
            string? image = ImageOf(relative, modules);
            bool shared = image is not null && image != TestImage && relative.StartsWith(image + "/Public/", StringComparison.Ordinal);
            foreach (Match match in GeneratedFunctionAddress.Matches(code))
            {
                string type = match.Groups["type"].Value;
                string name = type[(type.LastIndexOf(':') + 1)..].Trim();
                string spelled = Regex.Replace(type + match.Groups["arguments"].Value, "\\s+", " ");
                if (image is null || !owners.TryGetValue(name, out HashSet<string>? declaring) ||
                    (declaring.Contains(image) && !shared) || !IsConstantInitializer(code, match.Index))
                {
                    continue;
                }

                string function = match.Groups["function"].Value;
                string remedy = function == "Schema"
                    ? $"use &TypeOf<{spelled}> (for an enum, a function template in a header that calls GeneratedType<E>::Schema()) or a const table"
                    : "store the address of an inline function in a header that makes the call, or use a const table";
                string reason = declaring.Contains(image)
                    ? "a public header is compiled by other modules, where this function is imported"
                    : $"{spelled} belongs to {string.Join(", ", declaring.Order(StringComparer.Ordinal))}";
                failures.Add(new(relative, LineAt(code, match.Index), ModularConstantRule,
                    $"the address of GeneratedType<{spelled}>::{function} is not a constant expression in Modular builds ({reason}); {remedy}"));
            }
        }

        return failures;
    }

    private static string ParentFolder(string relative) => relative[..Math.Max(relative.LastIndexOf('/'), 0)];

    // 이 파일이 링크되는 이미지다: 모듈 폴더, 또는 시험 소스면 TestImage. 모듈에 들지 않는 파일은 null이다.
    private static string? ImageOf(string relative, HashSet<string> modules)
    {
        if (IsTestSource(relative))
        {
            return TestImage;
        }

        for (string folder = ParentFolder(relative); folder.Length != 0; folder = ParentFolder(folder))
        {
            if (modules.Contains(folder))
            {
                return folder;
            }
        }

        return null;
    }

    // code는 주석·리터럴·전처리 줄을 비운 글, literals는 주석만 비운 글이다(Binds가 가리키는 실제 타입 이름을 읽는다). 길이가 같다.
    private static void AddReflectedTypes(string literals, string code, string image, Dictionary<string, HashSet<string>> owners)
    {
        foreach (Match match in ReflectedDeclaration.Matches(code))
        {
            int end = match.Index + match.Length;
            for (int depth = 1; end < code.Length && depth != 0; ++end)
            {
                depth += code[end] switch
                {
                    '(' => 1,
                    ')' => -1,
                    _ => 0
                };
            }

            Match declared = ReflectedTypeName.Match(code, end);
            Match bound = BoundTypeName.Match(literals[match.Index..end]);
            foreach (Match name in new[] { declared, bound }.Where(name => name.Success))
            {
                if (!owners.TryGetValue(name.Groups["name"].Value, out HashSet<string>? declaring))
                {
                    owners.Add(name.Groups["name"].Value, declaring = new(StringComparer.Ordinal));
                }

                declaring.Add(image);
            }
        }
    }

    // index의 식이 constexpr·constinit 변수의 초기값 안에 있는가. 문장의 처음까지 거꾸로 가며 닫힌 괄호 안은 건너뛴다.
    private static bool IsConstantInitializer(string code, int index)
    {
        StringBuilder head = new();
        int depth = 0;
        for (int position = index - 1; position >= 0; --position)
        {
            char character = code[position];
            bool closing = character is ')' or ']' or '}';
            bool opening = character is '(' or '[' or '{';
            if (closing && !(character == '}' && depth == 0 && EndsStatement(code, position)))
            {
                ++depth;
                continue;
            }

            if (opening && depth != 0)
            {
                if (--depth == 0 && character == '(')
                {
                    head.Insert(0, ClosedGroup);
                }

                continue;
            }

            if (depth != 0)
            {
                continue;
            }

            if (closing || character == ';' || (character == '{' && BodyOf(code, position) != BodyKind.None))
            {
                // 문장의 처음이다. 바로 부르는 람다 안이면 그 결과를 받는 바깥 문장을 이어서 본다.
                if (IsConstantHead(head))
                {
                    return true;
                }

                position = CalledLambda(code, character == '{' ? position : EnclosingBrace(code, position));
                if (position < 0)
                {
                    return false;
                }

                head.Clear().Append(OpenGroup);
                continue;
            }

            if (character == '(' && DefaultArgument.IsMatch(head.ToString()))
            {
                return false;
            }

            head.Insert(0, opening ? OpenGroup : character);
        }

        return IsConstantHead(head);
    }

    private static bool IsConstantHead(StringBuilder head)
    {
        string text = ConstexprIf.Replace(TemplateHead.Replace(head.ToString(), " "), " ");
        Match end = DeclaratorEnd.Match(text);
        string declarator = end.Success ? text[..end.Index] : text;
        return ConstantSpecifier.IsMatch(declarator) && !ConstructorInitializers.IsMatch(declarator);
    }

    // 닫는 중괄호 뒤가 새 문장인가(함수·타입의 본문이 끝난 자리). 초기값 목록의 중괄호 뒤에는 쉼표·괄호·연산자·세미콜론이 온다.
    private static bool EndsStatement(string code, int brace)
    {
        int next = brace + 1;
        while (next < code.Length && char.IsWhiteSpace(code[next]))
        {
            ++next;
        }

        return next < code.Length && (char.IsLetter(code[next]) || code[next] is '_' or '~' ||
                                      code.AsSpan(next).StartsWith("[[") || code.AsSpan(next).StartsWith("::"));
    }

    private enum BodyKind
    {
        // 초기값 목록이다.
        None,
        Lambda,
        // 제어문의 본문이나 맨 블록이다.
        Block,
        // 함수·타입·이름 공간의 본문이다.
        Other
    }

    private static readonly Regex ControlHead = Pattern("^\\s*(?:(?:else\\s+)?if|for|while|switch|else|do|try|catch)\\b");

    // 중괄호가 여는 것이다.
    private static BodyKind BodyOf(string code, int brace)
    {
        int start = brace;
        for (int depth = 0; start > 0; --start)
        {
            char previous = code[start - 1];
            if (previous == ')')
            {
                ++depth;
            }
            else if (previous == '(' && depth != 0)
            {
                --depth;
            }
            else if (depth == 0 && previous is ';' or '{' or '}')
            {
                break;
            }
        }

        string head = TemplateHead.Replace(code[start..brace], " ").TrimEnd();
        if (head.Length == 0)
        {
            // 목록의 첫 원소이거나 맨 블록이다. 바깥 중괄호가 본문이면 블록이다.
            return start > 0 && code[start - 1] == '{' && BodyOf(code, start - 1) == BodyKind.None ? BodyKind.None : BodyKind.Block;
        }

        if (ControlHead.IsMatch(head))
        {
            return LambdaHead.IsMatch(head) ? BodyKind.Lambda : BodyKind.Block;
        }

        if (LambdaHead.IsMatch(head))
        {
            return BodyKind.Lambda;
        }

        return FunctionBodyHead.IsMatch(head) || (TypeBodyHead.IsMatch(head) && !ConstantSpecifier.IsMatch(head)) ? BodyKind.Other : BodyKind.None;
    }

    // brace가 여는 본문을 둘러싼, 바로 부르는 람다의 여는 중괄호다(블록은 지나간다). 없으면 -1이다.
    private static int CalledLambda(string code, int brace)
    {
        while (brace >= 0 && BodyOf(code, brace) == BodyKind.Block)
        {
            brace = EnclosingBrace(code, brace);
        }

        return brace >= 0 && BodyOf(code, brace) == BodyKind.Lambda && IsCalledWhereWritten(code, brace) ? brace : -1;
    }

    // 람다의 본문 뒤에 호출이 오는가(괄호로 싼 람다도 본다).
    private static bool IsCalledWhereWritten(string code, int opening)
    {
        int position = opening;
        for (int depth = 0; position < code.Length; ++position)
        {
            if (code[position] == '{')
            {
                ++depth;
            }
            else if (code[position] == '}' && --depth == 0)
            {
                break;
            }
        }

        do
        {
            ++position;
        } while (position < code.Length && (char.IsWhiteSpace(code[position]) || code[position] == ')'));

        return position < code.Length && code[position] == '(';
    }

    private static int EnclosingBrace(string code, int index)
    {
        int depth = 0;
        for (int position = index - 1; position >= 0; --position)
        {
            if (code[position] == '}')
            {
                ++depth;
            }
            else if (code[position] == '{' && --depth < 0)
            {
                return position;
            }
        }

        return -1;
    }
}
