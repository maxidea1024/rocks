#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 실행 중 navmesh 갱신 방식이다(Docs/Design/Navigation 2.5절 — UE ERuntimeGenerationType).
// Editor World는 설정과 상관없이 Dynamic이다(편집기 자동 갱신).
// - Static: Game·Tryout World는 BeginPlay에 한 번 짓고 바뀜을 받지 않는다.
// - DynamicModifiersOnly: 동적 장애물·NavModifierVolume 바뀜만 다시 짓는다.
// - Dynamic: 형상·장애물·volume 바뀜을 모두 다시 짓는다.
ROCKS_ENUM()
enum class NavRuntimeGeneration : uint8 {
    Static,
    DynamicModifiersOnly,
    Dynamic
};

} // namespace rocks
