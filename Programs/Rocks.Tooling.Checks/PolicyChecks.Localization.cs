using System.Text;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using Rocks.Tooling.Common;

namespace Rocks.Tooling.Checks;

/// <summary>현지화 정책 검사 결과다. 경고는 policy 종료 코드에 영향을 주지 않고 출력만 한다.</summary>
public sealed record LocalizationPolicyResult(IReadOnlyList<CheckFailure> Failures, IReadOnlyList<CheckFailure> Warnings);

public static partial class PolicyChecks
{
    // LP1 UI 모듈이다(Docs/Design/Localization 3.5절). 이 모듈에 공개 의존하는 Editor 모듈은 Build.cs에서 찾는다.
    private static readonly string[] LocalizationUiModules =
    [
        "Engine/Source/Runtime/UiCore",
        "Engine/Source/Runtime/UiFramework",
        "Engine/Source/Runtime/UiWidget",
        "Engine/Source/Runtime/UiWindowHost",
        "Engine/Source/Runtime/ConsoleUi",
        "Engine/Source/Runtime/GameConsole",
        "Engine/Plugins/Runtime/ScreenCanvas/Source/ScreenCanvas",
        "Engine/Source/Developer/ToolElements",
        "Engine/Source/Editor/EditorFramework",
    ];

    private const string LocalizationEditorRoot = "Engine/Source/Editor";

    // LP2 대상 뿌리다: Engine 층 런타임 모듈과 게임 프로젝트(템플릿) 모듈.
    private const string LocalizationPropertyRuntimeRoot = "Engine/Source/Runtime";

    private const string LocalizationTemplatesRoot = "Templates";

    public const string LocalizationAllowListPath = "Programs/Rocks.Tooling.Checks/LocalizationAllowList.json5";

    public const string LocalizationUiStringRule = "localization-ui-string";

    public const string LocalizationPropertyStringRule = "localization-property-string";

    public const string LocalizationFixedFromValueRule = "localization-fixed-from-value";

    public const string LocalizationAllowListRule = "localization-allow-list";

    // 반환값 자리의 허용 목록 이름이다.
    public const string LocalizationReturnName = "return";

    private static readonly Regex LocalizationBuildPublicDependencies = Pattern(@"PublicDependencies\s*=>\s*\[([^\]]*)\]");

    private static readonly Regex LocalizationQuotedName = Pattern("\"(\\w+)\"");

    // 선언 앞의 접근 지정자다(여러 개가 이어질 수 있다).
    private static readonly Regex LocalizationAccess = Pattern(@"^\s*(public|protected|private)\s*:(?!:)");

    // 선언 앞의 attribute([[nodiscard]] 등)다.
    private static readonly Regex LocalizationAttribute = Pattern(@"^\s*\[\[[^\]]*\]\]");

    // 선언 앞의 매크로 이름(대문자·숫자·밑줄, 괄호 인자는 따로 건너뛴다)이다.
    private static readonly Regex LocalizationMacroName = Pattern(@"^\s*([A-Z][A-Z0-9_]*[A-Z0-9])\b");

    // 무시하는 선언(별칭·friend·정적 단언·열거·전방 선언 등)의 첫 낱말이다.
    private static readonly Regex LocalizationIgnoredDeclaration = Pattern(
        @"^\s*(?:using|typedef|friend|static_assert|enum|namespace|concept|extern\s+template|template\s+(?:class|struct)\b|(?:class|struct|union)\s+\w+\s*$)");

    // 형식 스코프를 여는 머리다(class·struct·union 이름 — 앞의 API·속성 매크로와 __declspec(uuid(...))은 괄호 인자와 함께 건너뛴다). 이름은 한정 이름
    // (Outer::Inner — 클래스 밖 중첩 형식 정의)일 수 있고, 명시적 특수화의 템플릿 인자(Hash<Key>)는 이름에서 뺀다.
    private static readonly Regex LocalizationTypeHead = Pattern(
        @"^\s*(class|struct|union)\s+(?:\[\[[^\]]*\]\]\s*)*(?:__declspec\s*\((?:[^()]|\([^()]*\))*\)\s*)*(?:alignas\s*\([^)]*\)\s*)?(?:[A-Z][A-Z0-9_]*\s*(?:\([^)]*\)\s*)?\s+)*((?:\w+\s*::\s*)*\w+)\s*(?:<[^{;]*?>\s*)?(?:final\s*)?(?::(?!:)[^{]*)?$");

    private static readonly Regex LocalizationNamespaceHead = Pattern(@"^\s*(?:inline\s+)?namespace\b[\w\s:]*$|^\s*extern\s*$");

    private static readonly Regex LocalizationEnumHead = Pattern(@"^\s*enum\b");

    // 펼치면 private:으로 끝나는 형식 등록 매크로다(ElementType.h·DragOperationType.h).
    private static readonly string[] LocalizationPrivateClosingMacros = ["ROCKS_UI_ELEMENT", "ROCKS_UI_DRAG_OPERATION"];

    // 함수 이름 앞 지정자다(반환 형식에서 뺀다).
    private static readonly Regex LocalizationSpecifiers = Pattern(
        @"\b(?:virtual|static|inline|constexpr|consteval|explicit|friend|extern|noexcept|[A-Z][A-Z0-9_]*_API)\b");

    // 같은 파일의 문자열 상수 선언이다(LP3): constexpr·const의 StringView·const char*·char 배열(= 또는 중괄호 초기화).
    private static readonly Regex LocalizationStringConstant = Pattern(
        @"\b(?:constexpr|const)\b(?:\s+(?:static|inline|const|constexpr))*\s+(?:(?:::)?rocks\s*::\s*)?" +
        @"(?:StringView\s+(\w+)\s*(?:\[\s*\w*\s*\])?|(?:const\s+)?char\s*(?:const\s*)?\*\s*(?:const\s+)?(\w+)|char\s+(\w+)\s*\[\s*\w*\s*\])\s*[={]");

