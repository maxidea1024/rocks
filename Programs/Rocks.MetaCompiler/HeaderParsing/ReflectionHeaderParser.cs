using System.Text;
using System.Text.RegularExpressions;

namespace Rocks.MetaCompiler;

/// <summary>
/// 리플렉션 헤더 하나를 토큰으로 읽어 리플렉션 타입 선언을 모은다(Docs/Design/ReflectionHeaderParser.ko.md 7절 — UHT식, clang 없음).
/// <list type="bullet">
/// <item>namespace(inline·중첩 이름·익명), <c>extern "C++"</c>, 클래스·struct·union(리플렉션이 아니어도 본문 안 중첩 표지를 찾는다), enum을 따라간다.</item>
/// <item>표지 <c>ROCKS_CLASS</c>·<c>ROCKS_STRUCT</c>·<c>ROCKS_ENUM</c> 바로 뒤에는 완전한 정의가 와야 한다. 리플렉션 본문에서는 접근 지정자,
/// <c>ROCKS_GENERATED_BODY()</c>, <c>ROCKS_PROPERTY</c>·<c>ROCKS_NATIVE</c> 멤버, <c>ROCKS_FUNCTION</c> 함수, <c>ROCKS_SETTER</c>·<c>ROCKS_GETTER</c>·<c>ROCKS_RPC_SENDER</c>를 읽고,
/// 표지 없는 비정적 데이터 멤버를 따로 모은다(규칙 판정은 호출자 — 같은 문서 2.1절).</item>
/// <item>그 밖의 선언(함수 정의·생성자 초기화 목록·람다·중괄호 초기화·템플릿)은 끝을 정확히 찾아 건너뛴다.</item>
/// <item>모르는 구성(표지 뒤 정의 없음, 짝 없는 괄호, 표지 인자 괄호 없음)은 RMC2000이다.</item>
/// </list>
/// 사용 예: <c>IReadOnlyList&lt;ParsedType&gt; types = ReflectionHeaderParser.Parse(path, File.ReadAllText(path));</c>
/// </summary>
internal sealed partial class ReflectionHeaderParser
{
    private const string ParameterMacro = "ROCKS_PARAMETER";

    private readonly string file;

    private readonly IReadOnlyList<ActiveToken> tokens;

    private readonly List<ParsedType> types = [];

    private readonly List<ParsedConstant> constants = [];

    // 리플렉션 헤더 안 비리플렉션 레코드(한정 이름)와 클래스 템플릿(한정 이름)이다(ROCKS_STRUCT의 비리플렉션 빈 base 해석 — 2.3절).
    private readonly List<string> plainRecords = [];

    private readonly List<string> plainTemplates = [];

    // namespace 범위 using 선언(using X::Y;)이다: (그 namespace 안 한정 이름 '범위::Y', 쓴 대상 철자 'X::Y' — 앞 '::' 없이).
    private readonly List<(string Name, string Target)> usingDeclarations = [];

    // 한정 이름 마디(namespace·바깥 클래스)다.
    private readonly List<string> scope = [];

    private int index;

    private ReflectionHeaderParser(string file, IReadOnlyList<ActiveToken> tokens)
    {
        this.file = file;
        this.tokens = tokens;
    }

    /// <summary>헤더 text(경로 file)의 리플렉션 타입을 선언 순서로 돌려준다.</summary>
    /// <exception cref="MetadataException">토큰화·전처리·선언 구조 오류(RMC2000).</exception>
    public static IReadOnlyList<ParsedType> Parse(string file, string text) => ParseHeader(file, text).Types;

    /// <summary>헤더 text(경로 file)의 리플렉션 타입과 리플렉션 상수(<c>ROCKS_CONSTANT</c>)를 선언 순서로 돌려준다.</summary>
    /// <exception cref="MetadataException">토큰화·전처리·선언 구조 오류(RMC2000).</exception>
    public static (IReadOnlyList<ParsedType> Types, IReadOnlyList<ParsedConstant> Constants) ParseHeader(string file, string text)
    {
        ParsedHeader header = ParseAll(file, text);
        return (header.Types, header.Constants);
    }

    /// <summary>헤더 text(경로 file)의 리플렉션 타입·리플렉션 상수와 비리플렉션 레코드·클래스 템플릿 이름(한정 이름)이다.</summary>
    /// <exception cref="MetadataException">토큰화·전처리·선언 구조 오류(RMC2000).</exception>
    public static ParsedHeader ParseAll(string file, string text)
    {
        var parser = new ReflectionHeaderParser(file, HeaderPreprocessor.Filter(file, CppTokenizer.Tokenize(file, text)));
        parser.ParseScope(null);
        if (!parser.AtEnd)
        {
            throw parser.Error(parser.Current.Line, "unbalanced '}'");
        }

        return new(parser.types, parser.constants, parser.plainRecords, parser.plainTemplates, parser.usingDeclarations);
    }

