#pragma once

#include "MaterialSceneVelocity.h"

// 장면 MV(머티리얼 motion vector offset — Docs/Design/Renderer 54.7절 TS5b)다. 원점 카메라가 +X의
// cube 셋(한 변 100 cm)을 두 프레임 보고 velocity를 CPU 식과 대조한다. offset 머티리얼은 +Y
// 30 cm다. 배경은 비어 있다.
namespace sandbox {

// 왼쪽(−Y)부터 cube 순서다. 호출자가 이 순서로 머티리얼을 준다.
enum class MotionVectorOffsetObject : rocks::uint8 {
    // 서 있고 offset 머티리얼이다. 오른쪽 가장자리의 offset은 틈과 옆 cube에 닿는다.
    Still,
    // 보통 머티리얼이고 둘째 프레임에 +Y로 움직인다.
    Neighbor,
    // offset 머티리얼이고 둘째 프레임에 +Y로 움직인다.
    Moving,
    Count
};

VelocitySceneCase MotionVectorOffsetSceneCase() noexcept;

} // namespace sandbox
