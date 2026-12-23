#include "CurveTangentHandles.h"

#include <Core/Math/MathUtility.h>

namespace rocks::ui {

namespace {

// 접선과 가중치가 float를 넘지 않게 자르는 한도다.
constexpr double CurveTangentLimit = 1.0e30;

float ToTangent(double value) noexcept {
    return static_cast<float>(math::Clamp(value, -CurveTangentLimit, CurveTangentLimit));
}

float Length(Vec2 value) noexcept {
    return math::Sqrt(value.x * value.x + value.y * value.y);
}

Vec2 Direction(Vec2 value) noexcept {
    const float length = Length(value);
    return length > 0 ? value * (1.0f / length) : Vec2{};
}

Vec2 ToOffset(double x, double y) noexcept {
    return {static_cast<float>(math::Clamp(x, -CurveSpaceLimit, CurveSpaceLimit)),
            static_cast<float>(math::Clamp(y, -CurveSpaceLimit, CurveSpaceLimit))};
}

} // namespace

bool HasCurveHandle(Span<const CurveKeyView> keys, usize index, CurveKeyPart part) noexcept {
    switch (part) {
    case CurveKeyPart::Arrive:
        return index != 0 && keys[index - 1].shape.interp == CurveInterp::Cubic;
    case CurveKeyPart::Leave:
        return keys[index].shape.interp == CurveInterp::Cubic;
    case CurveKeyPart::Key:
        break;
    }

    return false;
}

bool IsCurveHandleWeighted(const CurveKeyShape& shape, CurveKeyPart part) noexcept {
    return shape.tangentWeight == CurveTangentWeight::Both ||
           shape.tangentWeight == (part == CurveKeyPart::Arrive ? CurveTangentWeight::Arrive
                                                                : CurveTangentWeight::Leave);
}

Vec2 CurveHandleOffset(const CurveSpace& space, const CurveKeyShape& shape,
                       CurveKeyPart part) noexcept {
    const bool arrive = part == CurveKeyPart::Arrive;
    const double side = arrive ? -1.0 : 1.0;
    const auto tangent = static_cast<double>(arrive ? shape.arriveTangent : shape.leaveTangent);
    if (IsCurveHandleWeighted(shape, part)) {
        // 가중치는 시간·값 평면의 길이다.
        const auto weight = static_cast<double>(arrive ? shape.arriveWeight : shape.leaveWeight);
        const double along = side * weight / math::Sqrt(1.0 + tangent * tangent);
        return ToOffset(along * space.PixelsPerTime(), -tangent * along * space.PixelsPerValue());
    }

    const double slope = -tangent * space.PixelsPerValue() / space.PixelsPerTime();
    const double along =
        side * static_cast<double>(CurveHandleLength) / math::Sqrt(1.0 + slope * slope);
    return ToOffset(along, slope * along);
}

void SolveCurveHandle(const CurveSpace& space, const CurveKeyShape& start, CurveKeyPart part,
                      Vec2 moved, bool keepLength, bool keepDirection, Vec2& last,
                      CurveKeyEdit& edit) noexcept {
    const bool arrive = part == CurveKeyPart::Arrive;
    const bool weighted = IsCurveHandleWeighted(start, part);
    Vec2 offset = CurveHandleOffset(space, start, part) + moved;
    if (weighted && keepLength) {
        const float length = Length(last);
        offset = Direction(offset) * length;
        if (arrive ? offset.x >= 0 : offset.x <= 0) {
            // 반대쪽으로 넘어가면 곧게 선다.
            offset = {0, offset.y > 0 ? length : offset.y < 0 ? -length : 0.0f};
        }
    } else if (weighted && keepDirection) {
        const Vec2 direction = Direction(last);
        const float along = offset.x * direction.x + offset.y * direction.y;
        offset = direction * math::Max(along, 1.0f);
    }

    last = offset;
    offset.x = arrive ? math::Min(offset.x, -CurveHandleMinimumOffset)
                      : math::Max(offset.x, CurveHandleMinimumOffset);
    const double time = static_cast<double>(offset.x) / space.PixelsPerTime();
    const double value = -static_cast<double>(offset.y) / space.PixelsPerValue();
    (arrive ? edit.arriveTangent : edit.leaveTangent) = ToTangent(value / time);
    if (weighted) {
        (arrive ? edit.arriveWeight : edit.leaveWeight) =
            ToTangent(math::Sqrt(time * time + value * value));
    }
}

} // namespace rocks::ui
