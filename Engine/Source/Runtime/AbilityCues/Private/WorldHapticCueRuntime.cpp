#include "WorldHapticCueRuntime.h"

#include "KeepCuePlace.h"

#include <AbilityCues/CuePlayContext.h>
#include <Gameplay/Components/HapticComponent.generated.h>
#include <Gameplay/Components/HapticComponent.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <InputActions/InputAssetAccess.h>
#include <World/World.h>

namespace rocks::detail {

Result<void> WorldHapticCueRuntime::Play(CuePlayContext& context) const noexcept {
    auto* const gameplay = context.GetWorld().GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay == nullptr) {
        return Result<void>::Success();
    }

    auto lease = context.LoadedAsset(effect_);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    input::HapticEffect effect(*allocator_);
    if (auto copied = input::CopyHapticEffect(context.Assets(), lease.Value(), effect); !copied) {
        return copied;
    }

    WorldHapticOptions options;
    options.looping = looping_;
    options.intensity = intensity_;
    ShapeAttenuationSettings attenuation(*allocator_);
    if (!attenuation_.IsNull()) {
        auto attenuationLease = context.LoadedAsset(attenuation_);
        if (!attenuationLease) {
            return Result<void>::Failure(attenuationLease.Error());
        }

        if (auto copied = input::CopyHapticAttenuation(context.Assets(), attenuationLease.Value(),
                                                       attenuation);
            !copied) {
            return copied;
        }

        options.attenuation = &attenuation;
    }

    return context.Place().parent.IsNull() ? PlayAtPlace(context, *gameplay, effect, options)
                                           : PlayAttached(context, *gameplay, effect, options);
}

Result<void> WorldHapticCueRuntime::PlayAtPlace(CuePlayContext& context,
                                                GameplayWorldSubsystem& gameplay,
                                                const input::HapticEffect& effect,
                                                const WorldHapticOptions& options) noexcept {
    const auto played = gameplay.PlayHapticAt(effect, context.Place().transform, options);
    if (!played) {
        return Result<void>::Failure(played.Error());
    }

    if (!context.IsLoop()) {
        return Result<void>::Success();
    }

    return context.StopWith([id = played.Value()](World& world) noexcept {
        if (auto* const at = world.GetSubsystem<GameplayWorldSubsystem>()) {
            (void)at->StopWorldHaptic(id);
        }
    });
}

Result<void> WorldHapticCueRuntime::PlayAttached(CuePlayContext& context,
                                                 GameplayWorldSubsystem& gameplay,
                                                 const input::HapticEffect& effect,
                                                 const WorldHapticOptions& options) noexcept {
    const CuePlace& place = context.Place();
    HapticAttachOptions attach;
    attach.socket = place.socket;
    attach.place = place.transform;
    attach.playback = options;
    const auto spawned = gameplay.SpawnHapticAttached(place.parent, effect, attach);
    if (!spawned) {
        return Result<void>::Failure(spawned.Error());
    }

    World& world = context.GetWorld();
    const ObjectHandle component = spawned.Value();
    Result<void> kept = world.With<HapticComponent>(
        component, [&](HapticComponent& haptic) noexcept { return KeepCuePlace(haptic, place); });
    if (!kept) {
        (void)world.DestroyComponent(component);
        return kept;
    }

    if (!context.IsLoop()) {
        return Result<void>::Success();
    }

    // 멈추면 autoDestroy가 컴포넌트를 없앤다.
    return context.StopWith([component](World& at) noexcept {
        (void)at.With<HapticComponent>(component,
                                       [](HapticComponent& haptic) noexcept { haptic.Stop(); });
    });
}

} // namespace rocks::detail
