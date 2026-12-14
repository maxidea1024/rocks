#pragma once

#include <Core/Text/StringView.h>

// PO 파일에서 도구가 읽는 표기다(Docs/Design/Localization 7.7절 "LZ3j 구현 규칙" — PO 쓰기,
// text-import). text-export가 쓰고 text-import가 읽는다. 모듈 안에서만 쓴다.
namespace rocks {

// 머리 항목의 내보내기 id 필드 이름이다(`X-Rocks-Export-Id: <id>`).
inline constexpr StringView TextPoExportIdField = "X-Rocks-Export-Id";

// 추출 주석(`#. `)의 기계 판독 라벨이다. 메모 줄과 헷갈리지 않게 `rocks-`를 붙인다. 가져오기는
// 항목의 마지막 `#. rocks-base: ` 줄 가운데 `<16 hex> <8 hex 또는 ->` 꼴인 것만 보조 지문으로 쓴다.
inline constexpr StringView TextPoStateLabel = "rocks-state: ";
inline constexpr StringView TextPoBaseLabel = "rocks-base: ";

// 번역문이 없을 때 보조 지문의 번역 자리다.
inline constexpr StringView TextPoNoTranslation = "-";

} // namespace rocks
