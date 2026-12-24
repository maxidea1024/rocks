#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundOscilloscope.h"

#include "SoundAnalyzerTime.h"

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace {

constexpr uint32 HistoryWindows = 2;
// 짧은 창에서도 20 Hz 한 주기 안의 trigger를 찾는다. 더 앞의 것은 지금 소리가 아니다.
constexpr float MinSearchMs = 50.0f;

float FiniteOr(float value, float fallback) noexcept {
    return math::IsFinite(value) ? value : fallback;
}

bool Crosses(SoundScopeTrigger trigger, float threshold, float before, float now) noexcept {
    switch (trigger) {
    case SoundScopeTrigger::None:
        return false;
    case SoundScopeTrigger::Rising:
        return before < threshold && now >= threshold;
    case SoundScopeTrigger::Falling:
        return before > threshold && now <= threshold;
    }

    return false;
}

} // namespace

SoundOscilloscope::SoundOscilloscope(Allocator& allocator) noexcept : history_(allocator) {
}

Result<void> SoundOscilloscope::Reset(uint32 channels, uint32 sampleRate) noexcept {
    Clear();
    const uint32 capacity = FramesOf(MaxScopeWindowMs, sampleRate) * HistoryWindows;
    if (auto sized = history_.TryResize(static_cast<usize>(capacity) * channels); !sized) {
        return sized;
    }

    channels_ = channels;
    sampleRate_ = sampleRate;
    capacity_ = capacity;
    PlaceWindow();
    return Result<void>::Success();
}

void SoundOscilloscope::Clear() noexcept {
    channels_ = 0;
    sampleRate_ = 0;
    windowFrames_ = 0;
    oldest_ = 0;
    triggered_ = false;
    history_.Clear();
}

bool SoundOscilloscope::SetSettings(const SoundOscilloscopeSettings& settings) noexcept {
    SoundOscilloscopeSettings next = settings;
    next.windowMs = math::Clamp(FiniteOr(settings.windowMs, DefaultScopeWindowMs), MinScopeWindowMs,
                                MaxScopeWindowMs);
    next.threshold = math::Clamp(FiniteOr(settings.threshold, 0.0f), -1.0f, 1.0f);
    if (next == settings_) {
        return false;
    }

    settings_ = next;
    if (channels_ != 0) {
        PlaceWindow();
    }

    return true;
}

void SoundOscilloscope::Process(const float* const* samples, uint32 frames) noexcept {
    if (channels_ == 0) {
        return;
    }

    // 링보다 긴 묶음은 끝부분만 남는다.
    const uint32 skipped = frames > capacity_ ? frames - capacity_ : 0;
    for (uint32 channel = 0; channel < channels_; ++channel) {
        float* ring = history_.Data() + static_cast<usize>(channel) * capacity_;
        uint32 at = oldest_;
        for (uint32 frame = skipped; frame < frames; ++frame) {
            ring[at] = samples[channel][frame];
            at = at + 1 == capacity_ ? 0 : at + 1;
        }
    }

    oldest_ = (oldest_ + (frames - skipped)) % capacity_;
    PlaceWindow();
}

float SoundOscilloscope::Sample(uint32 channel, uint32 frame) const noexcept {
    return channel < channels_ && frame < windowFrames_ ? History(channel, start_ + frame) : 0.0f;
}

float SoundOscilloscope::History(uint32 channel, uint32 index) const noexcept {
    return history_[static_cast<usize>(channel) * capacity_ + (oldest_ + index) % capacity_];
}

Optional<uint32> SoundOscilloscope::FindTrigger() const noexcept {
    if (settings_.trigger == SoundScopeTrigger::None) {
        return {};
    }

    const uint32 newest = capacity_ - windowFrames_;
    const uint32 search =
        math::Min(newest, math::Max(windowFrames_, FramesOf(MinSearchMs, sampleRate_)));
    for (uint32 at = newest; at > newest - search; --at) {
        if (Crosses(settings_.trigger, settings_.threshold, History(0, at - 1), History(0, at))) {
            return at;
        }
    }

    return {};
}

void SoundOscilloscope::PlaceWindow() noexcept {
    windowFrames_ =
        math::Min(FramesOf(settings_.windowMs, sampleRate_), capacity_ / HistoryWindows);
    const Optional<uint32> trigger = FindTrigger();
    triggered_ = trigger.HasValue();
    start_ = trigger ? *trigger : capacity_ - windowFrames_;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