    [GeneratedRegex(@"^ROCKS_[A-Z0-9_]+_API$", RegexOptions.CultureInvariant)]
    private static partial Regex ApiMacro();

    private bool AtEnd => index >= tokens.Count;

    private CppToken Current => tokens[index].Token;

    private CppToken At(int offset) => index + offset < tokens.Count ? tokens[index + offset].Token : default;

    // namespace·클래스 본문을 '}' 전까지 읽는다(owner는 리플렉션 클래스·struct 본문일 때 그 타입, access는 지금 접근 지정자).
    private void ParseScope(ParsedType? owner, bool classScope = false, string access = "public")
    {
        while (!AtEnd)
        {
            CppToken token = Current;
            if (token.IsPunctuator("}"))
            {
                return;
            }

            if (token.IsPunctuator(";"))
            {
                ++index;
                continue;
            }

            // [[속성]]은 뒤 선언에 붙는다 — 건너뛰고 그 선언(표지 멤버일 수 있다)을 읽는다.
            if (token.IsPunctuator("[") && At(1).IsPunctuator("["))
            {
                SkipBalanced();
                continue;
            }

            if (classScope && token.Kind == CppTokenKind.Identifier && token.Text is "public" or "protected" or "private" && At(1).IsPunctuator(":"))
            {
                access = token.Text;
                index += 2;
                continue;
            }

            // 리플렉션 본문의 소멸자(~이름)는 멤버 함수로 읽는다(interface 소멸자 규칙 — RMC3306).
            if (owner is not null && classScope && token.IsPunctuator("~"))
            {
                ParseOtherMember(owner, access);
                continue;
            }

            if (token.Kind != CppTokenKind.Identifier)
            {
                SkipDeclaration();
                continue;
            }

            switch (token.Text)
            {
                case "namespace" when !classScope:
                    ParseNamespace(inline: false);
                    continue;
                case "inline" when !classScope && At(1).IsIdentifier("namespace"):
                    ++index;
                    ParseNamespace(inline: true);
                    continue;
                case "extern" when !classScope && At(1).Kind == CppTokenKind.String && At(2).IsPunctuator("{"):
                    index += 3;
                    ParseScope(null);
                    Expect("}");
                    continue;
                case "ROCKS_CLASS" or "ROCKS_STRUCT" or "ROCKS_ENUM" or "ROCKS_INTERFACE":
                    ParseReflectedType(token, classScope ? access : "public", owner);
                    continue;
                case "ROCKS_CONSTANT" when !classScope:
                    ParseConstant();
                    continue;
                case "using" when !classScope && !At(1).IsIdentifier("namespace"):
                    ParseNamespaceUsing();
                    continue;
                case "ROCKS_CONSTANT":
                    throw Error(token.Line, "ROCKS_CONSTANT must be at namespace scope (Docs/Design/ReflectionHeaderParser.ko.md section 6.2)");
                case "ROCKS_GENERATED_BODY" when owner is not null:
                    ++index;
                    ReadArguments(token);
                    owner.GeneratedBodyLines.Add(token.Line);
                    continue;
                case "ROCKS_PROPERTY" or "ROCKS_NATIVE" when owner is not null:
                    ParseMember(owner, access);
                    continue;
                case "ROCKS_FUNCTION" when owner is not null:
                    ParseFunction(owner, access);
                    continue;
                case "ROCKS_SETTER" or "ROCKS_GETTER" when owner is not null:
                    ParseAccessor(owner, access);
                    continue;
                case "ROCKS_RPC_SENDER" when owner is not null:
                    ParseRpcSender(owner);
                    continue;
                case "ROCKS_PROPERTY" or "ROCKS_NATIVE" or "ROCKS_FUNCTION" or "ROCKS_SETTER" or "ROCKS_GETTER" or "ROCKS_RPC_SENDER" or "ROCKS_GENERATED_BODY" or
                    "ROCKS_ENUMERATOR":
                    throw Error(token.Line, $"{token.Text} outside a reflected class or struct body");
                case "template" when owner is not null && classScope:
                    ParseMemberTemplate(owner, access);
                    continue;
                case "template":
                    SkipTemplate();
                    continue;
                case "class" or "struct" or "union" when IsDefinitionAhead():
                    ParsePlainRecord(classScope ? access : "public");
                    continue;
                case "enum" when IsDefinitionAhead():
                    SkipDeclaration();
                    continue;
            }

            if (owner is not null && classScope)
            {
                ParseOtherMember(owner, access);
                continue;
            }

            SkipDeclaration();
        }
    }

