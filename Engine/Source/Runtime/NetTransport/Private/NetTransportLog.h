#pragma once

#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogCategory.h>

namespace rocks::net {

// 연결의 상태 변화, 종료 사유와 이벤트 이력이다(Docs/Design/GameNetworking 10.5절).
inline constexpr LogCategory LogNetConn{"NetConn"};

} // namespace rocks::net
