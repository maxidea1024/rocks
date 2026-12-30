#pragma once

#include <Base/Types.h>

namespace rocks {

// skinned 메시 소켓·본 변환을 돌려줄 좌표계다(Docs/Design/EngineRuntime 38.6절, UE
// ERelativeTransformSpace).
enum class SocketSpace : uint8 {
    // 월드다.
    World = 0,
    // 소유 Actor root 기준이다(root가 없으면 World).
    Actor = 1,
    // 컴포넌트 기준이다.
    Component = 2,
    // 소켓이면 붙은 본 기준(소켓 local), 본이면 부모 본 기준이다.
    ParentBone = 3
};

} // namespace rocks
