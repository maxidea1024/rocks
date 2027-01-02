#pragma once

#include <UiCore/Geometry.h>

namespace rocks {

class ScreenCanvas;

// Clip이나 Transform을 시작하기 전의 상태다.
struct ScreenCanvasState {
    ui::AffineTransform2D transform{};
    // 눌림 영역을 자르던 자리의 번호다.
    uint32 clip = 0;
    // 기록에 자르기를 쌓았는지, 쌓지 못해 범위 전체를 그리지 않는지다.
    bool clipped = false;
    bool hides = false;
};

// ScreenCanvas::Clip과 Transform이 미치는 범위다. 사라질 때 되돌린다.
class [[nodiscard]] ROCKS_SCREENCANVAS_API ScreenCanvasScope {
public:
    ~ScreenCanvasScope() noexcept;
    ScreenCanvasScope(const ScreenCanvasScope&) = delete;
    ScreenCanvasScope& operator=(const ScreenCanvasScope&) = delete;

private:
    friend class ScreenCanvas;
    ScreenCanvasScope(ScreenCanvas& canvas, const ScreenCanvasState& previous) noexcept
        : canvas_(canvas), previous_(previous) {
    }

    ScreenCanvas& canvas_;
    ScreenCanvasState previous_;
};

} // namespace rocks
