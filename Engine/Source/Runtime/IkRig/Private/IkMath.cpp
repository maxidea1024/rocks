#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/VectorUtility.h>
#include <IkRig/IkMath.h>

namespace rocks::ik_math {

Vec3d SafeNormal(const Vec3d& vector) noexcept {
    return vector.NormalizedOr(Vec3d::Zero(), math::KindaSmallNumber<double>);
}

Quatd RotationBetween(const Vec3d& from, const Vec3d& to) noexcept {
    const Vec3d start = SafeNormal(from);
    const Vec3d end = SafeNormal(to);
    return start == Vec3d::Zero() || end == Vec3d::Zero() ? Quatd::Identity()
                                                          : math::FindBetweenNormals(start, end);
}

double AngleAround(const Vec3d& axis, const Vec3d& from, const Vec3d& to) noexcept {
    const Vec3d start = SafeNormal(from - ProjectOntoUnit(from, axis));
    const Vec3d end = SafeNormal(to - ProjectOntoUnit(to, axis));
    if (start == Vec3d::Zero() || end == Vec3d::Zero()) {
        return 0.0;
    }

    return math::Atan2(Dot(axis, Cross(start, end)), Dot(start, end));
}

Quatd BlendRotation(const Quatd& from, const Quatd& to, double alpha) noexcept {
    const double kept = Dot(from, to) >= 0.0 ? 1.0 - alpha : alpha - 1.0;
    const Quatd blended(from.x * kept + to.x * alpha, from.y * kept + to.y * alpha,
                        from.z * kept + to.z * alpha, from.w * kept + to.w * alpha);
    auto normalized = blended.TryNormalize();
    return normalized ? normalized.Value() : from;
}

Vec3d AxisOf(const Quatd& rotation, IkAxis axis) noexcept {
    switch (axis) {
    case IkAxis::None:
        return Vec3d::Zero();
    case IkAxis::X:
        return rotation.GetAxisX();
    case IkAxis::Y:
        return rotation.GetAxisY();
    case IkAxis::Z:
        return rotation.GetAxisZ();
    }

    return Vec3d::Zero();
}

Quatd Renormalize(const Quatd& rotation) noexcept {
    auto normalized = rotation.TryNormalize();
    return normalized ? normalized.Value() : rotation;
}

Quatd ScaleRotation(const Quatd& rotation, const Vec3& axisAlpha) noexcept {
    auto angles = Rotator<double>::TryFromQuaternion(rotation);
    if (!angles) {
        return Quatd::Identity();
    }

    return Rotator<double>(angles.Value().pitch * axisAlpha.y, angles.Value().yaw * axisAlpha.z,
                           angles.Value().roll * axisAlpha.x)
        .ToQuaternion();
}

} // namespace rocks::ik_math
