#include <Core/Math/MathUtility.h>
#include <ToolElements/Curves/CurveSpace.h>

namespace rocks::ui {

namespace {

Interval<double> ClampedView(const Interval<double>& view) noexcept {
    double low = math::Clamp(view.min, -CurveSpaceLimit, CurveSpaceLimit);
    double high = math::Clamp(view.max, -CurveSpaceLimit, CurveSpaceLimit);
    if (high - low < CurveSpaceMinimumSpan) {
        const double half = CurveSpaceMinimumSpan * 0.5;
        // 한도 끝에서도 길이를 지킨다.
        const double center =
            math::Clamp(low + (high - low) * 0.5, -CurveSpaceLimit + half, CurveSpaceLimit - half);
        low = center - half;
        high = center + half;
    }

    return {low, high};
}

} // namespace

Result<void> CurveSpace::SetView(const Interval<double>& time,
                                 const Interval<double>& value) noexcept {
    if (!time.IsValid() || !value.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    time_ = ClampedView(time);
    value_ = ClampedView(value);
    return Result<void>::Success();
}

void CurveSpace::SetSize(Vec2 pixels) noexcept {
    size_ = pixels.IsFinite() ? Vec2(math::Max(pixels.x, 0.0f), math::Max(pixels.y, 0.0f)) : Vec2{};
}

bool CurveSpace::IsValid() const noexcept {
    return size_.x > 0 && size_.y > 0;
}

double CurveSpace::PixelsPerTime() const noexcept {
    return size_.x / time_.Size();
}

double CurveSpace::PixelsPerValue() const noexcept {
    return size_.y / value_.Size();
}

double CurveSpace::TimeToPixel(double time) const noexcept {
    return (time - time_.min) * PixelsPerTime();
}

double CurveSpace::ValueToPixel(double value) const noexcept {
    return (value_.max - value) * PixelsPerValue();
}

Vec2 CurveSpace::ToPixel(double time, double value) const noexcept {
    // float 범위 안으로 잘라 비유한 점을 만들지 않는다.
    const auto pixel = [](double at) noexcept {
        return static_cast<float>(math::Clamp(at, -CurveSpaceLimit, CurveSpaceLimit));
    };
    return {pixel(TimeToPixel(time)), pixel(ValueToPixel(value))};
}

double CurveSpace::TimeAt(double pixelX) const noexcept {
    return time_.min + pixelX / PixelsPerTime();
}

double CurveSpace::ValueAt(double pixelY) const noexcept {
    return value_.max - pixelY / PixelsPerValue();
}

void CurveSpace::Pan(Vec2 pixels) noexcept {
    if (!IsValid() || !pixels.IsFinite()) {
        return;
    }

    const double time = pixels.x / PixelsPerTime();
    const double value = pixels.y / PixelsPerValue();
    const Interval<double> movedTime(time_.min - time, time_.max - time);
    const Interval<double> movedValue(value_.min + value, value_.max + value);
    // 한도에 닿으면 그 축은 멈춘다(범위 길이가 바뀌지 않게).
    const auto inside = [](const Interval<double>& view) noexcept {
        return view.min >= -CurveSpaceLimit && view.max <= CurveSpaceLimit;
    };
    time_ = inside(movedTime) ? movedTime : time_;
    value_ = inside(movedValue) ? movedValue : value_;
}

void CurveSpace::ZoomAround(Vec2 at, double timeFactor, double valueFactor) noexcept {
    if (!IsValid() || !at.IsFinite()) {
        return;
    }

    const auto usable = [](double factor) noexcept { return math::IsFinite(factor) && factor > 0; };
    if (usable(timeFactor)) {
        const double time = TimeAt(at.x);
        time_ = ClampedView(
            {time - (time - time_.min) * timeFactor, time + (time_.max - time) * timeFactor});
    }

    if (usable(valueFactor)) {
        const double value = ValueAt(at.y);
        value_ = ClampedView({value - (value - value_.min) * valueFactor,
                              value + (value_.max - value) * valueFactor});
    }
}

} // namespace rocks::ui
