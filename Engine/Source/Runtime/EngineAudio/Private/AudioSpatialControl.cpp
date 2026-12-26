#include "AudioDeviceContext.h"

#include <Audio/Ambisonics.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>

// 엔진 공간화 plugin·앰비소닉 재생이다(Docs/Design/AudioSystem 3.55.5절 AU10d2): voice를 받을 때
// plugin voice·Soundfield 판정(불가하면 사운드마다 한 번 Warning·계수 — UE는 조용히 패닝, 07장),
// plugin 공간 파라미터(UE FSoundSource::GetSpatializationParams), Soundfield decode 회전(청자 ×
// 원천 — UE SFR 340).
namespace rocks {

namespace {

inline constexpr LogCategory LogAudioSpatial{"AudioSpatial"};

// 한 번 Warning 고리의 종류다.
constexpr uint8 SpatialWarnAmbisonics = 1;
constexpr uint8 SpatialWarnPlugin = 2;

// 청자–원천 방향을 정할 수 없는 거리(cm — UE GetSafeNormal SMALL_NUMBER)다.
constexpr double MinSpatialDirectionLength = 1.0e-8;

// stereo 채널 위치의 spread 절반 비율이다(UE HalfSpread = 0.5 × StereoSpread).
constexpr double StereoHalfSpreadRatio = 0.5;

Vec3 ToSpatialFloat(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

} // namespace

bool AudioDeviceContext::WarnSpatialOnce(const SoundPlayable& playable, uint8 kind) noexcept {
    // 에셋 사운드는 에셋 id, 메모리 사운드는 스냅숏 주소로 가린다(고리가 넘치면 오래된 것부터
    // 잊는다 — 같은 사운드가 다시 Warning할 수 있다).
    const bool hasAsset = playable.asset != AssetId{};
    for (const SpatialWarned& warned : spatialWarned_) {
        if (warned.kind == kind &&
            (hasAsset ? warned.asset == playable.asset : warned.playable == &playable)) {
            return false;
        }
    }

    SpatialWarned& slot = spatialWarned_[spatialWarnedNext_];
    slot.asset = playable.asset;
    slot.playable = hasAsset ? nullptr : &playable;
    slot.kind = kind;
    spatialWarnedNext_ = (spatialWarnedNext_ + 1) % MaxSpatialWarnedSounds;
    return true;
}

void AudioDeviceContext::DecideSpatialization(Record& record) noexcept {
    const SoundPlayable& playable = *record.sound.Get();
    const uint32 channels = playable.ChannelCount();
    record.soundfield = false;
    record.pluginVoice = false;
    // 앰비소닉 원본은 4채널만이다(UE AMS 362–373 — 아니면 표지를 무시한다).
    if (playable.isAmbisonics) {
        if (channels == audio::FoaChannelCount) {
            record.soundfield = true;
        } else {
            ++ambisonicsIgnored_;
            if (WarnSpatialOnce(playable, SpatialWarnAmbisonics)) {
                Log::Warning(LogAudioSpatial,
                             "Sound {Asset} is marked ambisonic but has {Channels} channels; "
                             "playing it as a normal sound",
                             playable.asset, channels);
            }
        }
    }

    // plugin은 공간 재생(spatialize)이고 방법이 Plugin일 때만이다(UE UseObjectBasedSpatialization
    // — AMS 2338–2353).
    if (!record.spatialized) {
        return;
    }

    const SoundAttenuation& attenuation = *AttenuationOf(record);
    if (!attenuation.spatialize ||
        attenuation.spatialization != SoundSpatializationMethod::Plugin) {
        return;
    }

    const char* reason = nullptr;
    if (!mixer_.HasSpatializer()) {
        reason = "no spatialization plugin is loaded";
    } else if (record.soundfield) {
        reason = "ambisonic sounds are decoded, not spatialized";
    } else if (playable.signalSource) {
        reason = "signal bus sources cannot use the plugin";
    } else if (channels > mixer_.SpatializerMaxChannels()) {
        reason = "the plugin accepts fewer channels";
    }

    if (reason != nullptr) {
        ++spatializerFallbacks_;
        if (WarnSpatialOnce(playable, SpatialWarnPlugin)) {
            Log::Warning(LogAudioSpatial,
                         "Sound {Asset} asks for plugin spatialization but {Reason}; using "
                         "panning",
                         playable.asset, reason);
        }

        return;
    }

    record.pluginVoice = true;
    record.lastEmitterRotation = record.rotation;
}

audio::AudioSpatialParams AudioDeviceContext::SpatialParamsFor(Record& record) noexcept {
    const ControlScene& scene = scenes_[record.scene];
    const SoundPlayable& playable = *record.sound.Get();
    audio::AudioSpatialParams params;
    params.listenerPosition = ToSpatialFloat(scene.listener.position);
    params.listenerRotation = Quat(scene.listener.rotation);
    const Vec3d toSource = record.position - scene.listener.position;
    const Vec3d relative = scene.listener.rotation.UnrotateVector(toSource);
    params.emitterPosition = ToSpatialFloat(relative);
    params.emitterWorldPosition = ToSpatialFloat(record.position);
    params.emitterWorldRotation = Quat(record.rotation);
    params.lastEmitterWorldRotation = Quat(record.lastEmitterRotation);
    record.lastEmitterRotation = record.rotation;
    params.distance = static_cast<float>(relative.Length());
    // 거리를 잴 자리를 따로 정했으면 그 자리에서 잰다(UE ListenerToSoundDistance — 3.64.5절).
    params.attenuationDistance =
        scene.listener.attenuationPosition
            ? static_cast<float>((record.position - *scene.listener.attenuationPosition).Length())
            : params.distance;
    params.nonSpatializedAmount = record.spatial.nonSpatializedAmount;
    // stereo 채널 위치(UE UpdateStereoEmitterPositions): 원천에서 Cross(청자→원천, 위) 방향으로
    // spread 절반만큼 L, 반대로 R을 둔 뒤 청자 기준으로 옮긴다.
    if (playable.ChannelCount() == 2) {
        const double length = toSource.Length();
        Vec3d offset;
        const SoundAttenuation* attenuation = AttenuationOf(record);
        if (length > MinSpatialDirectionLength && attenuation != nullptr) {
            const double half =
                StereoHalfSpreadRatio * static_cast<double>(attenuation->stereoSpread);
            offset = Cross(toSource / length, Vec3d(0.0, 0.0, 1.0)) * half;
        }

        params.leftChannelPosition = ToSpatialFloat(scene.listener.rotation.UnrotateVector(
            record.position + offset - scene.listener.position));
        params.rightChannelPosition = ToSpatialFloat(scene.listener.rotation.UnrotateVector(
            record.position - offset - scene.listener.position));
    }

    return params;
}

Quat AudioDeviceContext::SoundfieldRotationFor(const Record& record) const noexcept {
    // 청자 × 원천(UE OutputPositions.Rotation × InputData.Rotation). 2D 재생은 원천이 항등이다(UE
    // SOB 304–312).
    const Quatd& listener = scenes_[record.scene].listener.rotation;
    const Quatd source = record.spatialized ? record.rotation : Quatd::Identity();
    return Quat(listener * source);
}

} // namespace rocks
