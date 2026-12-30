#include "ControlRigMoveCheck.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>

namespace rocks::detail {

namespace control_rig_move_check {

// amount가 수가 아니면 참이다.
bool IsOver(double amount, double threshold) noexcept {
    return !(threshold < 0.0) && !(amount <= threshold);
}

} // namespace control_rig_move_check

bool HasMoved(const Transform3d& from, const Transform3d& to,
              const ControlRigMoveThresholds& thresholds) noexcept {
    using control_rig_move_check::IsOver;
    const double angle = math::RadiansToDegrees(AngularDistance(from.rotation, to.rotation));
    const Vec3d scale = to.scale - from.scale;
    return IsOver((to.translation - from.translation).Length(), thresholds.distance) ||
           IsOver(angle, thresholds.degrees) || IsOver(math::Abs(scale.x), thresholds.scale) ||
           IsOver(math::Abs(scale.y), thresholds.scale) ||
           IsOver(math::Abs(scale.z), thresholds.scale);
}

} // namespace rocks::detail
