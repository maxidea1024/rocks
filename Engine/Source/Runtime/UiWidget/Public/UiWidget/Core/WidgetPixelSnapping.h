#pragma once

#include <Meta/Annotations.h>
#include <UiCore/PixelSnapping.h>

namespace rocks::ui {

// Widget과 자손 그리기 정점을 창 픽셀에 맞출지 정한다(UE EWidgetPixelSnapping — Docs/Design/
// UiToolkit 52.2절 7항). UiCore PixelSnapping과 값 번호가 같다.
//   Inherit     — 가장 가까운 조상의 값을 따른다. 조상이 모두 Inherit이면 맞춘다.
//   Disabled    — 맞추지 않는다. 소수 위치로 부드럽게 움직이는 애니메이션에 쓴다.
//   SnapToPixel — 맞춘다. Disabled 조상 아래에서 다시 켤 때 쓴다.
// 거리장 글리프·삼각형·흐림·AA 선 같은 요소별 예외는 SnapToPixel로도 켜지지 않는다.
ROCKS_ENUM(ScriptType)
enum class WidgetPixelSnapping : uint8 {
    Inherit = 0,
    Disabled = 1,
    SnapToPixel = 2,
};

static_assert(static_cast<uint8>(WidgetPixelSnapping::Inherit) ==
                  static_cast<uint8>(PixelSnapping::Inherit),
              "WidgetPixelSnapping::Inherit must match PixelSnapping::Inherit");
static_assert(static_cast<uint8>(WidgetPixelSnapping::Disabled) ==
                  static_cast<uint8>(PixelSnapping::Disabled),
              "WidgetPixelSnapping::Disabled must match PixelSnapping::Disabled");
static_assert(static_cast<uint8>(WidgetPixelSnapping::SnapToPixel) ==
                  static_cast<uint8>(PixelSnapping::SnapToPixel),
              "WidgetPixelSnapping::SnapToPixel must match PixelSnapping::SnapToPixel");

// UiCore 값으로 바꾼다.
constexpr PixelSnapping ToElement(WidgetPixelSnapping value) noexcept {
    return static_cast<PixelSnapping>(value);
}

} // namespace rocks::ui