    // 문자열 리터럴의 시작이다(접두어 u8·u·U·L, raw R 포함).
    private static readonly Regex LocalizationLiteralStart = Pattern("^\\s*(?:u8|u|U|L)?R?\"");

    private static readonly Regex LocalizationFromValueCall = Pattern(@"\bText\s*::\s*FromValue\s*\(");

    private static readonly Regex LocalizationLiteralPrefixOnly = Pattern(@"^(?:u8|u|U|L)?R?$");

    private static readonly Regex LocalizationStringViewOnly = Pattern(@"^(?:(?:::)?rocks\s*::\s*)?StringView\s*[({]\s*(?:u8|u|U|L)?R?\s*[)}]$");

    private const string LocalizationUiStringMessage =
        "display text in UI modules must be rocks::Text; use Loc, Invariant or Text::FromValue (Docs/Design/Localization 3.5)";

    private const string LocalizationPropertyStringMessage =
        "a reflected String property shown to people should be rocks::Text (Docs/Design/Localization 3.5)";

    private const string LocalizationUnparsedMessage =
        "the localization check cannot parse this declaration, so the declarations after it would be skipped; " +
        "simplify it or extend PolicyChecks.Localization.cs (Docs/Design/Localization 3.5)";

    // 항목을 붙여 넣으라는 안내의 자리표시 reason이다(그대로 두면 실패다).
    private static readonly string[] LocalizationPlaceholderReasons = ["...", "<why it is not display text>"];

    private const string LocalizationFixedFromValueMessage =
        "Text::FromValue takes runtime values; write fixed text with Loc (translated) or Invariant (not translated) (Docs/Design/Localization 3.5)";

    /// <summary>
    /// 현지화 정책 LP1–LP3을 검사한다(Docs/Design/Localization 3.5절 "검사 방식").
    /// LP1(rule localization-ui-string): UI 모듈 공개 헤더의 public·protected 선언에서 StringView·String·const char* 인자·반환값·필드는
    /// 허용 목록에 없으면 실패다. LP2(rule localization-property-string): Engine 런타임·템플릿 모듈의 ROCKS_PROPERTY String 필드는
    /// 허용 목록에 없으면 경고다. LP3(rule localization-fixed-from-value): Text::FromValue에 리터럴이나 같은 파일의 문자열 상수를 넘기면
    /// 실패다(시험·fixture·벤치 제외). 어느 자리에도 쓰이지 않는 허용 목록 항목과 잘못된 항목은 localization-allow-list 실패다.
    /// </summary>
    /// <param name="root">저장소 뿌리다. 허용 목록이 없으면 빈 목록으로 본다.</param>
    /// <returns>실패와 경고다.</returns>
    public static LocalizationPolicyResult LocalizationPolicy(string root)
    {
        List<CheckFailure> failures = [];
        List<CheckFailure> warnings = [];
        LocalizationAllowList allowList = ReadLocalizationAllowList(root, failures);
        failures.AddRange(LocalizationFixedFromValues(root));
        if (!allowList.Valid)
        {
            // 목록이 깨졌으면 모든 자리가 실패로 쏟아지므로 목록 오류만 보고한다.
            return new(failures, warnings);
        }

        HashSet<string> uiHeaders = new(StringComparer.Ordinal);
        foreach (string module in LocalizationUiModuleRoots(root))
        {
            foreach (string path in Files(root, [module + "/Public"]))
            {
                if (path.EndsWith(".h", StringComparison.Ordinal) && !path.EndsWith(".generated.h", StringComparison.Ordinal))
                {
                    uiHeaders.Add(path);
                }
            }
        }

        foreach (string path in uiHeaders.Order(StringComparer.Ordinal))
        {
            string relative = Relative(root, path);
            List<int> unparsed = [];
            foreach (LocalizationSite site in LocalizationDeclarations(PolicySources.ReadText(path), uiSites: true, unparsed))
            {
                if (!allowList.Ui.TryGetValue((site.Symbol, site.Name), out LocalizationAllowEntry? entry))
                {
                    failures.Add(new(relative, site.Line, LocalizationUiStringRule,
                        $"{LocalizationUiStringMessage}; {site.Symbol} '{site.Name}' is {site.Type}. If it is not display text, " +
                        $"add {{symbol: \"{site.Symbol}\", name: \"{site.Name}\", reason: \"<why it is not display text>\"}} " +
                        $"to the ui list of {LocalizationAllowListPath} (keep the list sorted)"));
                }
                else
                {
                    entry.Used = true;
                }
            }

            foreach (int line in unparsed)
            {
                failures.Add(new(relative, line, LocalizationUiStringRule, LocalizationUnparsedMessage));
            }
        }

        foreach (string path in LocalizationPropertyHeaders(root))
        {
            string relative = Relative(root, path);
            bool uiHeader = uiHeaders.Contains(path);
            List<int> unparsed = [];
            foreach (LocalizationSite site in LocalizationDeclarations(PolicySources.ReadText(path), uiSites: false, unparsed))
            {
                // LP1이 보는 헤더의 public 필드는 LP1 항목이 덮는다(LP2로 다시 보지 않는다).
                if (uiHeader && site.Public)
                {
                    continue;
                }

                if (allowList.Properties.TryGetValue((site.Symbol, site.Name), out LocalizationAllowEntry? entry))
                {
                    entry.Used = true;
                    continue;
                }

                warnings.Add(new(relative, site.Line, LocalizationPropertyStringRule,
                    $"{LocalizationPropertyStringMessage}; {site.Symbol} '{site.Name}'. If it is not display text, add " +
                    $"{{symbol: \"{site.Symbol}\", name: \"{site.Name}\", reason: \"<why it is not display text>\"}} " +
                    $"to the properties list of {LocalizationAllowListPath} (keep the list sorted)"));
            }

            // 경고 규칙이라 해석하지 못한 선언도 경고다(UI 헤더는 위에서 실패로 이미 보고했다).
            if (!uiHeader)
            {
                foreach (int line in unparsed)
                {
                    warnings.Add(new(relative, line, LocalizationPropertyStringRule, LocalizationUnparsedMessage));
                }
            }
        }

        foreach (var (array, entries) in new[] { ("ui", allowList.Ui), ("properties", allowList.Properties) })
        {
            foreach (LocalizationAllowEntry entry in entries.Values)
            {
                if (!entry.Used)
                {
                    failures.Add(new(LocalizationAllowListPath, entry.Line, LocalizationAllowListRule,
                        $"{array} allow-list entry {entry.Symbol} '{entry.Name}' matches no declaration; remove it"));
                }
            }
        }

        return new(failures, warnings);
    }

