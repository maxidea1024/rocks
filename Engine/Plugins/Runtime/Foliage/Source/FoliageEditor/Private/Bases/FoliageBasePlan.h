#pragma once

#include <Core/Containers/Array.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Edit/FoliageBaseMove.h>
#include <FoliageTools/Edit/FoliageBaseRebind.h>
#include <FoliageTools/Search/FoliageRowKey.h>

namespace rocks {

// 닫히는 Transaction이 바닥에 한 일이다. 칸의 차례다.
struct FoliageBasePlan {
    bool IsEmpty() const noexcept {
        return moves.IsEmpty() && gone.IsEmpty() && rebinds.IsEmpty();
    }

    Array<FoliageBaseMove> moves{FoliageAllocator()};
    // 지워진 바닥이다.
    Array<FoliageRowKey> gone{FoliageAllocator()};
    // 지형은 남았거나 바뀌었고 컴포넌트만 없어진 바닥이다.
    Array<FoliageBaseRebind> rebinds{FoliageAllocator()};
};

} // namespace rocks
