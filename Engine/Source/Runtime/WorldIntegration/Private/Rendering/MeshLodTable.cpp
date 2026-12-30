#include <WorldIntegration/Rendering/MeshLodTable.h>

namespace rocks {

MeshLodTable::MeshLodTable(Allocator& allocator) noexcept
    : entries_(allocator), primitives_(allocator), slots_(allocator) {
}

Result<void> MeshLodTable::Set(uint32 primitive, const MeshLodTableEntry& entry) noexcept {
    if (primitive < slots_.Size() && slots_[primitive] != NoEntry) {
        entries_[slots_[primitive]] = entry;
        return Result<void>::Success();
    }

    const usize known = slots_.Size();
    if (primitive >= known) {
        if (auto grown = slots_.TryResize(static_cast<usize>(primitive) + 1); !grown) {
            return grown;
        }

        for (usize index = known; index < slots_.Size(); ++index) {
            slots_[index] = NoEntry;
        }
    }

    if (auto pushed = entries_.TryPushBack(entry); !pushed) {
        return pushed;
    }

    if (auto pushed = primitives_.TryPushBack(primitive); !pushed) {
        (void)entries_.TryPopBack();
        return pushed;
    }

    slots_[primitive] = static_cast<uint32>(entries_.Size() - 1);
    return Result<void>::Success();
}

void MeshLodTable::Remove(uint32 primitive) noexcept {
    if (primitive >= slots_.Size() || slots_[primitive] == NoEntry) {
        return;
    }

    const uint32 slot = slots_[primitive];
    const usize last = entries_.Size() - 1;
    entries_[slot] = entries_[last];
    primitives_[slot] = primitives_[last];
    slots_[primitives_[slot]] = slot;
    slots_[primitive] = NoEntry;
    (void)entries_.TryPopBack();
    (void)primitives_.TryPopBack();
}

} // namespace rocks
