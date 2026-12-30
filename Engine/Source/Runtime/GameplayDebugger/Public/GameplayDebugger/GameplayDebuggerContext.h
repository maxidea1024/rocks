#pragma once

#include <Core/Math/Vector3.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 항목이 보고서를 채울 때 받는 문맥이다(Docs/Design/GameplayDebugger 3.2절). 항목은 World를 고치지
// 않는다. 그 호출 동안만 유효하다.
struct GameplayDebuggerContext {
    World& world;
    // 디버거를 켠 플레이어의 PlayerController다.
    ObjectHandle player;
    // 그 플레이어가 조종하는 Pawn이다. 없으면 null이다.
    ObjectHandle playerPawn;
    // 보고 있는 Actor다. 설명의 needsTarget이 거짓인 항목에서는 null일 수 있다.
    ObjectHandle target;
    // 그 플레이어의 시점이다. 방향은 길이가 1이다.
    Vec3d viewLocation;
    Vec3d viewDirection;
};

} // namespace rocks
