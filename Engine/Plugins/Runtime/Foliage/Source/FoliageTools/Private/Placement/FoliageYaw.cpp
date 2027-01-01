#include <FoliageTools/Placement/FoliageYaw.h>

#include <Core/Math/Rotator.h>

namespace rocks {

namespace {

// value의 +Z 둘레 비틀림이다. z와 w만 남기면 된다. 둘 다 0이면(정확히 뒤집힘) 비틀림이 정해지지
// 않으므로 없는 것으로 본다.
Quaternion<double> FoliageTwist(const Quaternion<double>& value) noexcept {
    auto twist = Quaternion<double>(0.0, 0.0, value.z, value.w).TryNormalize();
    return twist ? twist.Value() : Quaternion<double>::Identity();
}

} // namespace

Quaternion<float> WithFoliageYaw(const Quaternion<float>& rotation, float yawDegrees) noexcept {
    const Quaternion<double> value(rotation);
    const Quaternion<double> swing = FoliageTwist(value).Conjugate() * value;
    const Quaternion<double> yaw =
        Rotator<double>(0.0, static_cast<double>(yawDegrees), 0.0).ToQuaternion();
    auto turned = (yaw * swing).TryNormalize();
    return turned ? Quaternion<float>(turned.Value()) : rotation;
}

Quaternion<float> WithFoliagePitch(const Quaternion<float>& rotation, float pitchDegrees) noexcept {
    const Quaternion<double> pitch =
        Rotator<double>(static_cast<double>(pitchDegrees), 0.0, 0.0).ToQuaternion();
    auto tilted = (FoliageTwist(Quaternion<double>(rotation)) * pitch).TryNormalize();
    return tilted ? Quaternion<float>(tilted.Value()) : rotation;
}

} // namespace rocks