    private void ParseNamespace(bool inline)
    {
        int line = Current.Line;
        ++index;
        var names = new List<string>();
        while (!AtEnd && Current.Kind == CppTokenKind.Identifier)
        {
            // C++20 중첩 inline: namespace a::inline b { }
            if (Current.IsIdentifier("inline"))
            {
                ++index;
                continue;
            }

            names.Add(Current.Text);
            ++index;
            if (!AtEnd && Current.IsPunctuator("::"))
            {
                ++index;
            }
        }

        if (!AtEnd && Current.IsPunctuator("="))
        {
            // namespace 별칭 — 리플렉션 헤더에서는 쓰지 않지만(4절) 구조는 건너뛴다.
            SkipDeclaration();
            return;
        }

        if (AtEnd || !Current.IsPunctuator("{"))
        {
            throw Error(line, "expected '{' after namespace name");
        }

        ++index;
        if (names.Count == 0)
        {
            names.Add("(anonymous namespace)");
        }

        _ = inline;
        scope.AddRange(names);
        ParseScope(null);
        Expect("}");
        scope.RemoveRange(scope.Count - names.Count, names.Count);
    }

    // 표지 + 정의: ROCKS_CLASS(…) class [API] Name [final] [: bases] { … };  ROCKS_ENUM(…) enum class Name : T { … };
    private void ParseReflectedType(CppToken marker, string outerAccess, ParsedType? outer)
    {
        ++index;
        string arguments = ReadArguments(marker);
        ParsedTypeKind kind = marker.Text switch
        {
            "ROCKS_CLASS" => ParsedTypeKind.Class,
            "ROCKS_STRUCT" => ParsedTypeKind.Struct,
            "ROCKS_INTERFACE" => ParsedTypeKind.Interface,
            _ => ParsedTypeKind.Enum
        };
        if (AtEnd)
        {
            throw Error(marker.Line, $"{marker.Text} must be followed by a definition");
        }

        if (Current.IsIdentifier("template"))
        {
            throw Error(marker.Line, $"{marker.Text} cannot mark a template");
        }

        string keyword;
        if (kind == ParsedTypeKind.Enum)
        {
            Expect("enum", marker.Line, $"{marker.Text} must be followed by an enum definition");
            keyword = "enum";
            if (!AtEnd && Current.Kind == CppTokenKind.Identifier && Current.Text is "class" or "struct")
            {
                keyword += " " + Current.Text;
                ++index;
            }
        }
        else
        {
            if (AtEnd || Current.Kind != CppTokenKind.Identifier || Current.Text is not ("class" or "struct"))
            {
                throw Error(marker.Line, $"{marker.Text} must be followed by a class or struct definition");
            }

            keyword = Current.Text;
            ++index;
        }

        string? api = null;
        while (!AtEnd && Current.IsPunctuator("[") && At(1).IsPunctuator("["))
        {
            SkipBalanced();
        }

        if (!AtEnd && Current.Kind == CppTokenKind.Identifier && ApiMacro().IsMatch(Current.Text))
        {
            api = Current.Text;
            ++index;
        }

        if (AtEnd || Current.Kind != CppTokenKind.Identifier)
        {
            throw Error(marker.Line, $"{marker.Text} must be followed by a named definition");
        }

        CppToken name = Current;
        ++index;
        var type = new ParsedType(kind, arguments, Qualify(name.Text), file, marker.Line, name.Line)
        {
            Keyword = keyword,
            ApiMacro = api,
            Outer = outer?.QualifiedName,
            OuterAccess = outerAccess
        };
        if (kind == ParsedTypeKind.Enum)
        {
            if (!AtEnd && Current.IsPunctuator(":"))
            {
                ++index;
                var underlying = new List<CppToken>();
                while (!AtEnd && !Current.IsPunctuator("{") && !Current.IsPunctuator(";"))
                {
                    underlying.Add(Current);
                    ++index;
                }

                type.Underlying = underlying;
            }

            Expect("{", marker.Line, $"{marker.Text} must be followed by a complete enum definition");
            types.Add(type);
            ParseEnumerators(type);
            Expect("}");
            return;
        }

        if (!AtEnd && Current.IsIdentifier("final"))
        {
            type.Final = true;
            ++index;
        }

        if (!AtEnd && Current.IsPunctuator(":"))
        {
            ++index;
            ParseBases(type);
        }

        Expect("{", marker.Line, $"{marker.Text} must be followed by a complete class or struct definition");
        types.Add(type);
        scope.Add(name.Text);
        ParseScope(type, classScope: true, access: keyword == "class" ? "private" : "public");
        scope.RemoveAt(scope.Count - 1);
        Expect("}");
    }

