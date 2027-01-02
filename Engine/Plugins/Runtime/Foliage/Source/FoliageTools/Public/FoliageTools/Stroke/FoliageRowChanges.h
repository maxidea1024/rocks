#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Stroke/FoliageBaseChange.h>
#include <FoliageTools/Stroke/FoliageVolumeChange.h>

namespace rocks {

// 한 번의 편집이 칸의 표에서 바꾼 줄이다. 획에는 없다. 바닥을
// 따라가거나(Docs/Design/Foliage 12.3절) 볼륨을 지울 때(13.6절) 있다.
struct FoliageRowChanges {
    bool IsEmpty() const noexcept {
        return bases.IsEmpty() && volumes.IsEmpty();
    }

    Array<FoliageBaseChange> bases{FoliageAllocator()};
    Array<FoliageVolumeChange> volumes{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
