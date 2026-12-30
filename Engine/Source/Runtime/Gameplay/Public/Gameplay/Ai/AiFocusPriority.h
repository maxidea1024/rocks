#pragma once

#include <Base/Types.h>

namespace rocks {

// AiController focus 칸 우선순위다(UE EAIFocusPriority — Docs/Design/EngineRuntime 39.3절). 값이
// 큰 칸이 먼저다. 게임은 Gameplay보다 큰 값을 써도 된다(칸 배열은 필요한 만큼 늘어난다).
struct AiFocusPriority {
    static constexpr uint8 Default = 0;
    // 경로 추종이 이동 방향을 둔다.
    static constexpr uint8 Move = 1;
    // 게임 코드 기본값이다.
    static constexpr uint8 Gameplay = 2;
};

} // namespace rocks
