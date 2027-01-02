#include "ComponentAudioAssets.h"

#include <AudioAssets/AttenuationSettings.generated.h>
#include <AudioAssets/ConcurrencyGroup.generated.h>
#include <AudioAssets/SoundCategory.generated.h>
#include <AudioAssets/SoundEffectChain.generated.h>
#include <AudioAssets/SoundEffectPreset.generated.h>
#include <AudioAssets/SoundSource.generated.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <EngineAudio/SoundGraphParameter.generated.h>
#include <World/Primitives/RenderVisualizerScene.h>
#include <World/World.h>

// AudioComponent의 에셋 참조다(Docs/Design/AudioSystem 3.63.3절 AU11a 사운드, 3.63.5절 AU11b 감쇠·
// 분류·동시 발음 그룹).
namespace rocks {

static_assert(ComponentSoundConcurrencyAssetSlotCount == MaxConcurrencyGroups,
              "each concurrency group of a component needs its own asset slot");

using engine_audio_detail::IsAudioAssetLoading;
using engine_audio_detail::ReadSharedValue;
using engine_audio_detail::ReleaseAudioAsset;
using engine_audio_detail::RequestAudioAsset;
using engine_audio_detail::RequestShownAudioAsset;

bool AudioComponent::IsAssetLoadPending() const noexcept {
    if (!IsRegistered()) {
        return false;
    }

    bool pending = IsAudioAssetLoading(*this, ComponentSoundAssetSlot) ||
                   IsAudioAssetLoading(*this, ComponentSoundAttenuationAssetSlot) ||
                   IsAudioAssetLoading(*this, ComponentSoundCategoryAssetSlot) ||
                   IsAudioAssetLoading(*this, ComponentSoundEffectChainAssetSlot);
    for (uint32 index = 0; index < concurrencyAssets_.Size() && index < MaxConcurrencyGroups;
         ++index) {
        pending =
            pending || IsAudioAssetLoading(*this, ComponentSoundConcurrencyAssetSlotFirst + index);
    }

    return pending || AreParametersLoading() || AreModulatorsLoading();
}

bool AudioComponent::IsReadyToStart() const noexcept {
    return !IsAssetLoadPending() && SceneComponent::IsReadyToStart();
}

Result<void> AudioComponent::OnRegister() noexcept {
    if (auto registered = SceneComponent::OnRegister(); !registered) {
        return registered;
    }

    RequestSound();
    RequestAttenuation();
    RequestCategory();
    RequestEffectChain();
    RequestConcurrency();
    RequestParameters();
    RequestModulators();
    BuildSavedModulation();
    return Result<void>::Success();
}

void AudioComponent::OnUnregister() noexcept {
    awaitingSound_ = false;
    // 해제하며 멈춘 재생은 알리지 않는다(3.63.7절). autoDestroy는 그대로 본다.
    endsQuietly_ = true;
    notifiedState_ = AudioPlayState::Stopped;
    // 에셋에서 온 값만 비운다. 코드로 넣은 값은 다시 얻을 길이 없으므로 남긴다.
    ReleaseAudioAsset(*this, ComponentSoundAssetSlot);
    if (soundFromAsset_) {
        sound_ = SoundSourceRef{};
        soundFromAsset_ = false;
    }

    shownAttenuation_ = SoundAttenuationRef{};
    ReleaseAudioAsset(*this, ComponentSoundAttenuationAssetSlot);
    if (attenuationFromAsset_) {
        attenuation_ = SoundAttenuationRef{};
        attenuationFromAsset_ = false;
    }

    ReleaseAudioAsset(*this, ComponentSoundCategoryAssetSlot);
    if (categoryFromAsset_) {
        category_ = SoundCategoryChainRef{};
        categoryFromAsset_ = false;
    }

    ReleaseAudioAsset(*this, ComponentSoundEffectChainAssetSlot);
    if (effectChainFromAsset_) {
        effectChain_ = SoundEffectChainRef{};
        effectChainFromAsset_ = false;
    }

    DropConcurrencyAssets();
    DropParameterAssets();
    DropModulators();
    savedModulation_.Reset();
    SceneComponent::OnUnregister();
}

Result<void> AudioComponent::SetSoundAsset(const SoftObjectRef<SoundSource>& asset) noexcept {
    const bool codeSound = sound_.IsValid() && !soundFromAsset_;
    if (asset == soundAsset_ && !codeSound) {
        return Result<void>::Success();
    }

    if (auto assigned = soundAsset_.TryAssign(asset); !assigned) {
        return assigned;
    }

    RestartSoundLoad();
    return Result<void>::Success();
}

Result<void> AudioComponent::SetSound(SoundSourceRef sound) noexcept {
    const bool replay = DropSound();
    // 빈 참조 대입은 할당하지 않는다.
    (void)soundAsset_.TryAssign(AssetId{}, StringView());
    sound_ = Move(sound);
    if (!replay || !sound_.IsValid()) {
        RefreshPlayState();
        return Result<void>::Success();
    }

    return Play();
}

Result<void>
AudioComponent::SetAttenuationAsset(const SoftObjectRef<AttenuationSettings>& asset) noexcept {
    const bool codeValue = attenuation_ && !attenuationFromAsset_;
    if (asset == attenuationAsset_ && !codeValue) {
        return Result<void>::Success();
    }

    if (auto assigned = attenuationAsset_.TryAssign(asset); !assigned) {
        return assigned;
    }

    RestartAttenuationLoad();
    return Result<void>::Success();
}

Result<void> AudioComponent::SetAttenuation(SoundAttenuationRef attenuation) noexcept {
    if (attenuation) {
        if (auto valid = ValidateSoundAttenuation(*attenuation.Get()); !valid) {
            return valid;
        }
    }

    ReleaseAudioAsset(*this, ComponentSoundAttenuationAssetSlot);
    (void)attenuationAsset_.TryAssign(AssetId{}, StringView());
    attenuation_ = Move(attenuation);
    attenuationFromAsset_ = false;
    SendAttenuation();
    PlayAfterLoad();
    return Result<void>::Success();
}

Result<void> AudioComponent::SetCategoryAsset(const SoftObjectRef<SoundCategory>& asset) noexcept {
    const bool codeValue = category_ && !categoryFromAsset_;
    if (asset == categoryAsset_ && !codeValue) {
        return Result<void>::Success();
    }

    if (auto assigned = categoryAsset_.TryAssign(asset); !assigned) {
        return assigned;
    }

    RestartCategoryLoad();
    return Result<void>::Success();
}

void AudioComponent::SetCategory(SoundCategoryChainRef chain) noexcept {
    ReleaseAudioAsset(*this, ComponentSoundCategoryAssetSlot);
    (void)categoryAsset_.TryAssign(AssetId{}, StringView());
    category_ = Move(chain);
    categoryFromAsset_ = false;
    PlayAfterLoad();
}

Result<void>
AudioComponent::SetEffectChainAsset(const SoftObjectRef<SoundEffectChain>& asset) noexcept {
    const bool codeValue = effectChain_ && !effectChainFromAsset_;
    if (asset == effectChainAsset_ && !codeValue) {
        return Result<void>::Success();
    }

    if (auto assigned = effectChainAsset_.TryAssign(asset); !assigned) {
        return assigned;
    }

    RestartEffectChainLoad();
    return Result<void>::Success();
}

void AudioComponent::SetEffectChain(SoundEffectChainRef chain) noexcept {
    ReleaseAudioAsset(*this, ComponentSoundEffectChainAssetSlot);
    (void)effectChainAsset_.TryAssign(AssetId{}, StringView());
    effectChain_ = Move(chain);
    effectChainFromAsset_ = false;
    PlayAfterLoad();
}

Result<void>
AudioComponent::SetConcurrencyAssets(Span<const SoftObjectRef<ConcurrencyGroup>> assets) noexcept {
    if (assets.Size() > MaxConcurrencyGroups) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Array<SoftObjectRef<ConcurrencyGroup>> copies(*allocator_);
    for (const SoftObjectRef<ConcurrencyGroup>& asset : assets) {
        SoftObjectRef<ConcurrencyGroup> copy(*allocator_);
        if (auto assigned = copy.TryAssign(asset); !assigned) {
            return assigned;
        }

        if (auto added = copies.TryPushBack(Move(copy)); !added) {
            return added;
        }
    }

    concurrencyAssets_ = Move(copies);
    RestartConcurrencyLoad();
    return Result<void>::Success();
}

Result<void> AudioComponent::SetConcurrency(Span<const SoundConcurrencyEntry> entries) noexcept {
    if (auto valid = ValidateSoundConcurrencyEntries(entries.Data(), entries.Size()); !valid) {
        return valid;
    }

    DropConcurrencyAssets();
    concurrencyAssets_.Clear();
    concurrencyCount_ = static_cast<uint32>(entries.Size());
    for (uint32 index = 0; index < concurrencyCount_; ++index) {
        concurrency_[index] = entries[index];
    }

    PlayAfterLoad();
    return Result<void>::Success();
}

bool AudioComponent::DropSound() noexcept {
    const bool playing = IsPlaying();
    StopPlayback(audio::DefaultStopFadeFrames);
    // 바꾸느라 멈춘 재생의 끝은 알리지 않고 autoDestroy도 보지 않는다(UE SetSound가 bAutoDestroy를
    // 잠시 끈다).
    lastPlayback_ = PlaybackHandle{};
    awaitingSound_ = false;
    ReleaseAudioAsset(*this, ComponentSoundAssetSlot);
    sound_ = SoundSourceRef{};
    soundFromAsset_ = false;
    shownAttenuation_ = SoundAttenuationRef{};
    return playing;
}

void AudioComponent::RestartSoundLoad() noexcept {
    const bool replay = DropSound();
    if (soundAsset_.IsNull() || !IsRegistered()) {
        RefreshPlayState();
        return;
    }

    RequestSound();
    if (!replay) {
        return;
    }

    // Play가 내는 상태 알림에서 컴포넌트가 사라질 수 있다.
    const AssetId asset = soundAsset_.asset;
    if (auto played = Play(); !played) {
        Log::Warning(LogEngineAudio, "Sound {Asset} could not replace the playing sound ({Error})",
                     asset, ErrorCodeName(played.Error()));
    }
}

void AudioComponent::RestartAttenuationLoad() noexcept {
    ReleaseAudioAsset(*this, ComponentSoundAttenuationAssetSlot);
    attenuation_ = SoundAttenuationRef{};
    attenuationFromAsset_ = false;
    if (IsRegistered()) {
        RequestAttenuation();
    }

    // 로드하는 동안 재생 중인 소리는 옛 감쇠를 쓴다(준비되면 바꾼다).
    if (!IsAudioAssetLoading(*this, ComponentSoundAttenuationAssetSlot)) {
        SendAttenuation();
        PlayAfterLoad();
    }
}

void AudioComponent::RestartCategoryLoad() noexcept {
    ReleaseAudioAsset(*this, ComponentSoundCategoryAssetSlot);
    category_ = SoundCategoryChainRef{};
    categoryFromAsset_ = false;
    if (IsRegistered()) {
        RequestCategory();
    }

    PlayAfterLoad();
}

void AudioComponent::RestartEffectChainLoad() noexcept {
    ReleaseAudioAsset(*this, ComponentSoundEffectChainAssetSlot);
    effectChain_ = SoundEffectChainRef{};
    effectChainFromAsset_ = false;
    if (IsRegistered()) {
        RequestEffectChain();
    }

    PlayAfterLoad();
}

void AudioComponent::RestartConcurrencyLoad() noexcept {
    DropConcurrencyAssets();
    concurrencyCount_ = 0;
    if (IsRegistered()) {
        RequestConcurrency();
    }

    PlayAfterLoad();
}

void AudioComponent::DropConcurrencyAssets() noexcept {
    for (uint32 index = 0; index < ComponentSoundConcurrencyAssetSlotCount; ++index) {
        ReleaseAudioAsset(*this, ComponentSoundConcurrencyAssetSlotFirst + index);
        loadedConcurrency_[index] = SoundConcurrencyEntry{};
    }

    loadedConcurrencyMask_ = 0;
}

void AudioComponent::RequestSound() noexcept {
    RequestShownAudioAsset(*this, ComponentSoundAssetSlot, soundAsset_, &OnSoundReady);
}

void AudioComponent::RequestAttenuation() noexcept {
    RequestShownAudioAsset(*this, ComponentSoundAttenuationAssetSlot, attenuationAsset_,
                           &OnAttenuationReady);
}

void AudioComponent::RequestCategory() noexcept {
    RequestAudioAsset(*this, ComponentSoundCategoryAssetSlot, categoryAsset_, &OnCategoryReady);
}

void AudioComponent::RequestEffectChain() noexcept {
    RequestAudioAsset(*this, ComponentSoundEffectChainAssetSlot, effectChainAsset_,
                      &OnEffectChainReady);
}

void AudioComponent::RequestConcurrency() noexcept {
    if (concurrencyAssets_.Size() > MaxConcurrencyGroups) {
        Log::Warning(LogEngineAudio,
                     "Audio component #{Slot} lists {Count} concurrency groups; only the first "
                     "{Limit} are used",
                     Handle().slot, concurrencyAssets_.Size(), MaxConcurrencyGroups);
    }

    const usize count =
        math::Min(concurrencyAssets_.Size(), static_cast<usize>(MaxConcurrencyGroups));
    for (usize index = 0; index < count; ++index) {
        const SoftObjectRef<ConcurrencyGroup>& group = concurrencyAssets_[index];
        // 같은 그룹을 두 번 넣으면 재생 하나를 두 번 센다.
        bool repeated = false;
        for (usize earlier = 0; earlier < index && !repeated; ++earlier) {
            repeated = concurrencyAssets_[earlier] == group;
        }

        if (!repeated) {
            RequestAudioAsset(*this,
                              ComponentSoundConcurrencyAssetSlotFirst + static_cast<uint32>(index),
                              group, &OnConcurrencyReady);
        }
    }
}

template <class Value>
void AudioComponent::DeliverAsset(const ComponentAssetReady& ready, Result<Value> value,
                                  void (AudioComponent::*apply)(const ComponentAssetReady&,
                                                                Value) noexcept) noexcept {
    if (engine_audio_detail::KeepsCurrentAudioAsset(ready, value)) {
        return;
    }

    if (!value) {
        engine_audio_detail::WarnAudioAssetFailed(ready, value.Error());
    }

    // 컴포넌트가 사라졌으면 With가 실패한다(할 일 없음).
    (void)ready.world->With<AudioComponent>(
        ready.component, [&](AudioComponent& component) noexcept {
            (component.*apply)(ready, value ? Move(value.Value()) : Value{});
            component.PlayAfterLoad();
        });
}

#if ROCKS_WITH_EDITOR_DATA
namespace {

// 감쇠 값이 와서 선이 달라졌다. Realtime을 끈 viewport도 다시 그리게 한다.
void RedrawSelectionLines(World& world) noexcept {
    if (RenderVisualizerScene* scene = world.GetRenderVisualizerScene()) {
        scene->NotifyVisualizersChanged();
    }
}

} // namespace
#endif

void AudioComponent::OnSoundReady(const ComponentAssetReady& ready) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    // 소리를 내지 않는 편집 World는 감쇠만 읽는다(3.63.13절).
    if (!engine_audio_detail::CanHearSound(*ready.world)) {
        DeliverAsset(ready, engine_audio_detail::ReadShownAttenuation(ready),
                     &AudioComponent::ApplyShownAttenuation);
        RedrawSelectionLines(*ready.world);
        return;
    }
#endif

