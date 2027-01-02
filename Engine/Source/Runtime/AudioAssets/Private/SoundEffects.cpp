#include <AudioAssets/SoundEffectChain.h>

#include "EffectPresetValues.h"

#include <AudioAssets/AudioObjectKey.h>
#include <AudioAssets/MixBusData.h>
#include <AudioAssets/SoundDynamicsPreset.h>
#include <AudioAssets/SoundDynamicsPreset.generated.h>
#include <AudioAssets/SoundEffectChain.generated.h>
#include <AudioAssets/SoundEffectPreset.generated.h>
#include <AudioAssets/SoundEqPreset.h>
#include <AudioAssets/SoundEqPreset.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>

// 소리마다 거는 효과 프리셋과 체인의 값 스냅숏이다(Docs/Design/AudioSystem 3.72.3절).
namespace rocks {

namespace {

inline constexpr LogCategory LogSoundEffectAssets{"SoundEffectAssets"};

Result<void> Finish(SoundEffectValue& out, const Object& owner) noexcept {
    out.presetKey = AudioObjectKey(owner.Handle());
    return ValidateSoundEffectValue(out);
}

} // namespace

Result<void> SoundEqPreset::MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                            const ObjectAccessContext& access) const noexcept {
    (void)registry;
    (void)access;
    out = SoundEffectValue{};
    if (auto made = audio_assets_detail::MakeEqParams(bands, out.params); !made) {
        return made;
    }

    return Finish(out, *this);
}

Result<void>
SoundDynamicsPreset::MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                     const ObjectAccessContext& access) const noexcept {
    (void)registry;
    (void)access;
    if (!audio_assets_detail::IsEnumWithin(type, BusDynamicsType::UpwardsCompressor) ||
        !audio_assets_detail::IsEnumWithin(peakMode, BusDynamicsPeakMode::Peak)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out = SoundEffectValue{};
    out.params = audio::MakeAudioEffectParams(audio::AudioEffectKind::Dynamics);
    audio::DynamicsSettings& settings = out.params.dynamics.settings;
    settings.mode = audio_assets_detail::ToDynamicsMode(type);
    settings.peakMode = audio_assets_detail::ToPeakMode(peakMode);
    settings.linkMode =
        stereoLinked ? audio::DynamicsLinkMode::Average : audio::DynamicsLinkMode::Disabled;
    settings.lookaheadMs = lookAheadMs;
    settings.attackMs = attackMs;
    settings.releaseMs = releaseMs;
    settings.thresholdDb = thresholdDb;
    settings.ratio = ratio;
    settings.kneeBandwidthDb = kneeBandwidthDb;
    settings.inputGainDb = inputGainDb;
    settings.outputGainDb = outputGainDb;
    settings.analogMode = analogMode;
    return Finish(out, *this);
}

Result<void> ValidateSoundEffectValue(const SoundEffectValue& value) noexcept {
    // Convolution은 늘 블록 전체를 받아야 해서 아직 소리에 걸 수 없다(3.72.4절 AU17d).
    if (value.presetKey == 0 || IsReservedAudioObjectKey(value.presetKey) ||
        value.params.kind == audio::AudioEffectKind::Convolution) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return audio::ValidateAudioEffectParams(value.params);
}

Result<void> ValidateSoundEffectChainValue(const SoundEffectChainValue& chain) noexcept {
    if (chain.count > audio::MaxVoiceEffects) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (uint32 index = 0; index < chain.count; ++index) {
        if (auto valid = ValidateSoundEffectValue(chain.entries[index]); !valid) {
            return valid;
        }
    }

    return Result<void>::Success();
}

Result<SoundEffectChainRef>
SoundEffectChain::MakeRef(Allocator& allocator, ObjectRegistry& registry,
                          const ObjectAccessContext& access) const noexcept {
    using Made = Result<SoundEffectChainRef>;
    auto made = SharedPtr<SoundEffectChainValue>::TryMake(allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    SoundEffectChainValue& chain = *made.Value().Get();
    chain.chainKey = AudioObjectKey(Handle());
    chain.serial = NextMixBusSerial();
    chain.playTails = playTails;
    for (usize index = 0; index < entries.Size(); ++index) {
        const SoundEffectChainEntry& entry = entries[index];
        const ObjectHandle handle = entry.preset.Handle();
        auto resolved = handle.IsNull() ? decltype(registry.Resolve<SoundEffectPreset>(
                                              access, handle))::Failure(ErrorCode::InvalidArgument)
                                        : registry.Resolve<SoundEffectPreset>(access, handle);
        if (!resolved || !resolved.Value().Get()) {
            // UE처럼 빈 칸은 건너뛴다(에디터에서 막 더한 칸 — 원인을 남긴다).
            Log::Warning(LogSoundEffectAssets,
                         "Sound effect chain entry {Index} is empty or not loaded; it is skipped",
                         index);
            continue;
        }

        if (chain.count >= audio::MaxVoiceEffects) {
            return Made::Failure(ErrorCode::CapacityExceeded);
        }

        // Borrow를 쥔 채 값을 만든다.
        if (auto value = resolved.Value().Get().Value()->MakeEffectValue(chain.entries[chain.count],
                                                                         registry, access);
            !value) {
            return Made::Failure(value.Error());
        }

        if (entry.bypass) {
            chain.bypassMask |= 1u << chain.count;
        }

        ++chain.count;
    }

    return Made::Success(SoundEffectChainRef(made.Value()));
}

} // namespace rocks
