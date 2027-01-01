#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <FoliageTools/Search/FoliageRowKey.h>
#include <FoliageTools/Spawn/FoliageSpawnPlan.h>
#include <FoliageTools/Spawn/FoliageSpawnVolume.h>
#include <FoliageTools/Spawn/FoliageSpawnedPlant.h>
#include <FoliageTools/Spawn/FoliageTileJoin.h>
#include <FoliageTools/Surface/FoliageSurfaceTracer.h>
#include <FoliageTools/Surface/FoliageTerrainWeights.h>
#include <FoliageTools/Surface/FoliageVertexColors.h>

namespace rocks {

class FoliagePaintType;
class World;

// 자리 하나를 본 답이다.
enum class FoliageSpawnVerdict : uint8 {
    Placed,
    // 땅이 없거나 규칙이 받지 않는다.
    Rejected,
    // 메시의 정점 색을 아직 읽는 중이다. 나중에 처음부터 다시 본다.
    Waiting
};

// 모의한 숲의 자리를 땅에 내린다(Docs/Design/Foliage 13.7절). 볼륨 안에서 수직으로 광선을 쏘고
// 종류의 규칙과 막는 볼륨을 본다. 레벨을 바꾸지 않는다. 같은 땅에서 같은 자리는 늘 같은 답이고,
// 자리를 묻는 차례와 상관없다. 난수는 식물과 타일과 규칙마다 따로다.
//
// 사용 예:
//   FoliageSpawnPlacer placer(world, plan, paints, ownRows);
//   for (const FoliageSpawnSpot& spot : spots) {
//       FoliageSpawnedPlant plant;
//       auto verdict = placer.Place(volume, spot, plant);
//       if (verdict && verdict.Value() == FoliageSpawnVerdict::Placed) { ... }
//   }
//
// 수명: 생성자의 인자를 모두 빌린다. 컴포넌트를 가린 답을 기억하므로 그사이 땅이 바뀌면 새로
// 만든다. 스레드: World의 게임 스레드 전용이다.
class ROCKS_FOLIAGETOOLS_API FoliageSpawnPlacer {
public:
    // paints는 plan.types와 같은 차례와 수다. ownRows는 이번에 다시 뿌리는 볼륨들의 식생이고 없는
    // 셈 친다(CollectFoliageVolumeRows).
    FoliageSpawnPlacer(World& world, const FoliageSpawnPlan& plan,
                       Span<const FoliagePaintType> paints,
                       const HashSet<FoliageRowKey>& ownRows) noexcept;

    // volume 안의 spot이다. Placed일 때만 out을 적는다. 오류: 깨진 메시 CorruptData, 할당 실패.
    Result<FoliageSpawnVerdict> Place(const FoliageSpawnVolume& volume,
                                      const FoliageSpawnSpot& spot,
                                      FoliageSpawnedPlant& out) noexcept;

private:
    World* world_;
    const FoliageSpawnPlan* plan_;
    Span<const FoliagePaintType> paints_;
    const HashSet<FoliageRowKey>* ownRows_;
    FoliageSurfaceTracer tracer_;
    FoliageVertexColors colors_;
    FoliageTerrainWeights weights_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
