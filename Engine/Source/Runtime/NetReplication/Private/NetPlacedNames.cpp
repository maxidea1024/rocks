#include "NetPlacedNames.h"

#include <NetBase/NetMemory.h>

namespace rocks::net {

NetPlacedNames::NetPlacedNames() noexcept
    : entries_(NetAllocator()), numbers_(NetAllocator()), changes_(NetAllocator()) {
}

Result<uint32> NetPlacedNames::FindOrAdd(const NetPlacedName& name) noexcept {
    if (const uint32 known = Find(name); known != 0) {
        return Result<uint32>::Success(known);
    }

    if (IsFull()) {
        return Result<uint32>::Success(0);
    }

    if (auto room = entries_.TryEnsureCapacity(entries_.Size() + 1); !room) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    const uint32 number = Count() + 1;
    if (!numbers_.Insert(name, number)) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    (void)entries_.TryPushBack(Entry{.name = name});
    return Result<uint32>::Success(number);
}

uint32 NetPlacedNames::Find(const NetPlacedName& name) const noexcept {
    const uint32* known = numbers_.Find(name);
    return known != nullptr ? *known : 0;
}

Result<void> NetPlacedNames::See(uint32 number, ObjectHandle object, bool layoutDiffers) noexcept {
    Entry& entry = At(number);
    if (entry.seen && (entry.object != object || entry.layoutDiffers != layoutDiffers)) {
        if (auto noted = changes_.TryPushBack(Change{.number = number, .previous = entry.object});
            !noted) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    entry.object = object;
    entry.layoutDiffers = layoutDiffers;
    entry.seen = true;
    return Result<void>::Success();
}

void NetPlacedNames::Clear() noexcept {
    entries_.Clear();
    numbers_.Clear();
    changes_.Clear();
}

} // namespace rocks::net
