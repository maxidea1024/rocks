#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/RichTextMarkup.h>

// 원문(서식 문구)의 서식 밖 글자다(Docs/Design/Localization 7.7절 "LZ3i 구현 규칙" — text-check
// 문장 조각, text-status 단어 수). 리치 텍스트 태그를 벗기고(RichTextMarkup) 서식 파서(5.2절 —
// 검사 모드의 글자 hook)가 내는 글자 구간만 남긴다: 문구와 모든 선택 인자 case 본문의 글자이고,
// 따옴표 인용(`'{'`·`''`)은 푼 글자다. 서식 자리(인자·키워드·selector·`#`)는 공백 하나로 바꿔 앞뒤
// 글자가 한 단어로 붙지 않게 한다(인용 따옴표만 사이에 있으면 붙인다). 모듈 안에서만 쓴다.
namespace rocks {

// source의 서식 밖 글자를 out에 담는다(out을 먼저 비운다). markup은 재사용할 분석기다. 오류:
// source가 잘못된 UTF-8이거나 서식 문법 오류면 InvalidArgument(그 원문은 lexer·동기화 진단이
// 알린다), 할당 실패.
Result<void> CollectSourceLiterals(StringView source, RichTextMarkup& markup,
                                   Array<char32_t>& out) noexcept;

// 원문에서 따옴표로 인용해 글자가 된 인자 자리(`'{Name}'`)를 찾아 처음 것의 이름을 돌려준다(없으면
// 빈 뷰). 중괄호만 인용한 `'{'Name'}'`은 뜻한 글자라 찾지 않는다. 실행 때처럼 태그가 든 원문을
// 그대로 읽는다: `'<b>{Name}</b>'`의 따옴표는 인용이 아니고, 태그 속성 안의 `'{Url}'`은 인용이다.
// 돌려준 뷰는 source를 가리킨다. 오류: source가 잘못된 UTF-8이거나 서식 문법 오류면
// InvalidArgument.
Result<StringView> FindQuotedArgument(StringView source) noexcept;

// 글자 그대로의 문구(메타데이터 원문 — 서식이 아니다, 7.7절 "LZ5a2c1 구현 규칙")의 글자를 out에
// 담는다(out을 먼저 비운다): 리치 텍스트 태그만 벗기고 나머지는 모두 글자다(`{`도). markup은
// 재사용할 분석기다. 오류: text가 잘못된 UTF-8이면 InvalidArgument, 할당 실패.
Result<void> CollectPlainLiterals(StringView text, RichTextMarkup& markup,
                                  Array<char32_t>& out) noexcept;

// 문자·숫자(L*·N*)가 하나라도 있는지다.
bool HasLetterOrDigit(Span<const char32_t> literals) noexcept;

// 단어 수다: 문자·숫자·결합 표지(L*·N*·M*)가 이어진 덩어리 수(`'`·`’`가 그런 글자 사이에 있으면
// 이어 붙인다).
usize CountSourceWords(Span<const char32_t> literals) noexcept;

// 공백 글자(공백·탭·CR·줄바꿈·NBSP·NNBSP·U+3000)인지다 — text-check 문장 조각의 원문 끝과 승인
// 이유의 공백뿐 판정이 같이 쓴다. 번역문 검사 규칙 10(7.9절)의 공백과는 CR만 다르다(번역문은 CR을
// 규칙 2에서 거부하므로 거기서는 볼 일이 없다).
bool IsSourceSpace(char32_t point) noexcept;

} // namespace rocks
