#include "PlantRecordKeeping.h"

#include <Core/Move.h>

namespace rocks::plant {

namespace {

template <class T>
bool IsSameReference(const SoftObjectRef<T>& left, const SoftObjectRef<T>& right) noexcept {
    return left.asset == right.asset && left.objectPath.View() == right.objectPath.View();
}

} // namespace

const PlantExportRecord* FindPlantRecord(Span<const PlantExportRecord> records,
                                         const Guid& node) noexcept {
    for (const PlantExportRecord& record : records) {
        if (record.node == node) {
            return &record;
        }
    }

    return nullptr;
}

Result<void> CopyPlantRecord(const PlantExportRecord& from, PlantExportRecord& to) noexcept {
    PlantExportRecord copy(to.slots.GetAllocator());
    copy.node = from.node;
    copy.collision = from.collision;
    copy.fingerprint = from.fingerprint;
    auto step = copy.mesh.TryAssign(from.mesh);
    if (step) {
        step = copy.skeleton.TryAssign(from.skeleton);
    }

    if (step) {
        step = copy.physics.TryAssign(from.physics);
    }

    for (const PlantExportedSlot& slot : from.slots) {
        PlantExportedSlot made(copy.slots.GetAllocator());
        if (step) {
            step = made.name.TryAssign(slot.name.View());
        }

        if (step) {
            step = made.material.TryAssign(slot.material);
        }

        if (step) {
            step = copy.slots.TryPushBack(Move(made));
        }
    }

    if (step) {
        to = Move(copy);
    }

    return step;
}

bool AreSamePlantRecords(const PlantExportRecord& left, const PlantExportRecord& right) noexcept {
    if (left.node != right.node || !IsSameReference(left.mesh, right.mesh) ||
        !IsSameReference(left.skeleton, right.skeleton) ||
        !IsSameReference(left.physics, right.physics) || left.collision != right.collision ||
        left.fingerprint != right.fingerprint || left.slots.Size() != right.slots.Size()) {
        return false;
    }

    for (usize index = 0; index < left.slots.Size(); ++index) {
        if (left.slots[index].name.View() != right.slots[index].name.View() ||
            !IsSameReference(left.slots[index].material, right.slots[index].material)) {
            return false;
        }
    }

    return true;
}

Result<bool> UpdatePlantRecords(Array<PlantExportRecord>& records, Span<const Guid> nodes,
                                Span<const PlantExportRecord> updates) noexcept {
    bool hasChanged = false;
    for (usize index = records.Size(); index > 0; --index) {
        bool isKept = false;
        for (const Guid& node : nodes) {
            isKept = isKept || node == records[index - 1].node;
        }

        if (isKept) {
            continue;
        }

        hasChanged = true;
        if (auto removed = records.TryRemoveAt(index - 1); !removed) {
            return Result<bool>::Failure(removed.Error());
        }
    }

    for (const PlantExportRecord& update : updates) {
        PlantExportRecord copy(records.GetAllocator());
        if (auto copied = CopyPlantRecord(update, copy); !copied) {
            return Result<bool>::Failure(copied.Error());
        }

        PlantExportRecord* known = nullptr;
        for (PlantExportRecord& record : records) {
            known = record.node == update.node ? &record : known;
        }

        if (known == nullptr) {
            if (auto added = records.TryPushBack(Move(copy)); !added) {
                return Result<bool>::Failure(added.Error());
            }

            hasChanged = true;
        } else if (!AreSamePlantRecords(*known, copy)) {
            *known = Move(copy);
            hasChanged = true;
        }
    }

    return Result<bool>::Success(hasChanged);
}

} // namespace rocks::plant
