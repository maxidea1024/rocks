#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// primitive의 형상을 언제 navmesh에 넣는지다(UE EHasCustomNavigableGeometry —
// Docs/Design/Navigation 13.4절). canEverAffectNavigation이 거짓이면 어느 값이든 넣지 않는다.
// - WhenCollidable: 질의 충돌이 있고 Pawn이나 Vehicle을 막을 때 넣는다.
// - Always: 컴포넌트의 충돌 설정과 관계없이 넣는다(UE EvenIfNotCollidable). 충돌을 끈 식생처럼
//   지나갈 수는 있어도 길에서는 빼고 싶은 것에 쓴다. 메시 원소마다 있는 충돌 설정은 그대로 본다.
// - Never: 충돌이 있어도 넣지 않는다(UE DontExport). 동적 장애물의 area는 그대로 낸다.
ROCKS_ENUM()
enum class NavigationGeometryExport : uint8 {
    WhenCollidable,
    Always,
    Never
};

} // namespace rocks
