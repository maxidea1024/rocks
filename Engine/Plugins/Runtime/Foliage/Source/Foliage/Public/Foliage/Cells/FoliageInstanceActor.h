#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>

namespace rocks {

// 식생 하나로 놓은 Actor다(FoliageCellComponent::SetActors).
struct FoliageInstanceActor {
    friend bool operator==(const FoliageInstanceActor&, const FoliageInstanceActor&) = default;

    // 식생 번호(FoliageInstance::id)다.
    uint32 id = 0;
    // 칸과 같은 Level에 있는 Actor의 entityGuid다. 0이면 Actor가 없다.
    Guid actor{};
};

} // namespace rocks
