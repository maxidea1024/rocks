#include "ComponentAudioAssets.h"

#include <AudioAssets/MixSnapshot.generated.h>
#include <AudioAssets/MixSnapshot.h>
#include <AudioAssets/ReverbPreset.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

// World 설정의 오디오 값이다(Docs/Design/AudioSystem 3.63.11절 AU11e, UE AWorldSettings의
// DefaultReverbSettings·DefaultAmbientZoneSettings·DefaultBaseSoundMix). 프레임마다 유효
// WorldSettings를 읽어 바뀐 것만 이 World의 scene에 건다. 맵을 열 때, 편집, 되돌리기가 모두 이
// 길이다.
namespace rocks {

using engine_audio_detail::ReadSharedValue;
using engine_audio_detail::RequestAudioAsset;

namespace {

// base 믹스는 장치에 하나라서 게임을 하는 World만 건다. 편집 World가 걸면 편집기의 다른 소리까지
// 바뀐다.
bool AppliesMix(const World& world) noexcept {
    return world.Kind() == WorldKind::Game || world.Kind() == WorldKind::Tryout;
}

// 유한하지 않은 값은 자기와도 같지 않아 프레임마다 바뀐 것으로 보인다. 범위 밖 값 하나로 바꿔
// 두면 검사가 한 번만 거절한다.
constexpr float OutOfRange = -1.0f;

float Comparable(float value) noexcept {
    return math::IsFinite(value) ? value : OutOfRange;
}

ZoneInteriorSettings Comparable(const ZoneInteriorSettings& settings) noexcept {
    if (ValidateZoneInteriorSettings(settings)) {
        return settings;
    }

    ZoneInteriorSettings rejected;
    rejected.exteriorVolume = OutOfRange;
    return rejected;
}

// slot의 요청을 놓고 새 에셋을 요청한다. 통지를 기다려야 하면 참이다.
template <class Asset>
bool RequestSetting(World& world, ObjectHandle actor, uint32 slot,
                    const SoftObjectRef<Object>& asset, ComponentAssetReadyFn ready) noexcept {
    auto* loader = world.GetSubsystem<ComponentAssetLoader>();
    if (loader != nullptr) {
        loader->Release(actor, slot);
    }

    RequestAudioAsset(world, actor, slot, asset.asset, asset.objectPath.View(),
                      GeneratedType<Asset>::Id(), ready);
    return loader != nullptr && loader->IsPending(actor, slot);
}

} // namespace

void AudioWorldSubsystem::UpdateWorldSettings(World& world) noexcept {
    if (!engine_audio_detail::CanHearSound(world)) {
        return;
    }

    const ObjectHandle actor = world.WorldSettingsActor();
    if (actor.IsNull()) {
        return;
    }

    const bool replaced = !(actor == settingsActor_);
    if (replaced) {
        ReleaseWorldSettingsAssets(world);
        settingsActor_ = actor;
    }

    // 요청은 WorldSettings를 빌린 동안 한다(참조를 복사하지 않게). 준비 통지는 다음 프레임 시작에만
    // 온다.
    const WorldAudioValues previous = settings_;
    (void)world.WithWorldSettings<WorldSettings>([&](WorldSettings& source) noexcept {
        settings_.applyReverb = source.defaultReverb.apply;
        settings_.reverbVolume = Comparable(source.defaultReverb.volume);
        settings_.reverbFadeTime = Comparable(source.defaultReverb.fadeTime);
        settings_.reverbPreset = source.defaultReverb.preset.asset;
        settings_.baseMix = source.defaultBaseSoundMix.asset;
        settings_.ambientZone = Comparable(source.defaultAmbientZone);
        if (replaced || !(settings_.reverbPreset == previous.reverbPreset)) {
            settingsPresetLoading_ = RequestSetting<ReverbPreset>(
                world, actor, WorldDefaultReverbAssetSlot, source.defaultReverb.preset,
                &AudioWorldSubsystem::OnWorldReverbReady);
            if (!settingsPresetLoading_) {
                settingsPreset_.Reset();
            }
        }

        if (AppliesMix(world) && (replaced || !(settings_.baseMix == previous.baseMix))) {
            settingsMixLoading_ = RequestSetting<MixSnapshot>(
                world, actor, WorldDefaultMixAssetSlot, source.defaultBaseSoundMix,
                &AudioWorldSubsystem::OnWorldMixReady);
            if (!settingsMixLoading_) {
                settingsMix_ = MixSnapshotRef{};
            }
        }
    });

    if (!replaced && settings_ == previous) {
        return;
    }

    if (replaced || settings_.applyReverb != previous.applyReverb ||
        settings_.reverbVolume != previous.reverbVolume ||
        settings_.reverbFadeTime != previous.reverbFadeTime ||
        !(settings_.reverbPreset == previous.reverbPreset)) {
        codeReverb_ = false;
        ApplyWorldReverb();
    }

    if (replaced || !(settings_.ambientZone == previous.ambientZone)) {
        auto set = engine_->SetSceneDefaultInterior(scene_, settings_.ambientZone);
        if (!set) {
            Log::Warning(LogEngineAudio,
                         "World setting defaultAmbientZone is out of range; the default is used "
                         "({Error})",
                         ErrorCodeName(set.Error()));
            (void)engine_->SetSceneDefaultInterior(scene_, ZoneInteriorSettings{});
        }
    }

    if (AppliesMix(world) && (replaced || !(settings_.baseMix == previous.baseMix))) {
        codeMix_ = false;
        ApplyWorldMix(world);
    }
}

void AudioWorldSubsystem::ReleaseWorldSettingsAssets(World& world) noexcept {
    if (settingsActor_.IsNull()) {
        return;
    }

    if (auto* loader = world.GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(settingsActor_, WorldDefaultReverbAssetSlot);
        loader->Release(settingsActor_, WorldDefaultMixAssetSlot);
    }

    settingsActor_ = ObjectHandle{};
    settingsPresetLoading_ = false;
    settingsMixLoading_ = false;
}

void AudioWorldSubsystem::ApplyWorldReverb() noexcept {
    // 읽는 동안에는 앞 리버브를 쓴다. 준비 통지가 다시 부른다.
    if (settingsPresetLoading_ || codeReverb_) {
        return;
    }

    ReverbSettingsValue value;
    value.apply = settings_.applyReverb;
    value.preset = settingsPreset_;
    value.volume = settings_.reverbVolume;
    value.fadeSeconds = settings_.reverbFadeTime;
    if (auto set = engine_->SetSceneDefaultReverb(scene_, value); !set) {
        Log::Warning(LogEngineAudio,
                     "World setting defaultReverb is out of range; no default reverb is used "
                     "({Error})",
                     ErrorCodeName(set.Error()));
        (void)engine_->SetSceneDefaultReverb(scene_, ReverbSettingsValue{});
    }
}

void AudioWorldSubsystem::ApplyWorldMix(World& world) noexcept {
    if (settingsMixLoading_ || codeMix_ || !AppliesMix(world)) {
        return;
    }

    if (settingsMix_) {
        if (auto set = engine_->SetBaseMix(settingsMix_); set) {
            changedBaseMix_ = true;
            return;
        }

        Log::Warning(LogEngineAudio, "World setting defaultBaseSoundMix cannot be used");
    }

    if (changedBaseMix_) {
        engine_->RestoreDefaultBaseMix();
        changedBaseMix_ = false;
    }
}

void AudioWorldSubsystem::OnWorldReverbReady(const ComponentAssetReady& ready) noexcept {
    auto* audio = ready.world->GetSubsystem<AudioWorldSubsystem>();
    if (audio == nullptr || audio->engine_ == nullptr || !audio->scene_.IsValid()) {
        return;
    }

    auto preset = ReadSharedValue<ReverbPresetValue>(
        ready,
        [](AudioEngineSubsystem& engine, AssetManager& assets, const AssetLease& lease) noexcept {
            return engine.MakeLoadedReverbPreset(assets, lease);
        });
    if (engine_audio_detail::KeepsCurrentAudioAsset(ready, preset)) {
        return;
    }

    audio->settingsPresetLoading_ = false;
    audio->settingsPreset_.Reset();
    if (preset) {
        audio->settingsPreset_ = Move(preset.Value());
    } else {
        engine_audio_detail::WarnAudioAssetFailed(ready, preset.Error());
    }

    audio->ApplyWorldReverb();
}

void AudioWorldSubsystem::OnWorldMixReady(const ComponentAssetReady& ready) noexcept {
    auto* audio = ready.world->GetSubsystem<AudioWorldSubsystem>();
    if (audio == nullptr || audio->engine_ == nullptr || !audio->scene_.IsValid()) {
        return;
    }

    auto mix = ReadSharedValue<MixSnapshotRef>(
        ready,
        [](AudioEngineSubsystem& engine, AssetManager& assets, const AssetLease& lease) noexcept {
            return engine.MakeLoadedMix(assets, lease);
        });
    if (engine_audio_detail::KeepsCurrentAudioAsset(ready, mix)) {
        return;
    }

    audio->settingsMixLoading_ = false;
    audio->settingsMix_ = mix ? Move(mix.Value()) : MixSnapshotRef{};
    if (!mix) {
        engine_audio_detail::WarnAudioAssetFailed(ready, mix.Error());
    }

    audio->ApplyWorldMix(*ready.world);
}

} // namespace rocks
