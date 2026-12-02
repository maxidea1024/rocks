namespace Rocks.MetaCompiler;

/// <summary>
/// 리플렉션 상수 하나다(<c>ROCKS_CONSTANT inline constexpr &lt;정수 형식&gt; 이름 = &lt;정수 상수식&gt;;</c> — Docs/Design/ReflectionHeaderParser.ko.md 6.2절).
/// <see cref="QualifiedName"/>은 namespace를 <c>::</c>로 이은 이름, <see cref="Scope"/>는 그 namespace(전역이면 빈 문자열), <see cref="TypeTokens"/>는 형식 토큰,
/// <see cref="Initializer"/>는 <c>=</c> 뒤 식 토큰, <see cref="Line"/>은 이름 줄이다.
/// </summary>
internal sealed record ParsedConstant(string QualifiedName, string Scope, IReadOnlyList<CppToken> TypeTokens, IReadOnlyList<CppToken> Initializer, string File,
    int Line);
