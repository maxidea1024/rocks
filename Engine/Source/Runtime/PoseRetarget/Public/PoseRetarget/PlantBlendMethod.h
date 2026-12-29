#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 발 고정 step이 고정한 자리에서 목표로 돌아가는 방식이다(Docs/Design/PoseRetarget 4.2절 — UE
// ESpeedPlantBlendMethod).
ROCKS_ENUM()
enum class PlantBlendMethod : uint8 {
    // 임계 감쇠 스프링이다. 고정할 때와 풀 때 모두 부드럽다. 빠른 발은 늘 조금 늦게 따라간다.
    Spring,
    // 속도를 올려 따라잡은 뒤에는 목표에 그대로 붙는다. 빠른 움직임이 흐려지지 않는다.
    MoveTowards,
};

} // namespace rocks
