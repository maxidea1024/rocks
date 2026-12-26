// 조준 Actor와 가늠쇠에서 Sparks가 부르는 함수다(Docs/Design/Abilities 9.5절).
#include "AbilityScriptCall.h"
#include "AbilityScriptValues.h"

#include <Abilities/Ability.generated.h>
#include <Abilities/Ability.h>
#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AbilityTargetActor.h>
#include <Abilities/TargetPlacementActor.h>
#include <Abilities/TargetReticle.h>
#include <Abilities/TargetTraceActor.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// 오류: 이름 pool이 없는 World면 Unsupported, 할당 실패.
Result<Name> InternName(World& world, StringView text) noexcept {
    if (text.IsEmpty()) {
        return Result<Name>::Success(Name());
    }

    NamePool* const names = world.Objects().Names();
    return names != nullptr ? names->TryIntern(text)
                            : Result<Name>::Failure(ErrorCode::Unsupported);
}

} // namespace

// --- AbilityTargetActor ---

void AbilityTargetActor::ScriptSetSource(WeakObjectRef<Object> object, StringView socket,
                                         const Vec3d& offset) noexcept {
    constexpr detail::AbilityScriptCall Call{"AbilityTargetActor", "SetSource"};
    World& world = GetWorld();
    const ObjectHandle from = object.Handle();
    const bool hasPlace =
        from.IsNull() || world.With<Actor>(from, [](const Actor&) noexcept {}).IsOk() ||
        world.With<SceneComponent>(from, [](const SceneComponent&) noexcept {}).IsOk();
    if (!hasPlace || !offset.IsFinite()) {
        Call.Warn(ErrorCode::InvalidArgument);
        return;
    }

    const auto name = InternName(world, socket);
    if (!name) {
        Call.Warn(name.Error());
        return;
    }

    source.object = from;
    source.socket = name.Value();
    source.offset = offset;
}

WeakObjectRef<Ability> AbilityTargetActor::ScriptTargetingAbility() const noexcept {
    return WeakObjectRef<Ability>(TargetingAbility());
}

WeakObjectRef<AbilitySystemComponent> AbilityTargetActor::ScriptTargetingSystem() const noexcept {
    return WeakObjectRef<AbilitySystemComponent>(TargetingSystem());
}

WeakObjectRef<Actor> AbilityTargetActor::ScriptAvatar() const noexcept {
    return WeakObjectRef<Actor>(Avatar());
}

WeakObjectRef<TargetReticle> AbilityTargetActor::ScriptReticle() const noexcept {
    return WeakObjectRef<TargetReticle>(Reticle());
}

// --- TargetTraceActor ---

TraceHit TargetTraceActor::ScriptAim() const noexcept {
    return detail::AbilityScriptValues::FromHit(Aim());
}

void TargetTraceActor::ScriptSetCollisionProfile(StringView name) noexcept {
    const auto interned = InternName(GetWorld(), name);
    if (!interned) {
        detail::AbilityScriptCall{"TargetTraceActor", "SetCollisionProfile"}.Warn(interned.Error());
        return;
    }

    collisionProfile = interned.Value();
}

// --- TargetPlacementActor ---

WeakObjectRef<Actor> TargetPlacementActor::ScriptPreview() const noexcept {
    return WeakObjectRef<Actor>(Preview());
}

// --- TargetReticle ---

WeakObjectRef<Actor> TargetReticle::ScriptTargetActor() const noexcept {
    return WeakObjectRef<Actor>(TargetActor());
}

} // namespace rocks
