#include "WorldConditionStateMemory.h"

#include <Core/Move.h>

namespace rocks {

WorldConditionStateMemory::WorldConditionStateMemory(
    Allocator& allocator, SharedPtr<const WorldConditionTemplate> query) noexcept
    : items(allocator), allocator_(allocator), query_(Move(query)) {
}

WorldConditionStateMemory::~WorldConditionStateMemory() noexcept {
    if (constructed_) {
        const auto conditions = query_->Items();
        for (usize index = conditions.Size(); index-- > 0;) {
            if (void* const state = StateOf(index); state != nullptr) {
                conditions[index].condition->DestroyState(state);
            }
        }
    }

    if (states_ != nullptr) {
        (void)allocator_.Deallocate(states_);
    }
}

Result<SharedPtr<WorldConditionStateMemory>>
WorldConditionStateMemory::Make(SharedPtr<const WorldConditionTemplate> query,
                                Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<WorldConditionStateMemory>>;
    auto made = SharedPtr<WorldConditionStateMemory>::TryMake(allocator, allocator, Move(query));
    if (!made) {
        return made;
    }

    WorldConditionStateMemory& memory = *made.Value();
    const auto conditions = memory.query_->Items();
    if (auto sized = memory.items.TryResize(conditions.Size()); !sized) {
        return Made::Failure(sized.Error());
    }

    if (memory.query_->StateBlockSize() != 0) {
        auto block = allocator.Allocate(memory.query_->StateBlockSize(),
                                        memory.query_->StateBlockAlignment());
        if (!block) {
            return Made::Failure(block.Error());
        }

        memory.states_ = static_cast<uint8*>(block.Value());
    }

    // 생성은 실패하지 않으므로 소멸자는 전부 없애거나 하나도 없애지 않는다.
    for (usize index = 0; index < conditions.Size(); ++index) {
        if (void* const state = memory.StateOf(index); state != nullptr) {
            conditions[index].condition->ConstructState(state);
        }
    }

    memory.constructed_ = true;
    return made;
}

void* WorldConditionStateMemory::StateOf(usize index) noexcept {
    const WorldConditionTemplate::Item& item = query_->Items()[index];
    return item.condition->StateSize() != 0 ? states_ + item.stateOffset : nullptr;
}

void WorldConditionStateMemory::Invalidate(usize index) noexcept {
    items[index].cached.Reset();
    ++items[index].generation;
    cachedResult.Reset();
    ++generation;
}

void WorldConditionStateMemory::ClearCache() noexcept {
    for (Item& item : items) {
        item.cached.Reset();
    }

    cachedResult.Reset();
}

} // namespace rocks
