#pragma once

#include <Core/Text/StringBuilder.h>

// 마크다운 인라인 글 처리 도구다(Docs/Design/UiToolkit 28.2절): 마크업 이스케이프, 엔티티 풀이,
// 탭 펼침, href percent-encoding, 제목 slug, 아이콘 경로 검사. MarkdownParse.cpp·MarkdownView가
// 쓴다.
namespace rocks::ui::markdown {

// RichText 마크업 글자로 넣는다(& < > " → &amp; &lt; &gt; &quot;). 이스케이프는 여기 한 곳이다.
Result<void> AppendEscaped(StringBuilderBase& out, StringView text) noexcept;

// 엔티티 원문(&name; · &#123; · &#x7B;)을 풀어 UTF-8로 붙인다. 숫자의 0·서로게이트·U+10FFFF 초과는
// U+FFFD(CommonMark §2.5), 모르는 이름은 원문 그대로다.
Result<void> AppendEntity(StringBuilderBase& out, StringView entity) noexcept;

// 탭을 탭 정지(MarkdownDocument::MarkdownTabSize)까지 공백으로 펼쳐 붙인다. column은 지금 줄의 칸
// 수(code point)이고 '\n'에서 0으로 돌아간다.
Result<void> AppendExpandingTabs(StringBuilderBase& out, StringView text, usize& column) noexcept;

// href를 percent-encoding해 붙인다(비ASCII·공백·제어 문자·" < > \ ^ ` { | } → %HH, 이미 있는
// %HH는 둔다, 홀로 선 %는 %25 — md4c-html과 같다).
Result<void> AppendPercentEncoded(StringBuilderBase& out, StringView href) noexcept;

// 제목 글의 GitHub식 slug를 붙인다(유니코드 소문자, 문장부호·기호 범주 제거 — '-'·'_'는
// 남김, 공백은 '-'). 중복 접미사는 호출자가 붙인다.
Result<void> AppendSlug(StringBuilderBase& out, StringView plain) noexcept;

// VectorImageKey 경로 문법인지다(빈 것 아님, [A-Za-z0-9_/.-], '/'로 시작·끝 않음, ".." 없음).
bool IsIconPath(StringView path) noexcept;

} // namespace rocks::ui::markdown
