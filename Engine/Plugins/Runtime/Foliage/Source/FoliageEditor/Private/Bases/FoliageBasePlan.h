#pragma once

#include <Core/Containers/Array.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Edit/FoliageBaseMove.h>
#include <FoliageTools/Search/FoliageRowKey.h>

namespace rocks {

// 닫히는 Transaction이 바닥에 한 일이다. 칸의 차례다.
struct FoliageBasePlan {
    bool IsEmpty() const noexcept {
        return moves.IsEmpty() && gone.IsEmpty();
    }

    Array<FoliageBaseMove> moves{FoliageAllocator()};
    // 지워진 바닥이다.
    Array<FoliageRowKey> gone{FoliageAllocator()};
};

} // namespace rocks
