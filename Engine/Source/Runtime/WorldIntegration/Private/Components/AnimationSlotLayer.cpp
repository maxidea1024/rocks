#include <Animation/BranchFilter.generated.h>
#include <Core/Move.h>
#include <WorldIntegration/Components/AnimationSlotLayer.generated.h>
#include <WorldIntegration/Components/AnimationSlotLayer.h>

namespace rocks {

Result<void> AnimationSlotLayer::TryCopyFrom(const AnimationSlotLayer& other) noexcept {
    Array<BranchFilter> copy(branches.GetAllocator());
    if (auto copied = copy.TryAppend(other.branches.View()); !copied) {
        return copied;
    }

    slot = other.slot;
    branches = Move(copy);
    return Result<void>::Success();
}

} // namespace rocks
