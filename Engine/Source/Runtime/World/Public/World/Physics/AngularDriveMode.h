#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 각 drive가 회전을 모는 방식이다(UE EAngularDriveMode — Docs/Design/PhysicsModule 8.1·8.4절).
// Slerp는 세 회전 축을 함께 사원수 오차로 몰고(slerp drive 값), TwistAndSwing은 twist 축과 두
// swing 축을 따로 몬다(twist·swing drive 값). Slerp는 회전 축 하나라도 Locked면 쓰지 않는다(UE).
ROCKS_ENUM()
enum class AngularDriveMode : uint8 {
    Slerp,
    TwistAndSwing
};

} // namespace rocks