    // LP1 모듈 뿌리다: UI 모듈과, Build.cs의 PublicDependencies가 그 모듈(또는 그런 Editor 모듈)을 가진 Editor 모듈.
    private static IReadOnlyList<string> LocalizationUiModuleRoots(string root)
    {
        List<string> modules = [.. LocalizationUiModules];
        HashSet<string> names = new(LocalizationUiModules.Select(module => module[(module.LastIndexOf('/') + 1)..]), StringComparer.Ordinal);
        string editor = Path.Combine(root, LocalizationEditorRoot);
        if (!Directory.Exists(editor))
        {
            return modules;
        }

        Dictionary<string, HashSet<string>> dependencies = new(StringComparer.Ordinal);
        foreach (string directory in Directory.EnumerateDirectories(editor).Order(StringComparer.Ordinal))
        {
            string name = Path.GetFileName(directory);
            string build = Path.Combine(directory, name + ".Build.cs");
            if (!File.Exists(build))
            {
                continue;
            }

            HashSet<string> publicNames = new(StringComparer.Ordinal);
            foreach (Match list in LocalizationBuildPublicDependencies.Matches(PolicySources.ReadText(build)))
            {
                foreach (Match quoted in LocalizationQuotedName.Matches(list.Groups[1].Value))
                {
                    publicNames.Add(quoted.Groups[1].Value);
                }
            }

            dependencies[name] = publicNames;
        }

        for (bool changed = true; changed;)
        {
            changed = false;
            foreach (var (name, publicNames) in dependencies)
            {
                if (!names.Contains(name) && publicNames.Overlaps(names))
                {
                    names.Add(name);
                    modules.Add(LocalizationEditorRoot + "/" + name);
                    changed = true;
                }
            }
        }

        return modules;
    }

    // LP2 대상 헤더다: Engine 런타임과 템플릿 소스의 헤더에서 시험 소스·시험 전용 모듈을 뺀 것.
    private static IEnumerable<string> LocalizationPropertyHeaders(string root)
    {
        List<string> folders = [LocalizationPropertyRuntimeRoot];
        string templates = Path.Combine(root, LocalizationTemplatesRoot);
        if (Directory.Exists(templates))
        {
            folders.AddRange(Directory.EnumerateDirectories(templates).Order(StringComparer.Ordinal)
                .Select(directory => LocalizationTemplatesRoot + "/" + Path.GetFileName(directory) + "/Source"));
        }

        TestOnlyModules testOnly = new(root);
        return Files(root, folders).Where(path =>
        {
            string relative = Relative(root, path);
            return relative.EndsWith(".h", StringComparison.Ordinal) && !relative.EndsWith(".generated.h", StringComparison.Ordinal) &&
                   !IsTestSource(relative) && !testOnly.Contains(relative);
        });
    }

    // LP3 제외: 시험 소스(템플릿 모듈의 Tests/ 포함), 시험 전용 모듈, 벤치·시험 프로그램(Programs/*Bench·*Tests).
    private static bool IsLocalizationFromValueExempt(string relative, TestOnlyModules testOnly)
    {
        string[] parts = relative.Split('/');
        return IsTestSource(relative) || testOnly.Contains(relative) ||
               (parts.Length > 1 && parts[0] == "Programs" &&
                (parts[1].EndsWith("Bench", StringComparison.Ordinal) || parts[1].EndsWith("Tests", StringComparison.Ordinal))) ||
               (parts.Length > 4 && parts[0] == LocalizationTemplatesRoot && parts[2] == "Source" && parts.Contains("Tests"));
    }

