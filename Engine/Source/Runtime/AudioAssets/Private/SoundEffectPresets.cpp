#include "EffectPresetValues.h"

#include <AudioAssets/SoundBitCrusherPreset.h>
#include <AudioAssets/SoundBitCrusherPreset.generated.h>
#include <AudioAssets/SoundChorusPreset.h>
#include <AudioAssets/SoundChorusPreset.generated.h>
#include <AudioAssets/SoundFilterPreset.h>
#include <AudioAssets/SoundFilterPreset.generated.h>
#include <AudioAssets/SoundFoldbackPreset.h>
#include <AudioAssets/SoundFoldbackPreset.generated.h>
#include <AudioAssets/SoundPhaserPreset.h>
#include <AudioAssets/SoundPhaserPreset.generated.h>
#include <AudioAssets/SoundRingModulationPreset.h>
#include <AudioAssets/SoundRingModulationPreset.generated.h>
#include <AudioAssets/SoundWaveShaperPreset.h>
#include <AudioAssets/SoundWaveShaperPreset.generated.h>
#include <AudioAssets/SoundEffectChain.h>
#include <AudioAssets/SoundMidSideSpreaderPreset.h>
#include <AudioAssets/SoundMidSideSpreaderPreset.generated.h>
#include <AudioAssets/SoundPannerPreset.h>
#include <AudioAssets/SoundPannerPreset.generated.h>
#include <AudioAssets/SoundStereoDelayPreset.h>
#include <AudioAssets/SoundStereoDelayPreset.generated.h>

// 소리마다 거는 음색·변조 효과 프리셋의 값 스냅숏이다(Docs/Design/AudioSystem 3.72.4절). EQ와
// dynamics는 SoundEffects.cpp에 있다.
namespace rocks {

namespace {

void StartSoundEffect(SoundEffectValue& out, audio::AudioEffectKind kind) noexcept {
    out = SoundEffectValue{};
    out.params = audio::MakeAudioEffectParams(kind);
}

audio::OscShape ToOscShape(SoundRingModulatorShape shape) noexcept {
    switch (shape) {
    case SoundRingModulatorShape::Saw:
        return audio::OscShape::Saw;
    case SoundRingModulatorShape::Triangle:
        return audio::OscShape::Triangle;
    case SoundRingModulatorShape::Square:
        return audio::OscShape::Square;
    case SoundRingModulatorShape::Sine:
        break;
    }

    return audio::OscShape::Sine;
}

} // namespace

Result<void>
SoundBitCrusherPreset::MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                       const ObjectAccessContext& access) const noexcept {
    (void)registry;
    (void)access;
    StartSoundEffect(out, audio::AudioEffectKind::BitCrusher);
    audio::BitCrusherEffectParams& params = out.params.bitCrusher;
    params.sampleRate = sampleRate;
    params.bitDepth = bitDepth;
    return audio_assets_detail::FinishSoundEffect(out, *this);
}

Result<void> SoundChorusPreset::MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                                const ObjectAccessContext& access) const noexcept {
    (void)registry;
    (void)access;
    StartSoundEffect(out, audio::AudioEffectKind::Chorus);
    audio::ChorusEffectParams& params = out.params.chorus;
    params.depth = depth;
    params.frequency = frequency;
    params.feedback = feedback;
    params.wetLevel = wetLevel;
    params.dryLevel = dryLevel;
    params.spread = spread;
    return audio_assets_detail::FinishSoundEffect(out, *this);
}

Result<void> SoundFilterPreset::MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                                const ObjectAccessContext& access) const noexcept {
    (void)registry;
    (void)access;
    if (!audio_assets_detail::IsEnumWithin(circuit, SoundFilterCircuit::Ladder) ||
        !audio_assets_detail::IsEnumWithin(type, SoundFilterType::BandStop)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    StartSoundEffect(out, audio::AudioEffectKind::Filter);
    audio::FilterEffectParams& params = out.params.filter;
    // 두 열거는 audio의 것과 순서가 같다.
    params.circuit = static_cast<audio::FilterEffectCircuit>(circuit);
    params.type = static_cast<audio::FilterEffectType>(type);
    params.cutoffHz = cutoffHz;
    params.q = q;
    return audio_assets_detail::FinishSoundEffect(out, *this);
}

Result<void>
SoundFoldbackPreset::MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                     const ObjectAccessContext& access) const noexcept {
    (void)registry;
    (void)access;
    StartSoundEffect(out, audio::AudioEffectKind::Foldback);
    audio::FoldbackEffectParams& params = out.params.foldback;
    params.inputGainDb = inputGainDb;
    params.thresholdDb = thresholdDb;
    params.outputGainDb = outputGainDb;
    return audio_assets_detail::FinishSoundEffect(out, *this);
}

