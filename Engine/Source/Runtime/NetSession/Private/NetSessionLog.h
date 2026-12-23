#pragma once

#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogCategory.h>

namespace rocks::net {

// 접속 요청, 검증, 거절이다(Docs/Design/GameNetworking 10.5절).
inline constexpr LogCategory LogNetSession{"NetSession"};

} // namespace rocks::net