    // base 목록: [access] [virtual] 형식 (, …)* — '{' 전까지. 쉼표는 꺾쇠·괄호 깊이 0에서만 나눈다.
    private void ParseBases(ParsedType type)
    {
        string defaultAccess = type.Keyword == "class" ? "private" : "public";
        while (!AtEnd && !Current.IsPunctuator("{"))
        {
            string access = defaultAccess;
            bool isVirtual = false;
            while (!AtEnd && Current.Kind == CppTokenKind.Identifier && Current.Text is "public" or "protected" or "private" or "virtual")
            {
                if (Current.Text == "virtual")
                {
                    isVirtual = true;
                }
                else
                {
                    access = Current.Text;
                }

                ++index;
            }

            var spelled = new List<CppToken>();
            int angle = 0;
            int paren = 0;
            while (!AtEnd && !(angle == 0 && paren == 0 && (Current.IsPunctuator(",") || Current.IsPunctuator("{"))))
            {
                CppToken token = Current;
                angle += token.IsPunctuator("<") ? 1 : token.IsPunctuator(">") && angle > 0 ? -1 : 0;
                paren += token.IsPunctuator("(") ? 1 : token.IsPunctuator(")") ? -1 : 0;
                spelled.Add(token);
                ++index;
            }

            type.Bases.Add(new(access, isVirtual, spelled));
            if (!AtEnd && Current.IsPunctuator(","))
            {
                ++index;
            }
        }
    }

    private void ParseEnumerators(ParsedType type)
    {
        while (!AtEnd && !Current.IsPunctuator("}"))
        {
            if (Current.IsPunctuator(","))
            {
                ++index;
                continue;
            }

            while (!AtEnd && Current.IsPunctuator("[") && At(1).IsPunctuator("["))
            {
                SkipBalanced();
            }

            if (AtEnd || Current.Kind != CppTokenKind.Identifier)
            {
                throw Error(AtEnd ? type.Line : Current.Line, "expected an enumerator name");
            }

            CppToken name = Current;
            ++index;
            string? arguments = null;
            while (!AtEnd && (Current.IsIdentifier("ROCKS_ENUMERATOR") || (Current.IsPunctuator("[") && At(1).IsPunctuator("["))))
            {
                if (Current.IsIdentifier("ROCKS_ENUMERATOR"))
                {
                    CppToken marker = Current;
                    ++index;
                    if (arguments is not null)
                    {
                        throw Error(marker.Line, "duplicate ROCKS_ENUMERATOR");
                    }

                    arguments = ReadArguments(marker);
                }
                else
                {
                    SkipBalanced();
                }
            }

            var initializer = new List<CppToken>();
            if (!AtEnd && Current.IsPunctuator("="))
            {
                ++index;
                int depth = 0;
                while (!AtEnd && !(depth == 0 && (Current.IsPunctuator(",") || Current.IsPunctuator("}"))))
                {
                    depth += Current.IsPunctuator("(") || Current.IsPunctuator("{") || Current.IsPunctuator("[") ? 1
                        : Current.IsPunctuator(")") || Current.IsPunctuator("}") || Current.IsPunctuator("]") ? -1 : 0;
                    initializer.Add(Current);
                    ++index;
                }
            }

            type.Enumerators.Add(new(name.Text, arguments, initializer, name.Line));
        }
    }

    // 리플렉션이 아닌 클래스·struct·union 정의다. 본문 안의 중첩 표지를 찾고, 정의 뒤 선언자(struct X { } x;)는 건너뛴다.
    private void ParsePlainRecord(string access)
    {
        string keyword = Current.Text;
        ++index;
        while (!AtEnd && Current.IsPunctuator("[") && At(1).IsPunctuator("["))
        {
            SkipBalanced();
        }

        if (!AtEnd && Current.Kind == CppTokenKind.Identifier && ApiMacro().IsMatch(Current.Text))
        {
            ++index;
        }

        string name = "(anonymous)";
        if (!AtEnd && Current.Kind == CppTokenKind.Identifier && Current.Text != "final")
        {
            name = Current.Text;
            ++index;
            while (!AtEnd && Current.IsPunctuator("::") && At(1).Kind == CppTokenKind.Identifier)
            {
                name = At(1).Text;
                index += 2;
            }
        }

        while (!AtEnd && !Current.IsPunctuator("{"))
        {
            ++index;
        }

        if (name != "(anonymous)")
        {
            plainRecords.Add(Qualify(name));
        }

        Expect("{");
        scope.Add(name);
        ParseScope(null, classScope: true, access: keyword == "class" ? "private" : "public");
        scope.RemoveAt(scope.Count - 1);
        Expect("}");
        _ = access;
        SkipDeclaration();
    }

    // ROCKS_PROPERTY(…)·ROCKS_NATIVE(…) 바로 뒤의 데이터 멤버 하나.
    private void ParseMember(ParsedType owner, string access)
    {
        CppToken marker = Current;
        bool editorData = tokens[index].EditorDataBlock;
        ++index;
        string arguments = ReadArguments(marker);
        Declaration declaration = ReadDeclaration();
        if (declaration.FunctionLike && !declaration.DeclaratorParen)
        {
            throw Error(marker.Line, $"{marker.Text} must annotate a data member, not a function");
        }

        Declarator declarator = SplitDeclarator(marker.Line, declaration.Tokens);
        bool isMutable = declarator.Specifiers.Any(token => token.IsIdentifier("mutable"));
        if (declarator.Specifiers.Any(token => token.IsIdentifier("static")))
        {
            throw Error(marker.Line, $"{marker.Text} cannot annotate a static data member");
        }

        List<CppToken> typeTokens = [.. declarator.Specifiers.Where(token => !token.IsIdentifier("mutable"))];
        owner.Members.Add(new(marker.Text == "ROCKS_NATIVE", arguments, declarator.Name.Text, typeTokens, isMutable, declarator.Extents,
            declarator.BitfieldWidth, marker.Line, declarator.Name.Line, access, editorData));
    }

