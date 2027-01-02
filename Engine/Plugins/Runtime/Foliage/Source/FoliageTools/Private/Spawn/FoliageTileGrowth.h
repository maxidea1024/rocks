#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageRivalGrid.h"

#include <Base/NumericLimits.h>
#include <Core/Math/RandomStream.h>
#include <FoliageTools/Spawn/FoliageTileSimulation.h>

namespace rocks {

// 타일 하나를 자라게 하는 동안의 상태다(SimulateFoliageTile의 몸통). 한 번 만들어 Run을 한 번
// 부른다.
class FoliageTileGrowth {
public:
    FoliageTileGrowth(const FoliageSpawnPlan& plan, uint32 variant, const CancelToken& cancel,
                      const FoliageSpawnLimits& limits) noexcept
        : plan_(plan), cancel_(cancel), limits_(limits), variant_(variant), grid_(plan) {
    }

    // 두 번(보통 식물, 그늘에서 싹트는 식물) 자라게 한다.
    Result<void> Run() noexcept;

    // 다 자란 식물을 자리마다 모은다. Run이 성공한 뒤 한 번 부른다.
    Result<FoliageSimulatedTile> Take() noexcept;

    // 한도를 넘은 까닭이 된 종류의 번호다. 씨앗이 많았으면 씨앗이, 식물이 많았으면 식물이 가장
    // 많은 것이다.
    uint32 CrowdedType() const noexcept;

private:
    // 이번 차례에 도는 종류인지다. 그늘에서 싹트는 종류는 두 번째 차례다.
    bool GrowsNow(uint32 type) const noexcept {
        return plan_.types[type].StartsInShade() == inShade_;
    }

    bool GrowsAt(uint32 type, int32 step) const noexcept {
        return GrowsNow(type) && step <= plan_.types[type].numSteps;
    }

    Result<void> RunPass() noexcept;
    Result<void> Sow() noexcept;
    Result<void> AgeAll(int32 step) noexcept;
    Result<void> SpreadAll(int32 step) noexcept;
    // 처음 씨앗 하나다. random은 그 종류의 자리 난수다.
    Result<void> SowOne(uint32 type, uint64 number, double shade, usize trees,
                        RandomStream& random) noexcept;
    // 식물을 놓는다. 자리가 모의하는 곳의 밖이거나 겹쳐서 지면 놓지 않는다.
    Result<void> Plant(const FoliageSpawnPlant& plant) noexcept;
    // 겹침을 풀어 진 이웃을 없앤다. plant가 지면 false이고 이웃은 그대로다.
    Result<bool> WinPlace(uint32 number, const FoliageSpawnPlant& plant) noexcept;
    void Kill(uint32 number) noexcept;
    // 죽은 것을 빼고 이웃 찾기를 지금 배율로 다시 만든다. 차례는 그대로다. pinned_의 앞과
    // parent_는 죽었어도 남기고, parent_와 parents_를 새 번호로 고친다.
    Result<void> Rebuild() noexcept;
    // 종류 type의 씨앗을 count개 뿌린다고 적는다. 오류: 한도를 넘음 CapacityExceeded.
    Result<void> CountSeeds(uint32 type, uint64 count) noexcept;
    // amount만큼 일했다고 적고 가끔 취소를 본다.
    Result<void> CheckIn(uint32 amount = 1) noexcept;

    const FoliageSpawnPlan& plan_;
    const CancelToken& cancel_;
    FoliageSpawnLimits limits_;
    uint32 variant_ = 0;
    bool inShade_ = false;
    uint32 work_ = 0;
    uint64 seeds_ = 0;
    // 종류마다 뿌린 씨앗이다.
    Array<uint64> seedsOfType_{FoliageAllocator()};
    bool hasTooManySeeds_ = false;
    // 번호가 이보다 작은 것은 죽어도 자리를 지킨다. 그늘에서 싹트는 씨앗이 번호로 나무를 고른다.
    usize pinned_ = 0;
    // 지금 씨앗을 떨어뜨리는 식물과, 이번 단계에 떨어뜨릴 식물의 수다.
    usize parent_ = NumericLimits<usize>::Max();
    usize parents_ = 0;
    usize aliveCount_ = 0;
    Array<FoliageSpawnPlant> plants_{FoliageAllocator()};
    Array<uint8> alive_{FoliageAllocator()};
    Array<uint32> losers_{FoliageAllocator()};
    FoliageRivalGrid grid_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
