#pragma once

#include <Core/Math/Rect.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>

namespace rocks::ui {

class UiWindow;

// Ctrl+Alt+Shift+K로 고른 문구다(UiWindowSet::SetOnTextPicked — Docs/Design/Localization 7.10절
// "LZ18c 구현 규칙"). 부르는 동안만 유효하다. 나중에 쓰려면 Text는 Clone하고 문맥은 복사한다.
struct PickedText {
    const Text& text;
    // 그 문구를 보인 문맥이다.
    const TextContextSnapshot& context;
    // 문구가 있던 창이다. 고른 뒤 닫혔으면 null이다. 부르는 동안 UiWindowSet::CaptureWindow로
    // 문구가 보이던 화면을 찍을 수 있다.
    UiWindow* window = nullptr;
    // 문구 레이블의 자리다(창 픽셀).
    Box2<float> area{};
};

} // namespace rocks::ui
