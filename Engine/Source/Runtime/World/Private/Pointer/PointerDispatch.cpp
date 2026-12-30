#include <World/Pointer/PointerDispatch.h>

#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Physics/HitResult.generated.h>
#include <World/Pointer/PointerHit.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

enum class PointerEdge : uint8 {
    Pressed,
    Released,
    Entered,
    Left
};

// UE IsActorValidToNotify·IsValid다.
bool PointerCanNotifyActor(World& world, ObjectHandle actor) noexcept {
    auto state = world.GetActorState(actor);
    return state && state.Value() != ActorState::PendingDestroy;
}

bool PointerCanNotifyComponent(World& world, ObjectHandle component) noexcept {
    auto state = world.GetComponentState(component);
    return state && state.Value() != ComponentState::PendingDestroy;
}

void PointerCallHook(Actor& target, PointerEdge edge, const PointerHit& pointer) noexcept {
    switch (edge) {
    case PointerEdge::Pressed:
        target.OnPointerPressed(pointer);
        break;
    case PointerEdge::Released:
        target.OnPointerReleased(pointer);
        break;
    case PointerEdge::Entered:
        target.OnPointerEntered(pointer);
        break;
    case PointerEdge::Left:
        target.OnPointerLeft(pointer);
        break;
    }
}

auto& PointerActorEvent(Actor& target, PointerEdge edge) noexcept {
    switch (edge) {
    case PointerEdge::Pressed:
        return target.actorPointerPressed;
    case PointerEdge::Released:
        return target.actorPointerReleased;
    case PointerEdge::Entered:
        return target.actorPointerEntered;
    case PointerEdge::Left:
        break;
    }

    return target.actorPointerLeft;
}

auto& PointerComponentEvent(PrimitiveComponent& target, PointerEdge edge) noexcept {
    switch (edge) {
    case PointerEdge::Pressed:
        return target.componentPointerPressed;
    case PointerEdge::Released:
        return target.componentPointerReleased;
    case PointerEdge::Entered:
        return target.componentPointerEntered;
    case PointerEdge::Left:
        break;
    }

    return target.componentPointerLeft;
}

// hook 뒤 이벤트다. hook이 Actor를 파괴했으면 이벤트는 내지 않는다.
void PointerNotifyActor(World& world, ObjectHandle actor, PointerEdge edge,
                        const PointerHit& pointer) noexcept {
    if (PointerCanNotifyActor(world, actor)) {
        (void)world.With<Actor>(
            actor, [&](Actor& target) noexcept { PointerCallHook(target, edge, pointer); });
    }

    if (PointerCanNotifyActor(world, actor)) {
        (void)world.With<Actor>(actor, [&](Actor& target) noexcept {
            PointerActorEvent(target, edge)
                .Broadcast({world.Objects(), world.Access(), actor}, WeakObjectRef<Actor>(actor),
                           pointer);
        });
    }
}

void PointerNotifyComponent(World& world, ObjectHandle component, PointerEdge edge,
                            const PointerHit& pointer) noexcept {
    if (PointerCanNotifyComponent(world, component)) {
        (void)world.With<PrimitiveComponent>(component, [&](PrimitiveComponent& target) noexcept {
            PointerComponentEvent(target, edge)
                .Broadcast({world.Objects(), world.Access(), component},
                           WeakObjectRef<PrimitiveComponent>(component), pointer);
        });
    }
}

} // namespace

void DispatchPointerButton(World& world, const PointerHit& pointer, bool released) noexcept {
    if (pointer.hit.component.IsNull()) {
        return;
    }

    const PointerEdge edge = released ? PointerEdge::Released : PointerEdge::Pressed;
    PointerNotifyActor(world, pointer.hit.actor, edge, pointer);
    PointerNotifyComponent(world, pointer.hit.component, edge, pointer);
}

PointerTarget DispatchPointerOver(World& world, const PointerTarget& previous,
                                  const PointerHit& pointer) noexcept {
    PointerTarget next;
    if (!pointer.hit.component.IsNull()) {
        next = {pointer.hit.component, pointer.hit.actor};
    }

    if (next == previous) {
        return next;
    }

    const bool sameActor = next.actor == previous.actor;
    if (next.component != previous.component) {
        PointerNotifyComponent(world, previous.component, PointerEdge::Left, pointer);
    }

    if (!sameActor) {
        PointerNotifyActor(world, previous.actor, PointerEdge::Left, pointer);
        PointerNotifyActor(world, next.actor, PointerEdge::Entered, pointer);
    }

    if (next.component != previous.component) {
        PointerNotifyComponent(world, next.component, PointerEdge::Entered, pointer);
    }

    return next;
}

} // namespace rocks
