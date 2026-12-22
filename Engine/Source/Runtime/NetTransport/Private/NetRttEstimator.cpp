#include <NetTransport/NetRttEstimator.h>

namespace rocks::net {
namespace {

// 최솟값은 이 길이의 구간 둘로 잰다.
constexpr uint64 RttMinimumWindowNs = 5'000'000'000;
constexpr uint64 RttMinimumLossDelayNs = 20'000'000;
// 상대의 ACK 지연도 구간 둘로 잰다. 이보다 긴 값은 tick이 아니라 사라진 ACK 때문이다.
constexpr uint64 PeerDelayWindowNs = 10'000'000'000;
constexpr uint64 PeerDelayLimitNs = 125'000'000;

} // namespace

void NetRttEstimator::AddSample(uint64 sentNs, uint64 receivedNs, uint64 delayNs) noexcept {
    const uint64 elapsed = receivedNs > sentNs ? receivedNs - sentNs : 1;
    const uint64 sample = delayNs < elapsed ? elapsed - delayNs : elapsed;
    if (!hasSample_) {
        hasSample_ = true;
        smoothedNs_ = sample;
        variationNs_ = sample / 2;
        windowStartNs_ = receivedNs;
        currentMinimumNs_ = sample;
        previousMinimumNs_ = 0;
        return;
    }

    const uint64 difference = sample > smoothedNs_ ? sample - smoothedNs_ : smoothedNs_ - sample;
    variationNs_ = (variationNs_ * 3 + difference) / 4;
    smoothedNs_ = (smoothedNs_ * 7 + sample) / 8;
    if (receivedNs >= windowStartNs_ + RttMinimumWindowNs) {
        // 구간 하나를 통째로 건너뛰었으면 이전 구간의 값도 오래된 것이다.
        previousMinimumNs_ =
            receivedNs < windowStartNs_ + RttMinimumWindowNs * 2 ? currentMinimumNs_ : 0;
        currentMinimumNs_ = sample;
        windowStartNs_ = receivedNs;
    } else if (sample < currentMinimumNs_) {
        currentMinimumNs_ = sample;
    }
}

void NetRttEstimator::AddPeerDelay(uint64 delayNs, uint64 nowNs) noexcept {
    if (nowNs >= delayWindowNs_ + PeerDelayWindowNs) {
        previousDelayNs_ = nowNs < delayWindowNs_ + PeerDelayWindowNs * 2 ? currentDelayNs_ : 0;
        currentDelayNs_ = 0;
        delayWindowNs_ = nowNs;
    }

    const uint64 delay = delayNs < PeerDelayLimitNs ? delayNs : PeerDelayLimitNs;
    currentDelayNs_ = delay > currentDelayNs_ ? delay : currentDelayNs_;
}

void NetRttEstimator::Reset() noexcept {
    *this = NetRttEstimator();
}

uint64 NetRttEstimator::MinimumNs() const noexcept {
    if (!hasSample_) {
        return smoothedNs_;
    }

    return previousMinimumNs_ != 0 && previousMinimumNs_ < currentMinimumNs_ ? previousMinimumNs_
                                                                             : currentMinimumNs_;
}

uint64 NetRttEstimator::LossDelayNs(uint64 ackDelayNs) const noexcept {
    const uint64 scaled = smoothedNs_ + smoothedNs_ / 4;
    const uint64 base = scaled > RttMinimumLossDelayNs ? scaled : RttMinimumLossDelayNs;
    const uint64 seen = currentDelayNs_ > previousDelayNs_ ? currentDelayNs_ : previousDelayNs_;
    return base + variationNs_ * 4 + (seen > ackDelayNs ? seen : ackDelayNs);
}

} // namespace rocks::net
