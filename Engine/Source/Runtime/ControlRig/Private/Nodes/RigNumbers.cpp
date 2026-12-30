#include "RigNumbers.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>

namespace rocks::rig_nodes {

RigNumbers ReadNumbers(RigValueType type, const void* data) noexcept {
    switch (type) {
    case RigValueType::Float:
        return RigNumbers{{*static_cast<const double*>(data)}, 1};
    case RigValueType::Vec2: {
        const Vec2d& value = *static_cast<const Vec2d*>(data);
        return RigNumbers{{value.x, value.y}, 2};
    }
    case RigValueType::Vec3: {
        const Vec3d& value = *static_cast<const Vec3d*>(data);
        return RigNumbers{{value.x, value.y, value.z}, 3};
    }
    case RigValueType::Rotator: {
        const auto& value = *static_cast<const Rotator<double>*>(data);
        return RigNumbers{{value.pitch, value.yaw, value.roll}, 3};
    }
    case RigValueType::Quaternion: {
        const Quatd& value = *static_cast<const Quatd*>(data);
        return RigNumbers{{value.x, value.y, value.z, value.w}, 4};
    }
    case RigValueType::Color: {
        const LinearColor& value = *static_cast<const LinearColor*>(data);
        return RigNumbers{{value.r, value.g, value.b, value.a}, 4};
    }
    default:
        break;
    }

    // 등록한 anyTypes가 성분으로 읽을 수 없는 타입을 받는다.
    ROCKS_ASSERT(false);
    return RigNumbers();
}

void WriteNumbers(RigNodeContext& context, const RigNumbers& numbers, bool isInvalid,
                  const RigValueSlot& target) noexcept {
    if (isInvalid) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    const bool isColor = target.Type() == RigValueType::Color;
    double values[RigNumbers::MaxCount] = {};
    bool isFinite = true;
    for (uint32 index = 0; index < numbers.count; ++index) {
        // 색의 성분은 float라 double에서 유한해도 넘칠 수 있다.
        const double value = numbers.values[index];
        const bool fits =
            isColor ? math::IsFinite(static_cast<float>(value)) : math::IsFinite(value);
        values[index] = fits ? value : 0.0;
        isFinite = isFinite && fits;
    }

    if (!isFinite) {
        context.Fail(RigNodeError::NotFinite);
    }

    switch (target.Type()) {
    case RigValueType::Float:
        target.Get<double>() = values[0];
        break;
    case RigValueType::Vec2:
        target.Get<Vec2d>() = Vec2d(values[0], values[1]);
        break;
    case RigValueType::Vec3:
        target.Get<Vec3d>() = Vec3d(values[0], values[1], values[2]);
        break;
    case RigValueType::Rotator:
        target.Get<Rotator<double>>() = Rotator<double>(values[0], values[1], values[2]);
        break;
    case RigValueType::Quaternion:
        // 한 성분만 0으로 하면 다른 회전이 된다.
        if (isFinite) {
            target.Get<Quatd>() = Quatd(values[0], values[1], values[2], values[3]);
        }

        break;
    case RigValueType::Color:
        target.Get<LinearColor>() =
            LinearColor(static_cast<float>(values[0]), static_cast<float>(values[1]),
                        static_cast<float>(values[2]), static_cast<float>(values[3]));
        break;
    default:
        ROCKS_ASSERT(false);
        break;
    }
}

void WriteNumber(RigNodeContext& context, double number, bool isInvalid,
                 const RigValueSlot& target) noexcept {
    WriteNumbers(context, RigNumbers{{number}, 1}, isInvalid, target);
}

void WriteTransform(RigNodeContext& context, const Transform3d& value,
                    const RigValueSlot& target) noexcept {
    if (!value.rotation.IsFinite() || !value.translation.IsFinite() || !value.scale.IsFinite()) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    const auto rotation = value.rotation.TryNormalize();
    if (!rotation) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    target.Get<Transform3d>() = Transform3d(rotation.Value(), value.translation, value.scale);
}

bool ReadFinite(RigNodeContext& context, const RigValueView& value, double& out) noexcept {
    out = value.Get<double>();
    if (math::IsFinite(out)) {
        return true;
    }

    context.Fail(RigNodeError::NotFinite);
    return false;
}

double DotNumbers(const RigNumbers& left, const RigNumbers& right) noexcept {
    double sum = 0.0;
    for (uint32 index = 0; index < left.count; ++index) {
        sum += left.values[index] * right.values[index];
    }

    return sum;
}

double LengthOf(const RigNumbers& numbers) noexcept {
    const double squared = DotNumbers(numbers, numbers);
    if (math::IsFinite(squared)) {
        return math::Sqrt(squared);
    }

    double largest = 0.0;
    for (uint32 index = 0; index < numbers.count; ++index) {
        const double magnitude = math::Abs(numbers.values[index]);
        if (!math::IsFinite(magnitude)) {
            return magnitude;
        }

        largest = math::Max(largest, magnitude);
    }

    RigNumbers scaled = numbers;
    for (uint32 index = 0; index < scaled.count; ++index) {
        scaled.values[index] /= largest;
    }

    return largest * math::Sqrt(DotNumbers(scaled, scaled));
}

} // namespace rocks::rig_nodes
