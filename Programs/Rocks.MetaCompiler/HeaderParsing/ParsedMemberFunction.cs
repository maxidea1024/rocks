namespace Rocks.MetaCompiler;

/// <summary>리플렉션 클래스·struct 본문의 표지 없는 멤버 함수 선언 하나다(<see cref="ParsedType.OtherFunctions"/>). <see cref="Tokens"/>는 선언 토큰(본문 제외)이다.</summary>
internal sealed record ParsedMemberFunction(string Name, int Line, bool Static, bool Template, bool Consteval, bool Deleted, string Access, IReadOnlyList<CppToken> Tokens);