    // ROCKS_FUNCTION(…) 바로 뒤의 멤버 함수 선언 하나.
    private void ParseFunction(ParsedType owner, string access)
    {
        CppToken marker = Current;
        bool editor = tokens[index].EditorBlock;
        ++index;
        string arguments = ReadArguments(marker);
        Declaration declaration = ReadDeclaration();
        if (!declaration.FunctionLike || declaration.DeclaratorParen)
        {
            throw Error(marker.Line, "ROCKS_FUNCTION must annotate a member function declaration");
        }

        List<CppToken> all = declaration.Tokens;
        int open = declaration.ParameterOpen;
        int close = declaration.ParameterClose;
        CppToken name = all[declaration.FunctionNameIndex];
        List<CppToken> prefix = [.. all.Take(open - 1)];
        bool isStatic = prefix.Any(token => token.IsIdentifier("static"));
        bool isVirtual = prefix.Any(token => token.IsIdentifier("virtual"));
        List<CppToken> returns = [.. prefix.Where(token => !(token.Kind == CppTokenKind.Identifier &&
            (token.Text is "static" or "virtual" or "inline" or "constexpr" || ApiMacro().IsMatch(token.Text))))];
        var parameters = new List<ParsedParameter>();
        var current = new List<CppToken>();
        int depth = 0;
        int angle = 0;
        for (int at = open + 1; at < close; ++at)
        {
            CppToken token = all[at];
            if (depth == 0 && angle == 0 && token.IsPunctuator(","))
            {
                parameters.Add(TakeParameterMacro(current));
                current = [];
                continue;
            }

            depth += token.IsPunctuator("(") || token.IsPunctuator("[") || token.IsPunctuator("{") ? 1
                : token.IsPunctuator(")") || token.IsPunctuator("]") || token.IsPunctuator("}") ? -1 : 0;
            angle += token.IsPunctuator("<") ? 1 : token.IsPunctuator(">") && angle > 0 ? -1 : 0;
            current.Add(token);
        }

        if (current.Count != 0 || parameters.Count != 0)
        {
            parameters.Add(TakeParameterMacro(current));
        }

        List<CppToken> trailing = [.. all.Skip(close + 1)];
        owner.Functions.Add(new(arguments, name.Text, returns, isStatic, isVirtual, parameters, trailing, declaration.HasBody, marker.Line, name.Line, access,
            editor));
    }

    // 매개변수 토큰의 맨 앞에 있는 ROCKS_PARAMETER(…)를 떼어 낸다. 다른 자리의 것은 오류다.
    private ParsedParameter TakeParameterMacro(List<CppToken> tokens)
    {
        string? arguments = null;
        IReadOnlyList<CppToken> rest = tokens;
        if (tokens.Count != 0 && tokens[0].IsIdentifier(ParameterMacro))
        {
            int depth = 0;
            int end = 1;
            while (end < tokens.Count)
            {
                depth += tokens[end].IsPunctuator("(") ? 1 : tokens[end].IsPunctuator(")") ? -1 : 0;
                if (depth == 0)
                {
                    break;
                }

                ++end;
            }

            if (end >= tokens.Count || !tokens[1].IsPunctuator("("))
            {
                throw Error(tokens[0].Line, $"{ParameterMacro} must be followed by '('");
            }

            arguments = Stringize(tokens.Skip(2).Take(end - 2));
            rest = [.. tokens.Skip(end + 1)];
        }

        if (rest.FirstOrDefault(token => token.IsIdentifier(ParameterMacro)) is { Text: not null } misplaced)
        {
            throw Error(misplaced.Line, $"{ParameterMacro} must be the first token of a parameter, once");
        }

        return new(arguments, rest);
    }

    // ROCKS_RPC_SENDER(name, Class::Function) — 매크로가 선언을 펼치므로 뒤에 ';'가 없다.
    private void ParseRpcSender(ParsedType owner)
    {
        CppToken marker = Current;
        ++index;
        string[] parts = ReadArguments(marker).Split(',', StringSplitOptions.TrimEntries);
        if (parts.Length != 2 || parts.Any(part => part.Length == 0))
        {
            throw Error(marker.Line, $"{marker.Text} takes (name, Class::Function)");
        }

        owner.RpcSenders.Add(new(parts[0], parts[1], marker.Line));
    }