Result<void> SoundPhaserPreset::MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                                const ObjectAccessContext& access) const noexcept {
    (void)registry;
    (void)access;
    if (!audio_assets_detail::IsEnumWithin(lfoShape, LfoShape::RandomSampleHold)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    StartSoundEffect(out, audio::AudioEffectKind::Phaser);
    audio::PhaserEffectParams& params = out.params.phaser;
    params.wetLevel = wetLevel;
    params.frequency = frequency;
    params.feedback = feedback;
    params.shape = static_cast<audio::ControlLfoShape>(lfoShape);
    params.quadraturePhase = useQuadraturePhase;
    return audio_assets_detail::FinishSoundEffect(out, *this);
}

Result<void>
SoundRingModulationPreset::MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                           const ObjectAccessContext& access) const noexcept {
    (void)registry;
    (void)access;
    if (!audio_assets_detail::IsEnumWithin(shape, SoundRingModulatorShape::Square)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    StartSoundEffect(out, audio::AudioEffectKind::RingModulation);
    audio::RingModulationEffectParams& params = out.params.ringModulation;
    params.shape = ToOscShape(shape);
    params.frequency = frequency;
    params.depth = depth;
    params.dryLevel = dryLevel;
    params.wetLevel = wetLevel;
    return audio_assets_detail::FinishSoundEffect(out, *this);
}

Result<void>
SoundWaveShaperPreset::MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                       const ObjectAccessContext& access) const noexcept {
    (void)registry;
    (void)access;
    StartSoundEffect(out, audio::AudioEffectKind::WaveShaper);
    audio::WaveShaperEffectParams& params = out.params.waveShaper;
    params.amount = amount;
    params.outputGainDb = outputGainDb;
    return audio_assets_detail::FinishSoundEffect(out, *this);
}

Result<void>
SoundStereoDelayPreset::MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                        const ObjectAccessContext& access) const noexcept {
    (void)registry;
    (void)access;
    if (!audio_assets_detail::IsEnumWithin(mode, SoundStereoDelayMode::PingPong) ||
        !audio_assets_detail::IsEnumWithin(filterType, SoundStereoDelayFilterType::Notch)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    StartSoundEffect(out, audio::AudioEffectKind::StereoDelay);
    audio::StereoDelayEffectParams& params = out.params.stereoDelay;
    // 두 열거는 audio의 것과 순서가 같다.
    params.mode = static_cast<audio::StereoDelayMode>(mode);
    params.filterType = static_cast<audio::StereoDelayFilterType>(filterType);
    params.delayMs = delayMs;
    params.feedback = feedback;
    params.delayRatio = delayRatio;
    params.wetLevel = wetLevel;
    params.dryLevel = dryLevel;
    params.filterEnabled = filterEnabled;
    params.filterCutoffHz = filterCutoffHz;
    params.filterQ = filterQ;
    return audio_assets_detail::FinishSoundEffect(out, *this);
}

Result<void>
SoundMidSideSpreaderPreset::MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                            const ObjectAccessContext& access) const noexcept {
    (void)registry;
    (void)access;
    if (!audio_assets_detail::IsEnumWithin(inputMode, SoundStereoChannelMode::LeftRight) ||
        !audio_assets_detail::IsEnumWithin(outputMode, SoundStereoChannelMode::LeftRight)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    StartSoundEffect(out, audio::AudioEffectKind::MidSideSpreader);
    audio::MidSideSpreaderEffectParams& params = out.params.midSideSpreader;
    params.spread = spread;
    // 열거는 audio의 것과 순서가 같다.
    params.input = static_cast<audio::StereoChannelMode>(inputMode);
    params.output = static_cast<audio::StereoChannelMode>(outputMode);
    params.equalPower = equalPower;
    return audio_assets_detail::FinishSoundEffect(out, *this);
}

Result<void> SoundPannerPreset::MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                                const ObjectAccessContext& access) const noexcept {
    (void)registry;
    (void)access;
    StartSoundEffect(out, audio::AudioEffectKind::Panner);
    out.params.panner.spread = spread;
    out.params.panner.pan = pan;
    return audio_assets_detail::FinishSoundEffect(out, *this);
}

} // namespace rocks
