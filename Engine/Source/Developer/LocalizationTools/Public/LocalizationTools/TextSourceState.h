#pragma once

#include <Core/Text/StringView.h>

namespace rocks {

// 원문 하나의 번역 상태다(Docs/Design/Localization 7.7절 "LZ3i 구현 규칙" — text-status 분류,
// "LZ3j 구현 규칙" — 내보내기 상태). text-status가 세고 text-export가 고르고 번역 패널의 작업
// 모델(TranslationWorkspace.h)이 행마다 보인다. 값 차례가 이름(TextSourceStateName)의 차례다.
enum class TextSourceState : uint8 {
    Translated,  // 확정했고 지금 원문 위(state가 reviewed·needs-review가 아님)
    Reviewed,    // 확정했고 state: reviewed
    NeedsReview, // 확정했지만 text-sync가 확인을 요청함(state: needs-review)
    Stale,       // 확정했지만 원문이 바뀜
    Unaccepted,  // 손으로 고치고 확정 전
    New,         // 번역 없음
    Rejected     // 필드 검사 거부·언어 파일 둘·항목 검사 오류
};

// 상태의 수다(열거 값은 0부터 이 수 미만).
inline constexpr usize TextSourceStateCount = 7;

// 상태 이름(`translated`·`reviewed`·`needs-review`·`stale`·`unaccepted`·`new`·`rejected`)이다.
// 정적 문자열이라 수명 제한이 없다. 열거 밖 값은 계약 위반(Fatal)이다.
//
// 사용 예:
//   TextSourceStateName(TextSourceState::NeedsReview);  // "needs-review"
ROCKS_LOCALIZATIONTOOLS_API StringView TextSourceStateName(TextSourceState state) noexcept;

// 이름을 상태로 되돌린다(대소문자 구분). 모르는 이름이면 거짓이고 out은 그대로다.
ROCKS_LOCALIZATIONTOOLS_API bool TryParseTextSourceState(StringView name,
                                                         TextSourceState& out) noexcept;

} // namespace rocks
