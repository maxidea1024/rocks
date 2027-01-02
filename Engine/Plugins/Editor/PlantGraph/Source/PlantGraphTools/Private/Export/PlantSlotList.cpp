#include "PlantSlotList.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::plant {

Result<uint32> PlantSlotList::Add(const SoftObjectRef<MaterialBase>& material,
                                  StringView name) noexcept {
    if (!material.IsNull()) {
        for (usize index = 0; index < slots_.Size(); ++index) {
            if (slots_[index].material == material) {
                return Result<uint32>::Success(static_cast<uint32>(index));
            }
        }
    }

    if (slots_.Size() >= PlantExportDraft::MaxSlots) {
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    Allocator& allocator = slots_.GetAllocator();
    PlantExportSlot slot(allocator);
    auto done = slot.material.TryAssign(material);
    if (done) {
        done = slot.name.TryAssign(name);
    }

    for (uint32 number = 2; done && IsTaken(slot.name.View()); ++number) {
        StringBuilder numbered(allocator);
        done = numbered.TryAppendFormat("{}{}", name, number);
        if (done) {
            done = slot.name.TryAssign(numbered.View());
        }
    }

    if (done) {
        done = slots_.TryPushBack(Move(slot));
    }

    return done ? Result<uint32>::Success(static_cast<uint32>(slots_.Size() - 1))
                : Result<uint32>::Failure(done.Error());
}

bool PlantSlotList::IsTaken(StringView name) const noexcept {
    for (const PlantExportSlot& slot : slots_) {
        if (EqualsIgnoringAsciiCase(slot.name.View(), name)) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::plant
