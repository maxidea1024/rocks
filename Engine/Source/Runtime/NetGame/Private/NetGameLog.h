#pragma once

#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogCategory.h>

namespace rocks::net {

// 게임과 세션의 연결이다: 듣기, 접속, 월드 열기, 로그인.
inline constexpr LogCategory LogNetGame{"NetGame"};

} // namespace rocks::net
