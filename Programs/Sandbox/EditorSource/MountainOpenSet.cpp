#include "MountainOpenSet.h"

namespace sandbox::mountain {

using namespace rocks;

MountainOpenSet::MountainOpenSet(Allocator& allocator) noexcept : entries_(allocator) {
}

Result<void> MountainOpenSet::Push(float height, int32 vertex) noexcept {
    const Entry entry{height, vertex};
    if (auto pushed = entries_.TryPushBack(entry); !pushed) {
        return pushed;
    }

    usize slot = entries_.Size() - 1;
    while (slot != 0) {
        const usize parent = (slot - 1) / 2;
        if (!Before(entry, entries_[parent])) {
            break;
        }

        entries_[slot] = entries_[parent];
        slot = parent;
    }

    entries_[slot] = entry;
    return Result<void>::Success();
}

int32 MountainOpenSet::Pop() noexcept {
    const int32 lowest = entries_[0].vertex;
    const usize count = entries_.Size() - 1;
    const Entry last = entries_[count];
    // 줄이기는 실패하지 않는다.
    (void)entries_.TryResize(count);
    if (count == 0) {
        return lowest;
    }

    usize slot = 0;
    for (usize child = 1; child < count; child = slot * 2 + 1) {
        if (child + 1 < count && Before(entries_[child + 1], entries_[child])) {
            ++child;
        }

        if (!Before(entries_[child], last)) {
            break;
        }

        entries_[slot] = entries_[child];
        slot = child;
    }

    entries_[slot] = last;
    return lowest;
}

} // namespace sandbox::mountain
