#include "../CopyPlayableHaptic.h"

#include <AssetRuntime/AssetManager.h>
#include <Attenuation/ShapeAttenuation.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Gameplay/Components/HapticComponent.generated.h>
#include <Gameplay/Components/HapticComponent.h>
#include <Gameplay/GameplayTypes.h>
#include <InputActions/Haptics/HapticAttenuation.generated.h>
#include <InputActions/Haptics/HapticEffectAsset.generated.h>
#include <InputActions/InputAssetAccess.h>
#include <World/Primitives/RenderVisualizerScene.h>
#include <World/World.h>

// 월드의 진동 컴포넌트의 에셋이다(Docs/Design/InputActions 10.3절). 같은 에셋을 쓰는 컴포넌트는
// 커브를 평탄화한 사본 하나를 나눈다(EngineRuntime 33.5절).
namespace rocks {

namespace haptic_component_assets_cpp {

namespace {

template <class Value>
struct SharedHapticValue final : ComponentAssetShared {
    explicit SharedHapticValue(Allocator& allocator) noexcept : value(allocator) {
    }

    Value value;
};

// 준비된 에셋의 사본이다. 없으면 copy(manager, lease, out)로 만들어 나눈다.
template <class Value>
Result<SharedPtr<const Value>>
ReadSharedValue(const ComponentAssetReady& ready,
                Result<void> (*copy)(AssetManager&, const AssetLease&, Value&) noexcept) noexcept {
    using Shared = SharedHapticValue<Value>;
    using Read = Result<SharedPtr<const Value>>;
    if (ready.error != ErrorCode::None) {
        return Read::Failure(ready.error);
    }

    if (SharedPtr<const Shared> found = ready.loader->FindShared<Shared>(ready)) {
        return Read::Success(SharedPtr<const Value>(found, &found->value));
    }

    auto made = SharedPtr<Shared>::TryMake(*ready.allocator, *ready.allocator);
    if (!made) {
        return Read::Failure(made.Error());
    }

    if (auto copied = copy(*ready.manager, *ready.lease, made.Value()->value); !copied) {
        return Read::Failure(copied.Error());
    }

    if (auto added = ready.loader->AddShared(ready, made.Value()); !added) {
        // 나누지 못해도 이 컴포넌트는 쓸 수 있다.
        Log::Warning(LogGameplay, "Haptic asset {Asset} is not shared between components ({Error})",
                     ready.asset, ErrorCodeName(added.Error()));
    }

    return Read::Success(SharedPtr<const Value>(made.Value(), &made.Value()->value));
}

// 읽지 못한 것을 알린다. 새 판이면 지금 값을 그대로 쓰므로 참이다.
bool ReportFailure(const ComponentAssetReady& ready, ErrorCode error) noexcept {
    if (ready.refreshed) {
        ready.loader->KeepCurrentVersion(ready, error);
        return true;
    }

    Log::Warning(LogGameplay, "Haptic asset {Asset} failed to load ({Error})", ready.asset,
                 ErrorCodeName(error));
    return false;
}

ComponentAssetLoader* LoaderOf(const Component& component) noexcept {
    return component.HasWorld() ? component.GetWorld().GetSubsystem<ComponentAssetLoader>()
                                : nullptr;
}

template <class T>
void RequestAsset(const Component& component, uint32 slot, const SoftObjectRef<T>& asset,
                  ComponentAssetReadyFn ready) noexcept {
    if (asset.IsNull()) {
        return;
    }

    ComponentAssetLoader* loader = LoaderOf(component);
    if (loader == nullptr) {
        Log::Warning(LogGameplay,
                     "Haptic asset {Asset} is not loaded: the world has no ComponentAssetLoader",
                     asset.asset);
        return;
    }

    if (asset.objectPath.ByteCount() != 0) {
        Log::Warning(LogGameplay,
                     "Haptic asset {Asset} is not loaded: sub-object paths are not supported",
                     asset.asset);
        return;
    }

    if (auto requested =
            loader->Request(component.Handle(), slot, asset.asset, GeneratedType<T>::Id(), ready);
        !requested) {
        Log::Warning(LogGameplay, "Haptic asset {Asset} could not be requested ({Error})",
                     asset.asset, ErrorCodeName(requested.Error()));
    }
}

void ReleaseAsset(const Component& component, uint32 slot) noexcept {
    if (ComponentAssetLoader* loader = LoaderOf(component)) {
        loader->Release(component.Handle(), slot);
    }
}

bool IsLoading(const Component& component, uint32 slot) noexcept {
    const ComponentAssetLoader* loader = LoaderOf(component);
    return loader != nullptr && loader->IsPending(component.Handle(), slot);
}

} // namespace

} // namespace haptic_component_assets_cpp

bool HapticComponent::IsEffectLoading() const noexcept {
    using namespace haptic_component_assets_cpp;
    return IsLoading(*this, ComponentHapticEffectAssetSlot);
}

bool HapticComponent::IsAttenuationLoading() const noexcept {
    using namespace haptic_component_assets_cpp;
    return !overrideAttenuation && IsLoading(*this, ComponentHapticAttenuationAssetSlot);
}

bool HapticComponent::IsAssetLoadPending() const noexcept {
    return IsRegistered() && (IsEffectLoading() || IsAttenuationLoading());
}

bool HapticComponent::IsReadyToStart() const noexcept {
    return !IsAssetLoadPending() && SceneComponent::IsReadyToStart();
}

Result<void> HapticComponent::OnRegister() noexcept {
    if (auto registered = SceneComponent::OnRegister(); !registered) {
        return registered;
    }

    RequestEffect();
    RequestAttenuation();
    return Result<void>::Success();
}

void HapticComponent::OnUnregister() noexcept {
    using namespace haptic_component_assets_cpp;
    awaiting_ = false;
    LeavePlayback();
    ReleaseAsset(*this, ComponentHapticEffectAssetSlot);
    // 에셋에서 온 값만 비운다. 코드로 넣은 값은 다시 얻을 길이 없다.
    if (effectFromAsset_) {
        effect_.Reset();
        effectFromAsset_ = false;
    }

    ReleaseAsset(*this, ComponentHapticAttenuationAssetSlot);
    attenuation_.Reset();
    SceneComponent::OnUnregister();
}

void HapticComponent::LeavePlayback() noexcept {
    WorldHapticPlayer* player = Player();
    const WorldHapticId id = playback_;
    playback_ = InvalidWorldHapticId;
    if (player == nullptr || id == InvalidWorldHapticId) {
        return;
    }

    // 재생성되면 새 컴포넌트가 다시 재생한다. 반복은 멈출 주인이 없어진다.
    if (stopWhenOwnerDestroyed || looping || IsAttenuationMissing() ||
        GetWorld().IsEndedForRegeneration(Handle())) {
        (void)player->Stop(id);
        return;
    }

    if (!overrideAttenuation) {
        player->Detach(id, attenuation_);
        return;
    }

    Result<void> left = ValidateShapeAttenuation(attenuationOverrides.View());
    if (left) {
        auto copy = SharedPtr<ShapeAttenuationSettings>::TryMake(*allocator_, *allocator_);
        left = copy ? copy.Value()->TryCopyFrom(attenuationOverrides)
                    : Result<void>::Failure(copy.Error());
        if (left) {
            player->Detach(id, Move(copy.Value()));
            return;
        }
    }

    (void)player->Stop(id);
    Log::Warning(LogGameplay,
                 "Haptic component #{Slot} stopped its effect when it was removed: the attenuation "
                 "could not be kept ({Error})",
                 Handle().slot, ErrorCodeName(left.Error()));
}

Result<void>
HapticComponent::SetEffectAsset(const SoftObjectRef<input::HapticEffectAsset>& asset) noexcept {
    const bool codeEffect = effect_ && !effectFromAsset_;
    if (asset == effectAsset_ && !codeEffect) {
        return Result<void>::Success();
    }

    if (auto assigned = effectAsset_.TryAssign(asset); !assigned) {
        return assigned;
    }

    RestartEffectLoad();
    return Result<void>::Success();
}

Result<void> HapticComponent::SetEffect(const input::HapticEffect& effect) noexcept {
    using namespace haptic_component_assets_cpp;
    auto copy = detail::CopyPlayableHaptic(effect, *allocator_);
    if (!copy) {
        return Result<void>::Failure(copy.Error());
    }

    const bool replay = IsPlaying();
    ReleaseAsset(*this, ComponentHapticEffectAssetSlot);
    // 빈 참조 대입은 할당하지 않는다.
    (void)effectAsset_.TryAssign(AssetId{}, StringView());
    effect_ = Move(copy.Value());
    effectFromAsset_ = false;
    ReplayAfterChange(replay);
    return Result<void>::Success();
}

Result<void> HapticComponent::SetAttenuationAsset(
    const SoftObjectRef<input::HapticAttenuation>& asset) noexcept {
    if (asset == attenuationAsset_) {
        return Result<void>::Success();
    }

    if (auto assigned = attenuationAsset_.TryAssign(asset); !assigned) {
        return assigned;
    }

    RestartAttenuationLoad();
    return Result<void>::Success();
}

void HapticComponent::RequestEffect() noexcept {
    using namespace haptic_component_assets_cpp;
    // 게임 World에서만 재생한다.
    if (Player() != nullptr && GetWorld().Kind() != WorldKind::Editor) {
        RequestAsset(*this, ComponentHapticEffectAssetSlot, effectAsset_, &OnEffectReady);
    }
}

void HapticComponent::RequestAttenuation() noexcept {
    using namespace haptic_component_assets_cpp;
    // 편집 World는 감쇠의 모양을 그린다(10.7절).
    if (Player() != nullptr || GetWorld().Kind() == WorldKind::Editor) {
        RequestAsset(*this, ComponentHapticAttenuationAssetSlot, attenuationAsset_,
                     &OnAttenuationReady);
    }
}

void HapticComponent::RestartEffectLoad() noexcept {
    using namespace haptic_component_assets_cpp;
    const bool replay = IsPlaying();
    ReleaseAsset(*this, ComponentHapticEffectAssetSlot);
    effect_.Reset();
    effectFromAsset_ = false;
    if (IsRegistered()) {
        RequestEffect();
    }

    ReplayAfterChange(replay);
}

void HapticComponent::ReplayAfterChange(bool replay) noexcept {
    if (!replay) {
        return;
    }

    if (!effect_ && effectAsset_.IsNull()) {
        Stop();
        return;
    }

    World& world = GetWorld();
    const ObjectHandle self = Handle();
    auto played = Play();
    if (played) {
        return;
    }

    // 새 효과를 낼 수 없으면 앞의 재생을 끝낸다. 알림이 컴포넌트를 파괴했으면 할 일이 없다.
    (void)world.With<HapticComponent>(self, [&](HapticComponent& component) noexcept {
        if (component.IsEnding()) {
            return;
        }

        Log::Warning(LogGameplay,
                     "Haptic component #{Slot} could not play its new effect ({Error})", self.slot,
                     ErrorCodeName(played.Error()));
        component.Stop();
    });
}

void HapticComponent::RestartAttenuationLoad() noexcept {
    using namespace haptic_component_assets_cpp;
    ReleaseAsset(*this, ComponentHapticAttenuationAssetSlot);
    if (IsRegistered()) {
        RequestAttenuation();
    }

    // 로드하는 동안 재생 중인 진동은 앞의 감쇠를 쓴다.
    if (!IsLoading(*this, ComponentHapticAttenuationAssetSlot)) {
        ApplyAttenuation({});
    }
}

void HapticComponent::ApplyAttenuation(
    SharedPtr<const ShapeAttenuationSettings> attenuation) noexcept {
    attenuation_ = Move(attenuation);
    if (playback_ != InvalidWorldHapticId && IsAttenuationMissing()) {
        Stop();
        return;
    }

    PlayAfterLoad();
}

void HapticComponent::OnEffectReady(const ComponentAssetReady& ready) noexcept {
    using namespace haptic_component_assets_cpp;
    auto read = ReadSharedValue<input::HapticEffect>(ready, &input::CopyHapticEffect);
    if (!read && ReportFailure(ready, read.Error())) {
        return;
    }

    (void)ready.world->With<HapticComponent>(
        ready.component, [&](HapticComponent& component) noexcept {
            // 늦게 끝난 옛 요청은 버린다.
            if (read && component.effectAsset_.asset == ready.asset) {
                component.effect_ = Move(read.Value());
                component.effectFromAsset_ = true;
            }

            component.PlayAfterLoad();
        });
}

void HapticComponent::OnAttenuationReady(const ComponentAssetReady& ready) noexcept {
    using namespace haptic_component_assets_cpp;
    auto read = ReadSharedValue<ShapeAttenuationSettings>(ready, &input::CopyHapticAttenuation);
    if (!read && ReportFailure(ready, read.Error())) {
        return;
    }

    (void)ready.world->With<HapticComponent>(
        ready.component, [&](HapticComponent& component) noexcept {
            if (component.attenuationAsset_.asset == ready.asset) {
                component.ApplyAttenuation(read ? Move(read.Value())
                                                : SharedPtr<const ShapeAttenuationSettings>{});
            }
        });
#if ROCKS_WITH_EDITOR_DATA
    // 선택 선이 달라졌다. Realtime을 끈 viewport도 다시 그리게 한다.
    if (RenderVisualizerScene* scene = ready.world->GetRenderVisualizerScene()) {
        scene->NotifyVisualizersChanged();
    }
#endif
}

void HapticComponent::PlayAfterLoad() noexcept {
    if (!awaiting_ || IsEffectLoading() || IsAttenuationLoading()) {
        return;
    }

    awaiting_ = false;
    // 에셋을 읽지 못했으면 이미 알렸다.
    if (effect_ && !IsAttenuationMissing()) {
        auto started = StartPlayback(awaitingStart_);
        if (started) {
            return;
        }

        Log::Warning(LogGameplay,
                     "Haptic component #{Slot} loaded its assets but could not play ({Error})",
                     Handle().slot, ErrorCodeName(started.Error()));
    }

    FinishPlayback(false);
}

} // namespace rocks
