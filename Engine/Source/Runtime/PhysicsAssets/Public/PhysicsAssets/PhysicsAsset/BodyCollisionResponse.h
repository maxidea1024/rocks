#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// physics asset body의 충돌 응답이다(UE EBodyCollisionResponse —
// Docs/Design/PhysicsModule 9.3·9.5절). Disabled면 그 body는 물리 충돌을 하지 않는다(질의는
// 컴포넌트 값을 따른다).
ROCKS_ENUM()
enum class BodyCollisionResponse : uint8 {
    Enabled = 0,
    Disabled = 1
};

} // namespace rocks
