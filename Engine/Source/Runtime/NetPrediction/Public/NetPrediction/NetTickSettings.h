#pragma once

#include <Base/Types.h>
#include <NetPrediction/NetInputGroup.h>
#include <NetPrediction/NetTickClock.h>

namespace rocks::net {

// 두 쪽의 tick을 맞추는 설정이다(Docs/Design/GameNetworking 9.17·9.18절, net.clock.*와
// net.input.*). 서버는 windowMs, intervalMs, maxRepeat를, 클라이언트는 나머지를 쓴다. windowMs는
// 둘이 같아야 하고 World를 열 때 읽는다. 나머지는 도는 동안 바꿔도 된다.
struct NetTickSettings {
    double margin = NetTickClockSettings{}.margin;
    double maxSpeedup = NetTickClockSettings{}.maxSpeedup;
    double maxSlowdown = NetTickClockSettings{}.maxSlowdown;
    uint32 jumpTicks = NetTickClockSettings{}.jumpTicks;
    uint32 windowMs = NetTickClockSettings{}.windowMs;
    // 서버가 Clock frame을 보내는 간격이다.
    uint32 intervalMs = 50;
    // 입력을 겹쳐 싣는 수다. 손실이 크면 두 배다(RedundancyAt).
    uint32 redundancy = 3;
    // 오지 않은 입력을 앞의 것으로 이어 쓰는 tick 수다. NetInputGroup::MostRepeat까지다.
    uint32 maxRepeat = NetInputGroup::DefaultMaxRepeat;

    // 최근 손실률이 2%를 넘으면 한 번에 여럿을 잃기 쉽다.
    uint32 RedundancyAt(double lossPercent) const noexcept {
        return lossPercent > 2.0 ? redundancy * 2 : redundancy;
    }

    NetTickClockSettings ClockAt(uint64 tickNs) const noexcept {
        return {.tickNs = tickNs,
                .margin = margin,
                .maxSpeedup = maxSpeedup,
                .maxSlowdown = maxSlowdown,
                .jumpTicks = jumpTicks,
                .windowMs = windowMs};
    }
};

} // namespace rocks::net
