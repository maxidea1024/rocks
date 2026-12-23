#pragma once

#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogCategory.h>

namespace rocks::net {

// 호스트와 진단 도구의 기록이다(Docs/Design/GameNetworking 10.5절).
inline constexpr LogCategory LogNet{"Net"};

} // namespace rocks::net
