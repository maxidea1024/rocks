#include "EffectCueRuntime.h"

#include "KeepCuePlace.h"

#include <AbilityCues/CuePlayContext.h>
#include <EnginePlume/EffectAttachLocation.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/EffectComponent.h>
#include <EnginePlume/EffectSpawn.h>
#include <EnginePlume/EffectSpawnOptions.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

// 값을 넣은 뒤 직접 켠다.
constexpr EffectSpawnOptions WaitingEffect{.autoActivate = false};

Result<ObjectHandle> SpawnEffect(World& world, const SoftObjectRef<PlumeSystem>& system,
                                 const CuePlace& place) noexcept {
    return place.parent.IsNull()
               ? SpawnEffectAt(world, system, place.transform, WaitingEffect)
               : SpawnEffectAttached(world, system, place.parent, place.socket, place.transform,
                                     EffectAttachLocation::KeepWorldPosition, WaitingEffect);
}

void StopEffect(World& world, ObjectHandle effect) noexcept {
    bool isWaiting = false;
    const auto stopped =
        world.With<EffectComponent>(effect, [&isWaiting](EffectComponent& component) noexcept {
            component.Deactivate();
            isWaiting = !component.IsActive();
        });
    if (stopped && isWaiting) {
        // 입자가 없으면 여기서 없앤다. 시스템을 기다리던 이펙트는 끝났다는 알림이 오지 않아
        // autoDestroy로는 사라지지 않는다.
        (void)world.DestroyComponent(effect);
    }
}

} // namespace

Result<void> EffectCueRuntime::Play(CuePlayContext& context) const noexcept {
    const auto loaded = context.LoadedAsset(system_.asset);
    if (!loaded) {
        return Result<void>::Failure(loaded.Error());
    }

    // 읽은 뒤 언어를 바꿨어도 읽어 둔 판을 낸다.
    SoftObjectRef<PlumeSystem> system(system_.objectPath.GetAllocator());
    system.asset = loaded.Value().Asset();
    World& world = context.GetWorld();
    auto spawned = SpawnEffect(world, system, context.Place());
    if (!spawned || spawned.Value().IsNull()) {
        return spawned ? Result<void>::Success() : Result<void>::Failure(spawned.Error());
    }

    const ObjectHandle effect = spawned.Value();
    auto started = world.With<EffectComponent>(
        effect, [&](EffectComponent& component) noexcept -> Result<void> {
            if (auto kept = KeepCuePlace(component, context.Place()); !kept) {
                return kept;
            }

            if (!magnitudeVariable_.IsEmpty()) {
                // 시스템에 없는 변수면 Plume이 Warning을 남긴다. 이펙트는 그대로 낸다.
                (void)component.SetFloat(magnitudeVariable_.View(), context.Magnitude());
            }

            component.Activate(true);
            return Result<void>::Success();
        });
    if (!started) {
        (void)world.DestroyComponent(effect);
        return started;
    }

    return context.IsLoop()
               ? context.StopWith([effect](World& at) noexcept { StopEffect(at, effect); })
               : Result<void>::Success();
}

} // namespace rocks::detail
