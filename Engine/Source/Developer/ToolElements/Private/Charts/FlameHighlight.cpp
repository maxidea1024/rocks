#include "FlameHighlight.h"

#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>

namespace rocks::ui {

namespace {

// 고름 외곽선 두께(px)와 범위 띠 알파(Primary에 곱함)다.
constexpr float SelectionOutline = 2;
constexpr float RangeBandAlpha = 0.2f;

Brush Solid() noexcept {
    Brush brush;
    brush.mode = BrushMode::Image;
    return brush;
}

bool SameBox(const Box2<float>& a, const Box2<float>& b) noexcept {
    return a.min == b.min && a.max == b.max;
}

} // namespace

FlameHighlight::FlameHighlight(Allocator& allocator) noexcept : Element(allocator) {
    SetVisibility(Visibility::HitTestInvisible);
}

void FlameHighlight::Show(Box2<float> plot, Optional<Vec2> band,
                          Optional<Box2<float>> outline) noexcept {
    const bool sameBand = band.HasValue() == band_.HasValue() && (!band || *band == *band_);
    const bool sameOutline =
        outline.HasValue() == outline_.HasValue() && (!outline || SameBox(*outline, *outline_));
    if (SameBox(plot, plot_) && sameBand && sameOutline) {
        return;
    }

    plot_ = plot;
    band_ = band;
    outline_ = outline;
    InvalidatePaint();
}

Optional<Vec2> FlameHighlight::Band() const noexcept {
    return band_;
}

Optional<Box2<float>> FlameHighlight::Outline() const noexcept {
    return outline_;
}

Vec2 FlameHighlight::ComputeDesiredSize(float) const noexcept {
    return {};
}

Result<void> FlameHighlight::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return Result<void>::Success();
}

Result<void> FlameHighlight::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (!band_ && !outline_) {
        return Result<void>::Success();
    }

    const Geometry& geometry = GetGeometry();
    const Vec2 plotSize = plot_.max - plot_.min;
    if (plotSize.x <= 0 || plotSize.y <= 0) {
        return Result<void>::Success();
    }

    auto painted =
        list.PushClip(geometry.MakeChild(plotSize, {1, 0, 0, 1, plot_.min.x, plot_.min.y}, {}, {}));
    if (!painted) {
        return painted;
    }

    const LinearColor primary = list.Theme().Get(ThemeSlot::Primary);
    const auto box = [&](float x, float y, float w, float h, LinearColor color) noexcept {
        return list.TryAddBrush(geometry.MakeChild({w, h}, {1, 0, 0, 1, x, y}, {}, {}), Solid(),
                                color, layer);
    };
    if (band_) {
        LinearColor color = primary;
        color.a *= RangeBandAlpha;
        const float a = math::Min(band_->x, band_->y);
        const float b = math::Max(band_->x, band_->y);
        painted = box(a, plot_.min.y, b - a, plotSize.y, color);
    }

    if (painted && outline_) {
        const Box2<float>& rect = *outline_;
        const float w = rect.max.x - rect.min.x;
        const float h = rect.max.y - rect.min.y;
        const float t = SelectionOutline;
        painted = box(rect.min.x - t, rect.min.y - t, w + t * 2, t, primary);
        if (painted) {
            painted = box(rect.min.x - t, rect.max.y, w + t * 2, t, primary);
        }

        if (painted) {
            painted = box(rect.min.x - t, rect.min.y, t, h, primary);
        }

        if (painted) {
            painted = box(rect.max.x, rect.min.y, t, h, primary);
        }
    }

    list.PopClip();
    return painted;
}

} // namespace rocks::ui
