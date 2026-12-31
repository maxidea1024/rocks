#include <FoliageTools/Placement/FoliageYaw.h>

#include <Core/Math/Rotator.h>

namespace rocks {

Quaternion<float> WithFoliageYaw(const Quaternion<float>& rotation, float yawDegrees) noexcept {
    // z와 w만 남기면 +Z 둘레의 비틀림이다. 둘 다 0이면(정확히 뒤집힘) 비틀림이 정해지지 않으므로
    // 없는 것으로 본다.
    const Quaternion<double> value(rotation);
    auto twist = Quaternion<double>(0.0, 0.0, value.z, value.w).TryNormalize();
    const Quaternion<double> swing = twist ? twist.Value().Conjugate() * value : value;
    const Quaternion<double> yaw =
        Rotator<double>(0.0, static_cast<double>(yawDegrees), 0.0).ToQuaternion();
    auto turned = (yaw * swing).TryNormalize();
    return turned ? Quaternion<float>(turned.Value()) : rotation;
}

} // namespace rocks
