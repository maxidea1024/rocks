namespace Rocks.MetaCompiler;

/// <summary>
/// 리플렉션 클래스의 <c>ROCKS_FUNCTION</c> 멤버 함수 선언 하나다(Docs/Design/ReflectionHeaderParser.ko.md 2.1·2.4절).
/// <see cref="ReturnTokens"/>는 이름 앞의 선언 지정자·반환 형식 토큰(<c>static</c>·<c>virtual</c>·API 매크로 제외), <see cref="Parameters"/>는 매개변수마다
/// 토큰(쉼표로 나눔, 기본 인자 포함), <see cref="TrailingTokens"/>는 닫는 괄호 뒤부터 <c>;</c>·본문 전까지의 토큰(<c>const</c>·<c>noexcept</c>·끝 반환형·
/// <c>= 0</c> …)이다. <see cref="Line"/>은 표지 줄, <see cref="NameLine"/>은 함수 이름 줄(identity inventory 줄), <see cref="EditorBlock"/>은 <c>#if ROCKS_WITH_EDITOR</c> 첫 가지 안인가다.
/// </summary>
internal sealed record ParsedFunction(string Arguments, string Name, IReadOnlyList<CppToken> ReturnTokens, bool Static, bool Virtual,
    IReadOnlyList<IReadOnlyList<CppToken>> Parameters, IReadOnlyList<CppToken> TrailingTokens, bool HasBody, int Line, int NameLine, string Access, bool EditorBlock);
