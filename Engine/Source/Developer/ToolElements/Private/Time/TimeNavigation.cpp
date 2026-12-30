#include "TimeNavigation.h"

#include "TimePixels.h"

#include <UiCore/InputMetrics.h>

namespace rocks::ui {

namespace {

// 휠 한 칸에 바뀌는 비율, 끌기 한 픽셀에 바뀌는 비율, 휠 한 칸에 옮기는 비율이다(UE).
constexpr double WheelZoom = 0.2;
constexpr double DragZoom = 0.01;
constexpr double WheelPan = 0.1;
// 한 번에 이보다 많이 확대하지 않는다.
constexpr double SmallestZoomFactor = 0.1;

} // namespace

bool TimeNavigation::Wheel(TimeScale& scale, float x, float width, float wheel,
                           const ModifierKeys& keys) noexcept {
    const TimePixels pixels(scale, width);
    if (!pixels.IsValid() || wheel == 0) {
        return false;
    }

    const auto notches = static_cast<double>(wheel);
    if (keys.control) {
        scale.Zoom(pixels.TimeAt(x), math::Max(1 - WheelZoom * notches, SmallestZoomFactor));
        return true;
    }

    if (keys.shift) {
        scale.Pan(-notches * WheelPan * scale.Range().Size());
        return true;
    }

    return false;
}

void TimeNavigation::Press(float x) noexcept {
    pressed_ = true;
    dragged_ = false;
    pressX_ = x;
    lastX_ = x;
}

bool TimeNavigation::IsPressed() const noexcept {
    return pressed_;
}

void TimeNavigation::Move(TimeScale& scale, float x, float width,
                          const ModifierKeys& keys) noexcept {
    const TimePixels pixels(scale, width);
    dragged_ = dragged_ || math::Abs(x - pressX_) >= PointerDragThreshold;
    if (!pressed_ || !dragged_ || !pixels.IsValid()) {
        return;
    }

    const auto moved = static_cast<double>(x - lastX_);
    lastX_ = x;
    if (keys.shift && keys.alt) {
        scale.Zoom(pixels.TimeAt(pressX_), math::Max(1 - DragZoom * moved, SmallestZoomFactor));
    } else {
        scale.Pan(-moved / pixels.PerSecond());
    }
}

bool TimeNavigation::Release() noexcept {
    const bool clicked = pressed_ && !dragged_;
    pressed_ = false;
    return clicked;
}

void TimeNavigation::Cancel() noexcept {
    pressed_ = false;
}

} // namespace rocks::ui
