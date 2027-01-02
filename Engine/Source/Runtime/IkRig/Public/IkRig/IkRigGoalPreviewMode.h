#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 편집기에서 목표를 놓는 방식이다(Docs/Design/IkRig 6.3절 — UE EIKRigGoalPreviewMode).
ROCKS_ENUM()
enum class IkRigGoalPreviewMode : uint8 {
    // 지금 애니메이션의 본에 차이를 더한 곳이다. 본을 따라 움직인다.
    Additive,
    // 기준 자세의 본에 차이를 더한 곳이다. 애니메이션이 움직여도 멈춰 있다.
    Absolute,
};

} // namespace rocks