    // LP3: Text::FromValue에 리터럴(또는 StringView(리터럴))이나 같은 파일의 문자열 상수 이름 하나를 넘기는 자리다.
    private static List<CheckFailure> LocalizationFixedFromValues(string root)
    {
        List<CheckFailure> failures = [];
        TestOnlyModules testOnly = new(root);
        foreach (string path in NativeSources(root, OwnedSourceRoots))
        {
            string relative = Relative(root, path);
            if (IsLocalizationFromValueExempt(relative, testOnly))
            {
                continue;
            }

            string text = PolicySources.ReadText(path);
            if (!text.Contains("FromValue", StringComparison.Ordinal))
            {
                continue;
            }

            // 두 글은 길이·위치가 같다: blanked는 구조(괄호 짝)를, literals는 인자 내용을 본다.
            string blanked = WithoutCommentsAndLiterals(text);
            string literals = WithoutComments(text);
            HashSet<string> constants = new(StringComparer.Ordinal);
            int[] parenDepth = LocalizationParenDepths(blanked);
            foreach (Match constant in LocalizationStringConstant.Matches(blanked))
            {
                // 괄호 안(기본 인자)의 선언은 파일 상수가 아니다.
                if (parenDepth[constant.Index] > 0)
                {
                    continue;
                }

                // 초기값이 문자열 리터럴인 것만 상수다(실행 중 값으로 초기화한 const 지역 변수는 아니다).
                int initializer = constant.Index + constant.Length;
                if (!LocalizationLiteralStart.IsMatch(literals[initializer..Math.Min(literals.Length, initializer + 16)]))
                {
                    continue;
                }

                for (int group = 1; group <= 3; ++group)
                {
                    if (constant.Groups[group].Success)
                    {
                        constants.Add(constant.Groups[group].Value);
                    }
                }
            }

            foreach (Match call in LocalizationFromValueCall.Matches(blanked))
            {
                int open = call.Index + call.Length - 1;
                int close = LocalizationMatching(blanked, open);
                if (close < 0)
                {
                    continue;
                }

                string structure = blanked[(open + 1)..close].Trim();
                string content = literals[(open + 1)..close].Trim();
                // blanked는 리터럴의 따옴표 부분만 지우므로 접두어(u8 등)는 구조에 남는다.
                bool literal = content.Contains('"') &&
                               (LocalizationLiteralPrefixOnly.IsMatch(structure) || LocalizationStringViewOnly.IsMatch(structure));
                bool constantName = Regex.IsMatch(structure, @"^\w+$") && constants.Contains(structure);
                if (literal || constantName)
                {
                    int line = 1 + blanked.AsSpan(0, call.Index).Count('\n');
                    failures.Add(new(relative, line, LocalizationFixedFromValueRule, LocalizationFixedFromValueMessage));
                }
            }
        }

        return failures;
    }

    // 각 위치의 괄호 깊이다(그 위치 앞까지 연 '(' 수 - 닫은 ')' 수).
    private static int[] LocalizationParenDepths(string code)
    {
        int[] depths = new int[code.Length + 1];
        int depth = 0;
        for (int index = 0; index < code.Length; ++index)
        {
            depths[index] = depth;
            if (code[index] == '(')
            {
                ++depth;
            }
            else if (code[index] == ')' && depth > 0)
            {
                --depth;
            }
        }

        depths[code.Length] = depth;
        return depths;
    }

    private sealed class LocalizationAllowEntry(string symbol, string name, int line)
    {
        public string Symbol { get; } = symbol;

        public string Name { get; } = name;

        public int Line { get; } = line;

        public bool Used { get; set; }
    }

    private sealed class LocalizationAllowList
    {
        public Dictionary<(string Symbol, string Name), LocalizationAllowEntry> Ui { get; } = [];

        public Dictionary<(string Symbol, string Name), LocalizationAllowEntry> Properties { get; } = [];

        // 목록의 형식·구조가 맞는가(항목 하나의 오류는 그 항목만 버리고 목록은 유효하다).
        public bool Valid { get; set; } = true;
    }

    private static readonly Regex LocalizationAllowListKey = Pattern(@"^\s*(\w+)\s*:|^\s*[""'](\w+)[""']\s*:");

    // 허용 목록을 읽는다. 없으면 빈 목록이다. 문법·구조 오류는 목록을 무효로 하고, 항목 오류(문자열 아닌 값·빈 값·자리표시 reason·중복)는
    // 그 항목의 줄에 실패로 보탠다.
    private static LocalizationAllowList ReadLocalizationAllowList(string root, List<CheckFailure> failures)
    {
        LocalizationAllowList list = new();
        string path = Path.Combine(root, LocalizationAllowListPath);
        if (!File.Exists(path))
        {
            return list;
        }

        byte[] bytes = File.ReadAllBytes(path);
        JsonNode? document;
        try
        {
            document = Json5Reader.Parse(bytes);
        }
        catch (Json5Exception error)
        {
            failures.Add(new(LocalizationAllowListPath, error.Line, LocalizationAllowListRule, error.Message));
            list.Valid = false;
            return list;
        }

        if (document is not JsonObject top)
        {
            failures.Add(new(LocalizationAllowListPath, 1, LocalizationAllowListRule, "the allow list must be an object with 'ui' and 'properties' arrays"));
            list.Valid = false;
            return list;
        }

        foreach (var (key, _) in top)
        {
            if (key is not ("ui" or "properties"))
            {
                failures.Add(new(LocalizationAllowListPath, 1, LocalizationAllowListRule, $"unknown key '{key}'; the allow list has only 'ui' and 'properties'"));
                list.Valid = false;
            }
        }

        // 항목의 줄 번호는 원문에서 정한다(Json5Reader는 위치를 남기지 않는다): 배열 키의 줄부터 symbol 값을 순서대로 찾는다
        // (큰따옴표·작은따옴표 둘 다).
        string source = Encoding.UTF8.GetString(bytes);
        string[] lines = source.Split('\n');
        foreach (var (key, target) in new[] { ("ui", list.Ui), ("properties", list.Properties) })
        {
            if (top[key] is not JsonArray array)
            {
                failures.Add(new(LocalizationAllowListPath, 1, LocalizationAllowListRule, $"missing '{key}' array"));
                list.Valid = false;
                continue;
            }

            int searchLine = Array.FindIndex(lines, line => LocalizationAllowListKey.Match(line) is { Success: true } match &&
                (match.Groups[1].Value == key || match.Groups[2].Value == key));
            searchLine = Math.Max(0, searchLine);
            foreach (JsonNode? item in array)
            {
                string? symbol = LocalizationAllowString(item, "symbol");
                string? name = LocalizationAllowString(item, "name");
                string? reason = LocalizationAllowString(item, "reason");
                int found = symbol is null ? -1 : Array.FindIndex(lines, searchLine, line =>
                    line.Contains("\"" + symbol + "\"", StringComparison.Ordinal) || line.Contains("'" + symbol + "'", StringComparison.Ordinal));
                if (found >= 0)
                {
                    searchLine = found + 1;
                }

                int lineNumber = found < 0 ? searchLine + 1 : found + 1;
                if (item is not JsonObject || string.IsNullOrWhiteSpace(symbol) || string.IsNullOrWhiteSpace(name) ||
                    string.IsNullOrWhiteSpace(reason))
                {
                    failures.Add(new(LocalizationAllowListPath, lineNumber, LocalizationAllowListRule,
                        $"'{key}' entries are objects with non-empty string symbol, name and reason"));
                    continue;
                }

                if (LocalizationPlaceholderReasons.Contains(reason.Trim()))
                {
                    failures.Add(new(LocalizationAllowListPath, lineNumber, LocalizationAllowListRule,
                        $"allow-list entry {symbol} '{name}' still has the placeholder reason; write why it is not display text"));
                    continue;
                }

                if (!target.TryAdd((symbol, name), new LocalizationAllowEntry(symbol, name, lineNumber)))
                {
                    failures.Add(new(LocalizationAllowListPath, lineNumber, LocalizationAllowListRule, $"duplicate allow-list entry {symbol} '{name}'"));
                }
            }
        }

        return list;
    }

