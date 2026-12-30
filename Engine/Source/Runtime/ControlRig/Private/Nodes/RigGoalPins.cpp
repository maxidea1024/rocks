#include "RigGoalPins.h"

#include "RigElementAccess.h"

#include <Core/Move.h>

namespace rocks::rig_nodes {

Result<void> AddGoalPins(RigNodePinList& pins, const RigNodePin& value, const RigNodePin& space,
                         bool isInSpace) noexcept {
    auto added = pins.Add(value);
    return added && isInSpace ? pins.Add(space) : Move(added);
}

bool ReadGoalPins(RigNodeContext& context, Span<const RigValueView> inputs, uint32& next,
                  RigTargetKind kind, bool isInSpace, RigAimGoal& out) noexcept {
    if (!ReadAimGoal(context, inputs[next++], kind, out)) {
        return false;
    }

    if (!isInSpace) {
        return true;
    }

    const uint32 space = FindPlacedElement(context, inputs[next++]);
    if (space == RigHierarchy::NoElement) {
        return false;
    }

    out = out.PlacedIn(context.Hierarchy().Transform(space, RigSpace::Global));
    return true;
}

} // namespace rocks::rig_nodes
