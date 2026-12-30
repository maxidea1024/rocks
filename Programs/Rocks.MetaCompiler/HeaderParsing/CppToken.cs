namespace Rocks.MetaCompiler;

/// <summary>
/// 리플렉션 헤더의 토큰 하나다(Docs/Design/ReflectionHeaderParser.ko.md 7절).
/// <list type="bullet">
/// <item><see cref="Text"/>는 원문 철자다(줄 이음은 빠지고, 리터럴은 따옴표·접두·escape를 그대로 둔다).</item>
/// <item><see cref="Line"/>은 토큰 첫 글자의 물리 줄(1부터)이다. 매크로를 펼치지 않으므로 진단·inventory 줄이 원문 줄이다.</item>
/// <item><see cref="LeadingSpace"/>는 같은 논리 줄에서 앞에 공백·주석이 있었는가다. 매크로 인자 문자열화(<c>#__VA_ARGS__</c>)가 토큰 사이 공백을
/// 하나로 줄이는 규칙을 재현하는 데 쓴다.</item>
/// <item><see cref="StartOfLine"/>은 논리 줄의 첫 토큰인가다(전처리 지시문 판정).</item>
/// </list>
/// </summary>
internal readonly record struct CppToken(CppTokenKind Kind, string Text, int Line, bool LeadingSpace, bool StartOfLine)
{
    /// <summary>이 철자의 식별자인가다.</summary>
    public bool IsIdentifier(string text) => Kind == CppTokenKind.Identifier && Text == text;

    /// <summary>이 철자의 구두점인가다.</summary>
    public bool IsPunctuator(string text) => Kind == CppTokenKind.Punctuator && Text == text;
}
