#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialParameterGroupMove.h"

#include "MaterialParameterListing.h"

#include <Core/Move.h>
#include <Core/Optional.h>

namespace rocks::editor {

namespace {

Optional<usize> FindShownGroup(Span<const StringView> groups, StringView name) noexcept {
    for (usize index = 0; index < groups.Size(); ++index) {
        if (SameMaterialParameterGroup(groups[index], name)) {
            return index;
        }
    }

    return {};
}

Optional<usize> FindListedGroup(Span<const String> groups, StringView name) noexcept {
    for (usize index = 0; index < groups.Size(); ++index) {
        if (SameMaterialParameterGroup(groups[index].View(), name)) {
            return index;
        }
    }

    return {};
}

// name이 group이나 그 안의 묶음("group|이름")인가다.
bool IsInGroup(StringView name, StringView group) noexcept {
    const usize length = group.ByteCount();
    return SameMaterialParameterGroup(name, group) ||
           (name.ByteCount() > length && name.StartsWith(group) &&
            name.SliceBytes(length, 1) == "|");
}

// shown의 묶음이 모두 적힌 order가 shown의 차례 그대로인가다.
bool KeepsShownOrder(Span<const StringView> shown, Span<const String> order) noexcept {
    usize last = 0;
    for (const StringView name : shown) {
        const Optional<usize> at = FindListedGroup(order, name);
        if (!at || *at < last) {
            return false;
        }

        last = *at;
    }

    return true;
}

Result<void> InsertGroup(Array<String>& groups, StringView name, usize index) noexcept {
    String copy(groups.GetAllocator());
    if (auto assigned = copy.TryAssign(name); !assigned) {
        return assigned;
    }

    return groups.TryInsert(Move(copy), index);
}

} // namespace

Result<bool> MoveMaterialParameterGroup(Span<const StringView> shown, StringView moved,
                                        StringView target, bool isAbove,
                                        Array<String>& order) noexcept {
    if (!FindShownGroup(shown, moved) || !FindShownGroup(shown, target) ||
        IsInGroup(target, moved)) {
        return Result<bool>::Success(false);
    }

    Array<String> next(order.GetAllocator());
    for (const String& name : order) {
        // 손으로 적은 목록에는 같은 이름이 둘 있을 수 있다. 순위는 앞의 것이다.
        if (FindListedGroup(next.View(), name.View())) {
            continue;
        }

        if (auto kept = InsertGroup(next, name.View(), next.Size()); !kept) {
            return Result<bool>::Failure(kept.Error());
        }
    }

    // 적히지 않은 묶음은 바로 앞에 보이는 묶음 다음에 적는다.
    usize place = 0;
    for (const StringView name : shown) {
        if (const Optional<usize> listed = FindListedGroup(next.View(), name)) {
            place = *listed + 1;
            continue;
        }

        if (auto added = InsertGroup(next, name, place); !added) {
            return Result<bool>::Failure(added.Error());
        }

        ++place;
    }

    // 보이는 묶음은 이제 모두 적혀 있다.
    Array<String> taken(order.GetAllocator());
    for (usize index = 0; index < next.Size();) {
        if (!IsInGroup(next[index].View(), moved)) {
            ++index;
            continue;
        }

        if (auto kept = taken.TryPushBack(Move(next[index])); !kept) {
            return Result<bool>::Failure(kept.Error());
        }

        if (auto removed = next.TryRemoveAt(index); !removed) {
            return Result<bool>::Failure(removed.Error());
        }
    }

    usize at = *FindListedGroup(next.View(), target) + (isAbove ? 0 : 1);
    for (String& name : taken) {
        if (auto inserted = next.TryInsert(Move(name), at++); !inserted) {
            return Result<bool>::Failure(inserted.Error());
        }
    }

    if (KeepsShownOrder(shown, next.View())) {
        return Result<bool>::Success(false);
    }

    order = Move(next);
    return Result<bool>::Success(true);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
