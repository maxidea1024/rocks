namespace Rocks.MetaCompiler;

/// <summary>
/// 리플렉션 함수의 매개변수 하나다. <see cref="Arguments"/>는 <c>ROCKS_PARAMETER</c> 인자의 문자열화 결과(없으면 null), <see cref="Tokens"/>는 매크로를 뺀
/// 토큰이다(기본 인자 포함).
/// </summary>
internal sealed record ParsedParameter(string? Arguments, IReadOnlyList<CppToken> Tokens);
