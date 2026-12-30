#include <AudioAssets/AudioObjectKey.h>
#include <AudioAssets/ImpulseResponse.generated.h>
#include <AudioAssets/ReverbPreset.h>
#include <AudioAssets/ReverbPreset.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>

// 리버브 프리셋 스냅숏이다(Docs/Design/AudioSystem 3.48.2·3.56.6절).
namespace rocks {

namespace {

inline constexpr LogCategory LogAudioReverbAssets{"AudioReverbAssets"};

} // namespace

Result<void> ReverbPreset::MakeValue(ReverbPresetValue& out, ObjectRegistry& registry,
                                     const ObjectAccessContext& access) const noexcept {
    if (kind != ReverbPresetKind::Algorithmic && kind != ReverbPresetKind::Convolution) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ReverbPresetValue value;
    value.presetKey = AudioObjectKey(Handle());
    if (kind == ReverbPresetKind::Convolution) {
        // 알고리즘 필드는 쓰지 않는다(기본값으로 둔다 — 값 검사 통과).
        value.kind = ReverbPresetKind::Convolution;
        value.params = DefaultReverbPresetParams();
        value.convolutionBlockFrames = ConvolutionBlockFrames(convolutionBlockSize);
        if (!impulseResponse.Handle().IsNull()) {
            auto resolved = registry.Resolve<ImpulseResponse>(access, impulseResponse.Handle());
            if (!resolved || !resolved.Value().Get()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            auto ref = resolved.Value().Get().Value()->MakeRef();
            if (!ref) {
                Log::Warning(LogAudioReverbAssets,
                             "Convolution reverb preset impulse response is not usable ({Error})",
                             ErrorCodeName(ref.Error()));
                return Result<void>::Failure(ref.Error());
            }

            value.impulse = Move(ref.Value());
        }

        if (auto valid = ValidateReverbPresetValue(value); !valid) {
            return valid;
        }

        out = Move(value);
        return Result<void>::Success();
    }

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

    out = Move(value);
    return Result<void>::Success();
}

Result<void> ValidateReverbPresetValue(const ReverbPresetValue& value) noexcept {
    if (value.presetKey == 0 || IsReservedAudioObjectKey(value.presetKey)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (value.kind == ReverbPresetKind::Convolution) {
        if (!audio::IsValidConvolutionPartitionFrames(value.convolutionBlockFrames)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (value.impulse) {
            if (auto valid = ValidateImpulseResponseData(*value.impulse); !valid) {
                return valid;
            }
        }
    } else if (value.kind != ReverbPresetKind::Algorithmic || value.impulse) {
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
