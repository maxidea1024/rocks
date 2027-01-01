#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Spawn/FoliageSimulatedTile.h>
#include <FoliageTools/Spawn/FoliageTileJoin.h>
#include <Task/WorkerScheduler.h>

namespace rocks {

struct FoliageSpawnForest;

// worker가 할 계산 하나다. 타일 하나를 자라게 하거나(area가 NoArea), 볼륨 하나의 숲을 이어 붙인다.
// handle이 끝나기 전에는 worker만 쓴다.
struct FoliageSpawnWork {
    static constexpr usize NoArea = NumericLimits<usize>::Max();

    // 계산한다. 아무 스레드에서나 부른다.
    void Run() noexcept;

    FoliageSpawnForest* forest = nullptr;
    // 자라게 할 종류다.
    uint32 variant = 0;
    // 이어 붙일 볼륨의 번호와 그 사각형이다.
    usize area = NoArea;
    Box2<double> square;
    CancelToken cancel;

    FoliageSimulatedTile tile;
    Array<FoliageSpawnSpot> spots{FoliageAllocator()};
    ErrorCode error = ErrorCode::None;
    // 너무 많아 멈추게 한 종류다. 없으면 NoType이다.
    static constexpr uint32 NoType = NumericLimits<uint32>::Max();
    uint32 crowdedType = NoType;
    WorkerTaskHandle handle;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
