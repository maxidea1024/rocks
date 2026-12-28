#include "ControlRigLinkTable.h"

#include "ControlRigAnimationLog.h"

#include <ControlRig/ControlRigInstance.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>

namespace rocks::detail {

namespace control_rig_link_table {

using State = ControlRigLinkState;

const char* ReasonOf(State state) noexcept {
    switch (state) {
    case State::MissingComponent:
        return "the actor has no scene component with this name";
    case State::MissingInstance:
        return "the component has no such instance";
    case State::MissingElement:
        return "the rig has no such element";
    case State::WrongElementKind:
        return "the element has no place to link";
    case State::Replaced:
        return "a later link uses the same target";
    case State::OwnComponent:
        return "a rig cannot be linked to its own component";
    case State::CarriesTheRig:
        return "the rig component is attached to it and would move with it; attach both side by "
               "side";
    case State::NotMovable:
        return "the component is not movable";
    case State::Simulating:
        return "physics moves the component";
    case State::MovedByServer:
        return "the server moves the component";
    case State::UnusableTransform:
        return "its transform cannot be used";
    case State::Linked:
    case State::NotReady:
    case State::WaitingForActor:
        break;
    }

    return nullptr;
}

bool IsUsableScene(World& world, ObjectHandle component) noexcept {
    bool isUsable = false;
    (void)world.With<SceneComponent>(component, [&](const SceneComponent& value) noexcept {
        isUsable = value.IsRegistered() && value.GetState() != ComponentState::PendingDestroy;
    });
    return isUsable;
}

bool LinksTheSame(const ControlRigLink& left, const ControlRigLink& right) noexcept {
    return left.usesOtherActor == right.usesOtherActor &&
           (!left.usesOtherActor || left.actor.Handle() == right.actor.Handle()) &&
           left.componentName == right.componentName && left.instance == right.instance &&
           left.elementKind == right.elementKind && left.element == right.element &&
           left.direction == right.direction;
}

// 자리가 있는 요소인지다.
bool HasPlace(const ControlRigInstance& rig, uint32 element) noexcept {
    return HasRigTransform(rig.Hierarchy().Kind(element)) && !rig.Hierarchy().IsChannel(element);
}

} // namespace control_rig_link_table

Result<void> ControlRigLinkTable::Reset(usize count) noexcept {
    if (auto reserved = slots_.TryReserve(count); !reserved) {
        return reserved;
    }

    isEdited_ = true;
    slots_.Clear();
    return slots_.TryResize(count);
}

Result<void> ControlRigLinkTable::Rearrange(Span<const ControlRigLink> before,
                                            Span<const ControlRigLink> after) noexcept {
    Array<ControlRigLinkSlot> slots(slots_.GetAllocator());
    if (auto sized = slots.TryResize(after.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < after.Size(); ++index) {
        for (usize old = 0; old < before.Size(); ++old) {
            if (control_rig_link_table::LinksTheSame(before[old], after[index])) {
                slots[index] = slots_[old];
                break;
            }
        }
    }

    isEdited_ = true;
    slots_ = Move(slots);
    return Result<void>::Success();
}

ObjectHandle ControlRigLinkTable::FindNamed(World& world, ObjectHandle actor, Name name) noexcept {
    ObjectHandle found;
    NamePool* const names = world.Objects().Names();
    const auto wanted =
        names != nullptr ? names->Acquire(name) : Result<NameLease>::Failure(ErrorCode::NotReady);
    if (!wanted) {
        return found;
    }

    (void)world.With<Actor>(actor, [&](const Actor& value) noexcept {
        for (const ObjectHandle component : value.Components()) {
            // 이름을 바꾸거나 지우는 중인 것은 건너뛴다.
            if (found.IsNull() && world.Objects().GetName(world.Access(), component, nameText_) &&
                NameTextEquals(nameText_.View(), wanted.Value().View()) &&
                control_rig_link_table::IsUsableScene(world, component)) {
                found = component;
            }
        }
    });
    return found;
}

ControlRigLinkState ControlRigLinkTable::FindComponent(World& world, ObjectHandle self,
                                                       const ControlRigLink& link,
                                                       ControlRigLinkSlot& slot) noexcept {
    if (!control_rig_link_table::IsUsableScene(world, slot.component)) {
        slot.component = {};
        slot.instance = {};
        ObjectHandle actor = link.actor.Handle();
        if (!link.usesOtherActor) {
            const auto owner = world.With<Component>(
                self, [](const Component& value) noexcept { return value.GetOwner(); });
            actor = owner ? owner.Value() : ObjectHandle{};
        }

        const auto root = world.With<Actor>(
            actor, [](const Actor& value) noexcept { return value.RootComponent(); });
        if (!root) {
            return ControlRigLinkState::WaitingForActor;
        }

        if (!link.componentName.IsNone()) {
            slot.component = FindNamed(world, actor, link.componentName);
        } else if (link.usesOtherActor &&
                   control_rig_link_table::IsUsableScene(world, root.Value())) {
            slot.component = root.Value();
        }

        if (slot.component.IsNull()) {
            return ControlRigLinkState::MissingComponent;
        }
    }

    if (slot.component == self) {
        return ControlRigLinkState::OwnComponent;
    }

    if (link.instance < 0) {
        return ControlRigLinkState::Linked;
    }

    bool isFound = false;
    (void)world.With<InstancedStaticMeshComponent>(
        slot.component, [&](const InstancedStaticMeshComponent& mesh) noexcept {
            if (slot.instance.IsNull()) {
                if (const auto id = mesh.GetInstanceId(link.instance)) {
                    slot.instance = id.Value();
                }
            }

            isFound = mesh.FindInstance(slot.instance).IsOk();
        });
    return isFound ? ControlRigLinkState::Linked : ControlRigLinkState::MissingInstance;
}

ControlRigLinkState
ControlRigLinkTable::CheckOutput(World& world, const ControlRigLink& link,
                                 const ControlRigLinkSlot& slot) const noexcept {
    ControlRigLinkState state = ControlRigLinkState::Linked;
    // 인스턴스를 옮겨도 컴포넌트는 그대로다.
    if (link.instance >= 0) {
        return state;
    }

    for (const ObjectHandle ancestor : ancestors_) {
        if (ancestor == slot.component) {
            return ControlRigLinkState::CarriesTheRig;
        }
    }

    (void)world.With<SceneComponent>(slot.component, [&](const SceneComponent& value) noexcept {
        if (value.Mobility() != ComponentMobility::Movable) {
            state = ControlRigLinkState::NotMovable;
        } else if (value.IsMovedByServer()) {
            state = ControlRigLinkState::MovedByServer;
        }
    });
    if (state == ControlRigLinkState::Linked) {
        (void)world.With<PrimitiveComponent>(
            slot.component, [&](const PrimitiveComponent& value) noexcept {
                state = value.IsSimulatingPhysics() ? ControlRigLinkState::Simulating : state;
            });
    }

    return state;
}

ControlRigLinkState ControlRigLinkTable::Find(World& world, ObjectHandle self,
                                              const ControlRigInstance& rig,
                                              const ControlRigLink& link,
                                              ControlRigLinkSlot& slot) noexcept {
    if (const auto state = FindComponent(world, self, link, slot);
        state != ControlRigLinkState::Linked) {
        return state;
    }

    if (link.direction == ControlRigLinkDirection::Output) {
        if (const auto state = CheckOutput(world, link, slot);
            state != ControlRigLinkState::Linked) {
            return state;
        }
    }

    // 아직 만들지 않은 rig다. 순서를 정할 수 있게 컴포넌트는 찾아 두었다.
    if (rig.ConstructionSerial() == 0) {
        return ControlRigLinkState::NotReady;
    }

    if (slot.element == RigHierarchy::NoElement) {
        return ControlRigLinkState::MissingElement;
    }

    return control_rig_link_table::HasPlace(rig, slot.element)
               ? ControlRigLinkState::Linked
               : ControlRigLinkState::WrongElementKind;
}

Result<void> ControlRigLinkTable::CollectAncestors(World& world, ObjectHandle self) noexcept {
    ancestors_.Clear();
    ObjectHandle scene = self;
    while (true) {
        const auto parent = world.With<SceneComponent>(
            scene, [](const SceneComponent& value) noexcept { return value.Parent(); });
        if (!parent || parent.Value().IsNull()) {
            return Result<void>::Success();
        }

        scene = parent.Value();
        if (auto added = ancestors_.TryPushBack(scene); !added) {
            return added;
        }
    }
}

void ControlRigLinkTable::ReplaceEarlier(Span<const ControlRigLink> links) noexcept {
    for (usize index = 0; index < slots_.Size(); ++index) {
        ControlRigLinkSlot& slot = slots_[index];
        if (slot.found != ControlRigLinkState::Linked) {
            slot.state = slot.found;
            continue;
        }

        // 쓸 수 없는 자리였는지는 다음에 쓸 때 다시 정한다.
        if (slot.state != ControlRigLinkState::UnusableTransform) {
            slot.state = ControlRigLinkState::Linked;
        }

        const bool isOutput = links[index].direction == ControlRigLinkDirection::Output;
        for (usize later = index + 1; later < slots_.Size(); ++later) {
            const ControlRigLinkSlot& other = slots_[later];
            const bool isSame =
                other.found == ControlRigLinkState::Linked &&
                links[later].direction == links[index].direction &&
                (isOutput ? other.component == slot.component && other.instance == slot.instance
                          : other.element == slot.element);
            if (isSame) {
                slot.state = ControlRigLinkState::Replaced;
                break;
            }
        }
    }
}

Result<void> ControlRigLinkTable::Refresh(World& world, ObjectHandle self,
                                          const ControlRigInstance& rig,
                                          Span<const ControlRigLink> links) noexcept {
    ROCKS_ASSERT(links.Size() == slots_.Size());
    if (auto collected = CollectAncestors(world, self); !collected) {
        return collected;
    }

    const bool isRebuilt = elementSerial_ != rig.ConstructionSerial();
    bool isChanged = isRebuilt || isEdited_;
    for (usize index = 0; index < slots_.Size(); ++index) {
        const ControlRigLink& link = links[index];
        ControlRigLinkSlot& slot = slots_[index];
        // 새 줄은 아직 요소를 찾지 않았다.
        if (isRebuilt || slot.found == ControlRigLinkState::NotReady) {
            slot.element = rig.Hierarchy().Find({link.elementKind, link.element});
        }

        const ObjectHandle component = slot.component;
        const PrimitiveInstanceId instance = slot.instance;
        const ControlRigLinkState found = Find(world, self, rig, link, slot);
        isChanged = isChanged || found != slot.found || component != slot.component ||
                    !(instance == slot.instance);
        slot.found = found;
    }

    isEdited_ = false;
    elementSerial_ = rig.ConstructionSerial();
    if (isChanged) {
        ReplaceEarlier(links);
        for (usize index = 0; index < slots_.Size(); ++index) {
            Report(self, rig, links[index], slots_[index], slots_[index].state);
        }
    }

    return Result<void>::Success();
}

void ControlRigLinkTable::NoteTransform(ObjectHandle self, const ControlRigInstance& rig,
                                        const ControlRigLink& link, ControlRigLinkSlot& slot,
                                        bool isUsable) noexcept {
    const ControlRigLinkState state =
        isUsable ? ControlRigLinkState::Linked : ControlRigLinkState::UnusableTransform;
    if (slot.state != state) {
        slot.state = state;
        Report(self, rig, link, slot, state);
    }
}

void ControlRigLinkTable::Report(ObjectHandle self, const ControlRigInstance& rig,
                                 const ControlRigLink& link, ControlRigLinkSlot& slot,
                                 ControlRigLinkState state) const noexcept {
    if (state == slot.reported) {
        return;
    }

    slot.reported = state;
    const char* const reason = control_rig_link_table::ReasonOf(state);
    if (reason == nullptr) {
        return;
    }

    NamePool& names = rig.Rig().program->Names();
    const auto component = names.Acquire(link.componentName);
    const auto element = names.Acquire(link.element);
    Log::Warning(LogControlRigAnimation,
                 "Control rig component #{Slot}: the link of element \"{Element}\" to component "
                 "\"{Component}\" is not used: {Reason}",
                 self.slot, element ? element.Value().View() : StringView("?"),
                 component ? component.Value().View() : StringView("root"), StringView(reason));
}

} // namespace rocks::detail
