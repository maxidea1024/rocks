#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <FoliageTools/Spawn/FoliageSpawnPlan.h>
#include <FoliageTools/Spawn/FoliageSpawnPlant.h>
#include <FoliageTools/Spawn/FoliageTileCache.h>

namespace rocks {

// 이어 붙인 숲의 식물 하나다. (tile, number)는 숲 안에서 하나뿐이다.
struct FoliageSpawnSpot {
    // place는 World의 자리(cm)다.
    FoliageSpawnPlant plant;
    // 식물이 난 타일이다. 식물은 그 옆 타일의 자리에 있을 수 있다.
    IntVec2 tile{};
    uint32 number = 0;
};

// 한 번에 이어 붙일 수 있는 타일의 수다.
inline constexpr uint64 MaxFoliageJoinTiles = 65536;

// area(cm, 위쪽 끝은 들지 않는다) 안의 숲이다(Docs/Design/Foliage 13.4절). 타일은 World 원점에서
// 시작하는 격자에 놓이고, 이웃한 타일에서 넘친 식물끼리는 센 것이 남는다. 답은 area의 크기나 놓인
// 자리와 상관없이 하나다. 그래서 나란한 두 area의 숲이 그대로 이어진다. 결과는 타일의 y, x,
// number의 차례다.
//
// 오류: 쓸 수 없는 area InvalidArgument, 너무 멀거나 커서 셀 수 없음 Overflow, 타일이
// MaxFoliageJoinTiles를 넘거나 식물이 너무 많음 CapacityExceeded, 취소 Cancelled, 할당 실패.
// CapacityExceeded가 종류 하나의 탓이면 tiles.CrowdedType이 그 번호다.
//
// 사용 예:
//   FoliageTileCache tiles(plan);
//   auto spots = JoinFoliageTiles(tiles, Box2<double>(Vec2d(0.0, 0.0), Vec2d(50000.0, 50000.0)));
ROCKS_FOLIAGETOOLS_API Result<Array<FoliageSpawnSpot>>
JoinFoliageTiles(FoliageTileCache& tiles, const Box2<double>& area,
                 const CancelToken& cancel = {}) noexcept;

// JoinFoliageTiles가 area에 쓸 타일의 종류를 variants의 뒤에 더한다. 겹치지 않고 커지는 차례다.
// 여러 스레드에서 미리 만들 때 쓴다. 드물게 사슬이 길면 여기에 없는 종류도 쓴다. 그것은
// JoinFoliageTiles가 만든다. 오류: JoinFoliageTiles의 area 오류, 할당 실패.
ROCKS_FOLIAGETOOLS_API Result<void> AppendFoliageVariants(const FoliageSpawnPlan& plan,
                                                          const Box2<double>& area,
                                                          Array<uint32>& variants) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
