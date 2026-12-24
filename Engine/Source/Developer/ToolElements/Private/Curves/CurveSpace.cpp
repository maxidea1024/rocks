#include <Core/Math/MathUtility.h>
#include <ToolElements/Curves/CurveSpace.h>

namespace rocks::ui {

Result<void> CurveSpace::SetView(const Interval<double>& time,
                                 const Interval<double>& value) noexcept {
    if (!time.IsValid() || !value.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    time_ = ClampViewRange(time);
    value_ = ClampViewRange(value);
    return Result<void>::Success();
}

void CurveSpace::MapValue(const Interval<double>& value) noexcept {
    if (value.IsValid() && value.Size() > 0) {
        value_ = value;
    }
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
        return static_cast<float>(math::Clamp(at, -ViewRangeLimit, ViewRangeLimit));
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
    time_ = PanViewRange(time_, -time);
    value_ = PanViewRange(value_, value);
}

void CurveSpace::ZoomAround(Vec2 at, double timeFactor, double valueFactor) noexcept {
    if (!IsValid() || !at.IsFinite()) {
        return;
    }

    time_ = ZoomViewRange(time_, TimeAt(at.x), timeFactor);
    value_ = ZoomViewRange(value_, ValueAt(at.y), valueFactor);
}

} // namespace rocks::ui
