#pragma once

#include <NetBase/NetAddress.h>
#include <NetLoad/NetLoadRun.h>

namespace rocks::launch {
class ApplicationContext;
} // namespace rocks::launch

// 부하 장면의 서버를 실제 시계로 띄운다(Docs/Design/GameNetworking 7.59절). 끝내라고 할 때까지
// 돌아오지 않는다. exitsOnInputEnd면 표준 입력이 끝나도 끝낸다. 프로세스의 종료 코드를 돌려준다.
int ServeScene(rocks::launch::ApplicationContext& context, const rocks::net::NetLoadDesc& load,
               const rocks::net::NetAddress& address, bool exitsOnInputEnd) noexcept;
