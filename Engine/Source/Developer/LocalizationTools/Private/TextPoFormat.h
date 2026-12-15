#pragma once

#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

// PO 파일에서 도구가 쓰고 읽는 표기다(Docs/Design/Localization 7.7절 "LZ3j 구현 규칙" — PO 쓰기,
// text-import). text-export가 쓰고 text-import가 읽는다. 모듈 안에서만 쓴다.
namespace rocks {

// 머리 항목의 내보내기 id 필드 이름이다(`X-Rocks-Export-Id: <id>`).
inline constexpr StringView TextPoExportIdField = "X-Rocks-Export-Id";

// 머리 항목에서 가져오기가 보는 필드다(`Language: ko`, `Content-Type: …; charset=UTF-8`).
inline constexpr StringView TextPoLanguageField = "Language";
inline constexpr StringView TextPoContentTypeField = "Content-Type";

// 추출 주석(`#. `)의 기계 판독 라벨이다. 메모 줄과 헷갈리지 않게 `rocks-`를 붙인다. 가져오기는
// 항목의 마지막 `#. rocks-base: ` 줄 가운데 `<16 hex> <8 hex 또는 ->` 꼴인 것만 보조 지문으로 쓴다.
inline constexpr StringView TextPoStateLabel = "rocks-state: ";
inline constexpr StringView TextPoBaseLabel = "rocks-base: ";

// 번역문이 없을 때 보조 지문의 번역 자리다.
inline constexpr StringView TextPoNoTranslation = "-";

// 줄 머리와 키워드다.
inline constexpr StringView TextPoExtracted = "#. ";
inline constexpr StringView TextPoContextKeyword = "msgctxt";
inline constexpr StringView TextPoIdKeyword = "msgid";
inline constexpr StringView TextPoPluralKeyword = "msgid_plural";
inline constexpr StringView TextPoStringKeyword = "msgstr";

// 검토 안 됨 표지(`#, fuzzy`)다.
inline constexpr StringView TextPoFuzzyFlag = "fuzzy";

// value를 PO 표기로 out에 붙인다. 문자열(따옴표 안)이면 이름 있는 이스케이프(`\\`·`\"`·`\n`·
// `\t`·`\r`)와 나머지 제어 문자·DEL의 `\ooo`(8진 세 자리)를 쓰고, comment면 탭을 뺀 제어 문자·
// DEL만 `\ooo`로 쓴다(단독 `\r`이 줄을 나누지 않게). 이스케이프하지 않는 byte는 이어진 구간째
// 붙인다(UTF-8 글자를 쪼개지 않는다). 할당 실패는 out의 상태(Status)에 남는다.
//
// 사용 예:
//   AppendPoEscaped(out, "Say \"hi\"\n", false);  // Say \"hi\"\n
void AppendPoEscaped(StringBuilderBase& out, StringView value, bool comment) noexcept;

// `<prefix><keyword> "<값>"` 줄을 붙인다. 줄바꿈이 끝이 아닌 자리에 있으면 첫 줄을 `""`로 두고
// 줄바꿈마다 한 줄로 나눈다(gettext 관례 — 이어지는 줄에도 prefix를 붙인다).
void AppendPoField(StringBuilderBase& out, StringView prefix, StringView keyword,
                   StringView value) noexcept;

// 추출 주석을 value의 줄마다 붙인다(`#. <label><줄>`). label이 없을 때 빈 줄은 `#.`다(끝 공백
// 없음).
void AppendPoComment(StringBuilderBase& out, StringView label, StringView value) noexcept;

} // namespace rocks
