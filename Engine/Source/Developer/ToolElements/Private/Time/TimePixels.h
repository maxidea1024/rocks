#pragma once

#include <Core/Math/MathUtility.h>
#include <ToolElements/Editing/ViewRange.h>
#include <ToolElements/Time/TimeScale.h>

namespace rocks::ui {

// 한 화면의 너비로 시간과 픽셀을 바꾼다. 너비가 0이면 쓰지 않는다(IsValid).
struct TimePixels {
    TimePixels(const TimeScale& scale, float pixels) noexcept
        : range(scale.Range()), width(static_cast<double>(pixels)) {
    }

    bool IsValid() const noexcept {
        return width > 0;
    }

    double PerSecond() const noexcept {
        return width / range.Size();
    }

    // 화면에서 아주 먼 시간도 float에 담기게 자른다.
    float X(double time) const noexcept {
        return static_cast<float>(
            math::Clamp((time - range.min) * PerSecond(), -ViewRangeLimit, ViewRangeLimit));
    }

    double TimeAt(float x) const noexcept {
        return range.min + static_cast<double>(x) / PerSecond();
    }

    Interval<double> range;
    double width;
};

} // namespace rocks::ui
