// 한 spawner의 숲을 읽기(Docs/Design/Foliage 13.8절).
#include "FoliageSpawnForest.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <FoliageTools/Spawn/FoliageSpawnSource.h>

namespace rocks {

namespace {

constexpr LogCategory LogFoliageSpawn{"FoliageSpawn"};

// 읽는 중이면 거짓이고, 그 밖의 오류면 asset을 탓한다.
Result<bool> StopFoliageRead(ErrorCode error, const AssetId& asset, AssetId& problem) noexcept {
    if (error == ErrorCode::NotReady) {
        return Result<bool>::Success(false);
    }

    problem = asset;
    return Result<bool>::Failure(error);
}

} // namespace

Result<bool> FoliageSpawnForest::Load(FoliageSpawnSource& source, AssetId& problem) noexcept {
    types.Clear();
    auto read = source.ReadSpawner(spawner, types);
    if (!read) {
        return StopFoliageRead(read.Error(), spawner.asset, problem);
    }

    if (types.IsEmpty()) {
        return StopFoliageRead(ErrorCode::InvalidArgument, spawner.asset, problem);
    }

    plan = Move(read.Value());
    // 하나가 아직이어도 나머지를 함께 읽기 시작하게 모두 묻는다.
    bool isReady = true;
    for (const SoftObjectRef<FoliageType>& type : types) {
        if (type.IsNull()) {
            return StopFoliageRead(ErrorCode::InvalidArgument, spawner.asset, problem);
        }

        auto paint = source.ReadPaint(type);
        if (!paint && paint.Error() != ErrorCode::NotReady) {
            return StopFoliageRead(paint.Error(), type.asset, problem);
        }

        isReady = isReady && paint;
    }

    return Result<bool>::Success(isReady);
}

Result<bool> FoliageSpawnForest::Capture(FoliageSpawnSource& source, AssetId& problem) noexcept {
    using Out = Result<bool>;
    plan.types.Clear();
    paints.Clear();
    for (usize index = 0; index < types.Size();) {
        auto values = source.ReadValues(types[index]);
        if (!values) {
            return StopFoliageRead(values.Error(), types[index].asset, problem);
        }

        auto added = plan.AddType(Move(values.Value()));
        if (!added && added.Error() == ErrorCode::AlreadyExists) {
            Log::Warning(LogFoliageSpawn,
                         "Foliage spawner {Spawner} names foliage type {Type} more than once; the "
                         "repeated entry is ignored",
                         spawner.asset, types[index].asset);
            (void)types.TryRemoveAt(index);
            continue;
        }

        if (!added) {
            return Out::Failure(added.Error());
        }

        auto paint = source.ReadPaint(types[index]);
        if (!paint) {
            return StopFoliageRead(paint.Error(), types[index].asset, problem);
        }

        if (auto pushed = paints.TryPushBack(Move(paint.Value())); !pushed) {
            return Out::Failure(pushed.Error());
        }

        ++index;
    }

    auto made = UniquePtr<FoliageTileCache>::TryMake(FoliageAllocator(), plan);
    if (!made) {
        return Out::Failure(made.Error());
    }

    tiles = Move(made.Value());
    return Out::Success(true);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
