#pragma once

#include <Base/Types.h>

namespace rocks::net {

// 왕복 시간의 평활값·편차·최솟값이다(RFC 6298의 계수, Docs/Design/GameNetworking 3.4절).
class ROCKS_NETTRANSPORT_API NetRttEstimator {
public:
    // sentNs에 보낸 패킷의 ACK를 receivedNs에 받았고 상대가 delayNs 동안 쥐고 있었다. 상대가 알린
    // 지연이 왕복 시간보다 길면(틀린 값) 빼지 않는다.
    void AddSample(uint64 sentNs, uint64 receivedNs, uint64 delayNs) noexcept;

    // 상대가 ACK를 쥐고 있던 시간 하나를 기억한다. 상대는 자기 tick에만 보내므로 약속한 ACK
    // 지연보다 길 수 있다(20 Hz 서버면 50 ms).
    void AddPeerDelay(uint64 delayNs, uint64 nowNs) noexcept;

    // 경로가 바뀌면 처음부터 다시 잰다.
    void Reset() noexcept;

    bool HasSample() const noexcept {
        return hasSample_;
    }

    // 표본이 없으면 어림한 처음 값이다.
    uint64 SmoothedNs() const noexcept {
        return smoothedNs_;
    }

    uint64 VariationNs() const noexcept {
        return variationNs_;
    }

    // 최근 5–10초의 최솟값이다. 표본이 없으면 SmoothedNs와 같다.
    uint64 MinimumNs() const noexcept;

    // ACK되지 않은 패킷을 손실로 볼 때까지의 시간이다. ackDelayNs는 상대가 ACK를 미룰 수 있는
    // 시간이다. 최근에 본 것이 더 길면 그것을 쓴다.
    uint64 LossDelayNs(uint64 ackDelayNs) const noexcept;

private:
    static constexpr uint64 InitialRttNs = 250'000'000;

    uint64 smoothedNs_ = InitialRttNs;
    uint64 variationNs_ = InitialRttNs / 2;
    uint64 windowStartNs_ = 0;
    uint64 currentMinimumNs_ = 0;
    uint64 previousMinimumNs_ = 0; // 0이면 이전 구간이 없다
    uint64 delayWindowNs_ = 0;
    uint64 currentDelayNs_ = 0; // 이번 구간에서 상대가 가장 오래 쥐고 있던 시간
    uint64 previousDelayNs_ = 0;
    bool hasSample_ = false;
};

} // namespace rocks::net
