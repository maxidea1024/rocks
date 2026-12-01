#include <AudioAssets/AudioObjectKey.h>
#include <AudioAssets/ReverbPreset.h>
#include <AudioAssets/ReverbPreset.generated.h>
#include <Core/Math/MathUtility.h>

// 리버브 프리셋 스냅숏이다(Docs/Design/AudioSystem 3.48.2절).
namespace rocks {

Result<void> ReverbPreset::MakeValue(ReverbPresetValue& out) const noexcept {
    if (kind == ReverbPresetKind::Convolution) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (kind != ReverbPresetKind::Algorithmic) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ReverbPresetValue value;
    value.presetKey = AudioObjectKey(Handle());
    audio::ReverbEffectParams& params = value.params;
    params.bypassEarlyReflections = bypassEarlyReflections;
    params.reflectionsDelay = reflectionsDelay;
    params.gainHf = gainHf;
    params.reflectionsGain = reflectionsGain;
    params.bypassLateReflections = bypassLateReflections;
    params.lateDelay = lateDelay;
    params.decayTime = decayTime;
    params.density = density;
    params.diffusion = diffusion;
    params.airAbsorptionGainHf = airAbsorptionGainHf;
    params.decayHfRatio = decayHfRatio;
    params.lateGain = lateGain;
    params.gain = gain;
    params.wetLevel = 0.0f;

    if (auto valid = ValidateReverbPresetValue(value); !valid) {
        return valid;
    }

    out = value;
    return Result<void>::Success();
}

Result<void> ValidateReverbPresetValue(const ReverbPresetValue& value) noexcept {
    if (value.presetKey == 0 || IsReservedAudioObjectKey(value.presetKey)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    audio::AudioEffectParams params = audio::MakeAudioEffectParams(audio::AudioEffectKind::Reverb);
    params.reverb = value.params;
    return audio::ValidateAudioEffectParams(params);
}

Result<void> ValidateReverbSettingsValue(const ReverbSettingsValue& value) noexcept {
    if (!math::IsFinite(value.volume) || value.volume < 0.0f || value.volume > 1.0f ||
        !math::IsFinite(value.fadeSeconds) || value.fadeSeconds < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (value.preset.HasValue()) {
        return ValidateReverbPresetValue(value.preset.Value());
    }

    return Result<void>::Success();
}

} // namespace rocks