    DeliverAsset(
        ready,
        ReadSharedValue<SoundSourceRef>(ready,
                                        [](AudioEngineSubsystem& engine, AssetManager& assets,
                                           const AssetLease& lease) noexcept {
                                            return engine.MakeLoadedPlayable(assets, lease);
                                        }),
        &AudioComponent::ApplyLoadedSound);
}

void AudioComponent::OnAttenuationReady(const ComponentAssetReady& ready) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    if (!engine_audio_detail::CanHearSound(*ready.world)) {
        DeliverAsset(ready, engine_audio_detail::ReadShownAttenuation(ready),
                     &AudioComponent::ApplyLoadedAttenuation);
        RedrawSelectionLines(*ready.world);
        return;
    }
#endif

    DeliverAsset(
        ready,
        ReadSharedValue<SoundAttenuationRef>(ready,
                                             [](AudioEngineSubsystem& engine, AssetManager& assets,
                                                const AssetLease& lease) noexcept {
                                                 return engine.MakeLoadedAttenuation(assets, lease);
                                             }),
        &AudioComponent::ApplyLoadedAttenuation);
}

void AudioComponent::OnCategoryReady(const ComponentAssetReady& ready) noexcept {
    DeliverAsset(ready,
                 ReadSharedValue<SoundCategoryChainRef>(
                     ready,
                     [](AudioEngineSubsystem& engine, AssetManager& assets,
                        const AssetLease& lease) noexcept {
                         return engine.MakeLoadedCategory(assets, lease);
                     }),
                 &AudioComponent::ApplyLoadedCategory);
}

