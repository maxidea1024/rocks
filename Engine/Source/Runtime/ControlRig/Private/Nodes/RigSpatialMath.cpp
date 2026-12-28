#include "RigSpatialMath.h"

#include "RigNumbers.h"

#include <Core/Math/MathUtility.h>

namespace rocks::rig_nodes {

void WriteVector(RigNodeContext& context, const Vec3d& value, const RigValueSlot& target) noexcept {
    WriteNumbers(context, ReadNumbers(RigValueType::Vec3, &value), false, target);
}

bool ReadRotation(RigNodeContext& context, const Quatd& value, Quatd& out) noexcept {
    if (!value.IsFinite()) {
        context.Fail(RigNodeError::NotFinite);
        return false;
    }

    const auto unit = value.TryNormalize();
    if (!unit) {
        context.Fail(RigNodeError::InvalidValue);
        return false;
    }

    out = unit.Value();
    return true;
}

bool ReadTransform(RigNodeContext& context, const Transform3d& value, Transform3d& out) noexcept {
    out.translation = value.translation;
    out.scale = value.scale;
    return ReadRotation(context, value.rotation, out.rotation);
}

void WriteRotation(RigNodeContext& context, const Quatd& value,
                   const RigValueSlot& target) noexcept {
    (void)ReadRotation(context, value, target.Get<Quatd>());
}

bool RequireDirection(RigNodeContext& context, Vec3d& value) noexcept {
    const double length = LengthOf(ReadNumbers(RigValueType::Vec3, &value));
    if (!math::IsFinite(length)) {
        context.Fail(RigNodeError::NotFinite);
        return false;
    }

    if (length <= NearlyZeroLength) {
        context.Fail(RigNodeError::InvalidValue);
        return false;
    }

    value = value / length;
    return true;
}

Vec3d AxisVector(RigAxis axis) noexcept {
    switch (axis) {
    case RigAxis::X:
        return Vec3d(1.0, 0.0, 0.0);
    case RigAxis::Y:
        return Vec3d(0.0, 1.0, 0.0);
    case RigAxis::Z:
        return Vec3d(0.0, 0.0, 1.0);
    case RigAxis::NegativeX:
        return Vec3d(-1.0, 0.0, 0.0);
    case RigAxis::NegativeY:
        return Vec3d(0.0, -1.0, 0.0);
    case RigAxis::NegativeZ:
        return Vec3d(0.0, 0.0, -1.0);
    }

    return Vec3d(1.0, 0.0, 0.0);
}

Quatd RotationBetweenNormals(const Vec3d& from, const Vec3d& to) noexcept {
    const double w = 1.0 + Dot(from, to);
    const Vec3d turn = Cross(from, to);
    // 반대에 가까우면 w는 각의 제곱으로 줄지만 외적은 각만큼 남는다.
    if (w > 1.0 || turn.Length() > NearlyZeroNumber) {
        const auto unit = Quatd(turn.x, turn.y, turn.z, w).TryNormalize();
        return unit ? unit.Value() : Quatd::Identity();
    }

    // 성분이 작은 축과 외적하면 0에 가까워지지 않는다.
    const Vec3d other =
        math::Abs(from.x) > math::Abs(from.y) ? Vec3d(0.0, 1.0, 0.0) : Vec3d(1.0, 0.0, 0.0);
    const Vec3d axis = Cross(from, Cross(from, other));
    const auto unit = Quatd(axis.x, axis.y, axis.z, 0.0).TryNormalize();
    return unit ? unit.Value() : Quatd::Identity();
}

void SplitRotation(const Quatd& rotation, Vec3d& axis, double& angle) noexcept {
    axis = Vec3d(rotation.x, rotation.y, rotation.z);
    const double sine = LengthOf(ReadNumbers(RigValueType::Vec3, &axis));
    if (sine <= NearlyZeroNumber) {
        axis = Vec3d(1.0, 0.0, 0.0);
        angle = 0.0;
        return;
    }

    axis = axis / sine;
    angle = 2.0 * math::Atan2(sine, rotation.w);
    if (angle > math::Pi<double>) {
        angle -= math::TwoPi<double>;
    }
}

Quatd RotationAround(const Vec3d& axis, double angle) noexcept {
    const double sine = math::Sin(angle * 0.5);
    return Quatd(axis.x * sine, axis.y * sine, axis.z * sine, math::Cos(angle * 0.5));
}

Quatd ScaledRotation(const Quatd& rotation, double factor) noexcept {
    Vec3d axis;
    double angle = 0.0;
    SplitRotation(rotation, axis, angle);
    return RotationAround(axis, angle * factor);
}

Quatd MixedRotation(const Quatd& from, const Quatd& to, double ratio) noexcept {
    const Quatd mixed = from * ScaledRotation(from.Conjugate() * to, ratio);
    const auto unit = mixed.TryNormalize();
    return unit ? unit.Value() : mixed;
}

namespace {

bool HasZeroScale(const Vec3d& scale) noexcept {
    return scale.GetAbs().MinComponent() <= NearlyZeroNumber;
}

Vec3d DivideByScale(const Vec3d& value, const Vec3d& scale) noexcept {
    const auto divide = [](double number, double by) noexcept {
        return math::IsNearlyZero(by, NearlyZeroNumber) ? 0.0 : number / by;
    };
    return Vec3d(divide(value.x, scale.x), divide(value.y, scale.y), divide(value.z, scale.z));
}

} // namespace

Transform3d InverseOf(const Transform3d& value) noexcept {
    const bool isFlat = value.scale.GetAbs().MaxComponent() <= NearlyZeroNumber;
    return isFlat ? Transform3d(value.rotation.Conjugate(), Vec3d::Zero(), Vec3d::Zero())
                  : value.InverseDiscardShear();
}

Transform3d RelativeTo(const Transform3d& value, const Transform3d& parent) noexcept {
    if (!HasZeroScale(parent.scale)) {
        return value.RelativeToDiscardShear(parent);
    }

    return Transform3d(parent.rotation.Conjugate() * value.rotation,
                       InverseTransformPoint(parent, value.translation),
                       DivideByScale(value.scale, parent.scale));
}

Vec3d InverseTransformVector(const Transform3d& parent, const Vec3d& vector) noexcept {
    return DivideByScale(parent.rotation.UnrotateVector(vector), parent.scale);
}

Vec3d InverseTransformPoint(const Transform3d& parent, const Vec3d& point) noexcept {
    return InverseTransformVector(parent, point - parent.translation);
}

} // namespace rocks::rig_nodes
