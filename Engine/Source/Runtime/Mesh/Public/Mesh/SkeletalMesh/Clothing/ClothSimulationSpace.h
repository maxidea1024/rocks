#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 천 관성 속도를 재는 공간이다(Docs/Design/ClothSimulation 1.5절·2.4절, UE
// EChaosSoftsSimulationSpace — Chaos/Public/Chaos/SoftsSimulationSpace.h:8–17, 값이 같다).
namespace rocks {

ROCKS_ENUM()
enum class ClothSimulationSpace : uint8 {
    WorldSpace = 0,
    ComponentSpace = 1,
    // 천마다 최상위 본(ClothingData::referenceBoneIndex)이다.
    ReferenceBoneSpace = 2
};

} // namespace rocks
