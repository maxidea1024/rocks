#include <Core/Math/MathUtility.h>
#include <ToolElements/Editing/ViewRange.h>

namespace rocks::ui {

Interval<double> ClampViewRange(const Interval<double>& view) noexcept {
    const double low = math::Clamp(view.min, -ViewRangeLimit, ViewRangeLimit);
    const double high = math::Clamp(view.max, -ViewRangeLimit, ViewRangeLimit);
    if (high - low >= ViewRangeMinimumSpan) {
        return {low, high};
    }

    // 한도 끝에서도 길이를 지킨다.
    constexpr double half = ViewRangeMinimumSpan * 0.5;
    const double center =
        math::Clamp(low + (high - low) * 0.5, -ViewRangeLimit + half, ViewRangeLimit - half);
    return {center - half, center + half};
}

Interval<double> ZoomViewRange(const Interval<double>& view, double at, double factor) noexcept {
    if (!math::IsFinite(at) || !math::IsFinite(factor) || factor <= 0) {
        return view;
    }

    return ClampViewRange({at - (at - view.min) * factor, at + (view.max - at) * factor});
}

Interval<double> PanViewRange(const Interval<double>& view, double offset) noexcept {
    const Interval<double> moved(view.min + offset, view.max + offset);
    const bool inside =
        math::IsFinite(offset) && moved.min >= -ViewRangeLimit && moved.max <= ViewRangeLimit;
    return inside ? moved : view;
}

} // namespace rocks::ui
