#include <Audio/AudioEffect.h>

#include "DelayEffect.h"
#include "DynamicsEffect.h"
#include "EqEffect.h"
#include "ReverbEffect.h"
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

// 버스 효과 생성·기본값·검사다(Docs/Design/AudioSystem 3.47.3–3.47.4절).
namespace rocks::audio {

namespace {

// UE FSubmixEffectDynamicsProcessorSettings 기본값이다(lookahead 3 ms·attack 10·release 100·
// ratio 1.5·link Average).
constexpr float DefaultEffectLookaheadMs = 3.0f;
constexpr float DefaultEffectAttackMs = 10.0f;
constexpr float DefaultEffectReleaseMs = 100.0f;
constexpr float DefaultEffectRatio = 1.5f;

bool IsWithin(float value, float minimum, float maximum) noexcept {
    return math::IsFinite(value) && value >= minimum && value <= maximum;
}

bool IsValidEq(const EqEffectParams& eq) noexcept {
    if (eq.bandCount > MaxEqBands) {
        return false;
    }

    for (uint32 index = 0; index < eq.bandCount; ++index) {
        const EqBand& band = eq.bands[index];
        if (!IsWithin(band.frequency, MinEqFrequency, MaxEqFrequency) ||
            !IsWithin(band.bandwidth, MinEqBandwidth, MaxEqBandwidth) ||
            !IsWithin(band.gainDb, MinEqGainDb, MaxEqGainDb)) {
            return false;
        }
    }

    return true;
}

bool IsValidKeyShelf(const DynamicsKeyShelf& shelf) noexcept {
    return IsWithin(shelf.cutoffHz, MinKeyShelfHz, MaxKeyShelfHz) &&
           IsWithin(shelf.gainDb, MinKeyShelfGainDb, MaxKeyShelfGainDb);
}

bool IsValidDynamics(const DynamicsEffectParams& dynamics) noexcept {
    const DynamicsSettings& settings = dynamics.settings;
    const bool enums =
        static_cast<uint32>(settings.mode) <=
            static_cast<uint32>(DynamicsMode::UpwardsCompressor) &&
        static_cast<uint32>(settings.peakMode) <=
            static_cast<uint32>(EnvelopePeakMode::RootMeanSquared) &&
        static_cast<uint32>(settings.linkMode) <= static_cast<uint32>(DynamicsLinkMode::Peak);
    return enums &&
           IsWithin(settings.thresholdDb, MinDynamicsThresholdDb, MaxDynamicsThresholdDb) &&
           IsWithin(settings.ratio, MinDynamicsEffectRatio, MaxDynamicsEffectRatio) &&
           IsWithin(settings.kneeBandwidthDb, 0.0f, MaxDynamicsKneeDb) &&
           IsWithin(settings.lookaheadMs, 0.0f, MaxDynamicsLookaheadMs) &&
           IsWithin(settings.attackMs, MinDynamicsAttackMs, MaxDynamicsAttackMs) &&
           IsWithin(settings.releaseMs, MinDynamicsReleaseMs, MaxDynamicsReleaseMs) &&
           IsWithin(settings.inputGainDb, -MaxDynamicsGainDb, MaxDynamicsGainDb) &&
           IsWithin(settings.outputGainDb, -MaxDynamicsGainDb, MaxDynamicsGainDb) &&
           IsWithin(settings.keyGainDb, -MaxDynamicsGainDb, MaxDynamicsGainDb) &&
           math::IsFinite(settings.analysisWindowMs) && settings.analysisWindowMs > 0.0f &&
           IsValidKeyShelf(settings.keyLowShelf) && IsValidKeyShelf(settings.keyHighShelf);
}

bool IsValidDelay(const DelayEffectParams& delay) noexcept {
    return IsWithin(delay.maximumDelayMs, MinDelayMaximumMs, MaxDelayMaximumMs) &&
           IsWithin(delay.interpolationMs, 0.0f, MaxDelayMaximumMs) &&
           IsWithin(delay.delayMs, 0.0f, MaxDelayMaximumMs);
}

bool IsValidReverb(const ReverbEffectParams& reverb) noexcept {
    return IsWithin(reverb.reflectionsDelay, 0.0f, MaxReverbReflectionsDelay) &&
           IsWithin(reverb.gainHf, 0.0f, 1.0f) &&
           IsWithin(reverb.reflectionsGain, 0.0f, MaxReverbReflectionsGain) &&
           IsWithin(reverb.lateDelay, 0.0f, MaxReverbLateDelay) &&
           IsWithin(reverb.decayTime, MinReverbDecayTime, MaxReverbDecayTime) &&
           IsWithin(reverb.density, 0.0f, 1.0f) && IsWithin(reverb.diffusion, 0.0f, 1.0f) &&
           IsWithin(reverb.airAbsorptionGainHf, 0.0f, 1.0f) &&
           IsWithin(reverb.decayHfRatio, MinReverbDecayHfRatio, MaxReverbDecayHfRatio) &&
           IsWithin(reverb.lateGain, 0.0f, MaxReverbLateGain) &&
           IsWithin(reverb.gain, 0.0f, 1.0f) &&
           IsWithin(reverb.wetLevel, 0.0f, MaxReverbWetLevel) &&
           IsWithin(reverb.dryLevel, 0.0f, 1.0f) &&
           static_cast<uint32>(reverb.quad) <= static_cast<uint32>(ReverbQuadBehavior::QuadFlipped);
}

bool IsValidConvolution(const ConvolutionEffectParams& convolution) noexcept {
    return IsWithin(convolution.wetLevel, 0.0f, 1.0f) &&
           IsWithin(convolution.dryLevel, 0.0f, 1.0f) &&
           IsWithin(convolution.normalizationGain, 0.0f, MaxConvolutionLinearGain) &&
           IsWithin(convolution.rearBleed, -MaxConvolutionLinearGain, MaxConvolutionLinearGain);
}

} // namespace

AudioEffectParams MakeAudioEffectParams(AudioEffectKind kind) noexcept {
    AudioEffectParams params;
    params.kind = kind;
    DynamicsSettings& settings = params.dynamics.settings;
    settings.mode = DynamicsMode::Compressor;
    settings.peakMode = EnvelopePeakMode::Peak;
    settings.linkMode = DynamicsLinkMode::Average;
    settings.lookaheadMs = DefaultEffectLookaheadMs;
    settings.attackMs = DefaultEffectAttackMs;
    settings.releaseMs = DefaultEffectReleaseMs;
    settings.ratio = DefaultEffectRatio;
    return params;
}

Result<void> ValidateAudioEffectParams(const AudioEffectParams& params) noexcept {
    bool valid = false;
    switch (params.kind) {
    case AudioEffectKind::Eq:
        valid = IsValidEq(params.eq);
        break;
    case AudioEffectKind::Dynamics:
        valid = IsValidDynamics(params.dynamics);
        break;
    case AudioEffectKind::Delay:
        valid = IsValidDelay(params.delay);
        break;
    case AudioEffectKind::Reverb:
        valid = IsValidReverb(params.reverb);
        break;
    case AudioEffectKind::Convolution:
        valid = IsValidConvolution(params.convolution);
        break;
    }

    return valid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<UniquePtr<AudioEffect>> CreateAudioEffect(const AudioEffectParams& params, uint32 sampleRate,
                                                 uint32 channels, uint32 maxFrames,
                                                 Allocator& allocator) noexcept {
    using Created = Result<UniquePtr<AudioEffect>>;
    if (!IsValidMixSampleRate(sampleRate) || channels == 0 || channels > MaxOutputChannels ||
        maxFrames == 0 || maxFrames > MaxBlockFrames ||
        static_cast<uint32>(params.kind) >= AudioEffectKindCount ||
        params.kind == AudioEffectKind::Convolution) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = ValidateAudioEffectParams(params); !valid) {
        return Created::Failure(valid.Error());
    }

    switch (params.kind) {
    case AudioEffectKind::Eq: {
        auto made = UniquePtr<EqEffect>::TryMake(allocator, sampleRate, channels, params.eq);
        if (!made) {
            return Created::Failure(made.Error());
        }

        return Created::Success(UniquePtr<AudioEffect>(Move(made.Value())));
    }
    case AudioEffectKind::Dynamics: {
        auto processor =
            DynamicsProcessor::TryCreate(sampleRate, channels, params.dynamics.settings, allocator);
        if (!processor) {
            return Created::Failure(processor.Error());
        }

        auto made = UniquePtr<DynamicsEffect>::TryMake(allocator, Move(processor.Value()),
                                                       params.dynamics.bypass);
        if (!made) {
            return Created::Failure(made.Error());
        }

        return Created::Success(UniquePtr<AudioEffect>(Move(made.Value())));
    }
    case AudioEffectKind::Delay: {
        const uint32 capacity = DelayEffect::CapacityFor(params.delay.maximumDelayMs, sampleRate);
        const usize floats = static_cast<usize>(capacity) * channels;
        auto memory = allocator.Allocate(floats * sizeof(float), AudioBufferAlignment);
        if (!memory) {
            return Created::Failure(memory.Error());
        }

        float* lines = static_cast<float*>(memory.Value());
        auto made = UniquePtr<DelayEffect>::TryMake(allocator, allocator, lines, capacity,
                                                    sampleRate, channels, params.delay);
        if (!made) {
            (void)allocator.Deallocate(lines);
            return Created::Failure(made.Error());
        }

        return Created::Success(UniquePtr<AudioEffect>(Move(made.Value())));
    }
    case AudioEffectKind::Reverb: {
        const usize floats = ReverbEffect::FloatsFor(sampleRate, maxFrames);
        auto memory = allocator.Allocate(floats * sizeof(float), AudioBufferAlignment);
        if (!memory) {
            return Created::Failure(memory.Error());
        }

        float* block = static_cast<float*>(memory.Value());
        auto made = UniquePtr<ReverbEffect>::TryMake(allocator, allocator, block, sampleRate,
                                                     channels, maxFrames, params.reverb);
        if (!made) {
            (void)allocator.Deallocate(block);
            return Created::Failure(made.Error());
        }

        return Created::Success(UniquePtr<AudioEffect>(Move(made.Value())));
    }
    case AudioEffectKind::Convolution:
        break;
    }

    return Created::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::audio
