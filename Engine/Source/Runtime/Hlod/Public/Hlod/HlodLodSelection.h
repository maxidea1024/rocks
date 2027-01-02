#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 기하를 모으는 빌더가 소스 메시의 어느 LOD를 읽는지다(UE EMeshLODSelectionType — Docs/Design/Hlod
// 4.3절).
ROCKS_ENUM()
enum class HlodLodSelection : uint8 {
    // 층이 보이기 시작하는 거리에서 오차가 pixelError 화소를 넘지 않는 가장 낮은 LOD다.
    ByDistance = 0,
    // specificLod다. 메시에 없으면 마지막 LOD다.
    Specific = 1,
    // 마지막 LOD다.
    Lowest = 2
};

} // namespace rocks
