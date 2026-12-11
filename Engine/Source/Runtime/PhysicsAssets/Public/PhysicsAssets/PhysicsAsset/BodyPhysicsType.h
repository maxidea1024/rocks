#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// physics asset body의 운동 종류다(UE EPhysicsType — Docs/Design/PhysicsModule 9.3·9.5절).
// Default는 컴포넌트를 따른다(컴포넌트가 시뮬레이션하면 시뮬레이션, 아니면 kinematic),
// Kinematic은 늘 애니메이션을 따르고, Simulated는 늘 시뮬레이션한다.
ROCKS_ENUM()
enum class BodyPhysicsType : uint8 {
    Default = 0,
    Kinematic = 1,
    Simulated = 2
};

} // namespace rocks
