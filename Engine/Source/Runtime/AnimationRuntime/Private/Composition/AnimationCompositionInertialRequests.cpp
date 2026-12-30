#include <AnimationRuntime/Composition/AnimationCompositionInertialRequests.h>
#include <Core/Assert.h>

namespace rocks::animation_composition_detail {

Result<void> AnimationCompositionInertialRequests::Reserve(usize count) noexcept {
    return requests_.TryEnsureCapacity(requests_.Size() + count);
}

void AnimationCompositionInertialRequests::Set(
    const AnimationCompositionInertialRequest& request) noexcept {
    for (AnimationCompositionInertialRequest& existing : requests_) {
        if (existing.slotGroup == request.slotGroup) {
            existing = request;
            return;
        }
    }

    const auto added = requests_.TryPushBack(request);
    ROCKS_ASSERT(added.IsOk());
}

} // namespace rocks::animation_composition_detail
