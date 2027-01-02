#include <EditorBackend/WorldEditing/ComponentAttachCheck.h>

#include "PlacedPrefabStructure.h"
#include <Core/Optional.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>
#include <Object/ObjectOrigin.h>
#include <Object/TypeLease.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// 판정에 쓰는 SceneComponent 값이다.
struct ComponentAttachFacts {
    ObjectHandle parent{};
    ComponentMobility mobility = ComponentMobility::Movable;
    bool editorOnly = false;
};

Optional<ComponentAttachFacts> ReadAttachFacts(World& world, ObjectHandle component) noexcept {
    auto facts = world.With<SceneComponent>(component, [](SceneComponent& scene) noexcept {
        return ComponentAttachFacts{.parent = scene.Parent(), .mobility = scene.Mobility()};
    });
    if (!facts) {
        return {};
    }

    auto lease = world.Objects().AcquireType(world.Access(), component);
    if (!lease) {
        return {};
    }

    facts.Value().editorOnly = HasFlag(lease.Value().Schema().flags, TypeFlags::EditorOnly);
    return facts.Value();
}

ObjectHandle AttachParent(World& world, ObjectHandle component) noexcept {
    auto parent = world.With<SceneComponent>(
        component, [](SceneComponent& scene) noexcept { return scene.Parent(); });
    return parent ? parent.Value() : ObjectHandle{};
}

ObjectHandle RootComponentOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

// component를 target 아래에 두어도 되는지다(자리·Mobility·에디터 전용). 되면 Attach다.
ComponentAttachAction CheckPlace(World& world, ObjectHandle component,
                                 const ComponentAttachFacts& facts, ObjectHandle target,
                                 const ComponentAttachFacts& targetFacts) noexcept {
    if (component == target) {
        return ComponentAttachAction::Self;
    }

    // 부착에는 순환이 없으므로 끝난다.
    for (ObjectHandle at = targetFacts.parent; !at.IsNull(); at = AttachParent(world, at)) {
        if (at == component) {
            return ComponentAttachAction::Descendant;
        }
    }

    if (!facts.editorOnly && targetFacts.editorOnly) {
        return ComponentAttachAction::EditorOnlyTarget;
    }

    if (facts.mobility == ComponentMobility::Static &&
        targetFacts.mobility != ComponentMobility::Static) {
        return ComponentAttachAction::StaticOnMovable;
    }

    if (facts.mobility == ComponentMobility::Stationary &&
        targetFacts.mobility == ComponentMobility::Movable) {
        return ComponentAttachAction::StationaryOnMovable;
    }

    return ComponentAttachAction::Attach;
}

} // namespace

bool IsAddedComponent(World& world, ObjectHandle component) noexcept {
    if (component.IsNull() || world.IsPendingDestroy(component)) {
        return false;
    }

    auto owner = world.With<Component>(component,
                                       [](Component& value) noexcept { return value.GetOwner(); });
    auto origin = world.Objects().GetOrigin(world.Access(), component);
    return owner && origin && origin.Value() != ObjectOrigin::ClassSubobject &&
           RootComponentOf(world, owner.Value()) != component;
}

bool HasAttachAncestorIn(World& world, ObjectHandle component,
                         Span<const ObjectHandle> components) noexcept {
    for (ObjectHandle at = AttachParent(world, component); !at.IsNull();
         at = AttachParent(world, at)) {
        for (const ObjectHandle other : components) {
            if (at == other) {
                return true;
            }
        }
    }

    return false;
}

ComponentAttachVerdict CheckAttachComponents(World& world, Span<const ObjectHandle> dragged,
                                             ObjectHandle target) noexcept {
    ComponentAttachVerdict verdict;
    if (dragged.IsEmpty() || target.IsNull() || world.IsPendingDestroy(target)) {
        return verdict;
    }

    verdict.component = dragged[0];
    const ObjectHandle actor = world.GetOwningActor(target);
    if (actor.IsNull()) {
        return verdict;
    }

    // 끄는 것은 모두 같은 Actor의 것이어야 하므로 놓는 곳만 본다.
    if (detail::PlacedEditIssue(world, actor) != CommandIssue::None) {
        verdict.action = ComponentAttachAction::PlacedPrefab;
        return verdict;
    }

    // 1. 끄는 것마다 옮길 수 있는지다. 하나면 그 이유, 여럿이면 한 가지 글이다(UE와 같다).
    for (const ObjectHandle component : dragged) {
        if (component.IsNull() || world.IsPendingDestroy(component) ||
            world.GetOwningActor(component) != actor) {
            return verdict;
        }

        const bool scene = ReadAttachFacts(world, component).HasValue();
        if (scene && IsAddedComponent(world, component)) {
            continue;
        }

        verdict.component = component;
        if (dragged.Size() > 1) {
            verdict.action = ComponentAttachAction::SomeNotMovable;
        } else {
            verdict.action = scene ? ComponentAttachAction::ClassComponent
                                   : ComponentAttachAction::NotSceneComponent;
        }

        return verdict;
    }

    // 2. 놓는 곳이다. Actor 행은 루트다.
    const ObjectHandle root = RootComponentOf(world, actor);
    verdict.target = target == actor ? root : target;
    const Optional<ComponentAttachFacts> targetFacts = ReadAttachFacts(world, verdict.target);
    if (!targetFacts) {
        verdict.action = ComponentAttachAction::TargetNotSceneComponent;
        return verdict;
    }

    // 3. 자리마다 본다.
    usize children = 0;
    usize moved = 0;
    for (const ObjectHandle component : dragged) {
        if (component != verdict.target && HasAttachAncestorIn(world, component, dragged)) {
            continue;
        }

        const Optional<ComponentAttachFacts> facts = ReadAttachFacts(world, component);
        if (!facts) {
            verdict.action = ComponentAttachAction::Invalid;
            return verdict;
        }

        ++moved;
        if (facts->parent == verdict.target) {
            ++children;
            continue;
        }

        const ComponentAttachAction place =
            CheckPlace(world, component, *facts, verdict.target, *targetFacts);
        if (place != ComponentAttachAction::Attach) {
            verdict.component = component;
            verdict.action = place;
            return verdict;
        }
    }

    if (children < moved) {
        verdict.action = ComponentAttachAction::Attach;
        return verdict;
    }

    if (verdict.target == root) {
        verdict.action = ComponentAttachAction::AlreadyAttached;
        return verdict;
    }

    // 4. 모두 지금 부모에 놓았다 — 루트 아래로 옮길 수 있어야 한다.
    const Optional<ComponentAttachFacts> rootFacts = ReadAttachFacts(world, root);
    if (!rootFacts) {
        verdict.action = ComponentAttachAction::TargetNotSceneComponent;
        return verdict;
    }

    for (const ObjectHandle component : dragged) {
        const Optional<ComponentAttachFacts> facts = ReadAttachFacts(world, component);
        if (!facts || HasAttachAncestorIn(world, component, dragged)) {
            continue;
        }

        const ComponentAttachAction place = CheckPlace(world, component, *facts, root, *rootFacts);
        if (place != ComponentAttachAction::Attach) {
            verdict.component = component;
            verdict.action = place;
            return verdict;
        }
    }

    verdict.action = ComponentAttachAction::Detach;
    return verdict;
}

} // namespace rocks::editor
