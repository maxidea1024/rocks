// 한 spawner의 숲을 읽기(Docs/Design/Foliage 13.8절).
#include "FoliageSpawnForest.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Move.h>
#include <FoliageTools/Spawn/FoliageSpawnSource.h>

namespace rocks {

Result<bool> FoliageSpawnForest::Read(FoliageSpawnSource& source, AssetId& problem) noexcept {
    using Out = Result<bool>;
    const auto stop = [&problem](ErrorCode error, const AssetId& asset) noexcept {
        if (error == ErrorCode::NotReady) {
            return Out::Success(false);
        }

        problem = asset;
        return Out::Failure(error);
    };

    if (!isSpawnerRead) {
        types.Clear();
        auto read = source.ReadSpawner(spawner, types);
        if (!read) {
            return stop(read.Error(), spawner.asset);
        }

        if (types.IsEmpty()) {
            return stop(ErrorCode::InvalidArgument, spawner.asset);
        }

        plan = Move(read.Value());
        isSpawnerRead = true;
    }

    // 하나가 아직이어도 나머지를 함께 읽기 시작하게 모두 묻는다.
    bool isWaiting = false;
    for (usize index = 0; index < types.Size(); ++index) {
        if (types[index].IsNull()) {
            return stop(ErrorCode::InvalidArgument, spawner.asset);
        }

        auto paint = source.ReadPaint(types[index]);
        if (!paint && paint.Error() != ErrorCode::NotReady) {
            return stop(paint.Error(), types[index].asset);
        }

        isWaiting = isWaiting || !paint;
    }

    if (isWaiting) {
        return Out::Success(false);
    }

    // 한 프레임에 모두 떠야 서로 맞는 값이 된다.
    plan.types.Clear();
    paints.Clear();
    for (usize index = 0; index < types.Size(); ++index) {
        auto values = source.ReadValues(types[index]);
        if (!values) {
            return stop(values.Error(), types[index].asset);
        }

        auto added = plan.AddType(Move(values.Value()));
        if (!added && added.Error() == ErrorCode::AlreadyExists) {
            // 같은 종류를 두 번 적었다. 한 번만 심는다.
            (void)types.TryRemoveAt(index--);
            continue;
        }

        if (!added) {
            return Out::Failure(added.Error());
        }

        auto paint = source.ReadPaint(types[index]);
        if (!paint) {
            return stop(paint.Error(), types[index].asset);
        }

        if (auto pushed = paints.TryPushBack(Move(paint.Value())); !pushed) {
            return Out::Failure(pushed.Error());
        }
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
