#include "DelayEffect.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

// delay 효과다(Docs/Design/AudioSystem 3.47.4절 — UE SubmixEffectDelay.cpp·Delay.cpp 167–337).
namespace rocks::audio {

namespace {

// ms → s 배율이다.
constexpr float DelayMillisecondsPerSecond = 1000.0f;

} // namespace

uint32 DelayEffect::CapacityFor(float maximumDelayMs, uint32 sampleRate) noexcept {
    // UE FDelay::Init: AudioBufferSize = (int32)(InBufferLengthSec · fs) + 1.
    const float seconds = maximumDelayMs / DelayMillisecondsPerSecond;
    return static_cast<uint32>(seconds * static_cast<float>(sampleRate)) + 1;
}

DelayEffect::DelayEffect(Allocator& allocator, float* memory, uint32 capacity, uint32 sampleRate,
                         uint32 channels, const DelayEffectParams& params) noexcept
    : allocator_(allocator), memory_(memory), capacity_(capacity), sampleRate_(sampleRate),
      channels_(channels), maximumDelayMs_(params.maximumDelayMs) {
    Reset();
    interpolationFrames_ = static_cast<uint32>(
        static_cast<float>(sampleRate_) * (params.interpolationMs / DelayMillisecondsPerSecond));
    // 첫 값은 바로 둔다(UE FLinearEase 첫 SetValue).
    Target(params.delayMs, true);
}

DelayEffect::~DelayEffect() {
    if (memory_ != nullptr) {
        const Result<void> released = allocator_.Deallocate(memory_);
        ROCKS_ASSERT(released);
        (void)released;
    }
}

void DelayEffect::SetParameters(const AudioEffectParams& params) noexcept {
    ROCKS_ASSERT(params.kind == AudioEffectKind::Delay);
    interpolationFrames_ =
        static_cast<uint32>(static_cast<float>(sampleRate_) *
                            (params.delay.interpolationMs / DelayMillisecondsPerSecond));
    // 목표가 바뀌었을 때만 지금 값에서 다시 옮긴다(UE는 값이 바뀐 갱신에서만 SetValue).
    if (math::Clamp(params.delay.delayMs, MinDelayMs, maximumDelayMs_) != targetMs_) {
        Target(params.delay.delayMs, false);
    }
}

void DelayEffect::Target(float delayMs, bool immediate) noexcept {
    // 길이는 [MinDelayMs, 최대]다(UE SetDelayLineLength).
    const float clamped = math::Clamp(delayMs, MinDelayMs, maximumDelayMs_);
    startMs_ = currentMs_;
    targetMs_ = clamped;
    tick_ = 0;
    duration_ = immediate ? 0 : interpolationFrames_;
    if (duration_ == 0) {
        currentMs_ = clamped;
        startMs_ = clamped;
    }
}

float DelayEffect::NextDelayFrames() noexcept {
    // frame마다 한 번 옮기고 마지막 frame에서 목표에 닿는다(UE는 채널마다 진행하고 목표에 닿지
    // 않는다 — 07장).
    if (tick_ < duration_) {
        ++tick_;
        currentMs_ = tick_ == duration_
                         ? targetMs_
                         : startMs_ + (targetMs_ - startMs_) * static_cast<float>(tick_) /
                                          static_cast<float>(duration_);
    }

    const float frames = currentMs_ * static_cast<float>(sampleRate_) / DelayMillisecondsPerSecond;
    return math::Clamp(frames, 0.0f, static_cast<float>(capacity_ - 1));
}

void DelayEffect::Process(const PlanarConstView& input, const PlanarConstView* key,
                          const PlanarView& output) noexcept {
    (void)key;
    ROCKS_ASSERT(input.channelCount == channels_ && output.channelCount == channels_ &&
                 input.frameCount == output.frameCount);
    for (uint32 frame = 0; frame < output.frameCount; ++frame) {
        const float delayFrames = NextDelayFrames();
        const uint32 whole = static_cast<uint32>(delayFrames);
        const float fraction = delayFrames - static_cast<float>(whole);
        // 읽기 위치 = 쓰기 − ⌊d⌋, 그 앞 칸과 Lerp(y[n], y[n−1], frac)다(UE FDelay::Read).
        const uint32 read =
            writeIndex_ >= whole ? writeIndex_ - whole : writeIndex_ + capacity_ - whole;
        const uint32 previous = read == 0 ? capacity_ - 1 : read - 1;
        for (uint32 channel = 0; channel < channels_; ++channel) {
            float* line = memory_ + static_cast<usize>(channel) * capacity_;
            line[writeIndex_] = input.channels[channel][frame];
            const float current = line[read];
            output.channels[channel][frame] = current + fraction * (line[previous] - current);
        }

        writeIndex_ = writeIndex_ + 1 == capacity_ ? 0 : writeIndex_ + 1;
    }
}

uint32 DelayEffect::TailHoldFrames() const noexcept {
    const float longest = currentMs_ > targetMs_ ? currentMs_ : targetMs_;
    // 분수 지연은 다음 칸까지 읽으므로 하나를 더한다.
    return static_cast<uint32>(longest * static_cast<float>(sampleRate_) /
                               DelayMillisecondsPerSecond) +
           1;
}

void DelayEffect::Reset() noexcept {
    const usize floats = static_cast<usize>(channels_) * capacity_;
    for (usize index = 0; index < floats; ++index) {
        memory_[index] = 0.0f;
    }

    writeIndex_ = 0;
    // 옮기던 길이도 끝낸다(지울 소리와 이을 것이 없다).
    Target(targetMs_, true);
}

} // namespace rocks::audio
