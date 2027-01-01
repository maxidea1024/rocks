#pragma once

#include <Core/Containers/Array.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Edit/FoliageBaseCopy.h>
#include <FoliageTools/Edit/FoliageBaseMove.h>
#include <FoliageTools/Edit/FoliageBaseRebind.h>
#include <FoliageTools/Search/FoliageRowKey.h>

namespace rocks {

// 닫히는 Transaction이 바닥에 한 일이다. 칸의 차례다.
struct FoliageBasePlan {
    bool IsEmpty() const noexcept {
        return copies.IsEmpty() && moves.IsEmpty() && gone.IsEmpty() && goneVolumes.IsEmpty() &&
               rebinds.IsEmpty();
    }

    // 복제한 바닥이다.
    Array<FoliageBaseCopy> copies{FoliageAllocator()};
    Array<FoliageBaseMove> moves{FoliageAllocator()};
    // 지워진 바닥이다.
    Array<FoliageRowKey> gone{FoliageAllocator()};
    // 지워진 볼륨이다. 칸의 볼륨 표의 줄이다.
    Array<FoliageRowKey> goneVolumes{FoliageAllocator()};
    // 지형은 남았거나 바뀌었고 컴포넌트만 없어진 바닥이다.
    Array<FoliageBaseRebind> rebinds{FoliageAllocator()};
};

} // namespace rocks
