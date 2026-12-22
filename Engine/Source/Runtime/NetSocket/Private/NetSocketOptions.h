#pragma once

#include <NetSocket/NetSocket.h>

#include "SocketApi.h"

namespace rocks::net {

// desc의 broadcast와 multicast 설정을 묶인 소켓에 건다. 게임 통신에는 필요 없는 기능이므로 실패는
// 로그에만 남긴다.
void ApplyLanOptions(NativeSocket socket, int family, const NetSocketDesc& desc) noexcept;

} // namespace rocks::net
