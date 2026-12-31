#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// ShellTryoutHost::RunInEverySession이 게임과 함께 주는, 그 게임의 세션이다(Docs/Design/RocksStrata
// 57.4절).
struct ShellTryoutSession {
    // 에디터가 켜져 있는 동안 다시 쓰지 않는 번호다. 0은 쓰지 않는다. 게임의 핸들을 기억할 때 함께
    // 둔다. 새 게임의 Engine이 끝난 게임과 같은 주소에 있을 수 있어 주소로는 구별하지 못한다.
    uint32 id = 0;
    // 플레이어의 번호(0부터)와, 함께 시작한 플레이어의 수다.
    int32 player = 0;
    int32 playerCount = 1;
    // 게임이 멈춰 있는지다. 이때 게임에 한 일은 다시 돌거나 한 프레임을 갈 때 듣는다.
    bool isPaused = false;
};

} // namespace rocks::editor
