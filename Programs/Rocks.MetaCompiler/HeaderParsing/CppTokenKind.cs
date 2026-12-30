namespace Rocks.MetaCompiler;

/// <summary>리플렉션 헤더 토큰의 종류다(Docs/Design/ReflectionHeaderParser.ko.md 7절 — C++ 전처리 토큰과 같은 분류).</summary>
internal enum CppTokenKind
{
    /// <summary>식별자·키워드(<c>class</c>, <c>ROCKS_PROPERTY</c>, <c>rocks</c> …).</summary>
    Identifier,

    /// <summary>전처리 숫자(<c>42</c>, <c>0x1F</c>, <c>1'000</c>, <c>1.5e-3f</c>).</summary>
    Number,

    /// <summary>문자열 리터럴(접두·raw 포함 — 철자는 원문 그대로).</summary>
    String,

    /// <summary>문자 리터럴(접두 포함 — 철자는 원문 그대로).</summary>
    Character,

    /// <summary>구두점. <c>&gt;</c>는 늘 한 글자씩이다(템플릿 닫기와 시프트는 파서가 <see cref="CppToken.LeadingSpace"/>로 가린다).</summary>
    Punctuator
}
