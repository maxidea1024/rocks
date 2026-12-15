#include "PixelCanvas.h"

#include <UiCore/PaintList.h>

namespace rocks::ui {

PixelCanvas::PixelCanvas(Allocator& allocator, PixelPaint paint) noexcept
    : Element(allocator), paint_(paint) {
    SetVisibility(Visibility::HitTestInvisible);
}

Vec2 PixelCanvas::ComputeDesiredSize(float) const noexcept {
    return {};
}

Result<void> PixelCanvas::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (paint_ == nullptr) {
        return Result<void>::Success();
    }

    return paint_(GetGeometry(), list, layer);
}

} // namespace rocks::ui
