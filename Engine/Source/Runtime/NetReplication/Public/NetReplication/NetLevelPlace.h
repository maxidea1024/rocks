#pragma once

#include <Base/Types.h>

namespace rocks::net {

// 인스턴스로 올린 레벨을 놓은 자리다. 두 쪽이 같은 자리에 올렸는지를 견줄 때만 쓴다
// (Docs/Design/GameNetworking 6.50절).
struct NetLevelPlace {
    double location[3] = {}; // cm
    double rotation[4] = {0.0, 0.0, 0.0, 1.0};
    double scale[3] = {1.0, 1.0, 1.0};
};

// 레벨의 구성원에 준 이어진 번호다. generation이 모두 같다.
struct NetLevelRun {
    uint32 first = 0;
    uint32 length = 0;
    uint8 generation = 0;
};

} // namespace rocks::net
