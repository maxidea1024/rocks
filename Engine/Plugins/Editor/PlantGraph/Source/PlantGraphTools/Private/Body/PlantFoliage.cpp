// 나무에 놓은 잎(Docs/Design/Foliage 17.11절).
#include <Core/Move.h>
#include <PlantGraphTools/Body/PlantFoliage.h>

namespace rocks::plant {

Result<void> PlantFoliage::CopyFrom(const PlantFoliage& other) noexcept {
    meshes.Clear();
    leaves.Clear();
    for (const SoftObjectRef<StaticMesh>& mesh : other.meshes) {
        SoftObjectRef<StaticMesh> copy(meshes.GetAllocator());
        if (auto copied = copy.TryAssign(mesh); !copied) {
            return copied;
        }

        if (auto added = meshes.TryPushBack(Move(copy)); !added) {
            return added;
        }
    }

    return leaves.TryAppend(other.leaves.View());
}

usize PlantFoliage::ByteSize() const noexcept {
    return meshes.Capacity() * sizeof(SoftObjectRef<StaticMesh>) +
           leaves.Capacity() * sizeof(PlantLeaf);
}

} // namespace rocks::plant
