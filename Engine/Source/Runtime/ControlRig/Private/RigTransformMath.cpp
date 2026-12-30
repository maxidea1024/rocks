#include <ControlRig/RigTransformMath.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

Quatd NormalizedRigRotation(const Quatd& rotation) noexcept {
    const auto unit = rotation.TryNormalize();
    return unit ? unit.Value() : Quatd::Identity();
}

bool IsZeroRigScale(double scale) noexcept {
    return math::Abs(scale) <= math::SmallNumber<double>;
}

Vec3d KeepZeroScaleAxes(const Vec3d& value, const Vec3d& scale, const Vec3d& previous) noexcept {
    return Vec3d(IsZeroRigScale(scale.x) ? previous.x : value.x,
                 IsZeroRigScale(scale.y) ? previous.y : value.y,
                 IsZeroRigScale(scale.z) ? previous.z : value.z);
}

double SafeRigDivide(double value, double divisor) noexcept {
    return IsZeroRigScale(divisor) ? 0.0 : value / divisor;
}

bool HasZeroRigScale(const Vec3d& scale) noexcept {
    return IsZeroRigScale(scale.x) || IsZeroRigScale(scale.y) || IsZeroRigScale(scale.z);
}

namespace {

double RigSign(double value) noexcept {
    return value < 0.0 ? -1.0 : 1.0;
}

} // namespace

Vec3d RigScaleSigns(const Vec3d& scale) noexcept {
    return Vec3d(RigSign(scale.x), RigSign(scale.y), RigSign(scale.z));
}

Quatd MirroredRigRotation(const Quatd& rotation, const Vec3d& signs) noexcept {
    return Quatd(rotation.x * signs.y * signs.z, rotation.y * signs.x * signs.z,
                 rotation.z * signs.x * signs.y, rotation.w);
}

Transform3d PlaceRigTransform(const Transform3d& base, const Transform3d& parent) noexcept {
    Transform3d placed;
    placed.translation =
        parent.rotation.RotateVector(base.translation * parent.scale) + parent.translation;
    placed.rotation = NormalizedRigRotation(
        parent.rotation * MirroredRigRotation(base.rotation, RigScaleSigns(parent.scale)));
    placed.scale = base.scale * parent.scale;
    return placed;
}

Transform3d RemoveRigTransform(const Transform3d& placed, const Transform3d& parent,
                               const Transform3d& previous) noexcept {
    const Quatd inverse = parent.rotation.Conjugate();
    const Vec3d offset = inverse.RotateVector(placed.translation - parent.translation);
    Transform3d base;
    base.translation = KeepZeroScaleAxes(Vec3d(SafeRigDivide(offset.x, parent.scale.x),
                                               SafeRigDivide(offset.y, parent.scale.y),
                                               SafeRigDivide(offset.z, parent.scale.z)),
                                         parent.scale, previous.translation);
    base.rotation = NormalizedRigRotation(
        MirroredRigRotation(inverse * placed.rotation, RigScaleSigns(parent.scale)));
    base.scale = KeepZeroScaleAxes(Vec3d(SafeRigDivide(placed.scale.x, parent.scale.x),
                                         SafeRigDivide(placed.scale.y, parent.scale.y),
                                         SafeRigDivide(placed.scale.z, parent.scale.z)),
                                   parent.scale, previous.scale);
    return base;
}

Transform3d OffsetForPlace(const Transform3d& placed, const Transform3d& value,
                           const Transform3d& previous) noexcept {
    Transform3d offset;
    offset.scale = KeepZeroScaleAxes(Vec3d(SafeRigDivide(placed.scale.x, value.scale.x),
                                           SafeRigDivide(placed.scale.y, value.scale.y),
                                           SafeRigDivide(placed.scale.z, value.scale.z)),
                                     value.scale, previous.scale);
    offset.rotation = NormalizedRigRotation(
        placed.rotation *
        MirroredRigRotation(value.rotation, RigScaleSigns(offset.scale)).Conjugate());
    offset.translation =
        placed.translation - offset.rotation.RotateVector(value.translation * offset.scale);
    return offset;
}

Transform3d InverseRigTransform(const Transform3d& value) noexcept {
    Transform3d inverse;
    inverse.scale = Vec3d(SafeRigDivide(1.0, value.scale.x), SafeRigDivide(1.0, value.scale.y),
                          SafeRigDivide(1.0, value.scale.z));
    inverse.rotation = MirroredRigRotation(value.rotation, RigScaleSigns(value.scale)).Conjugate();
    inverse.translation = -inverse.rotation.RotateVector(value.translation * inverse.scale);
    return inverse;
}

Vec3d ReflectRigPoint(const Vec3d& point, uint32 axis) noexcept {
    return Vec3d(axis == 0 ? -point.x : point.x, axis == 1 ? -point.y : point.y,
                 axis == 2 ? -point.z : point.z);
}

Quatd ReflectRigRotation(const Quatd& rotation, uint32 axis, uint32 flip) noexcept {
    // 거울을 앞뒤로 곱한 회전이다. 거울 축을 뺀 성분의 부호가 바뀐다.
    const Quatd mirrored(axis == 0 ? rotation.x : -rotation.x, axis == 1 ? rotation.y : -rotation.y,
                         axis == 2 ? rotation.z : -rotation.z, rotation.w);
    if (axis == flip) {
        return mirrored;
    }

    // 자기 축 둘을 뒤집는 것은 나머지 축으로 반 바퀴 도는 것이다.
    const uint32 rest = 3 - axis - flip;
    return mirrored *
           Quatd(rest == 0 ? 1.0 : 0.0, rest == 1 ? 1.0 : 0.0, rest == 2 ? 1.0 : 0.0, 0.0);
}

} // namespace rocks