    // ROCKS_SETTER(name, field)·ROCKS_GETTER(name, field) — 매크로가 선언(과 getter 본문)을 펼치므로 뒤에 ';'가 없다.
    private void ParseAccessor(ParsedType owner, string access)
    {
        CppToken marker = Current;
        bool editorData = tokens[index].EditorDataBlock;
        ++index;
        string arguments = ReadArguments(marker);
        string[] parts = arguments.Split(',', StringSplitOptions.TrimEntries);
        if (parts.Length != 2 || parts.Any(part => part.Length == 0))
        {
            throw Error(marker.Line, $"{marker.Text} takes (name, field)");
        }

        owner.Accessors.Add(new(marker.Text == "ROCKS_SETTER", parts[0], parts[1], marker.Line, access, editorData));
    }

    // 리플렉션 본문의 표지 없는 선언: 멤버 함수(생성자·연산자 포함)·friend 함수·using 선언은 이름을 모으고, typedef·static_assert·정적 멤버는
    // 건너뛰며, 비정적 데이터 멤버는 이름을 모은다.
    private void ParseOtherMember(ParsedType owner, string access)
    {
        CppToken first = Current;
        if (first.Kind == CppTokenKind.Identifier && first.Text is "typedef" or "static_assert" or "enum")
        {
            SkipDeclaration();
            return;
        }

        if (first.IsIdentifier("using"))
        {
            Declaration usingDeclaration = ReadDeclaration();
            List<CppToken> words = usingDeclaration.Tokens;
            if (!words.Any(token => token.IsPunctuator("=")) && words.Count >= 2 && words[^1].Kind == CppTokenKind.Identifier &&
                words.Any(token => token.IsPunctuator("::")))
            {
                owner.UsingDeclarations.Add((words[^1].Text, words[^1].Line));
            }

            return;
        }

        if (first.IsIdentifier("friend"))
        {
            Declaration friend = ReadDeclaration();
            if (friend.FunctionLike && !friend.DeclaratorParen)
            {
                CppToken name = friend.Tokens[friend.FunctionNameIndex];
                owner.FriendFunctions.Add((name.Text, name.Line));
            }

            return;
        }

        Declaration declaration = ReadDeclaration();
        if (declaration.FunctionLike && !declaration.DeclaratorParen)
        {
            AddMemberFunction(owner, declaration, template: false, access);
            return;
        }

        if (declaration.Tokens.Count == 0 || IsOpaqueRecord(declaration.Tokens))
        {
            return;
        }

        Declarator declarator = SplitDeclarator(first.Line, declaration.Tokens, allowMany: true);
        if (declarator.Specifiers.Any(token => token.Kind == CppTokenKind.Identifier && token.Text is "static" or "typedef" or "using" or "friend"))
        {
            return;
        }

        foreach (CppToken name in declarator.Names)
        {
            owner.UnannotatedDataMembers.Add((name.Text, name.Line));
        }
    }

    // 본문 없는 중첩 형식 선언('class Impl;')인지다. 이름만 알리므로 데이터 멤버가 아니다. 'struct Impl* held;'처럼 이름 뒤에 선언자가 오면
    // 멤버다.
    private static bool IsOpaqueRecord(List<CppToken> tokens)
    {
        if (tokens[0].Kind != CppTokenKind.Identifier || tokens[0].Text is not ("class" or "struct" or "union"))
        {
            return false;
        }

        List<CppToken> names = [.. tokens.Skip(1).Where(token => token.Kind != CppTokenKind.Identifier || !ApiMacro().IsMatch(token.Text))];
        return names.Count == 1 && names[0].Kind == CppTokenKind.Identifier;
    }

    // 멤버 함수 선언 하나를 OtherFunctions에 더한다(이름은 매개변수 괄호 앞 토큰 — 연산자는 'operator' 다음 철자, 소멸자는 '~' 다음 이름).
    private void AddMemberFunction(ParsedType owner, Declaration declaration, bool template, string access)
    {
        List<CppToken> tokens = declaration.Tokens;
        if (tokens.FirstOrDefault(token => token.IsIdentifier(ParameterMacro)) is { Text: not null } misplaced)
        {
            throw new MetadataException("ROCKS_PARAMETER must annotate a parameter of a ROCKS_FUNCTION", "RMC3513",
                "Its specifiers tell how an RPC argument is sent; put it before a parameter of a ROCKS_FUNCTION(Rpc = …) function.").At(new SourceSite(file, misplaced.Line));
        }

        CppToken name = tokens[declaration.FunctionNameIndex];
        List<CppToken> prefix = [.. tokens.Take(declaration.ParameterOpen - 1)];
        bool deleted = tokens.Skip(declaration.ParameterClose + 1).Select(token => token.Text).SequenceEqual(["=", "delete"]) ||
            tokens.Skip(declaration.ParameterClose + 1).SkipWhile(token => !token.IsPunctuator("=")).Skip(1).FirstOrDefault().IsIdentifier("delete");
        List<CppToken> trailing = [.. tokens.Skip(declaration.ParameterClose + 1)];
        bool pure = trailing.Count >= 2 && trailing[^2].IsPunctuator("=") && trailing[^1].Kind == CppTokenKind.Number && trailing[^1].Text == "0";
        bool destructor = declaration.FunctionNameIndex > 0 && tokens[declaration.FunctionNameIndex - 1].IsPunctuator("~");
        owner.OtherFunctions.Add(new(name.Text, name.Line, prefix.Any(token => token.IsIdentifier("static")), template,
            prefix.Any(token => token.IsIdentifier("consteval")), deleted, access, tokens, prefix.Any(token => token.IsIdentifier("virtual")), pure, destructor,
            trailing.Any(token => token.IsIdentifier("override")), trailing.Any(token => token.IsIdentifier("final")), prefix.Any(token => token.IsIdentifier("operator"))));
    }

