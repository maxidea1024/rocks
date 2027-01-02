#include "../Graph/PlantHashPart.h"

#include <Core/Move.h>
#include <PlantGraphTools/Meshes/PlantSourceMesh.h>

// 노드가 쓰는 메시의 삼각형이다(Docs/Design/Foliage 16.8절).
namespace rocks::plant {

Result<void> PlantSourceMesh::Fill(Array<Vec3>&& positions, Array<uint32>&& indices) noexcept {
    bool isValid = indices.Size() % 3 == 0;
    for (usize at = 0; isValid && at < indices.Size(); ++at) {
        isValid = indices[at] < positions.Size() && positions[indices[at]].IsFinite();
    }

    if (!isValid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ContentHasher hasher;
    HashPlantPart(hasher, Span<const uint8>(reinterpret_cast<const uint8*>(positions.Data()),
                                            positions.Size() * sizeof(Vec3)));
    HashPlantPart(hasher, Span<const uint8>(reinterpret_cast<const uint8*>(indices.Data()),
                                            indices.Size() * sizeof(uint32)));
    hash_ = hasher.Finish();
    triangleCount_ = indices.Size() / 3;
    positions_ = Move(positions);
    indices_ = Move(indices);
    return Result<void>::Success();
}

Result<const PlantMesh*> PlantSourceMesh::Open() const noexcept {
    using Out = Result<const PlantMesh*>;
    platform::LockGuard lock(lock_);
    if (!isBuilt_) {
        if (auto built = mesh_.Build(positions_.View(), indices_.View()); !built) {
            return Out::Failure(built.Error());
        }

        isBuilt_ = true;
        positions_ = Array<Vec3>(positions_.GetAllocator());
        indices_ = Array<uint32>(indices_.GetAllocator());
    }

    return Out::Success(&mesh_);
}

} // namespace rocks::plant
