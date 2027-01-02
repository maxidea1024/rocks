#pragma once

#include <Base/Types.h>

namespace rocks {

// RPC를 부른 때다(Docs/Design/GameNetworking 9.26절). 게임 코드는 RpcContext::Time()으로 읽는다.
//
// 네트워크로 온 Server RPC면 보낸 쪽이 말한 값이다. 서버가 앞선 쪽은 잘랐지만 지난 쪽은
// 그대로이므로, 판정에 쓸 때는 받아 줄 만큼만 거슬러 올라간다.
struct RpcTime {
    // 부른 때의 tick이다(NetTick의 값). 0이면 모른다. 그러면 나머지도 0이다.
    uint64 tick = 0;
    // 그 tick에서 다음 tick까지 간 만큼이다. 0 이상 1 미만이다.
    float fraction = 0.0F;
    // 그때 화면에 보던, 자기가 조종하지 않는 객체의 tick과 진행률이다. 0이면 모른다.
    uint64 viewTick = 0;
    float viewFraction = 0.0F;

    // 서버의 tick을 그대로 보는 쪽이 부른 것이다.
    static constexpr RpcTime At(uint64 tick) noexcept {
        return {.tick = tick, .viewTick = tick};
    }

    friend constexpr bool operator==(const RpcTime& left, const RpcTime& right) noexcept = default;
};

} // namespace rocks
