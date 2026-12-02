namespace Rocks.MetaCompiler;

/// <summary>
/// 리플렉션 메타 앞단이다(Docs/Design/ReflectionHeaderParser.ko.md HP5 — <c>--frontend</c>). <see cref="Clang"/>은 clang AST JSON과 탐침, <see cref="Header"/>는
/// 리플렉션 헤더만 읽는 새 앞단(UHT식)이다.
/// </summary>
internal enum MetaFrontEnd
{
    Clang,
    Header
}
