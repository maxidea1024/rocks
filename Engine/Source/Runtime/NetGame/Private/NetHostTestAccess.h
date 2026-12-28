#pragma once

#include "NetWorldReceiver.h"

#include <NetGame/NetHost.h>

// 시험이 접속한 World가 읽는 에셋의 답을 정하는 모듈 내부 접근점이다(Docs/Design/GameNetworking
// 6.66절). 쿠킹한 에셋 없이 읽는 중과 실패를 만들려면 여기뿐이므로, Tests/ 소스만 include한다(정책
// 검사 test-access-include).
namespace rocks::net::detail {

struct NetHostTestAccess {
    // 접속한 World가 있을 때 부른다. source는 그 World가 끝날 때까지 있어야 한다.
    static void SetPrefabSource(NetHost& host, NetPrefabSource& source) noexcept {
        host.receiver_->SetPrefabSource(source);
    }
};

} // namespace rocks::net::detail
