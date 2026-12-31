#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Spawn/FoliageSimulatedTile.h>
#include <FoliageTools/Spawn/FoliageSpawnPlan.h>
#include <FoliageTools/Spawn/FoliageTileSimulation.h>

namespace rocks {

// 숲 하나의 다 자란 타일들이다(Docs/Design/Foliage 13.4절). 타일의 종류마다 한 번만 자라게 한다.
// 여러 타일을 동시에 돌리려면 AppendFoliageVariants로 쓸 종류를 구해 SimulateFoliageTile을
// 스레드마다 부르고, 결과를 Insert로 넣는다. 넣지 않은 것은 Require가 그 자리에서 만든다.
//
// 스레드: 한 번에 한 스레드만 쓴다.
//
// 사용 예:
//   FoliageTileCache tiles(plan);
//   auto spots = JoinFoliageTiles(tiles, area, cancel);
class ROCKS_FOLIAGETOOLS_API FoliageTileCache {
public:
    // 모든 타일을 합친 식물의 한도다.
    static constexpr usize MaxPlants = 4194304;

    // plan은 이 객체보다 오래 살아야 한다.
    explicit FoliageTileCache(const FoliageSpawnPlan& plan, const FoliageSpawnLimits& limits = {},
                              usize maxPlants = MaxPlants) noexcept
        : plan_(plan), limits_(limits), maxPlants_(maxPlants) {
    }

    const FoliageSpawnPlan& Plan() const noexcept {
        return plan_;
    }

    // variant의 타일이다. 아직 없으면 nullptr이다. 포인터는 이 객체가 살아 있는 동안 유효하다.
    const FoliageSimulatedTile* Find(uint32 variant) const noexcept;

    // 만들어 둔 타일을 넣는다. 이미 있으면 그대로 두고 성공이다. 오류: 없는 종류 InvalidArgument,
    // 식물이 한도를 넘음 CapacityExceeded, 할당 실패.
    Result<void> Insert(uint32 variant, FoliageSimulatedTile&& tile) noexcept;

    // variant의 타일이다. 없으면 만든다. 오류: SimulateFoliageTile과 Insert의 것.
    Result<const FoliageSimulatedTile*> Require(uint32 variant, const CancelToken& cancel) noexcept;

    // 마지막 Require, Insert, JoinFoliageTiles가 한 종류를 너무 많이 심어 CapacityExceeded였으면 그
    // 번호다. 볼륨이 너무 커서였거나 성공했으면 비어 있다.
    Optional<uint32> CrowdedType() const noexcept {
        return crowdedType_;
    }

    // JoinFoliageTiles가 시작할 때 부른다.
    void ForgetCrowdedType() noexcept {
        crowdedType_.Reset();
    }

private:
    struct Slot {
        FoliageSimulatedTile tile;
        bool ready = false;
    };

    const FoliageSpawnPlan& plan_;
    FoliageSpawnLimits limits_;
    usize maxPlants_ = 0;
    usize plants_ = 0;
    Optional<uint32> crowdedType_;
    Array<Slot> slots_{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
