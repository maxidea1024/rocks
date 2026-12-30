#pragma once

#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogCategory.h>

namespace rocks::net {

// 게임과 세션의 연결이다: 듣기, 접속, 월드 열기, 로그인.
inline constexpr LogCategory LogNetGame{"NetGame"};

// 운영자의 행동이다: 서버에서 돌린 콘솔 줄, 추방.
inline constexpr LogCategory LogNetAudit{"NetAudit"};

} // namespace rocks::net
