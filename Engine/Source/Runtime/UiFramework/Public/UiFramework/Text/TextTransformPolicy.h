#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 묶인 글자를 보일 때 바꾸는 대소문자다(UE ETextTransformPolicy — Docs/Design/Localization 9.2b절
// LZ2b3). TextLabel이 묶인 Text를 풀 때마다 푼 결과에 적용하므로 언어가 바뀌어도 유지된다(메뉴
// 묶음 제목의 대문자 — UE SHeadingBlock). 문맥 언어의 규칙으로 바꾼다(Localization 5.10절 — 터키어
// i → İ). 글자 수가 바뀔 수 있다(ß → SS).
enum class TextTransformPolicy : uint8 {
    // 바꾸지 않는다.
    None,
    // 소문자로 보인다.
    ToLower,
    // 대문자로 보인다.
    ToUpper
};

} // namespace rocks::ui
