#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageSpawner.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <FoliageTools/Spawn/FoliageSpawnPlan.h>
#include <FoliageTools/Spawn/FoliageTileCache.h>
#include <FoliageTools/Spawn/FoliageTileJoin.h>
#include <Object/SoftObjectRef.h>
#include <Task/WorkerScheduler.h>

namespace rocks {

class FoliageSpawnSource;

// 한 spawner로 뿌리는 숲이다. 같은 spawner의 볼륨들이 함께 쓴다.
struct FoliageSpawnForest {
    // 에셋을 읽는다. 다 읽었으면 참이고, 아직 읽는 중이면 거짓이다. 오류면 problem이 탓한 에셋이다.
    Result<bool> Load(FoliageSpawnSource& source, AssetId& problem) noexcept;

    // 다 읽은 에셋의 값을 베낀다. 같은 프레임의 Load가 참일 때 부른다. 답은 Load와 같다.
    Result<bool> Capture(FoliageSpawnSource& source, AssetId& problem) noexcept;

    SoftObjectRef<FoliageSpawner> spawner{FoliageAllocator()};
    FoliageSpawnPlan plan;
    // plan.types와 같은 차례와 수다. 다 읽으면 바뀌지 않는다.
    Array<SoftObjectRef<FoliageType>> types{FoliageAllocator()};
    Array<FoliagePaintType> paints{FoliageAllocator()};
    // plan을 다 채운 뒤에 만든다.
    UniquePtr<FoliageTileCache> tiles;
    // 닿는 타일의 종류다. 차례로 모의한다.
    Array<uint32> variants{FoliageAllocator()};
    // variants 가운데 일을 낸 수와 끝난 수다.
    usize launched = 0;
    usize simulated = 0;
    // 이어 붙이는 일이 tiles를 쓰고 있다.
    bool isJoining = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
