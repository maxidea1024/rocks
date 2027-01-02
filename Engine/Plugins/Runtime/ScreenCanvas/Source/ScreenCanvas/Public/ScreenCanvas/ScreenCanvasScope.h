#pragma once

#include <UiCore/Geometry.h>

namespace rocks {

class ScreenCanvas;

// ScreenCanvas::Clip과 Transform이 미치는 범위다. 사라질 때 되돌린다.
class [[nodiscard]] ROCKS_SCREENCANVAS_API ScreenCanvasScope {
public:
    ~ScreenCanvasScope() noexcept;
    ScreenCanvasScope(const ScreenCanvasScope&) = delete;
    ScreenCanvasScope& operator=(const ScreenCanvasScope&) = delete;

private:
    friend class ScreenCanvas;
    ScreenCanvasScope(ScreenCanvas& canvas, const ui::AffineTransform2D& previous,
                      uint32 previousClip, bool clipped, bool hides) noexcept
        : canvas_(canvas), previous_(previous), previousClip_(previousClip), clipped_(clipped),
          hides_(hides) {
    }

    ScreenCanvas& canvas_;
    ui::AffineTransform2D previous_;
    // 눌림 영역을 자르던 자리의 번호다.
    uint32 previousClip_ = 0;
    // 기록에 자르기를 쌓았는지, 쌓지 못해 범위 전체를 그리지 않는지다.
    bool clipped_ = false;
    bool hides_ = false;
};

} // namespace rocks
