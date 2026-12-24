#pragma once

#include <Base/Types.h>

namespace rocks::net {

// 이 프로세스에서 객체가 맡은 역할이다(Docs/Design/GameNetworking 6.14절).
enum class NetRole : uint8 {
    None,        // 복제되지 않는 객체, 또는 단독 실행
    Authority,   // 상태를 정하는 쪽
    Controlling, // 이 클라이언트가 조종하고 예측하는 객체
    Observing,   // 서버의 상태를 받아 보여 주기만 하는 객체
};

} // namespace rocks::net