    // 리플렉션 본문의 멤버 템플릿: template<…> 뒤 선언이 함수면 이름을 모은다(오버로드·hook 검사 — 함수 템플릿 Validate는 RMC2309).
    private void ParseMemberTemplate(ParsedType owner, string access)
    {
        ++index;
        if (!AtEnd && Current.IsPunctuator("<"))
        {
            int angle = 0;
            int paren = 0;
            do
            {
                CppToken token = Current;
                paren += token.IsPunctuator("(") ? 1 : token.IsPunctuator(")") ? -1 : 0;
                if (paren == 0)
                {
                    angle += token.IsPunctuator("<") ? 1 : token.IsPunctuator(">") ? -1 : 0;
                }

                ++index;
            }
            while (!AtEnd && angle > 0);
        }

        if (!AtEnd && Current.Kind == CppTokenKind.Identifier && Current.Text is "class" or "struct" or "union" && IsDefinitionAhead())
        {
            while (!AtEnd && !Current.IsPunctuator("{"))
            {
                ++index;
            }

            SkipBalanced();
            SkipDeclaration();
            return;
        }

        Declaration declaration = ReadDeclaration();
        if (declaration.FunctionLike && !declaration.DeclaratorParen)
        {
            AddMemberFunction(owner, declaration, template: true, access);
        }
    }

    private string Qualify(string name) => scope.Count == 0 ? name : string.Join("::", scope) + "::" + name;

    // 표지 인자 '(' … ')'를 읽어 문자열화 결과(#__VA_ARGS__)를 돌려준다.
    private string ReadArguments(CppToken marker)
    {
        if (AtEnd || !Current.IsPunctuator("("))
        {
            throw Error(marker.Line, $"{marker.Text} must be followed by '('");
        }

        ++index;
        var arguments = new List<CppToken>();
        int depth = 0;
        while (!AtEnd)
        {
            CppToken token = Current;
            ++index;
            if (token.IsPunctuator(")") && depth == 0)
            {
                return Stringize(arguments);
            }

            depth += token.IsPunctuator("(") ? 1 : token.IsPunctuator(")") ? -1 : 0;
            arguments.Add(token);
        }

        throw Error(marker.Line, $"unterminated {marker.Text}(...)");
    }

    // 전처리기의 #__VA_ARGS__와 같은 문자열이다: 토큰 사이에 공백·줄바꿈이 있었으면 공백 하나, 없었으면 붙인다.
    private static string Stringize(IEnumerable<CppToken> tokens)
    {
        var text = new StringBuilder();
        foreach (CppToken token in tokens)
        {
            if (text.Length != 0 && (token.LeadingSpace || token.StartOfLine))
            {
                text.Append(' ');
            }

            text.Append(token.Text);
        }

        return text.ToString();
    }

    private bool IsDefinitionAhead()
    {
        // class/struct/union/enum 뒤 ';'·'*'·'&'·식별자+식별자(선언) 전에 '{'가 오면 정의다. 꺾쇠·괄호 안은 보지 않는다.
        for (int at = index + 1; at < tokens.Count; ++at)
        {
            CppToken token = tokens[at].Token;
            if (token.IsPunctuator("{"))
            {
                return true;
            }

            if (token.IsPunctuator(";") || token.IsPunctuator("(") || token.IsPunctuator("=") || token.IsPunctuator("*") || token.IsPunctuator("&") ||
                token.IsPunctuator(")") || token.IsPunctuator(","))
            {
                return false;
            }
        }

        return false;
    }

