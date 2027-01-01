#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <Core/Optional.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>

namespace rocks::editor {

namespace {

// actor가 이 World의 살아 있는 Actor면 참이고 root에 루트 SceneComponent(없으면 null)를 둔다.
bool ResolveActorRoot(World& world, ObjectHandle actor, ObjectHandle& root) noexcept {
    root = ObjectHandle{};
    if (actor.IsNull() || world.IsPendingDestroy(actor)) {
        return false;
    }

    auto borrowed = world.Resolve<Actor>(actor);
    if (!borrowed) {
        return false;
    }

    auto resolved = borrowed.Value().Get();
    if (!resolved) {
        return false;
    }

    root = resolved.Value()->RootComponent();
    return true;
}

// component의 Mobility다(풀 수 없으면 빈 값).
Optional<ComponentMobility> AttachMobilityOf(World& world, ObjectHandle component) noexcept {
    auto mobility = world.With<SceneComponent>(
        component, [](SceneComponent& value) noexcept { return value.Mobility(); });
    return mobility ? Optional<ComponentMobility>(mobility.Value()) : Optional<ComponentMobility>();
}

// component의 부착 부모 SceneComponent다(없거나 풀 수 없으면 null).
ObjectHandle AttachParentOf(World& world, ObjectHandle component) noexcept {
    auto borrowed = world.Resolve<SceneComponent>(component);
    if (!borrowed) {
        return ObjectHandle{};
    }

    auto resolved = borrowed.Value().Get();
    return resolved ? resolved.Value()->Parent() : ObjectHandle{};
}

} // namespace

ObjectHandle AttachParentActor(World& world, ObjectHandle actor) noexcept {
    ObjectHandle root;
    if (!ResolveActorRoot(world, actor, root) || root.IsNull()) {
        return ObjectHandle{};
    }

    const ObjectHandle parent = AttachParentOf(world, root);
    return parent.IsNull() ? ObjectHandle{} : world.GetOwningActor(parent);
}

ActorAttachCheck CheckAttachActor(World& world, ObjectHandle child, ObjectHandle parent) noexcept {
    ObjectHandle childRoot;
    ObjectHandle parentRoot;
    if (!ResolveActorRoot(world, child, childRoot) ||
        !ResolveActorRoot(world, parent, parentRoot)) {
        return ActorAttachCheck::NotActor;
    }

    if (child == parent) {
        return ActorAttachCheck::Self;
    }

    if (IsPlacedPrefabObject(world, child) || IsPlacedPrefabObject(world, parent)) {
        return ActorAttachCheck::PlacedPrefab;
    }

    if (childRoot.IsNull() || parentRoot.IsNull()) {
        return ActorAttachCheck::NoRootComponent;
    }

    // parent부터 부모 Actor를 따라 올라가 child를 만나면 parent가 자손이다(Component 부착은
    // 순환이 없으므로 끝난다).
    for (ObjectHandle at = AttachParentActor(world, parent); !at.IsNull();
         at = AttachParentActor(world, at)) {
        if (at == child) {
            return ActorAttachCheck::Descendant;
        }
    }

    if (AttachParentActor(world, child) == parent) {
        return ActorAttachCheck::AlreadyAttached;
    }

    // Static은 Static 부모에만 붙는다(UE CanParentActors — 런타임 AttachTo와 같은 규칙).
    const Optional<ComponentMobility> childMobility = AttachMobilityOf(world, childRoot);
    const Optional<ComponentMobility> parentMobility = AttachMobilityOf(world, parentRoot);
    if (childMobility && parentMobility && *childMobility == ComponentMobility::Static &&
        *parentMobility != ComponentMobility::Static) {
        return ActorAttachCheck::MobilityMismatch;
    }

    return ActorAttachCheck::Allowed;
}

ActorAttachCheck CheckDetachActor(World& world, ObjectHandle child) noexcept {
    ObjectHandle root;
    if (!ResolveActorRoot(world, child, root)) {
        return ActorAttachCheck::NotActor;
    }

    if (IsPlacedPrefabObject(world, child)) {
        return ActorAttachCheck::PlacedPrefab;
    }

    if (root.IsNull()) {
        return ActorAttachCheck::NoRootComponent;
    }

    return AttachParentOf(world, root).IsNull() ? ActorAttachCheck::NotAttached
                                                : ActorAttachCheck::Allowed;
}

} // namespace rocks::editor