    // 항목 객체의 문자열 값이다. 항목이 객체가 아니거나 값이 없거나 문자열이 아니면 null이다(예외를 던지지 않는다).
    private static string? LocalizationAllowString(JsonNode? item, string key) =>
        item is JsonObject entry && entry[key] is JsonValue value && value.TryGetValue(out string? text) ? text : null;

    /// <summary>LP1·LP2 후보 선언 자리다. Symbol은 이름공간을 뺀 형식 경로(함수는 형식::함수, 필드는 둘러싼 형식)다.</summary>
    internal sealed record LocalizationSite(string Symbol, string Name, string Type, int Line, bool Public);

    private enum LocalizationScopeKind
    {
        Namespace,
        Type,
    }

    private sealed class LocalizationScope(LocalizationScopeKind kind, string name, bool isPublic, bool hidden)
    {
        public LocalizationScopeKind Kind { get; } = kind;

        public string Name { get; } = name;

        // 지금 접근 구역이 public·protected인가.
        public bool IsPublic { get; set; } = isPublic;

        // 감싼 형식의 private 구역(또는 숨은 형식 안)에 선언된 형식이다. 멤버가 공개 API가 아니다.
        public bool Hidden { get; } = hidden;
    }

    /// <summary>
    /// 헤더 글에서 LP1(uiSites) 또는 LP2(!uiSites) 후보 선언을 찾는다. LP1은 이름공간 범위 함수와 형식의 public·protected 멤버 함수 인자·반환값,
    /// 정적이 아닌 데이터 멤버 중 StringView·String·const char*인 것이다. LP2는 ROCKS_PROPERTY가 붙은 String 데이터 멤버다(접근 무관).
    /// 주석·리터럴·전처리 줄을 지운 글을 중괄호 스코프로 나누는 lexical 근사다.
    /// </summary>
    /// <param name="text">헤더 원문이다.</param>
    /// <param name="uiSites">LP1 자리(true)인지 LP2 자리(false)인지다.</param>
    /// <param name="unparsed">해석하지 못한 '{' 머리의 줄을 더한다(그 뒤 선언이 조용히 빠지지 않게 호출자가 보고한다).</param>
    internal static IReadOnlyList<LocalizationSite> LocalizationDeclarations(string text, bool uiSites, List<int> unparsed)
    {
        string code = LocalizationWithoutPreprocessor(WithoutCommentsAndLiterals(text));
        List<LocalizationSite> sites = [];
        List<LocalizationScope> scopes = [];
        int start = 0;
        int index = 0;
        while (index < code.Length)
        {
            char c = code[index];
            if (c == ';')
            {
                LocalizationDeclaration(code, start, index, scopes, uiSites, sites);
                start = index + 1;
            }
            else if (c == '}')
            {
                if (scopes.Count > 0)
                {
                    scopes.RemoveAt(scopes.Count - 1);
                }

                start = index + 1;
            }
            else if (c == '{')
            {
                string head = LocalizationStripPrefixes(code[start..index], out _, out string? access);
                LocalizationApplyAccess(scopes, access);
                Match type = LocalizationTypeHead.Match(head);
                if (LocalizationNamespaceHead.IsMatch(head))
                {
                    scopes.Add(new(LocalizationScopeKind.Namespace, "", true, false));
                    start = index + 1;
                }
                else if (type.Success)
                {
                    bool hidden = scopes.Count > 0 && scopes[^1].Kind == LocalizationScopeKind.Type && (scopes[^1].Hidden || !scopes[^1].IsPublic);
                    scopes.Add(new(LocalizationScopeKind.Type, type.Groups[2].Value, type.Groups[1].Value != "class", hidden));
                    start = index + 1;
                }
                else
                {
                    LocalizationBrace brace = LocalizationBraceKind(head);
                    if (brace == LocalizationBrace.Unknown)
                    {
                        // 머리를 해석하지 못했다: 이 블록을 건너뛰고 다음 선언부터 새로 시작하되, 호출자가 크게 보고한다.
                        int headOffset = start + code[start..index].Length - code[start..index].TrimStart().Length;
                        unparsed.Add(1 + code.AsSpan(0, headOffset).Count('\n'));
                    }
                    else if (brace == LocalizationBrace.Body)
                    {
                        LocalizationDeclaration(code, start, index, scopes, uiSites, sites);
                    }

                    // 본문은 건너뛰고 다음 선언부터 시작한다. 초기화 중괄호(열거 본문·중괄호 초기화·생성자 초기화 항목)는 건너뛰고 선언이
                    // ';'까지 이어진다.
                    int close = LocalizationMatching(code, index);
                    index = close < 0 ? code.Length : close;
                    if (brace != LocalizationBrace.Initializer)
                    {
                        start = index + 1;
                    }
                }
            }

            ++index;
        }

        return sites;
    }

