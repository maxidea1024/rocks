#include "ControlRigLinkTarget.h"

#include <ControlRigAnimation/ControlRigLink.h>
#include <ControlRigAnimation/ControlRigMeshLink.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldTypes.h>

namespace rocks::detail {

namespace control_rig_link_target {

ObjectHandle FindNamed(World& world, ObjectHandle actor, Name name, String& text) noexcept {
    ObjectHandle found;
    NamePool* const names = world.Objects().Names();
    const auto wanted =
        names != nullptr ? names->Acquire(name) : Result<NameLease>::Failure(ErrorCode::NotReady);
    if (!wanted) {
        return found;
    }

    (void)world.With<Actor>(actor, [&](const Actor& value) noexcept {
        for (const ObjectHandle component : value.Components()) {
            // GetName은 뒤에 붙인다.
            text.Clear();
            // 이름을 바꾸거나 지우는 중인 것은 건너뛴다.
            if (found.IsNull() && world.Objects().GetName(world.Access(), component, text) &&
                NameTextEquals(text.View(), wanted.Value().View()) &&
                IsUsableScene(world, component)) {
                found = component;
            }
        }
    });
    return found;
}

} // namespace control_rig_link_target

ControlRigLinkTarget TargetOf(const ControlRigLink& link) noexcept {
    return {link.usesOtherActor, link.actor.Handle(), link.componentName};
}

ControlRigLinkTarget TargetOf(const ControlRigMeshLink& link) noexcept {
    return {link.usesOtherActor, link.actor.Handle(), link.componentName};
}

bool IsUsableScene(World& world, ObjectHandle component) noexcept {
    bool isUsable = false;
    (void)world.With<SceneComponent>(component, [&](const SceneComponent& value) noexcept {
        isUsable = value.IsRegistered() && value.GetState() != ComponentState::PendingDestroy;
    });
    return isUsable;
}

ControlRigLinkState FindLinkTarget(World& world, ObjectHandle self,
                                   const ControlRigLinkTarget& target, String& text,
                                   ObjectHandle& component) noexcept {
    if (!IsUsableScene(world, component)) {
        component = {};
        ObjectHandle actor = target.actor;
        if (!target.usesOtherActor) {
            const auto owner = world.With<Component>(
                self, [](const Component& value) noexcept { return value.GetOwner(); });
            actor = owner ? owner.Value() : ObjectHandle{};
        }

        const auto root = world.With<Actor>(
            actor, [](const Actor& value) noexcept { return value.RootComponent(); });
        if (!root) {
            return ControlRigLinkState::WaitingForActor;
        }

        if (!target.componentName.IsNone()) {
            component =
                control_rig_link_target::FindNamed(world, actor, target.componentName, text);
        } else if (target.usesOtherActor && IsUsableScene(world, root.Value())) {
            component = root.Value();
        }

        if (component.IsNull()) {
            return ControlRigLinkState::MissingComponent;
        }
    }

    return component == self ? ControlRigLinkState::OwnComponent : ControlRigLinkState::Linked;
}

} // namespace rocks::detail
