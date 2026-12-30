namespace Rocks.MetaCompiler;

/// <summary>
/// 리플렉션 헤더 하나의 파서 결과다(Docs/Design/ReflectionHeaderParser.ko.md 7절). <see cref="PlainRecords"/>·<see cref="PlainTemplates"/>는 같은 헤더의 비리플렉션
/// 레코드와 클래스 템플릿의 한정 이름이다(ROCKS_STRUCT의 비리플렉션 빈 base 해석 — 2.3절). <see cref="UsingDeclarations"/>는 namespace 범위 <c>using X::Y;</c>의
/// (그 namespace 안 한정 이름, 대상 철자)다(5절 이름 찾기).
/// </summary>
internal sealed record ParsedHeader(IReadOnlyList<ParsedType> Types, IReadOnlyList<ParsedConstant> Constants, IReadOnlyList<string> PlainRecords,
    IReadOnlyList<string> PlainTemplates, IReadOnlyList<(string Name, string Target)> UsingDeclarations);
