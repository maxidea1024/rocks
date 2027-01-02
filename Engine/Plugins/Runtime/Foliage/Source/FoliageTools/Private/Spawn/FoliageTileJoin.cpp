// 타일을 이어 붙인 숲(Docs/Design/Foliage 13.4절).
#include <FoliageTools/Spawn/FoliageTileJoin.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageTileJoiner.h"
#include "FoliageTileRange.h"

#include <Core/Error.h>

namespace rocks {

Result<Array<FoliageSpawnSpot>> JoinFoliageTiles(FoliageTileCache& tiles, const Box2<double>& area,
                                                 const CancelToken& cancel) noexcept {
    tiles.ForgetCrowdedType();
    FoliageTileJoiner joiner(tiles, cancel);
    return joiner.Join(area);
}

Result<void> AppendFoliageVariants(const FoliageSpawnPlan& plan, const Box2<double>& area,
                                   Array<uint32>& variants) noexcept {
    // 볼륨 밖의 식물이 안의 것을 이기는지 보려면 큰 식물 둘만큼 더 본다. 거기로 넘쳐 온 식물의
    // 타일은 그 둘레의 것이다.
    const double margin = plan.LargestReach() * 2.0 + plan.tileSize;
    auto inside = FoliageTileRange::Make(area, FoliageJoinSlack, plan.tileSize);
    if (!inside) {
        return Result<void>::Failure(inside.Error());
    }

    if (inside.Value().Count() > MaxFoliageJoinTiles) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    auto range = FoliageTileRange::Make(area, margin, plan.tileSize);
    if (!range) {
        return Result<void>::Failure(range.Error());
    }

    Array<uint8> used(FoliageAllocator());
    if (auto made = used.TryResize(plan.uniqueTiles); !made) {
        return made;
    }

    // 모든 종류가 나오면 그만 본다. 큰 식물이 있으면 범위가 타일 수십억 개일 수 있다.
    usize left = used.Size();
    for (int32 y = range.Value().first.y; y <= range.Value().last.y && left > 0; ++y) {
        for (int32 x = range.Value().first.x; x <= range.Value().last.x && left > 0; ++x) {
            uint8& isUsed = used[plan.VariantOf(IntVec2(x, y))];
            left -= isUsed == 0 ? 1 : 0;
            isUsed = 1;
        }
    }

    for (uint32 variant = 0; variant < used.Size(); ++variant) {
        if (used[variant] != 0) {
            if (auto added = variants.TryPushBack(variant); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