void AudioComponent::OnEffectChainReady(const ComponentAssetReady& ready) noexcept {
    DeliverAsset(
        ready,
        ReadSharedValue<SoundEffectChainRef>(ready,
                                             [](AudioEngineSubsystem& engine, AssetManager& assets,
                                                const AssetLease& lease) noexcept {
                                                 return engine.MakeLoadedEffectChain(assets, lease);
                                             }),
        &AudioComponent::ApplyLoadedEffectChain);
}

void AudioComponent::OnConcurrencyReady(const ComponentAssetReady& ready) noexcept {
    DeliverAsset(ready,
                 ReadSharedValue<SoundConcurrencyEntry>(
                     ready,
                     [](AudioEngineSubsystem& engine, AssetManager& assets,
                        const AssetLease& lease) noexcept {
                         return engine.MakeLoadedConcurrency(assets, lease);
                     }),
                 &AudioComponent::ApplyLoadedConcurrency);
}

void AudioComponent::OnParameterClipReady(const ComponentAssetReady& ready) noexcept {
    DeliverAsset(ready,
                 ReadSharedValue<soundgraph::SoundGraphClip>(
                     ready,
                     [](AudioEngineSubsystem& engine, AssetManager& assets,
                        const AssetLease& lease) noexcept {
                         return engine.MakeLoadedGraphClip(assets, lease);
                     }),
                 &AudioComponent::ApplyLoadedParameterClip);
}

