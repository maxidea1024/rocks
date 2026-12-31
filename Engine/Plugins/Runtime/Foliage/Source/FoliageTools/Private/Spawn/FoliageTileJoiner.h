#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageSpawnGrid.h"

#include <Core/Containers/HashSet.h>
#include <FoliageTools/Spawn/FoliageTileJoin.h>

namespace rocks {

// 타일을 이어 붙이는 동안의 상태다(JoinFoliageTiles의 몸통).
//
// 다른 타일의 식물과는 아직 겹침을 풀지 않았다. 식물은 자신을 이기는 더 센 식물 가운데 살아 있는
// 것이 있으면 진다. 센 쪽이 살아 있는지를 다시 물어야 하므로, 필요한 식물부터 차례로 정하고 답을
// 기억한다. 세기는 늘 커지므로 끝이 있다.
class FoliageTileJoiner {
public:
    FoliageTileJoiner(FoliageTileCache& tiles, const CancelToken& cancel) noexcept
        : tiles_(tiles), plan_(tiles.Plan()), cancel_(cancel) {
        grid_.Reset(plan_.tileSize / 1024.0);
    }

    Result<Array<FoliageSpawnSpot>> Join(const Box2<double>& area) noexcept;

private:
    enum class State : uint8 {
        Unknown,
        Lives,
        Dies,
    };

    // 답을 기다리는 식물 하나다. rivals_의 [next, 다음 줄의 처음)이 아직 묻지 않은 센 식물이다.
    struct Question {
        uint32 spot = 0;
        usize firstRival = 0;
        usize next = 0;
        usize end = 0;
    };

    // home 자리에 있는 식물을 모두 더한다. 그 타일과 둘레의 여덟에서 온다. 이미 더했으면 그대로다.
    Result<void> Load(const IntVec2& home) noexcept;
    Result<void> Decide(uint32 spot) noexcept;
    // spot을 이기는 다른 타일의 식물을 모아 물을 차례로 만든다.
    Result<void> Ask(uint32 spot) noexcept;
    // 값이 같으면 타일과 번호의 차례다. 같은 것이 없다.
    bool IsStronger(const FoliageSpawnSpot& spot, const FoliageSpawnSpot& other) const noexcept;

    FoliageTileCache& tiles_;
    const FoliageSpawnPlan& plan_;
    const CancelToken& cancel_;
    uint32 work_ = 0;
    HashSet<uint64> loaded_{FoliageAllocator()};
    Array<FoliageSpawnSpot> spots_{FoliageAllocator()};
    Array<State> states_{FoliageAllocator()};
    Array<Question> questions_{FoliageAllocator()};
    Array<uint32> rivals_{FoliageAllocator()};
    FoliageSpawnGrid grid_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
