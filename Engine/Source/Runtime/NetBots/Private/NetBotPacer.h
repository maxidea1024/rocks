#pragma once

#include <Base/Types.h>

namespace rocks::net {

// 스레드 하나가 자기 봇들을 언제 돌릴지 정한다. tick 하나를 NetBotPhases조로 나눠 고르게 편다.
// 시각은 부르는 쪽이 넣는다.
inline constexpr uint32 NetBotPhases = 8;

struct NetBotTurn {
    // 1부터 센다. 밀려서 건너뛴 것도 센다.
    uint64 tick = 0;
    uint32 phase = 0;
    // 돌았어야 할 때보다 이만큼 늦었다. 건너뛰기 전의 값이다.
    uint64 lateNs = 0;
    // 늦음이 간격의 절반을 넘는다. 건너뛴 뒤의 차례를 기준으로 한다.
    bool isLate = false;
    // 앞에서 통째로 건너뛴 tick의 수다.
    uint64 skippedTicks = 0;
};

class NetBotPacer {
public:
    // tickRate는 0이 아니다.
    NetBotPacer(uint64 startNs, uint32 tickRate) noexcept : startNs_(startNs), tickRate_(tickRate) {
    }

    // 다음 차례의 시각이다.
    uint64 NextNs() const noexcept {
        return At(turn_);
    }

    // 다음 차례를 꺼낸다. nowNs는 NextNs() 이상이다. 한 간격 넘게 밀렸으면 밀린 tick을 버린다.
    // 몰아서 돌면 서버가 실제로 없는 몰림을 본다.
    NetBotTurn Take(uint64 nowNs) noexcept {
        NetBotTurn turn;
        const uint64 intervalNs = SecondNs / tickRate_;
        turn.lateNs = nowNs - NextNs();
        turn.skippedTicks = turn.lateNs / intervalNs;
        turn_ += turn.skippedTicks * NetBotPhases;
        turn.isLate = nowNs > NextNs() + intervalNs / 2;
        turn.tick = turn_ / NetBotPhases + 1;
        turn.phase = static_cast<uint32>(turn_ % NetBotPhases);
        ++turn_;
        return turn;
    }

private:
    static constexpr uint64 SecondNs = 1'000'000'000;

    // 간격을 더해 가면 나머지가 쌓여 tick rate가 어긋난다. 초마다 맞춘다.
    uint64 At(uint64 turn) const noexcept {
        const uint64 perSecond = uint64{tickRate_} * NetBotPhases;
        return startNs_ + turn / perSecond * SecondNs + turn % perSecond * SecondNs / perSecond;
    }

    uint64 startNs_ = 0;
    uint64 turn_ = 0;
    uint32 tickRate_ = 0;
};

} // namespace rocks::net
