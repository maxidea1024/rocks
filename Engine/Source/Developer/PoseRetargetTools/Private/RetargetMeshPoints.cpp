#include <Core/Containers/HashMap.h>
#include <MeshSource/MeshSource.h>
#include <PoseRetargetTools/RetargetMeshPoints.h>

namespace rocks {

namespace {

// 정점을 끄는 본 가운데 가장 무거운 것이다. 같으면 앞의 것이다.
const BoneInfluence* HeaviestOf(Span<const BoneInfluence> influences) noexcept {
    const BoneInfluence* heaviest = nullptr;
    for (const BoneInfluence& one : influences) {
        if (one.weight > 0 && (heaviest == nullptr || one.weight > heaviest->weight)) {
            heaviest = &one;
        }
    }

    return heaviest;
}

// 본 번호는 16비트라 둘을 한 값에 담는다.
uint32 PairKey(uint32 dominant, uint32 bone) noexcept {
    constexpr uint32 BoneBits = 16;
    return (dominant << BoneBits) | bone;
}

} // namespace

Result<void> RetargetMeshPoints::Build(const MeshSource& mesh, uint32 boneCount) noexcept {
    parts_.Clear();
    const uint32 attribute =
        mesh.FindAttribute(MeshElement::Vertex, MeshAttributeName::SkinWeights);
    if (attribute == MeshNoAttribute) {
        return Result<void>::Success();
    }

    Allocator& allocator = parts_.GetAllocator();
    Array<Part> made(allocator);
    HashMap<uint32, uint32> places(allocator);
    const Span<const Vec3> positions = mesh.Positions();
    for (uint32 vertex = 0; vertex < positions.Size(); ++vertex) {
        const Span<const BoneInfluence> influences = mesh.Influences(attribute, vertex);
        const BoneInfluence* const heaviest = HeaviestOf(influences);
        if (heaviest == nullptr) {
            continue;
        }

        double total = 0.0;
        for (const BoneInfluence& one : influences) {
            total += one.weight;
        }

        for (const BoneInfluence& one : influences) {
            if (one.weight == 0) {
                continue;
            }

            if (one.boneIndex >= boneCount) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            auto place = places.FindOrAdd(PairKey(heaviest->boneIndex, one.boneIndex),
                                          static_cast<uint32>(made.Size()));
            if (!place) {
                return Result<void>::Failure(place.Error());
            }

            const uint32 index = *place.Value().value;
            if (index == made.Size()) {
                if (auto added = made.TryPushBack(Part{heaviest->boneIndex, one.boneIndex});
                    !added) {
                    return added;
                }
            }

            const double weight = one.weight / total;
            made[index].weightedPosition += Vec3d(positions[vertex]) * weight;
            made[index].weight += weight;
        }
    }

    parts_ = Move(made);
    return Result<void>::Success();
}

} // namespace rocks
