#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// crowd 따라가기 컴포넌트가 crowd에 드는 방식이다(Docs/Design/EngineRuntime 42.5.3절 — UE
// ECrowdSimulationState). CrowdFollowingComponent::simulationState 필드(원하는 상태)와
// EffectiveSimulationState()(등록 결과를 반영한 실효 상태)가 쓴다.
ROCKS_ENUM()
enum class CrowdSimulationState : uint8 {
    // crowd가 경로 따라가기·회피를 계산해 속도를 준다.
    Enabled,
    // 다른 agent가 피하는 장애물로만 든다(경로 따라가기는 부모 PathFollowingComponent).
    ObstacleOnly,
    // crowd 밖이다(경로 따라가기는 부모 PathFollowingComponent).
    Disabled
};

} // namespace rocks
