#include <NetTransport/NetRttEstimator.h>

namespace rocks::net {
namespace {

// 최솟값은 이 길이의 구간 둘로 잰다.
constexpr uint64 RttMinimumWindowNs = 5'000'000'000;
constexpr uint64 RttMinimumLossDelayNs = 20'000'000;
// 상대의 ACK 지연과 확인에 걸린 시간도 구간 둘로 잰다. 이보다 긴 지연은 tick이 아니라 사라진 ACK
// 때문이다.
constexpr uint64 PeerDelayWindowNs = 10'000'000'000;
constexpr uint64 PeerDelayLimitNs = 125'000'000;
// 회선이 끊겼다 이어지면 확인이 아주 늦다. 그것이 진짜 손실을 오래 가리지 않게 한다.
constexpr uint64 ConfirmationLimitNs = 1'000'000'000;
constexpr uint64 ForgottenLimitNs = 10'000'000'000;

} // namespace

void NetRttEstimator::RecentMaximum::Add(uint64 value, uint64 nowNs, uint64 windowNs) noexcept {
    if (nowNs >= startNs + windowNs) {
        previous = nowNs < startNs + windowNs * 2 ? current : 0;
        current = 0;
        startNs = nowNs;
    }

    current = value > current ? value : current;
}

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
    peerDelay_.Add(delayNs < PeerDelayLimitNs ? delayNs : PeerDelayLimitNs, nowNs,
                   PeerDelayWindowNs);
}

void NetRttEstimator::AddConfirmation(uint64 elapsedNs, uint64 nowNs) noexcept {
    const uint64 limit = smoothedNs_ + ConfirmationLimitNs;
    confirmation_.Add(elapsedNs < limit ? elapsedNs : limit, nowNs, PeerDelayWindowNs);
}

void NetRttEstimator::AddForgottenArrival(uint64 nowNs) noexcept {
    const uint64 doubled = LossDelayNs(0) * 2;
    confirmation_.Add(doubled < ForgottenLimitNs ? doubled : ForgottenLimitNs, nowNs,
                      PeerDelayWindowNs);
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
    const auto withMargin = [](uint64 valueNs) noexcept { return valueNs + valueNs / 4; };
    const uint64 scaled = withMargin(smoothedNs_);
    const uint64 base = scaled > RttMinimumLossDelayNs ? scaled : RttMinimumLossDelayNs;
    const uint64 seen = peerDelay_.Value();
    const uint64 expected = base + variationNs_ * 4 + (seen > ackDelayNs ? seen : ackDelayNs);
    const uint64 confirmed = withMargin(confirmation_.Value());
    return expected > confirmed ? expected : confirmed;
}

} // namespace rocks::net