void AudioComponent::OnParameterBankReady(const ComponentAssetReady& ready) noexcept {
    DeliverAsset(
        ready,
        ReadSharedValue<WaveTableBankRef>(ready,
                                          [](AudioEngineSubsystem& engine, AssetManager& assets,
                                             const AssetLease& lease) noexcept {
                                              return engine.MakeLoadedWaveTableBank(assets, lease);
                                          }),
        &AudioComponent::ApplyLoadedParameterBank);
}

void AudioComponent::OnModulatorReady(const ComponentAssetReady& ready) noexcept {
    DeliverAsset(
        ready,
        ReadSharedValue<ControlModulatorRef>(ready,
                                             [](AudioEngineSubsystem& engine, AssetManager& assets,
                                                const AssetLease& lease) noexcept {
                                                 return engine.MakeLoadedModulator(assets, lease);
                                             }),
        &AudioComponent::ApplyLoadedModulator);
}

// 아래는 요청한 에셋을 지금 참조와 대조한다. 늦게 끝난 옛 요청이 바뀐 참조 자리에 들어가지 않게
// 한다(EngineRuntime ERD64). 실패면 값이 비어 있다.
void AudioComponent::ApplyLoadedSound(const ComponentAssetReady& ready,
                                      SoundSourceRef sound) noexcept {
    if (soundAsset_.asset == ready.asset && sound.IsValid()) {
        sound_ = Move(sound);
        soundFromAsset_ = true;
    }
}

