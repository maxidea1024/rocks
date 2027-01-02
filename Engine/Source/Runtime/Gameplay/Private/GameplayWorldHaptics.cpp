#include "CopyPlayableHaptic.h"

#include <Attenuation/ShapeAttenuation.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Gameplay/Components/HapticComponent.generated.h>
#include <Gameplay/Components/HapticComponent.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 월드의 한 자리에서 진동을 한 번 내는 함수다(Docs/Design/InputActions 10.6절).
namespace rocks {

namespace gameplay_world_haptics_cpp {

namespace {

Result<void> SetUpAttachedHaptic(HapticComponent& haptic, ObjectHandle attachTo,
                                 const input::HapticEffect& effect,
                                 const HapticAttachOptions& options) noexcept {
    const WorldHapticOptions& playback = options.playback;
    haptic.autoActivate = false;
    haptic.autoDestroy = true;
    haptic.stopWhenOwnerDestroyed = options.stopWhenOwnerDestroyed;
    haptic.looping = playback.looping;
    haptic.ignoreTimeDilation = playback.ignoreTimeDilation;
    if (auto set = haptic.SetIntensityMultiplier(playback.intensity); !set) {
        return set;
    }

    if (auto set = haptic.SetEffect(effect); !set) {
        return set;
    }

    if (playback.attenuation != nullptr) {
        if (auto set = haptic.AdjustAttenuation(*playback.attenuation); !set) {
            return set;
        }
    }

    haptic.SetMobility(ComponentMobility::Movable);
    AttachmentRules rules;
    if (options.place.HasValue()) {
        if (auto placed = haptic.SetRelativeTransform(options.place.Value()); !placed) {
            return placed;
        }

        // 크기는 진동에 쓰이지 않으므로 부모를 따른다.
        rules = {AttachmentRule::KeepWorld, AttachmentRule::KeepWorld,
                 AttachmentRule::KeepRelative};
    }

    if (auto attached = haptic.AttachTo(attachTo, rules, options.socket); !attached) {
        return attached;
    }

    return haptic.Play(playback.startTime);
}

} // namespace

} // namespace gameplay_world_haptics_cpp

Result<WorldHapticId>
GameplayWorldSubsystem::PlayHapticAt(const input::HapticEffect& effect, const Transform& place,
                                     const WorldHapticOptions& options) noexcept {
    using Played = Result<WorldHapticId>;
    if (!math::IsFinite(options.intensity) || options.intensity < 0.0f) {
        return Played::Failure(ErrorCode::InvalidArgument);
    }

    if (world_ == nullptr || world_->State() != WorldState::Playing) {
        return Played::Failure(ErrorCode::NotReady);
    }

    Allocator& allocator = controllers_.GetAllocator();
    WorldHapticSource source;
    auto copy = detail::CopyPlayableHaptic(effect, allocator);
    if (!copy) {
        return Played::Failure(copy.Error());
    }

    source.effect = Move(copy.Value());
    if (options.attenuation != nullptr) {
        if (auto valid = ValidateShapeAttenuation(options.attenuation->View()); !valid) {
            return Played::Failure(valid.Error());
        }

        auto attenuation = SharedPtr<ShapeAttenuationSettings>::TryMake(allocator, allocator);
        if (!attenuation) {
            return Played::Failure(attenuation.Error());
        }

        if (auto filled = attenuation.Value()->TryCopyFrom(*options.attenuation); !filled) {
            return Played::Failure(filled.Error());
        }

        source.attenuation = Move(attenuation.Value());
    }

    source.location = place.translation;
    source.rotation = place.rotation;
    source.intensity = options.intensity;
    source.looping = options.looping;
    source.ignoreTimeDilation = options.ignoreTimeDilation;
    return worldHaptics_.Play(ObjectHandle{}, Move(source), options.startTime);
}

bool GameplayWorldSubsystem::StopWorldHaptic(WorldHapticId id) noexcept {
    return worldHaptics_.Stop(id);
}

Result<ObjectHandle>
GameplayWorldSubsystem::SpawnHapticAttached(ObjectHandle attachTo,
                                            const input::HapticEffect& effect,
                                            const HapticAttachOptions& options) noexcept {
    using Spawned = Result<ObjectHandle>;
    if (world_ == nullptr || world_->State() != WorldState::Playing) {
        return Spawned::Failure(ErrorCode::NotReady);
    }

    const auto owner = world_->With<SceneComponent>(
        attachTo, [](SceneComponent& scene) noexcept { return scene.GetOwner(); });
    if (!owner || owner.Value().IsNull()) {
        return Spawned::Failure(ErrorCode::InvalidArgument);
    }

    const auto added = world_->AddComponent<HapticComponent>(owner.Value());
    if (!added) {
        return Spawned::Failure(added.Error());
    }

    const ObjectHandle component = added.Value();
    const Result<void> played = world_->With<HapticComponent>(
        component, [&](HapticComponent& haptic) noexcept -> Result<void> {
            return gameplay_world_haptics_cpp::SetUpAttachedHaptic(haptic, attachTo, effect,
                                                                   options);
        });
    if (!played) {
        (void)world_->DestroyComponent(component);
        return Spawned::Failure(played.Error());
    }

    return Spawned::Success(component);
}

} // namespace rocks
