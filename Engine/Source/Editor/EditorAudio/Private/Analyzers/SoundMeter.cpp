#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundMeter.h"

#include "SoundAnalyzerTime.h"

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

SoundMeter::SoundMeter(Allocator& allocator) noexcept : channels_(allocator), levels_(allocator) {
}

Result<void> SoundMeter::Reset(uint32 channels, uint32 sampleRate) noexcept {
    Clear();
    rms_ = audio::MakeEnvelopeDetector(sampleRate, MeterResponseMs, MeterResponseMs,
                                       audio::EnvelopePeakMode::RootMeanSquared, true);
    peak_ = audio::MakeEnvelopeDetector(sampleRate, 0.0f, MeterResponseMs,
                                        audio::EnvelopePeakMode::Peak, true);
    holdFrames_ = FramesOf(MeterHoldMs, sampleRate);
    if (auto sized = levels_.TryResize(channels); !sized) {
        return sized;
    }

    auto sized = channels_.TryResize(channels);
    if (!sized) {
        Clear();
    }

    return sized;
}

void SoundMeter::Clear() noexcept {
    channels_.Clear();
    levels_.Clear();
}

void SoundMeter::Process(const float* const* samples, uint32 frames) noexcept {
    for (usize index = 0; index < channels_.Size(); ++index) {
        Channel& channel = channels_[index];
        SoundMeterLevel& level = levels_[index];
        for (uint32 frame = 0; frame < frames; ++frame) {
            const float sample = samples[index][frame];
            const float magnitude = math::Abs(sample);
            level.rms = audio::NextEnvelope(rms_, channel.rms, sample);
            level.peak = audio::NextEnvelope(peak_, channel.peak, sample);
            level.hasClipped = level.hasClipped || magnitude > 1.0f;
            if (magnitude >= level.heldPeak) {
                level.heldPeak = magnitude;
                channel.heldFrames = 0;
            } else if (++channel.heldFrames >= holdFrames_) {
                level.heldPeak = level.peak;
                channel.heldFrames = 0;
            }
        }
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
