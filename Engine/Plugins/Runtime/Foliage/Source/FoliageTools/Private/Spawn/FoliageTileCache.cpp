// 숲 하나의 다 자란 타일들(Docs/Design/Foliage 13.4절).
#include <FoliageTools/Spawn/FoliageTileCache.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <Core/Move.h>

namespace rocks {

const FoliageSimulatedTile* FoliageTileCache::Find(uint32 variant) const noexcept {
    return variant < slots_.Size() && slots_[variant].ready ? &slots_[variant].tile : nullptr;
}

Result<void> FoliageTileCache::Insert(uint32 variant, FoliageSimulatedTile&& tile) noexcept {
    ForgetCrowdedType();
    if (variant >= plan_.uniqueTiles) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(variant) != nullptr) {
        return Result<void>::Success();
    }

    if (tile.plants.Size() > maxPlants_ - plants_) {
        Array<usize> counts(FoliageAllocator());
        if (auto made = counts.TryResize(plan_.types.Size()); !made) {
            return made;
        }

        // 이 타일만이 아니라 숲 전체에서 가장 많은 종류다.
        const auto count = [&counts](const FoliageSimulatedTile& from) noexcept {
            for (const FoliageSpawnPlant& plant : from.plants) {
                ++counts[plant.type];
            }
        };
        count(tile);
        for (const Slot& slot : slots_) {
            count(slot.tile);
        }

        uint32 crowded = 0;
        for (uint32 type = 1; type < counts.Size(); ++type) {
            crowded = counts[type] > counts[crowded] ? type : crowded;
        }

        crowdedType_ = crowded;

        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // 자리를 한 번에 모두 만들어, 내준 포인터가 옮겨지지 않게 한다.
    if (slots_.IsEmpty()) {
        if (auto made = slots_.TryResize(plan_.uniqueTiles); !made) {
            return made;
        }
    }

    plants_ += tile.plants.Size();
    slots_[variant].tile = Move(tile);
    slots_[variant].ready = true;
    return Result<void>::Success();
}

Result<const FoliageSimulatedTile*> FoliageTileCache::Require(uint32 variant,
                                                              const CancelToken& cancel) noexcept {
    using Out = Result<const FoliageSimulatedTile*>;
    ForgetCrowdedType();
    if (const FoliageSimulatedTile* ready = Find(variant); ready != nullptr) {
        return Out::Success(ready);
    }

    uint32 crowded = 0;
    auto tile = SimulateFoliageTile(plan_, variant, cancel, limits_, &crowded);
    if (!tile) {
        if (tile.Error() == ErrorCode::CapacityExceeded) {
            crowdedType_ = crowded;
        }

        return Out::Failure(tile.Error());
    }

    if (auto inserted = Insert(variant, Move(tile.Value())); !inserted) {
        return Out::Failure(inserted.Error());
    }

    return Out::Success(Find(variant));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
