#include <UiCore/WidgetSurface.h>
#include <UiCore/Rendering/ViewportSource.h>

namespace rocks::ui {

SharedPtr<ViewportSource> WidgetSurface::GetViewportSource() const noexcept {
    return {};
}

uint32 WidgetSurface::RequestedPostBuffers() const noexcept {
    return 0;
}

SlotHandle WidgetSurface::GetPostBuffer(uint32) const noexcept {
    return {};
}

void WidgetSurface::SetPostBuffer(uint32, SlotHandle) noexcept {
}

bool WidgetSurface::NeedsCapture(uint64) const noexcept {
    return false;
}

Result<void> WidgetSurface::RecordContent(PaintList&) const noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

bool WidgetSurface::ReplacesContent() const noexcept {
    return true;
}

Box2<float> WidgetSurface::SurfaceBounds(Vec2 elementSize) const noexcept {
    return {{0, 0}, elementSize};
}

float WidgetSurface::SurfaceScale() const noexcept {
    return 1.0f;
}

UiTextureSampling WidgetSurface::SurfaceSampling() const noexcept {
    return UiTextureSampling::Premultiplied;
}

float WidgetSurface::SurfaceBlurSigma() const noexcept {
    return 0.0f;
}

} // namespace rocks::ui
