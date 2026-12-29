#include "InputBindingGroups.h"

#include <Core/Move.h>

namespace rocks::editor {

InputBindingGroups::InputBindingGroups(Allocator& allocator) noexcept
    : groups_(allocator), order_(allocator) {
}

Result<void> InputBindingGroups::TryBuild(Span<const input::InputBinding> bindings) noexcept {
    Array<Group> groups(groups_.GetAllocator());
    for (const input::InputBinding& binding : bindings) {
        const usize found = FindIn(groups.View(), binding.action);
        if (found < groups.Size()) {
            ++groups[found].count;
            continue;
        }

        if (auto pushed = groups.TryPushBack(Group{binding.action, 0, 1}); !pushed) {
            return pushed;
        }
    }

    Array<uint32> order(order_.GetAllocator());
    if (auto sized = order.TryResize(bindings.Size()); !sized) {
        return sized;
    }

    uint32 first = 0;
    for (Group& group : groups) {
        group.first = first;
        first += group.count;
        // 아래에서 채우며 다시 센다.
        group.count = 0;
    }

    for (usize index = 0; index < bindings.Size(); ++index) {
        Group& group = groups[FindIn(groups.View(), bindings[index].action)];
        order[group.first + group.count] = static_cast<uint32>(index);
        ++group.count;
    }

    groups_ = Move(groups);
    order_ = Move(order);
    return Result<void>::Success();
}

Span<const uint32> InputBindingGroups::Bindings(usize group) const noexcept {
    const Group& found = groups_[group];
    return order_.View().Slice(found.first, found.count);
}

usize InputBindingGroups::Find(const Guid& action) const noexcept {
    return FindIn(groups_.View(), action);
}

usize InputBindingGroups::FindIn(Span<const Group> groups, const Guid& action) noexcept {
    for (usize index = 0; index < groups.Size(); ++index) {
        if (groups[index].action == action) {
            return index;
        }
    }

    return groups.Size();
}

} // namespace rocks::editor
