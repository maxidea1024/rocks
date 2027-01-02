#include "EffectPresetValues.h"

#include <AudioAssets/AudioObjectKey.h>

// 효과 프리셋이 함께 쓰는 값 변환이다.
namespace rocks::audio_assets_detail {

audio::DynamicsMode ToDynamicsMode(BusDynamicsType type) noexcept {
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

audio::EnvelopePeakMode ToPeakMode(BusDynamicsPeakMode mode) noexcept {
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

Result<void> MakeEqParams(const Array<BusEqBand>& bands, audio::AudioEffectParams& out) noexcept {
    if (bands.Size() > audio::MaxEqBands) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out = audio::MakeAudioEffectParams(audio::AudioEffectKind::Eq);
    out.eq.bandCount = static_cast<uint32>(bands.Size());
    for (usize index = 0; index < bands.Size(); ++index) {
        const BusEqBand& band = bands[index];
        out.eq.bands[index] = {band.enabled, band.frequency, band.bandwidth, band.gainDb};
    }

    return Result<void>::Success();
}

Result<void> FinishSoundEffect(SoundEffectValue& out, const SoundEffectPreset& owner) noexcept {
    out.presetKey = AudioObjectKey(owner.Handle());
    return ValidateSoundEffectValue(out);
}

} // namespace rocks::audio_assets_detail
