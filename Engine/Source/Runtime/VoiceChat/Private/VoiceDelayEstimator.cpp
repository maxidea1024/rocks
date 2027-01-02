#include <VoiceChat/VoiceDelayEstimator.h>

#include <VoiceChat/VoicePacket.h>

namespace rocks::voicechat {

namespace {

constexpr int64 EstimatorMillisecond = 1'000'000;
constexpr int64 FrameNanoseconds = VoiceFrameMilliseconds * EstimatorMillisecond;
// 상대 지연이 이보다 크게 뛰면 편차가 아니라 새로 시작한 것이다.
constexpr int64 RestartNanoseconds = 1'000 * EstimatorMillisecond;
// 이보다 오래 쉬면 두 시계의 차이가 편차로 보인다. 앞의 표본을 버린다.
constexpr uint64 MaxGapNanoseconds = 5'000 * static_cast<uint64>(EstimatorMillisecond);
constexpr uint32 MinSamples = 20;
constexpr uint32 PercentileNumerator = 95;
constexpr uint32 PercentileDenominator = 100;
// 편차를 세는 1 ms 칸의 수다. 마지막 칸은 그 이상이다.
constexpr uint32 BinCount = 512;

} // namespace

void VoiceDelayEstimator::Add(uint16 frame, uint64 arrivalNanoseconds) noexcept {
    const bool longGap =
        arrivalNanoseconds > lastArrival_ && arrivalNanoseconds - lastArrival_ > MaxGapNanoseconds;
    lastArrival_ = arrivalNanoseconds;
    if (count_ == 0 || longGap) {
        Restart(frame, arrivalNanoseconds);
        return;
    }

    const int16 step =
        static_cast<int16>(static_cast<uint16>(frame - static_cast<uint16>(lastFrame_)));
    const int64 unwrapped = lastFrame_ + step;
    const int64 delay =
        static_cast<int64>(arrivalNanoseconds - origin_) - unwrapped * FrameNanoseconds;
    const int64 jump = delay - lastDelay_;
    if (jump > RestartNanoseconds || jump < -RestartNanoseconds) {
        Restart(frame, arrivalNanoseconds);
        return;
    }

    lastFrame_ = unwrapped;
    lastDelay_ = delay;
    delays_[cursor_] = delay;
    cursor_ = (cursor_ + 1) % HistorySize;
    count_ = count_ < HistorySize ? count_ + 1 : count_;
    Recompute();
}

void VoiceDelayEstimator::Restart(uint16 frame, uint64 arrivalNanoseconds) noexcept {
    // 목표는 이어 쓴다. 표본이 모일 때까지 앞의 연결 상태가 가장 나은 짐작이다.
    origin_ = arrivalNanoseconds;
    lastFrame_ = frame;
    lastDelay_ = -static_cast<int64>(frame) * FrameNanoseconds;
    delays_[0] = lastDelay_;
    cursor_ = 1;
    count_ = 1;
}

void VoiceDelayEstimator::Recompute() noexcept {
    if (count_ < MinSamples) {
        return;
    }

    int64 smallest = delays_[0];
    for (uint32 index = 1; index < count_; ++index) {
        smallest = delays_[index] < smallest ? delays_[index] : smallest;
    }

    uint16 bins[BinCount] = {};
    for (uint32 index = 0; index < count_; ++index) {
        const int64 milliseconds =
            (delays_[index] - smallest + EstimatorMillisecond - 1) / EstimatorMillisecond;
        ++bins[milliseconds < BinCount ? static_cast<uint32>(milliseconds) : BinCount - 1];
    }

    const uint32 wanted =
        (count_ * PercentileNumerator + PercentileDenominator - 1) / PercentileDenominator;
    uint32 seen = 0;
    uint32 spread = 0;
    for (uint32 bin = 0; bin < BinCount; ++bin) {
        seen += bins[bin];
        if (seen >= wanted) {
            spread = bin;
            break;
        }
    }

    const uint32 frames = (spread + VoiceFrameMilliseconds - 1) / VoiceFrameMilliseconds;
    target_ = (frames + 1) * VoiceFrameMilliseconds;
}

} // namespace rocks::voicechat
