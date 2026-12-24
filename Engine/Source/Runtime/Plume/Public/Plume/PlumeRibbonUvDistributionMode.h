#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 리본 길이 방향 UV 분배다(UE ENiagaraRibbonUVDistributionMode —
// Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.2절).
ROCKS_ENUM()
enum class PlumeRibbonUvDistributionMode : uint8 {
    // 되풀이 없이 구간마다 고르게 늘인다(구간 길이가 다르면 고르지 않음).
    ScaledUniformly = 0,
    // 되풀이 없이 구간 길이를 따져 리본 전체에 고르게 늘인다.
    ScaledUsingRibbonSegmentLength = 1,
    // tilingLength마다 리본 길이를 따라 되풀이한다.
    TiledOverRibbonLength = 2,
    // Particles.RibbonUVDistance × tilingLength로 되풀이한다(선로식 UV — 그 속성이 있어야 함).
    TiledFromStartOverRibbonLength = 3,
};

} // namespace rocks
