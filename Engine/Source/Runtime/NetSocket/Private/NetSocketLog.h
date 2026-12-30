#pragma once

#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogCategory.h>

namespace rocks::net {

// 소켓 열기와 OS 오류, 주소 차단이다(Docs/Design/GameNetworking 10.5절).
inline constexpr LogCategory LogNetSocket{"NetSocket"};

} // namespace rocks::net
