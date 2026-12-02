#include <Core/Math/MathUtility.h>
#include <ToolElements/Charts/ChartAxis.h>

namespace rocks::ui {

namespace {

// 값 축 이동 한도의 뷰 크기 여유다(UE ExtraSizeFactor 0.15).
constexpr double ValueExtraSize = 0.15;
// 시간 축 이동 한도의 뷰 기간 여유다(UE 0.25·0.75).
constexpr double TimeLeadingExtra = 0.25;
constexpr double TimeTrailingExtra = 0.75;
// 값 축 붙임 허용치(px)다(UE IsNearlyEqual(Pos, Min, 0.5)).
constexpr double ValueSnapPixels = 0.5;

} // namespace

ChartAxis::ChartAxis(ChartAxisKind kind) noexcept : kind_(kind) {
}

ChartAxisKind ChartAxis::Kind() const noexcept {
    return kind_;
}

void ChartAxis::SetSize(float pixels) noexcept {
    size_ = math::IsFinite(pixels) && pixels > 0 ? pixels : 0.0f;
}

float ChartAxis::Size() const noexcept {
    return size_;
}

Result<void> ChartAxis::SetDataRange(double min, double max) noexcept {
    if (!math::IsFinite(min) || !math::IsFinite(max) || min > max) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    dataMin_ = min;
    dataMax_ = max;
    return Result<void>::Success();
}

double ChartAxis::DataMin() const noexcept {
    return dataMin_;
}

double ChartAxis::DataMax() const noexcept {
    return dataMax_;
}

double ChartAxis::Start() const noexcept {
    return start_;
}

double ChartAxis::Scale() const noexcept {
    return scale_;
}

double ChartAxis::End() const noexcept {
    return start_ + static_cast<double>(size_) / scale_;
}

double ChartAxis::MinScale() const noexcept {
    return kind_ == ChartAxisKind::Time ? ChartTimeMinScale : ChartValueMinScale;
}

double ChartAxis::MaxScale() const noexcept {
    return kind_ == ChartAxisKind::Time ? ChartTimeMaxScale : ChartValueMaxScale;
}

Result<void> ChartAxis::SetView(double start, double scale) noexcept {
    if (!math::IsFinite(start) || !math::IsFinite(scale) || scale <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    start_ = start;
    scale_ = math::Clamp(scale, MinScale(), MaxScale());
    return Result<void>::Success();
}

double ChartAxis::ToPixel(double value) const noexcept {
    return (value - start_) * scale_;
}

double ChartAxis::FromPixel(double pixel) const noexcept {
    return start_ + pixel / scale_;
}

bool ChartAxis::ZoomTo(double scale, double pixel) noexcept {
    if (!math::IsFinite(scale) || !math::IsFinite(pixel) || scale <= 0) {
        return false;
    }

    const double next = math::Clamp(scale, MinScale(), MaxScale());
    if (next == scale_) {
        return false;
    }

    // 커서 아래 값을 그대로 둔다(UE ZoomWithFixedOffset).
    const double fixed = FromPixel(pixel);
    scale_ = next;
    start_ = fixed - pixel / scale_;
    return true;
}

bool ChartAxis::ZoomAt(float steps, double pixel) noexcept {
    if (!math::IsFinite(steps) || steps == 0) {
        return false;
    }

    const double factor =
        steps > 0
            ? platform::PlatformMath::Pow(1.0 + ChartZoomStep, static_cast<double>(steps))
            : platform::PlatformMath::Pow(1.0 / (1.0 + ChartZoomStep), static_cast<double>(-steps));
    return ZoomTo(scale_ * factor, pixel);
}

bool ChartAxis::ZoomBy(double factor) noexcept {
    return ZoomTo(scale_ * factor, static_cast<double>(size_) * 0.5);
}

void ChartAxis::Pan(double pixels) noexcept {
    if (math::IsFinite(pixels)) {
        start_ += pixels / scale_;
    }
}

void ChartAxis::Fit() noexcept {
    const double range = dataMax_ - dataMin_;
    if (size_ <= 0) {
        start_ = dataMin_;
        return;
    }

    if (range > 0) {
        scale_ = math::Clamp(static_cast<double>(size_) / range, MinScale(), MaxScale());
        start_ = dataMin_ + (range - static_cast<double>(size_) / scale_) * 0.5;
        return;
    }

    start_ = dataMin_ - static_cast<double>(size_) * 0.5 / scale_;
}

void ChartAxis::ScrollLimits(double& minStart, double& maxStart) const noexcept {
    const double size = static_cast<double>(size_);
    if (kind_ == ChartAxisKind::Time) {
        // UE GetHorizontalScrollLimits(164–177행)는 자료 시작을 0으로 본다 — Rocks는 자료 길이로
        // 비교한다.
        const double duration = size / scale_;
        if (dataMax_ - dataMin_ < duration) {
            minStart = dataMax_ - duration;
            maxStart = dataMin_;
        } else {
            minStart = dataMin_ - TimeLeadingExtra * duration;
            maxStart = dataMax_ - TimeTrailingExtra * duration;
        }

        return;
    }

    // UE GetScrollLimits(85–98행): px 위치로 계산한다.
    const double minPosition = dataMin_ * scale_;
    const double maxPosition = dataMax_ * scale_;
    double minPos = 0;
    double maxPos = 0;
    if (maxPosition - minPosition < size) {
        minPos = maxPosition - size;
        maxPos = minPosition;
    } else {
        minPos = minPosition - ValueExtraSize * size;
        maxPos = maxPosition - (1.0 - ValueExtraSize) * size;
    }

    minStart = minPos / scale_;
    maxStart = maxPos / scale_;
}

bool ChartAxis::PullTowardLimits() noexcept {
    double minStart = 0;
    double maxStart = 0;
    ScrollLimits(minStart, maxStart);
    const double tolerance = kind_ == ChartAxisKind::Time ? 1.0 / scale_ : ValueSnapPixels / scale_;
    double start = start_;
    if (start < minStart) {
        start = (1.0 - ChartLimitPull) * start + ChartLimitPull * minStart;
        if (math::Abs(start - minStart) <= tolerance) {
            start = minStart;
        }
    } else if (start > maxStart) {
        start = (1.0 - ChartLimitPull) * start + ChartLimitPull * maxStart;
        if (math::Abs(start - maxStart) <= tolerance) {
            start = maxStart;
        }

        if (start < minStart) {
            start = minStart;
        }
    }

    if (start == start_) {
        return false;
    }

    start_ = start;
    return true;
}

} // namespace rocks::ui
