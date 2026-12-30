#include <Core/Assert.h>
#include <WorldIntegration/Components/AnimationGraphBindingTable.h>

namespace rocks {

SharedPtr<const AnimationGraphBinding>
AnimationGraphBindingTable::Find(uint64 meshGeneration) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.meshGeneration == meshGeneration) {
            return entry.binding.Lock();
        }
    }

    return {};
}

Result<void>
AnimationGraphBindingTable::Add(uint64 meshGeneration,
                                const SharedPtr<const AnimationGraphBinding>& binding) noexcept {
    ROCKS_ASSERT(binding && !Find(meshGeneration));
    for (usize index = entries_.Size(); index-- > 0;) {
        if (entries_[index].binding.IsExpired()) {
            (void)entries_.TryRemoveAtSwap(index);
        }
    }

    return entries_.TryPushBack({meshGeneration, WeakPtr<const AnimationGraphBinding>(binding)});
}

} // namespace rocks
