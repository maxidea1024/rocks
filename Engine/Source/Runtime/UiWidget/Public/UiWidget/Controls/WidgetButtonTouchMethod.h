#pragma once

#include <Meta/Annotations.h>
#include <UiFramework/Controls/Button.h>

namespace rocks::ui {

// 버튼의 터치 방식이다(UE EButtonTouchMethod — Up이 없다). Element는 클릭 방식과 같은
// ButtonClickMethod를 쓰므로 그 값 번호의 부분 집합이다(Docs/Design/UiToolkit 46.2절).
ROCKS_ENUM(ScriptType)
enum class WidgetButtonTouchMethod : uint8 {
    DownAndUp = 0,
    Down = 1,
    PreciseTap = 3,
};

static_assert(static_cast<uint8>(WidgetButtonTouchMethod::DownAndUp) ==
                  static_cast<uint8>(ButtonClickMethod::DownAndUp),
              "WidgetButtonTouchMethod::DownAndUp must match ButtonClickMethod::DownAndUp");
static_assert(static_cast<uint8>(WidgetButtonTouchMethod::Down) ==
                  static_cast<uint8>(ButtonClickMethod::Down),
              "WidgetButtonTouchMethod::Down must match ButtonClickMethod::Down");
static_assert(static_cast<uint8>(WidgetButtonTouchMethod::PreciseTap) ==
                  static_cast<uint8>(ButtonClickMethod::Precise),
              "WidgetButtonTouchMethod::PreciseTap must match ButtonClickMethod::Precise");

// Element 층 값으로 바꾼다(Element 값에서 거꾸로 바꾸는 함수는 두지 않는다 — 터치에 뜻이 없는
// ButtonClickMethod::Up에 대응하는 값이 없다).
constexpr ButtonClickMethod ToElement(WidgetButtonTouchMethod value) noexcept {
    return static_cast<ButtonClickMethod>(value);
}

} // namespace rocks::ui
