#include "AudioEngineSettingsInternal.h"

#include <AssetRuntime/AssetManager.h>
#include <AudioAssets/AttenuationSettings.generated.h>
#include <AudioAssets/ConcurrencyGroup.generated.h>
#include <AudioAssets/SoundCategory.generated.h>
#include <AudioAssets/SoundSource.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <Platform/Atomics.h>
#include <World/World.h>

// AudioComponent의 에셋 참조다(Docs/Design/AudioSystem 3.63.3절 AU11a 사운드, 3.63.5절 AU11b 감쇠·
// 분류·동시 발음 그룹).
namespace rocks {

static_assert(ComponentSoundConcurrencyAssetSlotCount == MaxConcurrencyGroups,
              "each concurrency group of a component needs its own asset slot");

namespace {

// 같은 에셋을 쓰는 컴포넌트가 나누는 재생 값이다(EngineRuntime 33.5절).
template <class Value>
struct SharedAudioAssetValue final : ComponentAssetShared {
    Value value;
};

// 준비된 에셋의 재생 값이다: 나눠 쓰는 값이 있으면 그것, 없으면 make(engine, manager, lease)로
// 만들어 나눈다.
template <class Value, class Make>
Result<Value> ReadSharedValue(const ComponentAssetReady& ready, Make make) noexcept {
    using Shared = SharedAudioAssetValue<Value>;
    if (ready.error != ErrorCode::None) {
        return Result<Value>::Failure(ready.error);
    }

    if (SharedPtr<const Shared> found = ready.loader->FindShared<Shared>(ready)) {
        return Result<Value>::Success(found->value);
    }

    const auto* audio = ready.world->GetSubsystem<AudioWorldSubsystem>();
    AudioEngineSubsystem* engine = audio != nullptr ? audio->EngineAudio() : nullptr;
    if (engine == nullptr) {
        return Result<Value>::Failure(ErrorCode::NotReady);
    }

    Result<Value> made = make(*engine, *ready.manager, *ready.lease);
    if (!made) {
        return made;
    }

    // 나누지 못해도 이 컴포넌트는 쓸 수 있다.
    auto shared = SharedPtr<Shared>::TryMake(*ready.allocator);
    auto added = Result<void>::Failure(ErrorCode::OutOfMemory);
    if (shared) {
        shared.Value()->value = made.Value();
        added = ready.loader->AddShared(ready, Move(shared.Value()));
    }

    if (!added) {
        Log::Warning(LogEngineAudio,
                     "Audio asset {Asset} is not shared between components ({Error})", ready.asset,
                     ErrorCodeName(added.Error()));
    }

    return made;
}

} // namespace

bool AudioComponent::CanHearSound() const noexcept {
    const AudioWorldSubsystem* audio = Subsystem();
    const AudioEngineSubsystem* engine = audio != nullptr ? audio->EngineAudio() : nullptr;
    return engine != nullptr && engine->RunTraits().audioOutput;
}

bool AudioComponent::IsAssetLoadPending() const noexcept {
    if (!IsRegistered()) {
        return false;
    }

    bool pending = IsLoading(ComponentSoundAssetSlot) ||
                   IsLoading(ComponentSoundAttenuationAssetSlot) ||
                   IsLoading(ComponentSoundCategoryAssetSlot);
    for (uint32 index = 0; index < concurrencyAssets_.Size() && index < MaxConcurrencyGroups;
         ++index) {
        pending = pending || IsLoading(ComponentSoundConcurrencyAssetSlotFirst + index);
    }

    return pending;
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
    RequestConcurrency();
    return Result<void>::Success();
}

void AudioComponent::OnUnregister() noexcept {
    awaitingSound_ = false;
    // 해제하며 멈춘 재생은 알리지 않는다(3.63.7절). autoDestroy는 그대로 본다.
    endsQuietly_ = true;
    notifiedState_ = AudioPlayState::Stopped;
    // 에셋에서 온 값만 비운다. 코드로 넣은 값은 다시 얻을 길이 없으므로 남긴다.
    ReleaseAsset(ComponentSoundAssetSlot);
    if (soundFromAsset_) {
        sound_ = SoundSourceRef{};
        soundFromAsset_ = false;
    }

    ReleaseAsset(ComponentSoundAttenuationAssetSlot);
    if (attenuationFromAsset_) {
        attenuation_ = SoundAttenuationRef{};
        attenuationFromAsset_ = false;
    }

    ReleaseAsset(ComponentSoundCategoryAssetSlot);
    if (categoryFromAsset_) {
        category_ = SoundCategoryChainRef{};
        categoryFromAsset_ = false;
    }

    DropConcurrencyAssets();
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

    ReleaseAsset(ComponentSoundAttenuationAssetSlot);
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
    ReleaseAsset(ComponentSoundCategoryAssetSlot);
    (void)categoryAsset_.TryAssign(AssetId{}, StringView());
    category_ = Move(chain);
    categoryFromAsset_ = false;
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
    ReleaseAsset(ComponentSoundAssetSlot);
    sound_ = SoundSourceRef{};
    soundFromAsset_ = false;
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
    ReleaseAsset(ComponentSoundAttenuationAssetSlot);
    attenuation_ = SoundAttenuationRef{};
    attenuationFromAsset_ = false;
    if (IsRegistered()) {
        RequestAttenuation();
    }

    // 로드하는 동안 재생 중인 소리는 옛 감쇠를 쓴다(준비되면 바꾼다).
    if (!IsLoading(ComponentSoundAttenuationAssetSlot)) {
        SendAttenuation();
        PlayAfterLoad();
    }
}

void AudioComponent::RestartCategoryLoad() noexcept {
    ReleaseAsset(ComponentSoundCategoryAssetSlot);
    category_ = SoundCategoryChainRef{};
    categoryFromAsset_ = false;
    if (IsRegistered()) {
        RequestCategory();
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
        ReleaseAsset(ComponentSoundConcurrencyAssetSlotFirst + index);
        loadedConcurrency_[index] = SoundConcurrencyEntry{};
    }

    loadedConcurrencyMask_ = 0;
}

void AudioComponent::RequestSound() noexcept {
    RequestAsset(ComponentSoundAssetSlot, soundAsset_.asset, soundAsset_.objectPath.View(),
                 GeneratedType<SoundSource>::Id(), &OnSoundReady);
}

void AudioComponent::RequestAttenuation() noexcept {
    RequestAsset(ComponentSoundAttenuationAssetSlot, attenuationAsset_.asset,
                 attenuationAsset_.objectPath.View(), GeneratedType<AttenuationSettings>::Id(),
                 &OnAttenuationReady);
}

void AudioComponent::RequestCategory() noexcept {
    RequestAsset(ComponentSoundCategoryAssetSlot, categoryAsset_.asset,
                 categoryAsset_.objectPath.View(), GeneratedType<SoundCategory>::Id(),
                 &OnCategoryReady);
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
            RequestAsset(ComponentSoundConcurrencyAssetSlotFirst + static_cast<uint32>(index),
                         group.asset, group.objectPath.View(),
                         GeneratedType<ConcurrencyGroup>::Id(), &OnConcurrencyReady);
        }
    }
}

