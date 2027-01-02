#include "PlantRecordKeeping.h"

#include <Core/Move.h>

namespace rocks::plant {

namespace {

template <class T>
bool IsSameReference(const SoftObjectRef<T>& left, const SoftObjectRef<T>& right) noexcept {
    return left.asset == right.asset && left.objectPath.View() == right.objectPath.View();
}

} // namespace

Result<void> CopyPlantRecord(const PlantExportRecord& from, PlantExportRecord& to) noexcept {
    PlantExportRecord copy(to.slots.GetAllocator());
    copy.graph = from.graph;
    copy.meshFile = from.meshFile;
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
    if (left.graph != right.graph || left.node != right.node || left.meshFile != right.meshFile ||
        !IsSameReference(left.mesh, right.mesh) ||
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

Result<void> CopyPlantRecord(const PlantBarkRecord& from, PlantBarkRecord& to) noexcept {
    PlantBarkRecord copy(to.textures.GetAllocator());
    copy.graph = from.graph;
    copy.node = from.node;
    copy.fingerprint = from.fingerprint;
    auto step = copy.material.TryAssign(from.material);
    for (const PlantBakedTexture& texture : from.textures) {
        PlantBakedTexture made(copy.textures.GetAllocator());
        if (step) {
            step = made.name.TryAssign(texture.name.View());
        }

        if (step) {
            step = made.texture.TryAssign(texture.texture);
        }

        if (step) {
            step = copy.textures.TryPushBack(Move(made));
        }
    }

    if (step) {
        to = Move(copy);
    }

    return step;
}

bool AreSamePlantRecords(const PlantBarkRecord& left, const PlantBarkRecord& right) noexcept {
    if (left.graph != right.graph || left.node != right.node ||
        !IsSameReference(left.material, right.material) || left.fingerprint != right.fingerprint ||
        left.textures.Size() != right.textures.Size()) {
        return false;
    }

    for (usize index = 0; index < left.textures.Size(); ++index) {
        if (left.textures[index].name.View() != right.textures[index].name.View() ||
            !IsSameReference(left.textures[index].texture, right.textures[index].texture)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::plant
