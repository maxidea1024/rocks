#include <Plume/PlumeMeshWarnedSet.h>

namespace rocks {

PlumeMeshWarnedSet::PlumeMeshWarnedSet(Allocator& allocator) noexcept
    : meshes_(allocator), nonMaterials_(allocator) {
}

Result<bool> PlumeMeshWarnedSet::FirstMesh(ObjectHandle mesh) noexcept {
    return Insert(meshes_, mesh);
}

Result<bool> PlumeMeshWarnedSet::FirstNonMaterial(ObjectHandle object) noexcept {
    return Insert(nonMaterials_, object);
}

Result<bool> PlumeMeshWarnedSet::Insert(Array<ObjectHandle>& list, ObjectHandle handle) noexcept {
    for (const ObjectHandle seen : list) {
        if (seen == handle) {
            return Result<bool>::Success(false);
        }
    }

    if (auto pushed = list.TryPushBack(handle); !pushed) {
        return Result<bool>::Failure(pushed.Error());
    }

    return Result<bool>::Success(true);
}

} // namespace rocks
