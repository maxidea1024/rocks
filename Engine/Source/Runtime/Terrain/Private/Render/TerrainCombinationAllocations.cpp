#include "TerrainCombinationAllocations.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Terrain/Render/TerrainMaterialCombinationText.h>
#include <Terrain/TerrainEngineAssetIds.h>

namespace rocks {

Result<void> EncodeCombinationAllocations(Span<const TerrainWeightmapAllocation> allocations,
                                          NamePool& names, TerrainCombinationKind kind,
                                          String& out) noexcept {
    // layers는 leases가 붙든 글을 가리킨다.
    Array<NameLease> leases(out.GetAllocator());
    if (auto reserved = leases.TryReserve(allocations.Size()); !reserved) {
        return reserved;
    }

    Array<TerrainCombinationLayer> layers(out.GetAllocator());
    if (auto reserved = layers.TryReserve(allocations.Size()); !reserved) {
        return reserved;
    }

    for (const TerrainWeightmapAllocation& allocation : allocations) {
        const bool isCutHole = kind == TerrainCombinationKind::Polyte &&
                               allocation.layerInfo.asset == EngineTerrainHoleLayerId;
        if (allocation.layerName.IsNone() || isCutHole) {
            continue;
        }

        if (allocation.textureIndex < 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto name = names.Acquire(allocation.layerName);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        (void)layers.TryPushBack(TerrainCombinationLayer{
            name.Value().View(), static_cast<uint32>(allocation.textureIndex)});
        (void)leases.TryPushBack(Move(name.Value()));
    }

    return EncodeTerrainMaterialCombination(out.GetAllocator(), layers.View(), kind, out);
}

} // namespace rocks
