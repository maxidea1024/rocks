#include <Audio/AudioEffect.h>

#include "BitCrusherEffect.h"
#include "ChorusEffect.h"
#include "DelayEffect.h"
#include "DynamicsEffect.h"
#include "EqEffect.h"
#include "FilterEffect.h"
#include "FoldbackEffect.h"
#include "PhaserEffect.h"
#include "ReverbEffect.h"
#include "RingModulationEffect.h"
#include "StereoDelayEffect.h"
#include "StereoMatrixEffect.h"
#include "WaveShaperEffect.h"
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

// 효과 생성·기본값·검사다(Docs/Design/AudioSystem 3.47.3–3.47.4·3.72.4절).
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

bool IsUnit(float value) noexcept {
    return IsWithin(value, 0.0f, 1.0f);
}

bool IsAtLeast(float value, float minimum) noexcept {
    return math::IsFinite(value) && value >= minimum;
}

bool IsValidFilter(const FilterEffectParams& filter) noexcept {
    if (!IsAtLeast(filter.cutoffHz, MinFilterEffectCutoffHz) ||
        !IsWithin(filter.q, MinFilterEffectQ, MaxFilterEffectQ)) {
        return false;
    }

    switch (filter.circuit) {
    case FilterEffectCircuit::OnePole:
        return filter.type == FilterEffectType::LowPass ||
               filter.type == FilterEffectType::HighPass;
    case FilterEffectCircuit::StateVariable:
        return static_cast<uint32>(filter.type) <= static_cast<uint32>(FilterEffectType::BandStop);
    case FilterEffectCircuit::Ladder:
        return static_cast<uint32>(filter.type) <= static_cast<uint32>(FilterEffectType::BandPass);
    }

    return false;
}

bool IsValidChorus(const ChorusEffectParams& chorus) noexcept {
    return IsUnit(chorus.depth) && IsAtLeast(chorus.frequency, 0.0f) && IsUnit(chorus.feedback) &&
           IsUnit(chorus.wetLevel) && IsUnit(chorus.dryLevel) && IsUnit(chorus.spread);
}

bool IsValidPhaser(const PhaserEffectParams& phaser) noexcept {
    return IsUnit(phaser.wetLevel) && IsAtLeast(phaser.frequency, 0.0f) &&
           IsUnit(phaser.feedback) &&
           static_cast<uint32>(phaser.shape) <=
               static_cast<uint32>(ControlLfoShape::RandomSampleHold);
}

bool IsValidStereoDelay(const StereoDelayEffectParams& delay) noexcept {
    return static_cast<uint32>(delay.mode) <= static_cast<uint32>(StereoDelayMode::PingPong) &&
           static_cast<uint32>(delay.filterType) <=
               static_cast<uint32>(StereoDelayFilterType::Notch) &&
           IsWithin(delay.delayMs, 0.0f, MaxStereoDelayMs) && IsUnit(delay.feedback) &&
           IsWithin(delay.delayRatio, -1.0f, 1.0f) && IsUnit(delay.wetLevel) &&
           IsUnit(delay.dryLevel) &&
           IsWithin(delay.filterCutoffHz, MinStereoDelayCutoffHz, MaxStereoDelayCutoffHz) &&
           IsWithin(delay.filterQ, MinFilterEffectQ, MaxFilterEffectQ);
}

bool IsValidMidSideSpreader(const MidSideSpreaderEffectParams& spreader) noexcept {
    return IsUnit(spreader.spread) &&
           static_cast<uint32>(spreader.input) <=
               static_cast<uint32>(StereoChannelMode::LeftRight) &&
           static_cast<uint32>(spreader.output) <=
               static_cast<uint32>(StereoChannelMode::LeftRight);
}

bool IsValidRingModulation(const RingModulationEffectParams& ring) noexcept {
    return static_cast<uint32>(ring.shape) <= static_cast<uint32>(OscShape::Triangle) &&
           IsAtLeast(ring.frequency, MinRingModulationHz) && IsUnit(ring.depth) &&
           IsUnit(ring.dryLevel) && IsUnit(ring.wetLevel);
}

