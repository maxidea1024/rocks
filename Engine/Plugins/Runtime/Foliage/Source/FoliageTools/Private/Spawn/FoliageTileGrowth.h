#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageSpawnGrid.h"

#include <Core/Math/RandomStream.h>
#include <FoliageTools/Spawn/FoliageTileSimulation.h>

namespace rocks {

// 타일 하나를 자라게 하는 동안의 상태다(SimulateFoliageTile의 몸통). 한 번 만들어 Run을 한 번
// 부른다.
class FoliageTileGrowth {
public:
    FoliageTileGrowth(const FoliageSpawnPlan& plan, uint32 variant, const CancelToken& cancel,
                      const FoliageSpawnLimits& limits) noexcept
        : plan_(plan), cancel_(cancel), limits_(limits), variant_(variant) {
    }

    // 두 번(보통 식물, 그늘에서 싹트는 식물) 자라게 한다.
    Result<void> Run() noexcept;

    // 다 자란 식물을 자리마다 모은다. Run이 성공한 뒤 한 번 부른다.
    Result<FoliageSimulatedTile> Take() noexcept;

    // 지금 식물이(없으면 씨앗이) 가장 많은 종류의 번호다.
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
    // 죽은 것을 빼고 이웃 찾기를 지금 배율로 다시 만든다. 차례는 그대로다.
    Result<void> Rebuild() noexcept;
    // 가끔 취소를 본다.
    Result<void> CheckIn() noexcept;

    const FoliageSpawnPlan& plan_;
    const CancelToken& cancel_;
    FoliageSpawnLimits limits_;
    uint32 variant_ = 0;
    bool inShade_ = false;
    uint32 work_ = 0;
    uint64 seeds_ = 0;
    usize aliveCount_ = 0;
    Array<FoliageSpawnPlant> plants_{FoliageAllocator()};
    Array<uint8> alive_{FoliageAllocator()};
    Array<uint32> losers_{FoliageAllocator()};
    FoliageSpawnGrid grid_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
