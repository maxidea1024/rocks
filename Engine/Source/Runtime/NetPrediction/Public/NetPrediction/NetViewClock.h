#pragma once

#include <Base/Types.h>
#include <NetBase/NetTick.h>

namespace rocks::net {

// 이쪽이 조종하지 않는 것을 얼마나 뒤의 시각으로 보는지다(Docs/Design/GameNetworking 9.25절,
// net.interp.*).
struct NetInterpolationSettings {
    // 0이면 서버가 보내는 간격의 두 배다.
    uint32 minDelayMs = 0;
    // 0이면 보간하지 않고 받은 대로 바로 놓는다.
    uint32 maxDelayMs = 200;
    // 새 자리가 오지 않을 때 마지막 속도로 이어 가는 시간이다.
    uint32 maxExtrapolateMs = 100;
};

// 서버의 시간축에서 지금 보는 시각이다. tick이 끝난 자리에서 fraction만큼 더 갔다.
struct NetViewTime {
    NetTick tick;
    double fraction = 0.0; // [0, 1)

    bool IsValid() const noexcept {
        return tick.IsValid();
    }

    // other에서 여기까지의 tick 수다. 앞서면 음수다.
    double Since(NetTick other) const noexcept {
        return static_cast<double>(tick - other) + fraction;
    }

    double Since(const NetViewTime& other) const noexcept {
        return static_cast<double>(tick - other.tick) + (fraction - other.fraction);
    }

    // ticks가 음수면 그대로다.
    NetViewTime After(double ticks) const noexcept;
};

// 받은 State의 tick과 도착 시각에서 보는 시각을 정한다. 되도록 늦게 온 것도 제때 쓰이게 뒤처지고,
// 뒤로는 가지 않는다.
//
// 사용 예:
//   clock.OnState(tick, arrivalNs);                  // State를 읽을 때마다
//   clock.Update(tickNs, sendTicks, nowNs, settings); // frame마다, 받은 것을 놓기 앞에
//   if (clock.Time().IsValid()) { ... }
class ROCKS_NETPREDICTION_API NetViewClock {
public:
    // 지연은 서버가 이만큼 보내는 동안을 넘지 않는다. 밀린 자리를 두는 줄이 이보다 길다.
    static constexpr uint32 MaxDelaySends = 24;

    // 서버가 tick까지 돌린 것을 실은 State가 arrivalNs에 왔다. 이미 들은 tick이면 아무 일도 하지
    // 않는다.
    void OnState(NetTick tick, uint64 arrivalNs) noexcept;

    // tickNs는 지금의 시간 배율에서 tick 하나의 실제 길이이고, 멈췄으면 0이다. sendTicks는 서버가
    // 보내는 간격이다. tickNs가
    // 바뀌면 추정을 새로 모은다.
    void Update(uint64 tickNs, uint32 sendTicks, uint64 nowNs,
                const NetInterpolationSettings& settings) noexcept;

    // 아직 정하지 못했으면 IsValid가 거짓이다.
    const NetViewTime& Time() const noexcept {
        return time_;
    }

    // 지금 목표로 하는 지연이다(tick 단위). 진단에 쓴다.
    double DelayTicks() const noexcept {
        return delay_;
    }

private:
    static constexpr uint32 SampleCount = 64;
    static constexpr uint32 RecentCount = 8; // 모두 늦으면 서버가 tick을 버린 것이다

    struct Sample {
        NetTick tick;
        uint64 ns = 0;
    };

    // 표본이 말하는, atNs에 서버가 origin_에서 간 tick 수다.
    double OffsetOf(const Sample& sample) const noexcept;
    void Measure(uint32 sendTicks, const NetInterpolationSettings& settings) noexcept;
    void KeepNewest(uint32 count) noexcept;

    Sample samples_[SampleCount]; // 온 차례다. 마지막이 가장 새것이다
    uint32 count_ = 0;
    uint64 tickNs_ = 0;
    bool isPaused_ = false;
    uint64 updatedNs_ = 0;
    Sample origin_; // OffsetOf의 기준이다. 큰 수끼리 빼지 않게 한다
    double best_ = 0.0;
    double delay_ = 0.0;
    double most_ = 0.0; // 지연의 상한이다(tick)
    NetViewTime time_;
    bool isChanged_ = false; // 잰 뒤에 표본이 바뀌었다
};

} // namespace rocks::net
