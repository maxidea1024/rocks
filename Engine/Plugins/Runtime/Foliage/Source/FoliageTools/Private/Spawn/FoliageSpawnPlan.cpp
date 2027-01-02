// 숲 하나의 값(Docs/Design/Foliage 13.3절, 13.4절).
#include <FoliageTools/Spawn/FoliageSpawnPlan.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Foliage/FoliageHash.h>
#include <Foliage/FoliageSpawner.h>

namespace rocks {

Result<FoliageSpawnPlan> FoliageSpawnPlan::Make(const FoliageSpawner& spawner) noexcept {
    if (auto valid = spawner.ValidateValues(); !valid) {
        return Result<FoliageSpawnPlan>::Failure(valid.Error());
    }

    FoliageSpawnPlan plan;
    plan.randomSeed = spawner.randomSeed;
    plan.tileSize = static_cast<double>(spawner.tileSize);
    plan.uniqueTiles = static_cast<uint32>(spawner.numUniqueTiles);
    return Result<FoliageSpawnPlan>::Success(Move(plan));
}

Result<void> FoliageSpawnPlan::AddType(FoliageSpawnTypeValues&& type) noexcept {
    for (const FoliageSpawnTypeValues& each : types) {
        if (each.asset == type.asset) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return types.TryPushBack(Move(type));
}

uint32 FoliageSpawnPlan::VariantOf(const IntVec2& tile) const noexcept {
    uint64 hash = AddFoliageHash(0, static_cast<uint32>(randomSeed));
    hash = AddFoliageHash(hash, static_cast<uint32>(tile.x));
    hash = AddFoliageHash(hash, static_cast<uint32>(tile.y));
    return static_cast<uint32>(hash % uniqueTiles);
}

double FoliageSpawnPlan::LargestReach() const noexcept {
    double largest = 0.0;
    for (const FoliageSpawnTypeValues& type : types) {
        largest = math::Max(largest, type.LargestReach());
    }

    return largest;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
