#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Spawn/FoliageSpawnedPlant.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class FoliagePaintType;

// 볼륨 하나에 심을 식물 전부다. plants가 비면 그 볼륨이 심은 것을 모두 지우라는 뜻이다.
struct FoliageSpawnedVolume {
    // FoliageVolume이다.
    ObjectHandle volume;
    // FoliageSpawnedPlant::type이 이것의 번호다. 빌린 것이다.
    Span<const FoliagePaintType> types;
    Array<FoliageSpawnedPlant> plants{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
