namespace Rocks.MetaCompiler;

/// <summary>
/// 리플렉션 enum의 열거자 하나다. <see cref="Arguments"/>는 <c>ROCKS_ENUMERATOR</c> 인자 문자열(없으면 null), <see cref="Initializer"/>는 <c>=</c> 뒤 토큰(없으면
/// 빈 목록 — 값은 앞 열거자 + 1), <see cref="Line"/>은 열거자 이름 줄이다.
/// </summary>
internal sealed record ParsedEnumerator(string Name, string? Arguments, IReadOnlyList<CppToken> Initializer, int Line);