void AudioComponent::ApplyLoadedAttenuation(const ComponentAssetReady& ready,
                                            SoundAttenuationRef attenuation) noexcept {
    if (attenuationAsset_.asset != ready.asset) {
        return;
    }

    attenuationFromAsset_ = static_cast<bool>(attenuation);
    attenuation_ = Move(attenuation);
    SendAttenuation();
}

void AudioComponent::ApplyLoadedCategory(const ComponentAssetReady& ready,
                                         SoundCategoryChainRef chain) noexcept {
    if (categoryAsset_.asset == ready.asset) {
        categoryFromAsset_ = static_cast<bool>(chain);
        category_ = Move(chain);
    }
}

void AudioComponent::ApplyLoadedEffectChain(const ComponentAssetReady& ready,
                                            SoundEffectChainRef chain) noexcept {
    if (effectChainAsset_.asset == ready.asset) {
        effectChainFromAsset_ = static_cast<bool>(chain);
        effectChain_ = Move(chain);
    }
}

void AudioComponent::ApplyLoadedConcurrency(const ComponentAssetReady& ready,
                                            SoundConcurrencyEntry entry) noexcept {
    const uint32 index = ready.slot - ComponentSoundConcurrencyAssetSlotFirst;
    if (entry.key != 0 && index < concurrencyAssets_.Size() &&
        concurrencyAssets_[index].asset == ready.asset) {
        loadedConcurrency_[index] = entry;
        loadedConcurrencyMask_ |= 1u << index;
    }
}

void AudioComponent::SendAttenuation() noexcept {
    AudioWorldSubsystem* audio = Subsystem();
    if (audio == nullptr || !HasActivePlayback()) {
        return;
    }

    if (auto sent = audio->SetPlaybackAttenuation(playback_, attenuation_); !sent) {
        Log::Warning(LogEngineAudio,
                     "Audio component #{Slot} could not change the attenuation of its playing "
                     "sound ({Error})",
                     Handle().slot, ErrorCodeName(sent.Error()));
    }
}

void AudioComponent::PlayAfterLoad() noexcept {
    if (!awaitingSound_ || IsAssetLoadPending()) {
        return;
    }

    awaitingSound_ = false;
    // 소리가 없으면 로드에 실패했다(경고는 이미 남겼다).
    if (sound_.IsValid()) {
        auto played = StartPlay(awaitingStart_, awaitingFade_);
        if (played) {
            RefreshPlayState();
            return;
        }

        Log::Warning(LogEngineAudio,
                     "Audio component #{Slot} loaded its assets but could not play ({Error})",
                     Handle().slot, ErrorCodeName(played.Error()));
    }

    FinishUnstartedPlay();
}

} // namespace rocks
