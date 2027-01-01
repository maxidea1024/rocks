#pragma once

#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogCategory.h>

namespace rocks::net {

// 운영 지표의 묶음이다. 한 줄이 JSON 하나다(Docs/Design/GameNetworking 7.57절).
inline constexpr LogCategory LogNetMetrics{"NetMetrics"};

} // namespace rocks::net
