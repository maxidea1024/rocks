#include <Attenuation/ShapeAttenuation.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Gameplay/Components/HapticComponent.generated.h>
#include <Gameplay/Components/HapticComponent.h>
#include <Gameplay/GameplayTypes.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <World/World.h>

// 월드의 진동 컴포넌트의 재생이다(Docs/Design/InputActions 10.3절 — UE ForceFeedbackComponent.cpp).
// 에셋은 HapticComponentAssets.cpp에 있다. playbackFinished를 알리는 함수는 자신을 파괴할 수
// 있으므로, 부른 뒤에는 handle로 다시 찾는다.
namespace rocks {

HapticComponent::HapticComponent(Allocator& allocator) noexcept
    : SceneComponent(allocator), attenuationOverrides(allocator), playbackFinished(allocator),
      effectAsset_(allocator), attenuationAsset_(allocator), allocator_(&allocator) {
}

WorldHapticPlayer* HapticComponent::Player() const noexcept {
    auto* gameplay = HasWorld() ? GetWorld().GetSubsystem<GameplayWorldSubsystem>() : nullptr;
    return gameplay != nullptr ? &gameplay->WorldHaptics() : nullptr;
}

bool HapticComponent::IsEnding() const noexcept {
    return GetWorld().State() != WorldState::Playing || GetWorld().IsPendingDestroy(Handle()) ||
           GetWorld().IsEndedForRegeneration(Handle());
}

bool HapticComponent::TakePlayback() noexcept {
    const WorldHapticId id = playback_;
    playback_ = InvalidWorldHapticId;
    if (id == InvalidWorldHapticId) {
        return false;
    }

    if (WorldHapticPlayer* player = Player()) {
        (void)player->Stop(id);
    }

    return true;
}

Result<void> HapticComponent::Play(float startTime) noexcept {
    if (!math::IsFinite(startTime) || startTime < 0.0f || (!effect_ && effectAsset_.IsNull()) ||
        (overrideAttenuation && !ValidateShapeAttenuation(attenuationOverrides.View()))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 에셋을 정했는데 값이 없고 기다리지도 않으면 읽지 못한 것이다.
    const bool missing =
        (!effect_ && !IsEffectLoading()) || (IsAttenuationMissing() && !IsAttenuationLoading());
    if (!IsRegistered() || Player() == nullptr || IsEnding() || missing) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    awaiting_ = false;
    if (!TakePlayback()) {
        return StartPlayback(startTime);
    }

    World& world = GetWorld();
    const ObjectHandle self = Handle();
    playbackFinished.Broadcast({world.Objects(), world.Access(), self});
    Result<void> started = Result<void>::Failure(ErrorCode::NotReady);
    (void)world.With<HapticComponent>(self, [&](HapticComponent& component) noexcept {
        // 알림 안에서 시작한 재생은 이 재생이 대신한다.
        component.awaiting_ = false;
        (void)component.TakePlayback();
        started = component.StartPlayback(startTime);
    });
    return started;
}

bool HapticComponent::IsAttenuationMissing() const noexcept {
    return !overrideAttenuation && !attenuation_ && !attenuationAsset_.IsNull();
}

Result<void> HapticComponent::StartPlayback(float startTime) noexcept {
    // 앞의 알림이 컴포넌트를 파괴했을 수 있다.
    if (IsEnding()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (IsEffectLoading() || IsAttenuationLoading()) {
        awaiting_ = true;
        awaitingStart_ = startTime;
        return Result<void>::Success();
    }

    WorldHapticPlayer* player = Player();
    if (player == nullptr || !effect_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    WorldHapticSource source;
    ReadPlayingSource(source);
    auto played = player->Play(Handle(), Move(source), startTime);
    if (!played) {
        return Result<void>::Failure(played.Error());
    }

    playback_ = played.Value();
    return Result<void>::Success();
}

Result<void> HapticComponent::ScriptPlay() noexcept {
    return Play();
}

Result<void> HapticComponent::ScriptPlayFrom(float startTime) noexcept {
    return Play(startTime);
}

void HapticComponent::Stop() noexcept {
    const bool canceled = awaiting_;
    awaiting_ = false;
    const bool stopped = TakePlayback();
    if (stopped || canceled) {
        FinishPlayback(stopped);
    }
}

bool HapticComponent::IsPlaying() const noexcept {
    return awaiting_ || playback_ != InvalidWorldHapticId;
}

Result<void> HapticComponent::SetIntensityMultiplier(float value) noexcept {
    if (!math::IsFinite(value) || value < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    intensityMultiplier = value;
    return Result<void>::Success();
}

Result<void> HapticComponent::AdjustAttenuation(const ShapeAttenuationSettings& settings) noexcept {
    if (auto valid = ValidateShapeAttenuation(settings.View()); !valid) {
        return valid;
    }

    if (auto copied = attenuationOverrides.TryCopyFrom(settings); !copied) {
        return copied;
    }

    overrideAttenuation = true;
    // 감쇠 에셋만 기다리던 재생이면 이제 시작한다.
    PlayAfterLoad();
    return Result<void>::Success();
}

void HapticComponent::ReadPlayingSource(WorldHapticSource& source) const noexcept {
    // 새 효과를 로드하는 동안에는 재생이 없으므로 비어 있지 않다. 그래도 앞의 효과를 지우지 않는다.
    if (effect_) {
        source.effect = effect_;
    }

    source.location = WorldLocation();
    source.rotation = WorldQuaternion();
    source.intensity =
        math::IsFinite(intensityMultiplier) ? math::Max(intensityMultiplier, 0.0f) : 0.0f;
    source.looping = looping;
    source.ignoreTimeDilation = ignoreTimeDilation;
}

float HapticComponent::AttenuationAt(const Vec3d& location) const noexcept {
    if (!overrideAttenuation && !attenuation_) {
        // 감쇠 에셋을 아직 읽지 못했으면 월드 어디서나 최대로 떨지 않게 한다.
        return attenuationAsset_.IsNull() ? 1.0f : 0.0f;
    }

    const ShapeAttenuation shape =
        overrideAttenuation ? attenuationOverrides.View() : attenuation_->View();
    return ValidateShapeAttenuation(shape)
               ? EvaluateShapeAttenuation(shape, location, WorldLocation(), WorldQuaternion(), 1.0f)
               : 0.0f;
}

void HapticComponent::OnPlaybackFinished(WorldHapticId id) noexcept {
    if (playback_ == id) {
        playback_ = InvalidWorldHapticId;
        FinishPlayback(true);
    }
}

void HapticComponent::FinishPlayback(bool notify) noexcept {
    if (!HasWorld() || IsEnding()) {
        return;
    }

    World& world = GetWorld();
    const ObjectHandle self = Handle();
    if (notify) {
        playbackFinished.Broadcast({world.Objects(), world.Access(), self});
    }

    (void)world.With<HapticComponent>(self, [&](HapticComponent& component) noexcept {
        // 알림 안에서 다시 재생했으면 그 재생이 끝날 때 본다.
        if (!component.autoDestroy || component.IsPlaying() || component.IsEnding()) {
            return;
        }

        if (auto destroyed = world.DestroyFinishedComponent(self); !destroyed) {
            Log::Warning(LogGameplay,
                         "Haptic component #{Slot} could not be destroyed after playing ({Error})",
                         self.slot, ErrorCodeName(destroyed.Error()));
        }
    });
}

void HapticComponent::OnStart() noexcept {
    if (!autoActivate || (!effect_ && effectAsset_.IsNull())) {
        return;
    }

    // 읽지 못한 에셋은 이미 알렸다.
    if (auto played = Play(); !played && played.Error() != ErrorCode::NotReady) {
        Log::Warning(LogGameplay,
                     "Haptic component #{Slot} could not play when it started ({Error})",
                     Handle().slot, ErrorCodeName(played.Error()));
    }
}

void HapticComponent::OnDisable() noexcept {
    // 파괴도 먼저 컴포넌트를 끈다. 그때 진동을 남길지는 OnUnregister가 정한다.
    if (stopOnDisable && !IsEnding()) {
        Stop();
    }
}

} // namespace rocks
