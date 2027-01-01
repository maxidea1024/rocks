#include <NetTransport/NetRateController.h>

#include <NetBase/NetTime.h>

namespace rocks::net {
namespace {

constexpr double RateLossThresholdPercent = 5.0;
// 1초에 이보다 적게 보낸 연결의 손실률은 우연이다(keep-alive 넷 가운데 하나가 25%다).
constexpr uint32 RateMinimumLossSamples = 10;
constexpr uint64 RateMinimumDelayRiseNs = 50'000'000;
constexpr uint64 RateClearNs = 2'000'000'000;
constexpr uint64 RateLowerNumerator = 85;
constexpr uint64 RateLowerDenominator = 100;
constexpr uint32 RateRaiseDivisor = 20;

} // namespace

bool NetRateController::IsCongested(const NetRateSample& sample) noexcept {
    if (sample.lossSampleCount >= RateMinimumLossSamples &&
        sample.lossPercent > RateLossThresholdPercent) {
        return true;
    }

    const uint64 half = sample.minimumRttNs / 2;
    const uint64 rise = half > RateMinimumDelayRiseNs ? half : RateMinimumDelayRiseNs;
    return sample.smoothedRttNs > sample.minimumRttNs + rise;
}

void NetRateController::Reset(const NetRateLimits& limits, uint64 nowNs) noexcept {
    limits_ = limits;
    limits_.minimum = limits.minimum < limits.maximum ? limits.minimum : limits.maximum;
    rate_ = limits_.maximum;
    nextNs_ = nowNs + NetMsToNs(limits_.intervalMs);
    clearSinceNs_ = nowNs;
}

NetRateChange NetRateController::Evaluate(const NetRateSample& sample, uint64 nowNs) noexcept {
    nextNs_ = nowNs + NetMsToNs(limits_.intervalMs);
    const uint32 before = rate_;
    if (IsCongested(sample)) {
        clearSinceNs_ = nowNs;
        const uint32 lowered =
            static_cast<uint32>(uint64{rate_} * RateLowerNumerator / RateLowerDenominator);
        rate_ = lowered > limits_.minimum ? lowered : limits_.minimum;
        return rate_ != before ? NetRateChange::Lowered : NetRateChange::None;
    }

    if (nowNs < clearSinceNs_ + RateClearNs) {
        return NetRateChange::None;
    }

    const uint32 room = limits_.maximum - rate_;
    const uint32 step = limits_.maximum / RateRaiseDivisor;
    rate_ += step < room ? step : room;
    return rate_ != before ? NetRateChange::Raised : NetRateChange::None;
}

NetRateChange NetRateController::Restore(uint32 bytesPerSecond) noexcept {
    const uint32 target = bytesPerSecond < limits_.maximum ? bytesPerSecond : limits_.maximum;
    if (target <= rate_) {
        return NetRateChange::None;
    }

    rate_ = target;
    return NetRateChange::Raised;
}

} // namespace rocks::net
