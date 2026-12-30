#include <AudioAssets/AudioObjectKey.h>
#include <Audio/Decibels.h>
#include <AudioAssets/BusConvolutionReverbPreset.h>
#include <AudioAssets/BusConvolutionReverbPreset.generated.h>
#include <AudioAssets/ImpulseResponse.generated.h>
#include <AudioAssets/BusDelayPreset.h>
#include <AudioAssets/BusDelayPreset.generated.h>
#include <AudioAssets/BusDynamicsPreset.h>
#include <AudioAssets/BusDynamicsPreset.generated.h>
#include <AudioAssets/BusEffectPreset.generated.h>
#include <AudioAssets/BusEqPreset.h>
#include <AudioAssets/BusEqPreset.generated.h>
#include <AudioAssets/BusReverbPreset.h>
#include <AudioAssets/BusReverbPreset.generated.h>
#include <AudioAssets/MixBus.h>
#include <AudioAssets/MixBus.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>

// 버스 효과 프리셋의 값 스냅숏이다(Docs/Design/AudioSystem 3.47.6절 AU7g2b).
namespace rocks {

namespace {

inline constexpr LogCategory LogAudioBusEffectAssets{"AudioBusEffectAssets"};

audio::DynamicsMode ModeOf(BusDynamicsType type) noexcept {
    switch (type) {
    case BusDynamicsType::Compressor:
        return audio::DynamicsMode::Compressor;
    case BusDynamicsType::Limiter:
        return audio::DynamicsMode::Limiter;
    case BusDynamicsType::Expander:
        return audio::DynamicsMode::Expander;
    case BusDynamicsType::Gate:
        return audio::DynamicsMode::Gate;
    case BusDynamicsType::UpwardsCompressor:
        return audio::DynamicsMode::UpwardsCompressor;
    }

    return audio::DynamicsMode::Compressor;
}

audio::EnvelopePeakMode PeakOf(BusDynamicsPeakMode mode) noexcept {
    switch (mode) {
    case BusDynamicsPeakMode::MeanSquared:
        return audio::EnvelopePeakMode::MeanSquared;
    case BusDynamicsPeakMode::RootMeanSquared:
        return audio::EnvelopePeakMode::RootMeanSquared;
    case BusDynamicsPeakMode::Peak:
        return audio::EnvelopePeakMode::Peak;
    }

    return audio::EnvelopePeakMode::Peak;
}

audio::DynamicsLinkMode LinkOf(BusDynamicsLinkMode mode) noexcept {
    switch (mode) {
    case BusDynamicsLinkMode::Disabled:
        return audio::DynamicsLinkMode::Disabled;
    case BusDynamicsLinkMode::Average:
        return audio::DynamicsLinkMode::Average;
    case BusDynamicsLinkMode::Peak:
        return audio::DynamicsLinkMode::Peak;
    }

    return audio::DynamicsLinkMode::Average;
}

// 열거 값이 범위 안인지다(직렬화로 들어온 값 방어).
template <class Enum>
bool IsEnumWithin(Enum value, Enum last) noexcept {
    return static_cast<uint32>(value) <= static_cast<uint32>(last);
}

Result<void> Finish(BusEffectValue& out, const Object& owner) noexcept {
    out.presetKey = AudioObjectKey(owner.Handle());
    return audio::ValidateAudioEffectParams(out.params);
}

bool IsConvolutionDbWithin(float value, float minimum, float maximum) noexcept {
    return math::IsFinite(value) && value >= minimum && value <= maximum;
}

} // namespace

uint32 ConvolutionBlockFrames(ConvolutionBlockSize size) noexcept {
    switch (size) {
    case ConvolutionBlockSize::Frames256:
        return 256;
    case ConvolutionBlockSize::Frames512:
        return 512;
    case ConvolutionBlockSize::Frames1024:
        return 1024;
    }

    return 0;
}

Result<void>
BusConvolutionReverbPreset::MakeEffectValue(BusEffectValue& out, ObjectRegistry& registry,
                                            const ObjectAccessContext& access) const noexcept {
    const uint32 partitionFrames = ConvolutionBlockFrames(blockSize);
    if (partitionFrames == 0 ||
        !IsConvolutionDbWithin(wetVolumeDb, MinConvolutionLevelDb, MaxConvolutionLevelDb) ||
        !IsConvolutionDbWithin(dryVolumeDb, MinConvolutionLevelDb, MaxConvolutionLevelDb) ||
        !IsConvolutionDbWithin(rearBleedDb, MinConvolutionRearBleedDb, MaxConvolutionRearBleedDb)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out = BusEffectValue{};
    out.params = audio::MakeAudioEffectParams(audio::AudioEffectKind::Convolution);
    audio::ConvolutionEffectParams& convolution = out.params.convolution;
    // UE SubmixEffectConvolutionReverb.cpp: dB → 선형, 위상 반전은 bleed 부호.
    convolution.wetLevel = audio::DecibelsToLinear(wetVolumeDb);
    convolution.dryLevel = audio::DecibelsToLinear(dryVolumeDb);
    convolution.rearBleed =
        audio::DecibelsToLinear(rearBleedDb) * (invertRearBleedPhase ? -1.0f : 1.0f);
    convolution.rearFlip = rearFlip;
    convolution.bypass = bypass;
    out.convolutionLayout.partitionFrames = partitionFrames;
    out.convolutionLayout.mixInputToImpulse = mixInputToImpulse;
    out.convolutionLayout.mixOutputToOutput = mixOutputToOutput;
    if (!impulseResponse.Handle().IsNull()) {
        auto resolved = registry.Resolve<ImpulseResponse>(access, impulseResponse.Handle());
        if (!resolved || !resolved.Value().Get()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto ref = resolved.Value().Get().Value()->MakeRef();
        if (!ref) {
            // IR은 하드 참조라 같이 로드되지만 표본을 아직 올리지 않았으면 조용히 건너뛰지 않는다
            // (3.56.4절).
            Log::Warning(LogAudioBusEffectAssets,
                         "Convolution reverb preset impulse response is not usable ({Error})",
                         ErrorCodeName(ref.Error()));
            return Result<void>::Failure(ref.Error());
        }

        out.impulse = Move(ref.Value());
        convolution.normalizationGain = out.impulse->NormalizationGain();
    }

    return Finish(out, *this);
}

Result<void> BusEqPreset::MakeEffectValue(BusEffectValue& out, ObjectRegistry& registry,
                                          const ObjectAccessContext& access) const noexcept {
    (void)registry;
    (void)access;
    if (bands.Size() > audio::MaxEqBands) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out = BusEffectValue{};
    out.params = audio::MakeAudioEffectParams(audio::AudioEffectKind::Eq);
    out.params.eq.bandCount = static_cast<uint32>(bands.Size());
    for (usize index = 0; index < bands.Size(); ++index) {
        const BusEqBand& band = bands[index];
        out.params.eq.bands[index] = {band.enabled, band.frequency, band.bandwidth, band.gainDb};
    }

    return Finish(out, *this);
}

Result<void> BusDynamicsPreset::MakeEffectValue(BusEffectValue& out, ObjectRegistry& registry,
                                                const ObjectAccessContext& access) const noexcept {
    if (!IsEnumWithin(type, BusDynamicsType::UpwardsCompressor) ||
        !IsEnumWithin(peakMode, BusDynamicsPeakMode::Peak) ||
        !IsEnumWithin(linkMode, BusDynamicsLinkMode::Peak) ||
        !IsEnumWithin(keySource, BusDynamicsKeySource::Bus)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out = BusEffectValue{};
    out.params = audio::MakeAudioEffectParams(audio::AudioEffectKind::Dynamics);
    audio::DynamicsSettings& settings = out.params.dynamics.settings;
    settings.mode = ModeOf(type);
    settings.peakMode = PeakOf(peakMode);
    settings.linkMode = LinkOf(linkMode);
    settings.inputGainDb = inputGainDb;
    settings.thresholdDb = thresholdDb;
    settings.ratio = ratio;
    settings.kneeBandwidthDb = kneeBandwidthDb;
    settings.lookaheadMs = lookAheadMs;
    settings.attackMs = attackMs;
    settings.releaseMs = releaseMs;
    settings.analogMode = analogMode;
    settings.keyAudition = keyAudition;
    settings.keyGainDb = keyGainDb;
    settings.outputGainDb = outputGainDb;
    settings.keyHighShelf = {keyHighShelf.enabled, keyHighShelf.cutoffHz, keyHighShelf.gainDb};
    settings.keyLowShelf = {keyLowShelf.enabled, keyLowShelf.cutoffHz, keyLowShelf.gainDb};
    out.params.dynamics.bypass = bypass;
    if (keySource == BusDynamicsKeySource::Bus) {
        // key 버스는 키만 싣는다(재귀 스냅숏 방지 — 장치에 등록된 버스여야 쓰인다).
        if (keyBus.Handle().IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto resolved = registry.Resolve<MixBus>(access, keyBus.Handle());
        if (!resolved || !resolved.Value().Get()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        out.keyBusKey = AudioObjectKey(keyBus.Handle());
    }

    return Finish(out, *this);
}

Result<void> BusReverbPreset::MakeEffectValue(BusEffectValue& out, ObjectRegistry& registry,
                                              const ObjectAccessContext& access) const noexcept {
    (void)registry;
    (void)access;
    out = BusEffectValue{};
    out.params = audio::MakeAudioEffectParams(audio::AudioEffectKind::Reverb);
    audio::ReverbEffectParams& reverb = out.params.reverb;
    reverb.bypassEarlyReflections = bypassEarlyReflections;
    reverb.reflectionsDelay = reflectionsDelay;
    reverb.gainHf = gainHf;
    reverb.reflectionsGain = reflectionsGain;
    reverb.bypassLateReflections = bypassLateReflections;
    reverb.lateDelay = lateDelay;
    reverb.decayTime = decayTime;
    reverb.density = density;
    reverb.diffusion = diffusion;
    reverb.airAbsorptionGainHf = airAbsorptionGainHf;
    reverb.decayHfRatio = decayHfRatio;
    reverb.lateGain = lateGain;
    reverb.gain = gain;
    reverb.wetLevel = wetLevel;
    reverb.dryLevel = dryLevel;
    reverb.bypass = bypass;
    return Finish(out, *this);
}

Result<void> BusDelayPreset::MakeEffectValue(BusEffectValue& out, ObjectRegistry& registry,
                                             const ObjectAccessContext& access) const noexcept {
    (void)registry;
    (void)access;
    out = BusEffectValue{};
    out.params = audio::MakeAudioEffectParams(audio::AudioEffectKind::Delay);
    out.params.delay.maximumDelayMs = maximumDelayMs;
    out.params.delay.interpolationMs = interpolationMs;
    out.params.delay.delayMs = delayMs;
    return Finish(out, *this);
}

Result<void> ValidateBusEffectValue(const BusEffectValue& value) noexcept {
    if (value.presetKey == 0 || IsReservedAudioObjectKey(value.presetKey) ||
        IsReservedAudioObjectKey(value.keyBusKey) ||
        (value.keyBusKey != 0 && value.params.kind != audio::AudioEffectKind::Dynamics)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (value.params.kind == audio::AudioEffectKind::Convolution) {
        if (!audio::IsValidConvolutionPartitionFrames(value.convolutionLayout.partitionFrames)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (value.impulse) {
            if (auto valid = ValidateImpulseResponseData(*value.impulse); !valid) {
                return valid;
            }
        }
    } else if (value.impulse) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return audio::ValidateAudioEffectParams(value.params);
}

Result<void> ValidateBusEffectChainValue(const BusEffectChainValue& chain) noexcept {
    if (chain.count > audio::MaxBusEffects) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (!math::IsFinite(chain.autoDisableTime) || chain.autoDisableTime < 0.0f ||
        chain.autoDisableTime > MaxBusAutoDisableTime) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 index = 0; index < chain.count; ++index) {
        if (auto valid = ValidateBusEffectValue(chain.entries[index]); !valid) {
            return valid;
        }
    }

    return Result<void>::Success();
}

Result<BusEffectChainRef> MakeBusEffectChainValue(Span<const ObjectHandle> presets,
                                                  bool autoDisable, float autoDisableTime,
                                                  Allocator& allocator, ObjectRegistry& registry,
                                                  const ObjectAccessContext& access) noexcept {
    using Made = Result<BusEffectChainRef>;
    if (!math::IsFinite(autoDisableTime) || autoDisableTime < 0.0f ||
        autoDisableTime > MaxBusAutoDisableTime) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<BusEffectChainValue>::TryMake(allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    BusEffectChainValue& chain = *made.Value().Get();
    chain.serial = NextMixBusSerial();
    chain.autoDisable = autoDisable;
    chain.autoDisableTime = autoDisableTime;
    for (usize index = 0; index < presets.Size(); ++index) {
        const ObjectHandle handle = presets[index];
        auto resolved = handle.IsNull() ? decltype(registry.Resolve<BusEffectPreset>(
                                              access, handle))::Failure(ErrorCode::InvalidArgument)
                                        : registry.Resolve<BusEffectPreset>(access, handle);
        if (!resolved || !resolved.Value().Get()) {
            // UE처럼 빈 칸은 건너뛴다(에디터에서 막 더한 칸 — 원인을 남긴다).
            Log::Warning(LogAudioBusEffectAssets,
                         "Bus effect chain entry {Index} is empty or not loaded; it is skipped",
                         index);
            continue;
        }

        if (chain.count >= audio::MaxBusEffects) {
            return Made::Failure(ErrorCode::CapacityExceeded);
        }

        // Borrow를 쥔 채 값을 만든다.
        if (auto value = resolved.Value().Get().Value()->MakeEffectValue(chain.entries[chain.count],
                                                                         registry, access);
            !value) {
            return Made::Failure(value.Error());
        }

        ++chain.count;
    }

    return Made::Success(BusEffectChainRef(made.Value()));
}

} // namespace rocks
