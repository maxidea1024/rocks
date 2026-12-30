#include "RigFixedSteps.h"

#include <Core/Math/MathUtility.h>

namespace rocks::rig_nodes {

double RigStepPlan::InputRatio(uint32 step) const noexcept {
    return math::Clamp(firstInput + inputSpacing * static_cast<double>(step), 0.0, 1.0);
}

RigStepPlan PlanSteps(double deltaSeconds, double& remaining) noexcept {
    RigStepPlan plan;
    const double total = remaining + deltaSeconds;
    const double steps = platform::PlatformMath::Floor(total / RigStepSeconds);
    if (steps > static_cast<double>(RigStepPlan::MaxSteps)) {
        plan.count = RigStepPlan::MaxSteps;
        plan.firstInput = 1.0 / static_cast<double>(RigStepPlan::MaxSteps);
        plan.inputSpacing = plan.firstInput;
        remaining = math::Fmod(total, RigStepSeconds);
    } else {
        plan.count = static_cast<uint32>(steps);
        if (plan.count != 0 && deltaSeconds > 0.0) {
            plan.firstInput = (RigStepSeconds - remaining) / deltaSeconds;
            plan.inputSpacing = RigStepSeconds / deltaSeconds;
        }

        remaining = math::Max(total - steps * RigStepSeconds, 0.0);
    }

    plan.shownRatio = math::Min(remaining / RigStepSeconds, 1.0);
    return plan;
}

} // namespace rocks::rig_nodes
