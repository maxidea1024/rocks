#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Foliage/FoliageAllocator.h>

namespace rocks {

// 게임이 없앤 식생이다(FoliageWorldSubsystem::RemoveInstance). 저장하지 않는다.
struct FoliageRemovedInstances {
    // 묶음 안의 번호다. 작은 것부터이고 겹치지 않는다.
    Array<uint32> indices{FoliageAllocator()};
};

} // namespace rocks