    // 접근 지정자(마지막 것)를 현재 형식 스코프에 적용한다.
    private static void LocalizationApplyAccess(List<LocalizationScope> scopes, string? access)
    {
        if (access is not null && scopes.Count > 0 && scopes[^1].Kind == LocalizationScopeKind.Type)
        {
            scopes[^1].IsPublic = access != "private";
        }
    }

    // 선언 하나(code[start..end))를 본다.
    private static void LocalizationDeclaration(string code, int start, int end, List<LocalizationScope> scopes, bool uiSites,
        List<LocalizationSite> sites)
    {
        string raw = code[start..end].TrimEnd();
        string declaration = LocalizationStripPrefixes(raw, out bool property, out string? access);
        LocalizationApplyAccess(scopes, access);
        if (declaration.Length == 0 || LocalizationIgnoredDeclaration.IsMatch(declaration))
        {
            return;
        }

        bool inType = scopes.Count > 0 && scopes[^1].Kind == LocalizationScopeKind.Type;
        bool isPublic = !inType || (scopes[^1].IsPublic && !scopes[^1].Hidden);
        string typePath = string.Join("::", scopes.Where(scope => scope.Kind == LocalizationScopeKind.Type).Select(scope => scope.Name));
        // 접두를 지운 선언은 raw의 접미다(앞만 지우므로) — 그 시작 위치의 줄이다.
        int offset = start + raw.Length - declaration.Length;
        int line = 1 + code.AsSpan(0, Math.Min(code.Length, offset)).Count('\n');

        int paren = LocalizationTopLevelParen(declaration);
        if (paren >= 0)
        {
            if (!uiSites || !isPublic)
            {
                return;
            }

            string before = declaration[..paren].TrimEnd();
            Match nameMatch = Regex.Match(before, @"(operator\s*\S+|~?\w+)$");
            bool isOperator = nameMatch.Success && nameMatch.Value.StartsWith("operator", StringComparison.Ordinal);
            // 변수 초기화(= Make(...))와 다른 곳에 선언된 멤버의 클래스 밖 정의(Type::Name(...))는 보지 않는다.
            if (!nameMatch.Success || (!isOperator && before.Contains('=')) ||
                before[..nameMatch.Index].TrimEnd().EndsWith("::", StringComparison.Ordinal) ||
                Regex.IsMatch(before[..nameMatch.Index], @">\s*::\s*$"))
            {
                return;
            }

            string function = nameMatch.Groups[1].Value;
            string returnType = LocalizationSpecifiers.Replace(before[..nameMatch.Index], " ").Trim();
            string symbol = typePath.Length == 0 ? function : typePath + "::" + function;
            if (LocalizationStringType(returnType) is string shownReturn)
            {
                sites.Add(new(symbol, LocalizationReturnName, shownReturn, line, isPublic));
            }

            int close = LocalizationMatching(declaration, paren);
            if (close < 0)
            {
                return;
            }

            List<string> parameters = LocalizationSplitTopLevel(declaration[(paren + 1)..close], ',');
            for (int position = 0; position < parameters.Count; ++position)
            {
                string parameter = LocalizationBeforeTopLevel(parameters[position], '=').Trim();
                Match named = Regex.Match(parameter, @"^(.*?)\s*\b(\w+)\s*(?:\[[^\]]*\])?$");
                string type = parameter;
                string name = "#" + (position + 1);
                if (named.Success && LocalizationStringType(named.Groups[1].Value) is not null)
                {
                    type = named.Groups[1].Value;
                    name = named.Groups[2].Value;
                }

                if (LocalizationStringType(type) is string shown)
                {
                    sites.Add(new(symbol, name, shown, line, isPublic));
                }
            }

            return;
        }

        // 데이터 멤버다: 정적·constexpr 상수와 이름공간 범위 변수는 보지 않는다.
        if (!inType || Regex.IsMatch(declaration, @"\b(?:static|constexpr|typedef|using)\b"))
        {
            return;
        }

        if (uiSites ? !isPublic : !property)
        {
            return;
        }

        List<string> declarators = LocalizationSplitTopLevel(LocalizationWithoutBraces(declaration), ',');
        Match first = Regex.Match(LocalizationBeforeTopLevel(declarators[0], '=').Trim(), @"^(.*?)\s*\b(\w+)\s*(?:\[[^\]]*\])?(?:\s*:\s*\d+)?$");
        if (!first.Success)
        {
            return;
        }

        string fieldType = first.Groups[1].Value;
        string? fieldShown = LocalizationStringType(fieldType);
        if (fieldShown is null || (!uiSites && fieldShown != "String"))
        {
            return;
        }

        sites.Add(new(typePath, first.Groups[2].Value, fieldShown, line, isPublic));
        for (int more = 1; more < declarators.Count; ++more)
        {
            Match next = Regex.Match(LocalizationBeforeTopLevel(declarators[more], '=').Trim(), @"^(\w+)$");
            if (next.Success)
            {
                sites.Add(new(typePath, next.Groups[1].Value, fieldShown, line, isPublic));
            }
        }
    }

    // 형식 철자가 LP1 문자열 형식이면 보일 이름(StringView·String·const char*)을, 아니면 null을 돌려준다.
    private static string? LocalizationStringType(string type)
    {
        string normalized = Regex.Replace(type, @"\b(?:const|volatile|typename|mutable)\b|::\s*|\brocks\b|&", " ");
        normalized = Regex.Replace(normalized, @"\s+", " ").Trim();
        if (normalized is "StringView" or "String")
        {
            return normalized;
        }

        bool constChar = Regex.IsMatch(type, @"\bconst\s+char\s*\*|\bchar\s+const\s*\*");
        return constChar && Regex.Replace(normalized, @"\s", "") is "char*" or "char**" ? "const char*" : null;
    }

