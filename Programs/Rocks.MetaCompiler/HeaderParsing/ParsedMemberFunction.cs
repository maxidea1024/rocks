namespace Rocks.MetaCompiler;

/// <summary>
/// 리플렉션 클래스·struct·interface 본문의 표지 없는 멤버 함수 선언 하나다(<see cref="ParsedType.OtherFunctions"/>). <see cref="Tokens"/>는 선언 토큰(본문 제외),
/// <see cref="Virtual"/>은 <c>virtual</c> 키워드, <see cref="Pure"/>는 <c>= 0</c>, <see cref="Destructor"/>는 소멸자(<c>~이름</c>)다. <see cref="Override"/>·<see cref="Final"/>은
/// 닫는 괄호 뒤의 <c>override</c>·<c>final</c>이고, <see cref="Operator"/>는 연산자·변환 함수다.
/// </summary>
internal sealed record ParsedMemberFunction(string Name, int Line, bool Static, bool Template, bool Consteval, bool Deleted, string Access, IReadOnlyList<CppToken> Tokens,
    bool Virtual = false, bool Pure = false, bool Destructor = false, bool Override = false, bool Final = false, bool Operator = false);
