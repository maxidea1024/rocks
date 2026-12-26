// component weightmap 묶음(Docs/Design/Terrain 14.7.2절).
#include <Terrain/Render/TerrainWeightmaps.h>

#include <Core/Error.h>
#include <Core/Move.h>

namespace rocks {

namespace {

constexpr int32 WeightmapChannelCount = 4;

} // namespace

Result<SharedPtr<const TerrainWeightmaps>>
TerrainWeightmaps::Create(Span<const TerrainWeightmapAllocation> allocations,
                          Array<SharedPtr<TerrainRenderTexture>>&& textures) noexcept {
    using CreateResult = Result<SharedPtr<const TerrainWeightmaps>>;
    for (const SharedPtr<TerrainRenderTexture>& texture : textures) {
        if (!texture) {
            return CreateResult::Failure(ErrorCode::InvalidArgument);
        }
    }

    Array<TerrainWeightmapAllocation> copies(TerrainAllocator());
    if (auto reserved = copies.TryReserve(allocations.Size()); !reserved) {
        return CreateResult::Failure(reserved.Error());
    }

    for (const TerrainWeightmapAllocation& allocation : allocations) {
        if (allocation.textureIndex < 0 ||
            static_cast<usize>(allocation.textureIndex) >= textures.Size() ||
            allocation.channel < 0 || allocation.channel >= WeightmapChannelCount) {
            return CreateResult::Failure(ErrorCode::InvalidArgument);
        }

        TerrainWeightmapAllocation copy(TerrainAllocator());
        copy.layerName = allocation.layerName;
        copy.textureIndex = allocation.textureIndex;
        copy.channel = allocation.channel;
        if (auto assigned = copy.layerInfo.TryAssign(allocation.layerInfo); !assigned) {
            return CreateResult::Failure(assigned.Error());
        }

        (void)copies.TryPushBack(Move(copy));
    }

    auto made =
        SharedPtr<TerrainWeightmaps>::TryMake(TerrainAllocator(), Move(copies), Move(textures));
    if (!made) {
        return CreateResult::Failure(made.Error());
    }

    return CreateResult::Success(SharedPtr<const TerrainWeightmaps>(Move(made.Value())));
}

bool TerrainWeightmaps::HasAllocations(
    Span<const TerrainWeightmapAllocation> other) const noexcept {
    if (allocations.Size() != other.Size()) {
        return false;
    }

    for (usize index = 0; index < other.Size(); ++index) {
        const TerrainWeightmapAllocation& left = allocations[index];
        const TerrainWeightmapAllocation& right = other[index];
        if (left.layerInfo.asset != right.layerInfo.asset || left.layerName != right.layerName ||
            left.textureIndex != right.textureIndex || left.channel != right.channel) {
            return false;
        }
    }

    return true;
}

} // namespace rocks
