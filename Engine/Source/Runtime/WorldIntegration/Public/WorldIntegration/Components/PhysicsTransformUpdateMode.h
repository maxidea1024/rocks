#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 물리 시뮬레이션과 컴포넌트 변환 중 어느 쪽이 다른 쪽을 움직이는지다(UE
// EPhysicsTransformUpdateMode — 값 순서 그대로, UE 철자 Upates는 고침, Docs/Design/EngineRuntime
// 38.9절). 적용은 CR16.
ROCKS_ENUM()
enum class PhysicsTransformUpdateMode : uint8 {
    // 시뮬레이션이 컴포넌트 변환을 갱신한다.
    SimulationUpdatesComponentTransform = 0,
    // 컴포넌트 변환이 kinematic이다(시뮬레이션이 바꾸지 않는다).
    ComponentTransformIsKinematic = 1,
};

} // namespace rocks
