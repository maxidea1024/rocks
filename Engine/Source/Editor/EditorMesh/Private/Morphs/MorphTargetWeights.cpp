#include "MorphTargetWeights.h"

namespace rocks::editor {

usize MorphTargetWeights::IndexOf(Name target) const noexcept {
    usize index = 0;
    while (index < values_.Size() && values_[index].target != target) {
        ++index;
    }

    return index;
}

Optional<float> MorphTargetWeights::Find(Name target) const noexcept {
    const usize index = IndexOf(target);
    return index < values_.Size() ? Optional<float>(values_[index].weight) : Optional<float>();
}

Result<bool> MorphTargetWeights::Set(Span<const Name> targets, float weight) noexcept {
    if (auto reserved = values_.TryReserve(values_.Size() + targets.Size()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    bool changed = false;
    for (const Name target : targets) {
        const usize index = IndexOf(target);
        if (index == values_.Size()) {
            (void)values_.TryPushBack({.target = target, .weight = weight});
            changed = true;
        } else if (values_[index].weight != weight) {
            values_[index].weight = weight;
            changed = true;
        }
    }

    return Result<bool>::Success(changed);
}

bool MorphTargetWeights::Remove(Span<const Name> targets) noexcept {
    bool changed = false;
    for (const Name target : targets) {
        const usize index = IndexOf(target);
        if (index < values_.Size()) {
            (void)values_.TryRemoveAt(index);
            changed = true;
        }
    }

    return changed;
}

} // namespace rocks::editor