// 지연선 메모리를 잡고 그것을 넘겨받는 효과를 만든다.
template <class Effect, class Params>
Result<UniquePtr<AudioEffect>> MakeLineEffect(Allocator& allocator, uint32 sampleRate,
                                              uint32 channels, const Params& params) noexcept {
    const uint32 capacity = Effect::CapacityFor(sampleRate);
    const usize floats = static_cast<usize>(capacity) * Effect::LineCount(channels);
    auto memory = allocator.Allocate(floats * sizeof(float), AudioBufferAlignment);
    if (!memory) {
        return Result<UniquePtr<AudioEffect>>::Failure(memory.Error());
    }

    float* lines = static_cast<float*>(memory.Value());
    auto made = UniquePtr<Effect>::TryMake(allocator, allocator, lines, capacity, sampleRate,
                                           channels, params);
    if (!made) {
        (void)allocator.Deallocate(lines);
        return Result<UniquePtr<AudioEffect>>::Failure(made.Error());
    }

    return Result<UniquePtr<AudioEffect>>::Success(UniquePtr<AudioEffect>(Move(made.Value())));
}

// 할당을 더 하지 않는 효과를 만든다.
template <class Effect, class... Args>
Result<UniquePtr<AudioEffect>> MakeSimpleEffect(Allocator& allocator,
                                                const Args&... args) noexcept {
    auto made = UniquePtr<Effect>::TryMake(allocator, args...);
    if (!made) {
        return Result<UniquePtr<AudioEffect>>::Failure(made.Error());
    }

    return Result<UniquePtr<AudioEffect>>::Success(UniquePtr<AudioEffect>(Move(made.Value())));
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
    case AudioEffectKind::Filter:
        valid = IsValidFilter(params.filter);
        break;
    case AudioEffectKind::Chorus:
        valid = IsValidChorus(params.chorus);
        break;
    case AudioEffectKind::Phaser:
        valid = IsValidPhaser(params.phaser);
        break;
    case AudioEffectKind::BitCrusher:
        valid = IsWithin(params.bitCrusher.sampleRate, MinBitCrusherSampleRate,
                         MaxBitCrusherSampleRate) &&
                IsWithin(params.bitCrusher.bitDepth, MinBitCrusherBits, MaxBitCrusherBits);
        break;
    case AudioEffectKind::WaveShaper:
        valid = IsAtLeast(params.waveShaper.amount, 0.0f) &&
                IsWithin(params.waveShaper.outputGainDb, MinWaveShaperGainDb, MaxWaveShaperGainDb);
        break;
    case AudioEffectKind::Foldback:
        valid =
            IsWithin(params.foldback.inputGainDb, 0.0f, MaxFoldbackInputGainDb) &&
            IsWithin(params.foldback.thresholdDb, MinFoldbackThresholdDb, MaxFoldbackThresholdDb) &&
            IsWithin(params.foldback.outputGainDb, MinFoldbackOutputGainDb,
                     MaxFoldbackOutputGainDb);
        break;
    case AudioEffectKind::RingModulation:
        valid = IsValidRingModulation(params.ringModulation);
        break;
    case AudioEffectKind::StereoDelay:
        valid = IsValidStereoDelay(params.stereoDelay);
        break;
    case AudioEffectKind::MidSideSpreader:
        valid = IsValidMidSideSpreader(params.midSideSpreader);
        break;
    case AudioEffectKind::Panner:
        valid =
            IsWithin(params.panner.spread, -1.0f, 1.0f) && IsWithin(params.panner.pan, -1.0f, 1.0f);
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
    case AudioEffectKind::Chorus:
        return MakeLineEffect<ChorusEffect>(allocator, sampleRate, channels, params.chorus);
    case AudioEffectKind::StereoDelay:
        return MakeLineEffect<StereoDelayEffect>(allocator, sampleRate, channels,
                                                 params.stereoDelay);
    case AudioEffectKind::MidSideSpreader:
    case AudioEffectKind::Panner:
        return MakeSimpleEffect<StereoMatrixEffect>(allocator, sampleRate, channels, params);
    case AudioEffectKind::Filter:
        return MakeSimpleEffect<FilterEffect>(allocator, sampleRate, channels, params.filter);
    case AudioEffectKind::Phaser:
        return MakeSimpleEffect<PhaserEffect>(allocator, sampleRate, channels, params.phaser);
    case AudioEffectKind::BitCrusher:
        return MakeSimpleEffect<BitCrusherEffect>(allocator, sampleRate, channels,
                                                  params.bitCrusher);
    case AudioEffectKind::WaveShaper:
        return MakeSimpleEffect<WaveShaperEffect>(allocator, channels, params.waveShaper);
    case AudioEffectKind::Foldback:
        return MakeSimpleEffect<FoldbackEffect>(allocator, channels, params.foldback);
    case AudioEffectKind::RingModulation:
        return MakeSimpleEffect<RingModulationEffect>(allocator, sampleRate, channels,
                                                      params.ringModulation);
    case AudioEffectKind::Convolution:
        break;
    }

    return Created::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::audio
