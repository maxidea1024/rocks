#pragma once

#include <Base/Types.h>
#include <Terrain/Polyte/TerrainPolyteGroupState.h>

namespace rocks {

// 상태마다의 Polyte 메시 묶음 수다(진단과 상세 패널).
//
// 사용 예:
//   const TerrainPolyteGroupCounts counts = terrains->Polyte().Counts(world, proxy);
//   Show(counts.Of(TerrainPolyteGroupState::Ready), counts.Total());
struct TerrainPolyteGroupCounts {
    uint32 groups[TerrainPolyteGroupStateCount] = {};

    uint32 Of(TerrainPolyteGroupState state) const noexcept {
        return groups[static_cast<usize>(state)];
    }

    uint32 Total() const noexcept {
        uint32 total = 0;
        for (const uint32 count : groups) {
            total += count;
        }

        return total;
    }
};

} // namespace rocks
