#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundAnalyzers.h"

#include <Audio/Decibels.h>
#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace {

// 화면의 바닥(-60 dB)보다 충분히 낮다.
constexpr float SilentDecibels = -80.0f;

} // namespace

SoundAnalyzers::SoundAnalyzers(Allocator& allocator) noexcept
    : meter_(allocator), oscilloscope_(allocator), spectrum_(allocator) {
}

Result<void> SoundAnalyzers::Reset(uint32 channels, uint32 sampleRate) noexcept {
    ++revision_;
    channels_ = channels;
    Result<void> ready = meter_.Reset(channels, sampleRate);
    if (ready) {
        ready = oscilloscope_.Reset(channels, sampleRate);
    }

    if (ready) {
        ready = spectrum_.Reset(channels, sampleRate);
    }

    if (!ready) {
        Clear();
    }

    return ready;
}

void SoundAnalyzers::Clear() noexcept {
    ++revision_;
    channels_ = 0;
    meter_.Clear();
    oscilloscope_.Clear();
    spectrum_.Clear();
}

void SoundAnalyzers::Process(float* const* samples, uint32 frames) noexcept {
    if (channels_ == 0 || frames == 0) {
        return;
    }

    for (uint32 channel = 0; channel < channels_; ++channel) {
        for (uint32 frame = 0; frame < frames; ++frame) {
            // 한 번 들어온 NaN은 평활 값에 계속 남는다.
            if (!math::IsFinite(samples[channel][frame])) {
                samples[channel][frame] = 0.0f;
            }
        }
    }

    ++revision_;
    meter_.Process(samples, frames);
    oscilloscope_.Process(samples, frames);
    if (analyzesSpectrum_) {
        spectrum_.Process(samples, frames);
    }
}

void SoundAnalyzers::SetScopeSettings(const SoundOscilloscopeSettings& settings) noexcept {
    if (oscilloscope_.SetSettings(settings)) {
        ++revision_;
    }
}

void SoundAnalyzers::SetAnalyzesSpectrum(bool analyzes) noexcept {
    if (analyzes != analyzesSpectrum_) {
        ++revision_;
        analyzesSpectrum_ = analyzes;
        spectrum_.Restart();
    }
}

bool SoundAnalyzers::IsSilent() const noexcept {
    const float floor = audio::DecibelsToLinear(SilentDecibels);
    for (const SoundMeterLevel& level : meter_.Levels()) {
        if (level.heldPeak > floor || level.peak > floor || level.rms > floor) {
            return false;
        }
    }

    for (const float band : spectrum_.Bands()) {
        if (band > floor) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