void AudioComponent::RequestAsset(uint32 slot, const AssetId& asset, StringView path, TypeId type,
                                  void (*ready)(const ComponentAssetReady&) noexcept) noexcept {
    if (asset.IsNull() || !CanHearSound()) {
        return;
    }

    auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        // 호스트 구성 문제라 프로세스에서 처음 한 번만 남긴다(EngineRuntime 33.4절).
        static uint32 reported = 0;
        if (platform::AtomicExchange(&reported, 1u) == 0) {
            Log::Warning(LogEngineAudio,
                         "Audio asset {Asset} is not loaded: the world has no "
                         "ComponentAssetLoader bound to an AssetManager",
                         asset);
        }

        return;
    }

    if (path.ByteCount() != 0) {
        Log::Warning(LogEngineAudio,
                     "Audio asset {Asset} is not loaded: sub-object paths are not supported",
                     asset);
        return;
    }

    if (auto requested = loader->Request(Handle(), slot, asset, type, ready); !requested) {
        Log::Warning(LogEngineAudio, "Audio asset {Asset} could not be requested ({Error})", asset,
                     ErrorCodeName(requested.Error()));
    }
}

void AudioComponent::ReleaseAsset(uint32 slot) noexcept {
    // OnUnregister에서는 World가 이미 등록 표시를 내렸으므로 World 연결로 판단한다(33.3절 4).
    if (!HasWorld()) {
        return;
    }

    if (auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(Handle(), slot);
    }
}

bool AudioComponent::IsLoading(uint32 slot) const noexcept {
    const auto* loader = HasWorld() ? GetWorld().GetSubsystem<ComponentAssetLoader>() : nullptr;
    return loader != nullptr && loader->IsPending(Handle(), slot);
}

template <class Value>
void AudioComponent::DeliverAsset(const ComponentAssetReady& ready, Result<Value> value,
                                  void (AudioComponent::*apply)(const ComponentAssetReady&,
                                                                Value) noexcept) noexcept {
    if (!value) {
        Log::Warning(LogEngineAudio,
                     "Audio asset {Asset} of an audio component failed to load ({Error})",
                     ready.asset, ErrorCodeName(value.Error()));
    }

    // 컴포넌트가 사라졌으면 With가 실패한다(할 일 없음).
    (void)ready.world->With<AudioComponent>(
        ready.component, [&](AudioComponent& component) noexcept {
            (component.*apply)(ready, value ? Move(value.Value()) : Value{});
            component.PlayAfterLoad();
        });
}

void AudioComponent::OnSoundReady(const ComponentAssetReady& ready) noexcept {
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

// 아래 넷은 요청한 에셋을 지금 참조와 대조한다. 늦게 끝난 옛 요청이 바뀐 참조 자리에 들어가지 않게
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
        auto played = StartPlay(awaitingStartFrame_, awaitingFade_);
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
