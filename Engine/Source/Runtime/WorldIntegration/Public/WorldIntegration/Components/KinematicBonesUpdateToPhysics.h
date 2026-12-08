#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 물리 실행 중 시뮬레이션하지 않는 본을 애니메이션 위치로 갱신할지다(UE
// EKinematicBonesUpdateToPhysics — 값 순서 그대로, Docs/Design/EngineRuntime 38.9절). 적용은 CR16.
ROCKS_ENUM()
enum class KinematicBonesUpdateToPhysics : uint8 {
    // 시뮬레이션하지 않는 본을 갱신한다.
    SkipSimulatingBones = 0,
    // kinematic 변화의 물리 갱신을 모두 건너뛴다.
    SkipAllBones = 1,
};

} // namespace rocks
