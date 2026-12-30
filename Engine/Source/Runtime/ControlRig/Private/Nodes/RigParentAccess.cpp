#include "RigParentAccess.h"

#include "RigElementBuild.h"

namespace rocks::rig_nodes {

uint32 FindParentedElement(RigNodeContext& context, const RigValueView& child) noexcept {
    const uint32 found = context.FindElement(child);
    if (found == RigHierarchy::NoElement || context.Hierarchy().AllowsParentChange(found)) {
        return found;
    }

    context.Fail(RigNodeError::WrongElementKind, context.Hierarchy().Key(found));
    return RigHierarchy::NoElement;
}

uint32 RequireParent(RigNodeContext& context, uint32 parent) noexcept {
    if (parent == RigHierarchy::NoElement || context.Hierarchy().AllowsChildren(parent)) {
        return parent;
    }

    context.Fail(RigNodeError::WrongElementKind, context.Hierarchy().Key(parent));
    return RigHierarchy::NoElement;
}

void ReportParentChange(RigNodeContext& context, uint32 child,
                        const Result<void>& changed) noexcept {
    if (!changed) {
        ReportBuild(context, context.Hierarchy().Key(child), changed.Error());
    }
}

} // namespace rocks::rig_nodes