    // 선언 앞의 접두(접근 지정자·attribute·template<>·대문자 매크로와 그 괄호 인자)를 지운다. ROCKS_PROPERTY가 있었는지와 마지막
    // 접근 지정자(없으면 null)를 알린다. 돌려준 글은 입력(Trim한 것)의 접미다.
    private static string LocalizationStripPrefixes(string declaration, out bool property, out string? access)
    {
        property = false;
        access = null;
        string text = declaration.Trim();
        while (true)
        {
            Match accessMatch = LocalizationAccess.Match(text);
            if (accessMatch.Success)
            {
                access = accessMatch.Groups[1].Value;
                text = text[accessMatch.Length..].TrimStart();
                continue;
            }

            Match attribute = LocalizationAttribute.Match(text);
            if (attribute.Success)
            {
                text = text[attribute.Length..].TrimStart();
                continue;
            }

            if (Regex.IsMatch(text, @"^alignas\s*\("))
            {
                int close = LocalizationMatching(text, text.IndexOf('('));
                if (close < 0)
                {
                    return "";
                }

                text = text[(close + 1)..].TrimStart();
                continue;
            }

            if (text.StartsWith("template", StringComparison.Ordinal) && Regex.IsMatch(text, @"^template\s*<"))
            {
                int open = text.IndexOf('<');
                int close = LocalizationMatchingAngle(text, open);
                if (close < 0)
                {
                    return "";
                }

                text = LocalizationWithoutRequires(text[(close + 1)..].TrimStart());
                continue;
            }

            Match macro = LocalizationMacroName.Match(text);
            if (macro.Success)
            {
                string rest = text[macro.Length..].TrimStart();
                if (macro.Groups[1].Value == "ROCKS_PROPERTY")
                {
                    property = true;
                }

                // 형식 등록 매크로는 private:으로 끝난다(ElementType.h·DragOperationType.h).
                if (LocalizationPrivateClosingMacros.Contains(macro.Groups[1].Value))
                {
                    access = "private";
                }

                if (rest.StartsWith('('))
                {
                    int close = LocalizationMatching(rest, 0);
                    if (close < 0)
                    {
                        return "";
                    }

                    text = rest[(close + 1)..].TrimStart();
                    continue;
                }

                if (macro.Groups[1].Value.EndsWith("_API", StringComparison.Ordinal))
                {
                    text = rest;
                    continue;
                }
            }

            return text;
        }
    }

    private enum LocalizationBrace
    {
        // 함수 본문이다.
        Body,

        // 선언 안의 중괄호다(열거 본문·중괄호 초기화·기본 인자의 람다·생성자 초기화 항목).
        Initializer,

        // 해석하지 못한 머리다.
        Unknown,
    }

    // 이름공간·형식이 아닌 '{' 머리를 가른다: 최상위 괄호 뒤가 한정자뿐이거나 생성자 초기화 목록이 끝났으면 본문, 괄호가 없거나 '=' 뒤·
    // 닫히지 않은 괄호 안·생성자 초기화 항목이면 초기화, 그 밖(괄호가 닫혔는데 뒤를 모름, class·struct 머리를 못 읽음)은 Unknown이다.
    private static LocalizationBrace LocalizationBraceKind(string head)
    {
        string text = LocalizationStripPrefixes(head, out _, out _);
        if (LocalizationEnumHead.IsMatch(text))
        {
            return LocalizationBrace.Initializer;
        }

        if (Regex.IsMatch(text, @"^(?:class|struct|union)\b"))
        {
            return LocalizationBrace.Unknown;
        }

        int paren = LocalizationTopLevelParen(text);
        if (paren < 0 || text[..paren].Contains('='))
        {
            return LocalizationBrace.Initializer;
        }

        int close = LocalizationMatching(text, paren);
        if (close < 0)
        {
            return LocalizationBrace.Initializer;
        }

        string rest = LocalizationWithoutNoexceptArguments(text[(close + 1)..]);
        rest = Regex.Replace(rest, @"\b(?:const|volatile|noexcept|override|final|mutable)\b|&&|&", " ").Trim();
        // 배열 참조를 돌려주는 함수(T (&Name(args) noexcept)[N])는 괄호 뒤에 배열 크기만 남는다.
        if (rest.Length == 0 || rest.StartsWith("->", StringComparison.Ordinal) || rest.StartsWith("requires", StringComparison.Ordinal) ||
            Regex.IsMatch(rest, @"^\[\s*\w*\s*\]$"))
        {
            return LocalizationBrace.Body;
        }

        if (!rest.StartsWith(':') || rest.StartsWith("::", StringComparison.Ordinal))
        {
            return LocalizationBrace.Unknown;
        }

        // 생성자 초기화 목록: 마지막 항목이 괄호·중괄호로 끝났으면 이 '{'는 본문이다(아니면 항목의 중괄호 초기화).
        List<string> items = LocalizationSplitTopLevel(rest[1..], ',');
        string last = items.Count == 0 ? "" : items[^1].TrimEnd();
        return last.EndsWith(')') || last.EndsWith('}') ? LocalizationBrace.Body : LocalizationBrace.Initializer;
    }

    // noexcept(...)의 괄호 인자(중첩 괄호 포함)를 지운다.
    private static string LocalizationWithoutNoexceptArguments(string text)
    {
        while (Regex.Match(text, @"\bnoexcept\s*\(") is { Success: true } match)
        {
            int open = match.Index + match.Length - 1;
            int close = LocalizationMatching(text, open);
            text = text[..match.Index] + " " + (close < 0 ? "" : text[(close + 1)..]);
        }

        return text;
    }

