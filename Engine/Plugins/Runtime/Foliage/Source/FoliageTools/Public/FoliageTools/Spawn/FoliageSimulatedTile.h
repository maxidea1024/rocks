#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Spawn/FoliageSpawnPlant.h>

namespace rocks {

// 다 자란 타일 하나다(Docs/Design/Foliage 13.3절). 씨앗은 타일 안에만 뿌리지만 거기서 퍼진 식물은
// 옆 타일의 자리까지 넘친다. 넘친 것도 모두 들어 있다. 이어 붙일 때 이음매를 메운다.
struct FoliageSimulatedTile {
    // 넘친 자리는 타일과 둘레의 여덟이다.
    static constexpr usize RegionCount = 9;

    // offset(x와 y가 −1, 0, 1)만큼 떨어진 타일의 자리에 중심이 있는 식물이다. (0, 0)은 타일 안이다.
    // 첫 원소의 번호를 first에 적는다.
    Span<const FoliageSpawnPlant> Region(const IntVec2& offset, usize& first) const noexcept {
        const usize region = static_cast<usize>((offset.y + 1) * 3 + offset.x + 1);
        first = regionStart[region];
        return plants.View().Slice(first, regionStart[region + 1] - first);
    }

    // 자리마다 모여 있고, 한 자리 안에서는 만든 차례다. 번호가 곧 겹침의 마지막 차례다.
    Array<FoliageSpawnPlant> plants{FoliageAllocator()};
    uint32 regionStart[RegionCount + 1] = {};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
