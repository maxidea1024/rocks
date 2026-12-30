#include <UiCore/WidgetSurface.h>

#include <Core/Math/MathUtility.h>
#include <UiCore/Rendering/ViewportSource.h>

namespace rocks::ui {

namespace {

// 상한에 걸린 배율을 상한보다 반 화소 안쪽으로 둔다(실수 오차로 올림이 1 커지지 않게).
constexpr float SurfaceLimitMargin = 0.5f;

} // namespace

float QuantizedSurfaceScale(const AffineTransform2D& layout) noexcept {
    const float axis = math::Sqrt(layout.m00 * layout.m00 + layout.m10 * layout.m10);
    return math::Max(math::Round(axis * SurfaceScaleSteps), 1.0f) / SurfaceScaleSteps;
}

float LimitSurfaceScale(float scale, const Box2<float>& bounds, float maxPixels) noexcept {
    const float longest = math::Max(bounds.max.x - bounds.min.x, bounds.max.y - bounds.min.y);
    if (longest * scale <= maxPixels) {
        return scale;
    }

    // maxPixels / longest를 다시 곱하면 실수 오차로 maxPixels를 조금 넘어 올림이 1 커질 수 있다.
    // 반 화소 안쪽으로 둔다.
    return (maxPixels - SurfaceLimitMargin) / longest;
}

Geometry SurfaceClipGeometry(const Box2<float>& bounds, float scale) noexcept {
    const Vec2 size = (bounds.max - bounds.min) * scale;
    return Geometry::Root({math::Ceil(size.x), math::Ceil(size.y)}, {});
}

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

bool WidgetSurface::FollowsInnerSurfaces() const noexcept {
    return false;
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