    // template<> 뒤의 requires 절(괄호 식, 또는 이름<인자>를 &&·||로 이은 것)을 지운다.
    private static string LocalizationWithoutRequires(string text)
    {
        if (!Regex.IsMatch(text, @"^requires\b"))
        {
            return text;
        }

        int index = "requires".Length;
        while (true)
        {
            while (index < text.Length && char.IsWhiteSpace(text[index]))
            {
                ++index;
            }

            if (index < text.Length && text[index] == '!')
            {
                ++index;
                continue;
            }

            if (index < text.Length && text[index] == '(')
            {
                int close = LocalizationMatching(text, index);
                if (close < 0)
                {
                    return "";
                }

                index = close + 1;
            }
            else
            {
                Match name = Regex.Match(text[index..], @"^(?:::)?\w+(?:\s*::\s*\w+)*");
                if (!name.Success)
                {
                    return text[index..];
                }

                index += name.Length;
                if (index < text.Length && text[index] == '<')
                {
                    int close = LocalizationMatchingAngle(text, index);
                    if (close < 0)
                    {
                        return "";
                    }

                    index = close + 1;
                }
            }

            Match join = Regex.Match(text[index..], @"^\s*(?:&&|\|\|)");
            if (!join.Success)
            {
                return text[index..].TrimStart();
            }

            index += join.Length;
        }
    }

    // 전처리 줄(이어지는 줄 포함)을 공백으로 바꾼다(줄 번호는 그대로).
    private static string LocalizationWithoutPreprocessor(string code)
    {
        StringBuilder result = new(code.Length);
        bool directive = false;
        int lineStart = 0;
        for (int index = 0; index <= code.Length; ++index)
        {
            if (index < code.Length && code[index] != '\n')
            {
                continue;
            }

            string line = code[lineStart..index];
            if (!directive && line.TrimStart().StartsWith('#'))
            {
                directive = true;
            }

            if (directive)
            {
                result.Append(' ', line.Length);
                directive = line.TrimEnd().EndsWith('\\');
            }
            else
            {
                result.Append(line);
            }

            if (index < code.Length)
            {
                result.Append('\n');
            }

            lineStart = index + 1;
        }

        return result.ToString();
    }

    // 최상위(템플릿 인자·배열 크기 밖) 첫 '('의 위치다. 없으면 -1이다. operator 이름의 기호 괄호(operator())는 이름으로 본다.
    private static int LocalizationTopLevelParen(string text)
    {
        int angle = 0;
        int bracket = 0;
        for (int index = 0; index < text.Length; ++index)
        {
            char c = text[index];
            if (c == '[' || (c == ']' && bracket > 0))
            {
                bracket += c == '[' ? 1 : -1;
                continue;
            }

            if (bracket > 0)
            {
                continue;
            }

            if (c == '<')
            {
                ++angle;
            }
            else if (c == '>' && angle > 0 && !(index > 0 && text[index - 1] == '-'))
            {
                --angle;
            }
            else if (c == '(' && angle == 0)
            {
                Match op = Regex.Match(text[..index], @"\boperator\s*$");
                if (op.Success && index + 1 < text.Length && text[index + 1] == ')')
                {
                    ++index;
                    continue;
                }

                return index;
            }
        }

        return -1;
    }

    // text[open]의 여는 괄호('(' '{' '[')와 짝인 닫는 괄호 위치다. 없으면 -1이다.
    private static int LocalizationMatching(string text, int open)
    {
        int depth = 0;
        for (int index = open; index < text.Length; ++index)
        {
            char c = text[index];
            if (c is '(' or '{' or '[')
            {
                ++depth;
            }
            else if (c is ')' or '}' or ']')
            {
                if (--depth == 0)
                {
                    return index;
                }
            }
        }

        return -1;
    }

    private static int LocalizationMatchingAngle(string text, int open)
    {
        int depth = 0;
        for (int index = open; index < text.Length; ++index)
        {
            if (text[index] == '<')
            {
                ++depth;
            }
            else if (text[index] == '>' && --depth == 0)
            {
                return index;
            }
        }

        return -1;
    }

    // 괄호·중괄호·대괄호·꺾쇠 밖의 구분자로 나눈다.
    private static List<string> LocalizationSplitTopLevel(string text, char separator)
    {
        List<string> parts = [];
        int depth = 0;
        int angle = 0;
        int start = 0;
        for (int index = 0; index < text.Length; ++index)
        {
            char c = text[index];
            if (c is '(' or '{' or '[')
            {
                ++depth;
            }
            else if (c is ')' or '}' or ']')
            {
                --depth;
            }
            else if (c == '<' && depth == 0)
            {
                ++angle;
            }
            else if (c == '>' && depth == 0 && angle > 0)
            {
                --angle;
            }
            else if (c == separator && depth == 0 && angle == 0)
            {
                parts.Add(text[start..index]);
                start = index + 1;
            }
        }

        if (start < text.Length && !string.IsNullOrWhiteSpace(text[start..]))
        {
            parts.Add(text[start..]);
        }

        return parts;
    }

    // 최상위 구분자 앞까지다(기본 인자·초기값을 뗀다).
    private static string LocalizationBeforeTopLevel(string text, char separator)
    {
        List<string> parts = LocalizationSplitTopLevel(text + separator, separator);
        return parts.Count == 0 ? text : parts[0];
    }

    // 최상위 중괄호 초기화({...})를 지운다.
    private static string LocalizationWithoutBraces(string text)
    {
        StringBuilder result = new(text.Length);
        int depth = 0;
        foreach (char c in text)
        {
            if (c == '{')
            {
                ++depth;
            }
            else if (c == '}')
            {
                --depth;
            }
            else if (depth == 0)
            {
                result.Append(c);
            }
        }

        return result.ToString();
    }
}
