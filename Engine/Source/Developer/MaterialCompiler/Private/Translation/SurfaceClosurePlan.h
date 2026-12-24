#pragma once

#include <Base/Types.h>

#include "SurfaceRecord.h"

// 예산 루프가 정한 표면 트리의 모양이다(Docs/Design/LayeredSurface 8.9절). 마디는 표면 기록 트리를
// 경로마다 편 전위 순서다(왼쪽 자식 먼저, 사용자 parameter blending 기록은 펴지 않는다).
//
// 사용 예(같은 순서로 기록 트리를 걷는다):
//   const SurfacePlanNode& node = plan.nodes[index++];
//   if (node.closure) { index += node.descendants; /* 이 아래를 closure 하나로 접는다 */ }
namespace rocks::material::detail {

struct SurfacePlanNode {
    // 버려지지 않은 BSDF인가다. parameter blending 뿌리도 여기 든다.
    bool closure = false;
    bool top = false;
    bool bottom = false;
    // 켜진 기능이다(SurfaceFeature 비트). 예산이 기능을 끄면 0이다.
    uint16 features = 0;
    // 이 마디 아래에 편 마디 수다.
    uint8 descendants = 0;
};

struct SurfaceClosurePlan {
    SurfacePlanNode nodes[SurfaceMaxOperatorCount];
    uint32 count = 0;
};

} // namespace rocks::material::detail
