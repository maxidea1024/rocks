#include <BehaviorTreeDebug/BehaviorTreeTimeline.h>

namespace rocks {

BehaviorTreeTimeline::BehaviorTreeTimeline(ObjectHandle component, Allocator& allocator) noexcept
    : component_(component), ownerName_(allocator), steps_(allocator) {
}

Optional<usize> BehaviorTreeTimeline::Find(uint64 number) const noexcept {
    for (usize index = steps_.Size(); index > 0; --index) {
        if (steps_[index - 1]->number == number) {
            return index - 1;
        }
    }

    return {};
}

Optional<usize> BehaviorTreeTimeline::FindAt(double seconds) const noexcept {
    for (usize index = steps_.Size(); index > 0; --index) {
        if (steps_[index - 1]->worldTime <= seconds) {
            return index - 1;
        }
    }

    return {};
}

void BehaviorTreeTimeline::Trim(usize limit) noexcept {
    if (steps_.Size() > limit) {
        (void)steps_.TryRemoveAt(0, steps_.Size() - limit);
    }
}

} // namespace rocks
