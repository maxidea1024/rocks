namespace Rocks.MetaCompiler;

/// <summary>
/// 리플렉션 헤더 파서가 찾은 리플렉션 타입 하나다(Docs/Design/ReflectionHeaderParser.ko.md 7절).
/// <list type="bullet">
/// <item><see cref="QualifiedName"/>은 namespace(inline 포함)·바깥 클래스를 <c>::</c>로 이은 이름이다(identity inventory 이름과 같다).</item>
/// <item><see cref="Arguments"/>는 표지 인자 문자열, <see cref="MarkerLine"/>은 표지 줄, <see cref="Line"/>은 타입 이름 줄이다(inventory 줄).</item>
/// <item><see cref="Keyword"/>는 <c>class</c>·<c>struct</c>(enum은 <c>enum class</c>·<c>enum struct</c>·<c>enum</c>), <see cref="ApiMacro"/>는 키워드와 이름 사이의
/// export 매크로(없으면 null), <see cref="Underlying"/>은 enum의 <c>:</c> 뒤 토큰이다.</item>
/// <item>멤버 목록은 선언 순서다. <see cref="UnannotatedDataMembers"/>는 표지 없는 비정적 데이터 멤버 이름과 줄이다(지금 규칙은 오류 — 검증이 판정한다).</item>
/// </list>
/// </summary>
internal sealed class ParsedType(ParsedTypeKind kind, string arguments, string qualifiedName, string file, int markerLine, int line)
{
    public ParsedTypeKind Kind { get; } = kind;

    public string Arguments { get; } = arguments;

    public string QualifiedName { get; } = qualifiedName;

    public string File { get; } = file;

    public int MarkerLine { get; } = markerLine;

    public int Line { get; } = line;

    public string Keyword { get; set; } = "";

    public string? ApiMacro { get; set; }

    public bool Final { get; set; }

    public IReadOnlyList<CppToken> Underlying { get; set; } = [];

    public List<ParsedBase> Bases { get; } = [];

    public List<ParsedMember> Members { get; } = [];

    public List<ParsedFunction> Functions { get; } = [];

    public List<ParsedAccessor> Accessors { get; } = [];

    public List<ParsedRpcSender> RpcSenders { get; } = [];

    public List<ParsedEnumerator> Enumerators { get; } = [];

    public List<(string Name, int Line)> UnannotatedDataMembers { get; } = [];

    /// <summary>
    /// 표지 없는 멤버 함수 선언이다(이름·이름 줄·static·멤버 템플릿·consteval·삭제됨). 리플렉션 함수 이름의 오버로드(RMC2702)와 hook(Validate·
    /// InitSubobjectDefaults·Migrate·Trace) 검사가 쓴다. 생성자·소멸자·연산자도 들어 있다.
    /// </summary>
    public List<ParsedMemberFunction> OtherFunctions { get; } = [];

    /// <summary><c>friend</c> 함수 선언의 이름이다(숨은 friend Validate 거부 — RMC2309).</summary>
    public List<(string Name, int Line)> FriendFunctions { get; } = [];

    /// <summary>멤버 using 선언(<c>using Base::Name;</c>)의 마지막 이름이다(using Validate 거부 — RMC2309).</summary>
    public List<(string Name, int Line)> UsingDeclarations { get; } = [];

    /// <summary><c>ROCKS_GENERATED_BODY()</c> 줄들이다(둘 이상이면 중복).</summary>
    public List<int> GeneratedBodyLines { get; } = [];

    /// <summary>이 타입을 감싼 바깥 클래스의 이름(중첩 타입이면)과 그 자리의 접근 지정자다.</summary>
    public string? Outer { get; set; }

    public string OuterAccess { get; set; } = "public";
}
