#pragma once

#include <Base/Types.h>

namespace rocks::net {

// 연결 하나가 올려 둘 수 있는 레벨의 수다. 넘으면 위반이다.
inline constexpr uint32 NetMaxLoadedLevels = 16'384;

// 레벨에 놓인 객체의 복제가 어떻게 끝났는지다.
enum class NetMemberEnd : uint8 {
    None,
    Destroyed,
    Detached, // 받는 쪽의 객체는 남는다
};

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
