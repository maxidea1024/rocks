namespace Rocks.MetaCompiler;

/// <summary>리플렉션 클래스·struct의 base 하나다(접근 지정자 — 쓰지 않았으면 키워드 기본값, <c>virtual</c> 여부, 형식 철자 토큰).</summary>
internal sealed record ParsedBase(string Access, bool Virtual, IReadOnlyList<CppToken> TypeTokens);
