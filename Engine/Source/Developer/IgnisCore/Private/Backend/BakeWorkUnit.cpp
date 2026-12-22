#include <IgnisCore/Backend/BakeWorkUnit.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>

namespace rocks::ignis {

Result<Array<BakeWorkUnit>> ListBakeWorkUnits(const BakeScene& scene,
                                              Allocator& allocator) noexcept {
    uint64 total = 0;
    for (const BakeAllocation& allocation : scene.allocations) {
        const uint64 tiles = (uint64{allocation.resolution} + BakeTileSize - 1) / BakeTileSize;
        total += tiles * tiles;
    }

    if (total > NumericLimits<uint32>::Max()) {
        return Result<Array<BakeWorkUnit>>::Failure(ErrorCode::CapacityExceeded);
    }

    Array<BakeWorkUnit> units(allocator);
    if (!units.TryReserve(static_cast<usize>(total))) {
        return Result<Array<BakeWorkUnit>>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < scene.allocations.Size(); ++index) {
        const uint32 resolution = scene.allocations[index].resolution;
        for (uint32 y = 0; y < resolution; y += BakeTileSize) {
            for (uint32 x = 0; x < resolution; x += BakeTileSize) {
                BakeWorkUnit unit;
                unit.index = static_cast<uint32>(units.Size());
                unit.allocation = static_cast<uint32>(index);
                unit.rect = BakeTexelRect{x, y, math::Min(BakeTileSize, resolution - x),
                                          math::Min(BakeTileSize, resolution - y)};
                if (!units.TryPushBack(unit)) {
                    return Result<Array<BakeWorkUnit>>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }
    }

    return Result<Array<BakeWorkUnit>>::Success(static_cast<Array<BakeWorkUnit>&&>(units));
}

} // namespace rocks::ignis
