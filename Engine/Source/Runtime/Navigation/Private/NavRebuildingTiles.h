#pragma once

#include "NavBoundsTiles.h"

#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Navigation/NavTileCoord.h>

namespace rocks::navigation {

// 디버그 표시가 붉게 그리는, 다시 짓는 tile이다(Docs/Design/Navigation 9.6절 ND79). 집합은 모두
// 빌린 값이고 열쇠는 TileKeyOf다. 기본값은 비어 있다.
struct NavRebuildingTiles {
    const HashSet<uint64>* queued = nullptr;
    const HashSet<uint64>* building = nullptr;
    // 막 붙은 좌표와 붉게 두는 끝 시각이다.
    const HashMap<uint64, double>* rebuiltUntil = nullptr;
    double now = 0.0;

    bool IsEmpty() const noexcept {
        return (queued == nullptr || queued->IsEmpty()) &&
               (building == nullptr || building->IsEmpty()) &&
               (rebuiltUntil == nullptr || rebuiltUntil->IsEmpty());
    }

    bool Contains(NavTileCoord coord) const noexcept {
        const uint64 key = TileKeyOf(coord);
        if ((queued != nullptr && queued->Contains(key)) ||
            (building != nullptr && building->Contains(key))) {
            return true;
        }

        const double* until = rebuiltUntil != nullptr ? rebuiltUntil->Find(key) : nullptr;
        return until != nullptr && now < *until;
    }
};

} // namespace rocks::navigation
