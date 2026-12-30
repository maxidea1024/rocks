namespace Rocks.MetaCompiler;

/// <summary>
/// 리플렉션 타입의 표지가 붙은 데이터 멤버 하나다(<c>ROCKS_PROPERTY</c> 또는 <c>ROCKS_NATIVE</c> — Docs/Design/ReflectionHeaderParser.ko.md 2.1·2.4절).
/// <list type="bullet">
/// <item><see cref="Arguments"/>는 표지 인자의 문자열화 결과다(clang 앞단의 <c>#__VA_ARGS__</c>와 같은 문자열 — 지정자 해석의 입력).</item>
/// <item><see cref="TypeTokens"/>는 선언 지정자·형식 철자 토큰이다(이름 앞까지 — <c>mutable</c>은 <see cref="Mutable"/>로 뺀다).</item>
/// <item><see cref="Extents"/>는 C 배열 차원마다 대괄호 안 토큰 철자, <see cref="BitfieldWidth"/>는 <c>:</c> 뒤 폭 철자다(없으면 null).</item>
/// <item><see cref="Line"/>은 표지 줄, <see cref="NameLine"/>은 멤버 이름 줄이다(identity inventory 줄 — 표지가 따로 한 줄이면 둘이 다르다). <see cref="EditorDataBlock"/>은 <c>#if ROCKS_WITH_EDITOR_DATA</c> 첫 가지 안인가다.</item>
/// </list>
/// </summary>
internal sealed record ParsedMember(bool Native, string Arguments, string Name, IReadOnlyList<CppToken> TypeTokens, bool Mutable,
    IReadOnlyList<string> Extents, string? BitfieldWidth, int Line, int NameLine, string Access, bool EditorDataBlock);
