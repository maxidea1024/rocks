#include <Collision/ConstraintValidation.h>
#include <Core/Math/MathUtility.h>

// constraint 값 검증이다(Docs/Design/PhysicsModule 8.4·9.3절).
namespace rocks {

namespace {

// 0 이상이고 Jolt float로 넘쳐도(배율 포함) 무한이 되지 않는 값이다.
bool IsNonNegativeBounded(double value) noexcept {
    return math::IsFinite(value) && value >= 0.0 && value <= ConstraintMaxValue;
}

bool IsBoundedValue(double value) noexcept {
    return math::IsFinite(value) && math::Abs(value) <= ConstraintMaxValue;
}

bool IsBoundedVector(const Vec3d& value) noexcept {
    return IsBoundedValue(value.x) && IsBoundedValue(value.y) && IsBoundedValue(value.z);
}

bool IsValidMotion(ConstraintMotion motion) noexcept {
    return motion == ConstraintMotion::Free || motion == ConstraintMotion::Limited ||
           motion == ConstraintMotion::Locked;
}

bool IsValidSoftLimit(const ConstraintSoftLimit& soft) noexcept {
    return IsNonNegativeBounded(soft.stiffness) && IsNonNegativeBounded(soft.damping) &&
           IsNonNegativeBounded(soft.restitution) && soft.restitution <= 1.0;
}

bool IsValidAngle(double degrees) noexcept {
    return IsNonNegativeBounded(degrees) && degrees <= ConstraintMaxAngularLimitDegrees;
}

bool IsValidDrive(const ConstraintDrive& drive) noexcept {
    return IsNonNegativeBounded(drive.stiffness) && IsNonNegativeBounded(drive.damping) &&
           IsNonNegativeBounded(drive.maxForce);
}

} // namespace

bool IsValidConstraintLimits(const ConstraintLimits& limits) noexcept {
    return IsValidMotion(limits.linearX) && IsValidMotion(limits.linearY) &&
           IsValidMotion(limits.linearZ) && IsNonNegativeBounded(limits.linearLimit) &&
           IsValidSoftLimit(limits.linearSoft) && IsValidMotion(limits.swing1) &&
           IsValidMotion(limits.swing2) && IsValidMotion(limits.twist) &&
           IsValidAngle(limits.swing1LimitDegrees) && IsValidAngle(limits.swing2LimitDegrees) &&
           IsValidAngle(limits.twistLimitDegrees) && IsValidSoftLimit(limits.swingSoft) &&
           IsValidSoftLimit(limits.twistSoft);
}

bool IsValidConstraintDrives(const ConstraintDrives& drives) noexcept {
    const bool mode = drives.angularMode == AngularDriveMode::Slerp ||
                      drives.angularMode == AngularDriveMode::TwistAndSwing;
    return mode && IsBoundedVector(drives.positionTarget) &&
           IsBoundedVector(drives.velocityTarget) && IsValidDrive(drives.linearX) &&
           IsValidDrive(drives.linearY) && IsValidDrive(drives.linearZ) &&
           IsValidDrive(drives.twist) && IsValidDrive(drives.swing) && IsValidDrive(drives.slerp) &&
           IsBoundedValue(drives.orientationTarget.pitch) &&
           IsBoundedValue(drives.orientationTarget.yaw) &&
           IsBoundedValue(drives.orientationTarget.roll) &&
           IsBoundedVector(drives.angularVelocityTarget);
}

bool IsValidConstraintBreakSettings(const ConstraintBreakSettings& breaking) noexcept {
    return IsNonNegativeBounded(breaking.linearThreshold) &&
           IsNonNegativeBounded(breaking.angularThreshold);
}

bool IsValidConstraintFrame(const Transform& frame) noexcept {
    return frame.translation.IsFinite() && frame.rotation.IsFinite() &&
           frame.rotation.IsNormalized(ConstraintFrameRotationTolerance) &&
           frame.scale.IsFinite() &&
           frame.scale.Equals(Vec3d::One(), ConstraintFrameScaleTolerance) &&
           math::Abs(frame.translation.x) <= ConstraintMaxValue &&
           math::Abs(frame.translation.y) <= ConstraintMaxValue &&
           math::Abs(frame.translation.z) <= ConstraintMaxValue;
}

} // namespace rocks