    private void SkipTemplate()
    {
        ++index;
        if (!AtEnd && Current.IsPunctuator("<"))
        {
            int angle = 0;
            int paren = 0;
            do
            {
                CppToken token = Current;
                paren += token.IsPunctuator("(") ? 1 : token.IsPunctuator(")") ? -1 : 0;
                if (paren == 0)
                {
                    angle += token.IsPunctuator("<") ? 1 : token.IsPunctuator(">") ? -1 : 0;
                }

                ++index;
            }
            while (!AtEnd && angle > 0);
        }

        // 템플릿 선언 안의 리플렉션 표지는 지금 규칙상 없다(템플릿 리플렉션 타입 거부). 정의는 통째로 건너뛴다.
        if (!AtEnd && Current.Kind == CppTokenKind.Identifier && Current.Text is "class" or "struct" or "union" && IsDefinitionAhead())
        {
            // 주 템플릿 이름(특수화 '<'가 바로 뒤에 없는 이름)을 모은다.
            if (At(1).Kind == CppTokenKind.Identifier && !At(2).IsPunctuator("<") && !ApiMacro().IsMatch(At(1).Text))
            {
                plainTemplates.Add(Qualify(At(1).Text));
            }

            while (!AtEnd && !Current.IsPunctuator("{"))
            {
                ++index;
            }

            SkipBalanced();
        }

        SkipDeclaration();
    }

    private void SkipDeclaration() => ReadDeclaration();

    // namespace 범위 using 선언(5절 — 'using X::Y;'는 그 namespace에 Y를 더한다). 별칭 선언(using A = B;)은 리플렉션 헤더에서 해석에 쓰지 않으므로 건너뛴다.
    private void ParseNamespaceUsing()
    {
        Declaration declaration = ReadDeclaration();
        List<CppToken> words = declaration.Tokens;
        if (words.Count < 4 || words.Any(token => token.IsPunctuator("=")) || words[^1].Kind != CppTokenKind.Identifier)
        {
            return;
        }

        string target = string.Concat(words.Skip(1).Select(token => token.Text)).TrimStart(':');
        if (!target.Contains("::", StringComparison.Ordinal) || words.Skip(1).Any(token => !(token.Kind == CppTokenKind.Identifier || token.IsPunctuator("::"))))
        {
            return;
        }

        usingDeclarations.Add((Qualify(words[^1].Text), target));
    }

    // ROCKS_CONSTANT inline constexpr <정수 형식> 이름 = <정수 상수식>; (6.2절). 형식이 정수인지와 식 값은 HeaderFrontEnd가 판정한다.
    private void ParseConstant()
    {
        int line = Current.Line;
        ++index;
        Expect("inline", line, "ROCKS_CONSTANT must be followed by 'inline constexpr <integer type> Name = <constant expression>;'");
        Expect("constexpr", line, "ROCKS_CONSTANT must be followed by 'inline constexpr <integer type> Name = <constant expression>;'");
        var declaration = new List<CppToken>();
        int equals = -1;
        while (!AtEnd && !Current.IsPunctuator(";"))
        {
            if (Current.IsPunctuator("{") || Current.IsPunctuator("}"))
            {
                throw Error(Current.Line, "ROCKS_CONSTANT initializer must be '= <integer constant expression>' (no braces)");
            }

            if (equals < 0 && Current.IsPunctuator("="))
            {
                equals = declaration.Count;
            }

            declaration.Add(Current);
            ++index;
        }

        Expect(";", line);
        if (equals < 2 || equals == declaration.Count - 1 || declaration[equals - 1].Kind != CppTokenKind.Identifier)
        {
            throw Error(line, "ROCKS_CONSTANT must be 'inline constexpr <integer type> Name = <constant expression>;'");
        }

        CppToken name = declaration[equals - 1];
        constants.Add(new ParsedConstant(Qualify(name.Text), string.Join("::", scope), declaration.Take(equals - 1).ToList(),
            declaration.Skip(equals + 1).ToList(), file, name.Line));
    }

    private void SkipBalanced()
    {
        string open = Current.Text;
        string close = open switch
        {
            "(" => ")",
            "[" => "]",
            "{" => "}",
            _ => throw Error(Current.Line, "internal: not an opening bracket")
        };
        int line = Current.Line;
        int depth = 0;
        while (!AtEnd)
        {
            if (Current.IsPunctuator(open))
            {
                ++depth;
            }
            else if (Current.IsPunctuator(close))
            {
                --depth;
                if (depth == 0)
                {
                    ++index;
                    return;
                }
            }

            ++index;
        }

        throw Error(line, $"unbalanced '{open}'");
    }

    private void Expect(string punctuatorOrKeyword, int line = 0, string? message = null)
    {
        if (!AtEnd && (Current.IsPunctuator(punctuatorOrKeyword) || Current.IsIdentifier(punctuatorOrKeyword)))
        {
            ++index;
            return;
        }

        throw Error(AtEnd ? line : Current.Line, message ?? $"expected '{punctuatorOrKeyword}'");
    }

    private MetadataException Error(int line, string message) =>
        new MetadataException("reflected header: " + message, "RMC2000",
            "Write the reflected declaration in the supported form (Docs/Design/ReflectionHeaderParser.ko.md section 7).").At(new SourceSite(file, line));
}
