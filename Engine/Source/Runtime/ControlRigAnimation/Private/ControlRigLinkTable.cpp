#include "ControlRigLinkTable.h"

#include "ControlRigAnimationLog.h"
#include "ControlRigElementValue.h"
#include "ControlRigLinkTarget.h"

#include <Base/InitializerList.h>
#include <ControlRig/ControlRigInstance.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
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
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshPoseView.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>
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
    case State::NotSkeletalMesh:
        return "bones and curves need a skeletal mesh component";
    case State::MissingBone:
        return "the mesh has no such bone";
    case State::NothingInCommon:
        return "no bone or curve of the mesh has the name of a rig element";
    case State::PosedByAnother:
        return "another component poses the mesh";
    case State::FollowsAnotherMesh:
        return "the mesh follows the pose of another mesh";
    case State::ReadsOwnPose:
        return "this component poses the mesh and would read its own result; use a Control Rig "
               "node in the animation graph of the mesh";
    case State::AttachedToBone:
        return "the rig component or the output is attached to a bone or socket of a mesh this "
               "component poses; attach it to the mesh itself, or link it in relative space";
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
    case State::WaitingForMesh:
        break;
    }

    return nullptr;
}

// 본이나 커브를 잇는 줄인지다.
bool UsesPose(const ControlRigLink& link) noexcept {
    return !link.bone.IsNone() || link.elementKind == RigElementKind::Curve;
}

// 커브 줄이 쓰는 메시의 커브다.
Name CurveOf(const ControlRigLink& link) noexcept {
    return link.bone.IsNone() ? link.element : link.bone;
}

bool LinksTheSame(const ControlRigLink& left, const ControlRigLink& right) noexcept {
    return TargetOf(left) == TargetOf(right) && left.bone == right.bone &&
           left.instance == right.instance && left.elementKind == right.elementKind &&
           left.element == right.element && left.direction == right.direction;
}

// 두 줄이 World의 같은 것을 움직이는지다.
bool MovesTheSame(const ControlRigLink& left, const ControlRigLinkSlot& leftSlot,
                  const ControlRigLink& right, const ControlRigLinkSlot& rightSlot) noexcept {
    if (leftSlot.component != rightSlot.component || leftSlot.usesPose != rightSlot.usesPose) {
        return false;
    }

    if (!leftSlot.usesPose) {
        return leftSlot.instance == rightSlot.instance;
    }

    const bool isCurve = left.elementKind == RigElementKind::Curve;
    return isCurve == (right.elementKind == RigElementKind::Curve) &&
           (isCurve ? CurveOf(left) == CurveOf(right) : leftSlot.bone == rightSlot.bone);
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

Result<void> ControlRigLinkTable::ResetMeshes(usize count) noexcept {
    if (auto reserved = meshes_.TryReserve(count); !reserved) {
        return reserved;
    }

    isEdited_ = true;
    meshes_.Clear();
    return meshes_.TryResize(count);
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

ControlRigLinkState ControlRigLinkTable::FindInstance(World& world, int32 instance,
                                                      ControlRigLinkSlot& slot) noexcept {
    bool isFound = false;
    (void)world.With<InstancedStaticMeshComponent>(
        slot.component, [&](const InstancedStaticMeshComponent& mesh) noexcept {
            if (slot.instance.IsNull()) {
                if (const auto id = mesh.GetInstanceId(instance)) {
                    slot.instance = id.Value();
                }
            }

            isFound = mesh.FindInstance(slot.instance).IsOk();
        });
    return isFound ? ControlRigLinkState::Linked : ControlRigLinkState::MissingInstance;
}

ControlRigLinkState ControlRigLinkTable::CheckPose(World& world, ObjectHandle self,
                                                   ObjectHandle component,
                                                   ControlRigLinkDirection direction,
                                                   uint64& generation) const noexcept {
    generation = 0;
    ObjectHandle leader;
    const bool isOutput = direction == ControlRigLinkDirection::Output;
    ErrorCode error = ErrorCode::None;
    const auto found = world.With<SkeletalMeshComponent>(
        component, [&](const SkeletalMeshComponent& mesh) noexcept {
            const SkeletalMeshPoseView pose = mesh.PoseView();
            generation = pose.IsReady() ? pose.mesh->generation : 0;
            leader = mesh.LeaderPoseComponent();
            if (isOutput) {
                const auto allowed = mesh.CanTakePose(self);
                error = allowed ? ErrorCode::None : allowed.Error();
            }
        });
    if (!found) {
        return ControlRigLinkState::NotSkeletalMesh;
    }

    if (generation == 0 || error == ErrorCode::NotReady) {
        return ControlRigLinkState::WaitingForMesh;
    }

    if (error != ErrorCode::None) {
        return error == ErrorCode::AlreadyExists ? ControlRigLinkState::PosedByAnother
                                                 : ControlRigLinkState::FollowsAnotherMesh;
    }

    if (!isOutput) {
        // 다른 메시를 따르는 메시는 그 메시의 자세를 보인다.
        return GivesPose(component) || (!leader.IsNull() && GivesPose(leader))
                   ? ControlRigLinkState::ReadsOwnPose
                   : ControlRigLinkState::Linked;
    }

    for (const Ancestor& ancestor : ancestors_) {
        if (ancestor.component == component && ancestor.isBySocket) {
            return ControlRigLinkState::AttachedToBone;
        }
    }

    return ControlRigLinkState::Linked;
}

ControlRigLinkState ControlRigLinkTable::FindBone(World& world, const ControlRigLink& link,
                                                  ControlRigLinkSlot& slot) noexcept {
    if (link.elementKind == RigElementKind::Curve) {
        return ControlRigLinkState::Linked;
    }

    if (slot.bone != ControlRigLinkSlot::UnknownBone) {
        return slot.bone < 0 ? ControlRigLinkState::MissingBone : ControlRigLinkState::Linked;
    }

    (void)world.With<SkeletalMeshComponent>(
        slot.component, [&](const SkeletalMeshComponent& mesh) noexcept {
            const SkeletalMeshPoseView pose = mesh.PoseView();
            slot.bone =
                pose.IsReady() ? pose.mesh->bones.FindBone(link.bone) : ControlRigLinkSlot::NoBone;
        });
    return slot.bone < 0 ? ControlRigLinkState::MissingBone : ControlRigLinkState::Linked;
}

bool ControlRigLinkTable::GivesPose(ObjectHandle component) const noexcept {
    for (const ControlRigMeshLinkSlot& mesh : meshes_) {
        // 이름이 같은 것이 없는 메시에는 주지 않는다. 짝지은 뒤에 알게 되므로 다음에 볼 때 풀린다.
        if (mesh.component == component && mesh.givesPose &&
            mesh.state != ControlRigLinkState::NothingInCommon) {
            return true;
        }
    }

    for (const ControlRigLinkSlot& slot : slots_) {
        if (slot.component == component && slot.givesPose) {
            return true;
        }
    }

    return false;
}

ControlRigLinkState ControlRigLinkTable::FindMesh(World& world, ObjectHandle self,
                                                  const ControlRigMeshLink& link,
                                                  ControlRigMeshLinkSlot& slot) noexcept {
    slot.meshGeneration = 0;
    ControlRigLinkState state =
        FindLinkTarget(world, self, TargetOf(link), nameText_, slot.component);
    if (state == ControlRigLinkState::Linked) {
        state = CheckPose(world, self, slot.component, link.direction, slot.meshGeneration);
    }

    return state;
}

bool ControlRigLinkTable::IsUnderPosedBone(World& world, ObjectHandle component) const noexcept {
    bool isUnder = false;
    while (!component.IsNull() && !isUnder) {
        ObjectHandle parent;
        bool isBySocket = false;
        (void)world.With<SceneComponent>(component, [&](const SceneComponent& value) noexcept {
            parent = value.Parent();
            isBySocket = !value.AttachSocketName().IsEmpty();
        });
        isUnder = isBySocket && GivesPose(parent);
        component = parent;
    }

    return isUnder;
}

ControlRigLinkState
ControlRigLinkTable::CheckOutput(World& world, const ControlRigLink& link,
                                 const ControlRigLinkSlot& slot) const noexcept {
    ControlRigLinkState state = ControlRigLinkState::Linked;
    // 인스턴스를 옮겨도 컴포넌트는 그대로다.
    if (link.instance >= 0) {
        return state;
    }

    for (const Ancestor& ancestor : ancestors_) {
        if (ancestor.component == slot.component) {
            return ControlRigLinkState::CarriesTheRig;
        }
    }

    // World의 자리는 소켓의 앞 프레임 자리로 셈하게 된다. 부모 기준의 자리는 소켓과 함께 움직인다.
    if (link.space == ControlRigLinkSpace::World && IsUnderPosedBone(world, slot.component)) {
        return ControlRigLinkState::AttachedToBone;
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
    const ObjectHandle before = slot.component;
    const bool isOutput = link.direction == ControlRigLinkDirection::Output;
    slot.usesPose = control_rig_link_table::UsesPose(link);
    ControlRigLinkState state =
        FindLinkTarget(world, self, TargetOf(link), nameText_, slot.component);
    if (slot.component != before) {
        slot.instance = {};
        // 출력의 바탕은 옛 대상의 것이다. 입력의 바탕은 rig 요소의 것이라 그대로다.
        if (isOutput) {
            slot.base = {};
            slot.curveBase = {};
        }
    }

    if (state == ControlRigLinkState::Linked && slot.usesPose) {
        const uint64 generation = slot.meshGeneration;
        state = CheckPose(world, self, slot.component, link.direction, slot.meshGeneration);
        slot.bone = generation == slot.meshGeneration ? slot.bone : ControlRigLinkSlot::UnknownBone;
        if (state == ControlRigLinkState::Linked) {
            state = FindBone(world, link, slot);
        }
    } else if (state == ControlRigLinkState::Linked) {
        state = link.instance >= 0 ? FindInstance(world, link.instance, slot) : state;
        if (state == ControlRigLinkState::Linked && isOutput) {
            state = CheckOutput(world, link, slot);
        }
    }

    if (state != ControlRigLinkState::Linked) {
        return state;
    }

    // 아직 만들지 않은 rig다. 순서를 정할 수 있게 컴포넌트는 찾아 두었다.
    if (rig.ConstructionSerial() == 0) {
        return ControlRigLinkState::NotReady;
    }

    if (slot.element == RigHierarchy::NoElement) {
        return ControlRigLinkState::MissingElement;
    }

    // 종류가 Curve면 usesPose다. 남은 것은 채널 컨트롤이다.
    return rig.Hierarchy().IsChannel(slot.element) ? ControlRigLinkState::WrongElementKind
                                                   : ControlRigLinkState::Linked;
}

Result<void> ControlRigLinkTable::CollectAncestors(World& world, ObjectHandle self) noexcept {
    ancestors_.Clear();
    ObjectHandle scene = self;
    while (true) {
        Ancestor ancestor;
        (void)world.With<SceneComponent>(scene, [&](const SceneComponent& value) noexcept {
            ancestor.component = value.Parent();
            ancestor.isBySocket = !value.AttachSocketName().IsEmpty();
        });
        if (ancestor.component.IsNull()) {
            return Result<void>::Success();
        }

        scene = ancestor.component;
        if (auto added = ancestors_.TryPushBack(ancestor); !added) {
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
                (isOutput
                     ? control_rig_link_table::MovesTheSame(links[index], slot, links[later], other)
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
                                          Span<const ControlRigLink> links,
                                          Span<const ControlRigMeshLink> meshLinks) noexcept {
    ROCKS_ASSERT(links.Size() == slots_.Size() && meshLinks.Size() == meshes_.Size());
    if (auto collected = CollectAncestors(world, self); !collected) {
        return collected;
    }

    const bool isRebuilt = elementSerial_ != rig.ConstructionSerial();
    isChanged_ = isRebuilt || isEdited_;
    if (isRebuilt) {
        for (ControlRigLinkSlot& slot : slots_) {
            slot.element = RigHierarchy::NoElement;
        }
    }

    // 자세를 주는 메시를 먼저 알아야 그 메시를 읽는 입력을 거른다.
    for (const auto direction : {ControlRigLinkDirection::Output, ControlRigLinkDirection::Input}) {
        RefreshMeshes(world, self, rig, meshLinks, direction);
        RefreshLinks(world, self, rig, links, direction, true);
        RefreshLinks(world, self, rig, links, direction, false);
    }

    isEdited_ = false;
    elementSerial_ = rig.ConstructionSerial();
    if (!isChanged_) {
        return Result<void>::Success();
    }

    ++serial_;
    ReplaceEarlier(links);
    for (usize index = 0; index < slots_.Size(); ++index) {
        Report(self, rig, links[index], slots_[index], slots_[index].state);
    }

    return Result<void>::Success();
}

void ControlRigLinkTable::RefreshMeshes(World& world, ObjectHandle self,
                                        const ControlRigInstance& rig,
                                        Span<const ControlRigMeshLink> links,
                                        ControlRigLinkDirection direction) noexcept {
    for (usize index = 0; index < meshes_.Size(); ++index) {
        const ControlRigMeshLink& link = links[index];
        if (link.direction != direction) {
            continue;
        }

        ControlRigMeshLinkSlot& slot = meshes_[index];
        const ControlRigMeshLinkSlot before = slot;
        slot.found = FindMesh(world, self, link, slot);
        slot.givesPose = slot.found == ControlRigLinkState::Linked &&
                         direction == ControlRigLinkDirection::Output;
        // 아직 만들지 않은 rig다.
        if (slot.found == ControlRigLinkState::Linked && rig.ConstructionSerial() == 0) {
            slot.found = ControlRigLinkState::NotReady;
        }

        const bool isChanged = slot.found != before.found || slot.component != before.component ||
                               slot.meshGeneration != before.meshGeneration;
        isChanged_ = isChanged_ || isChanged;
        // 이름이 같은 것이 있는지와 쓸 수 없는 자리였는지는 쓰는 쪽이 적는다.
        if (isChanged) {
            NoteMesh(self, rig, link, slot, slot.found);
        }
    }
}

void ControlRigLinkTable::RefreshLinks(World& world, ObjectHandle self,
                                       const ControlRigInstance& rig,
                                       Span<const ControlRigLink> links,
                                       ControlRigLinkDirection direction, bool usesPose) noexcept {
    for (usize index = 0; index < slots_.Size(); ++index) {
        const ControlRigLink& link = links[index];
        if (link.direction != direction || control_rig_link_table::UsesPose(link) != usesPose) {
            continue;
        }

        ControlRigLinkSlot& slot = slots_[index];
        // 새 줄과 다시 만든 rig는 아직 요소를 찾지 않았다.
        if (isChanged_ && slot.element == RigHierarchy::NoElement) {
            slot.element = rig.Hierarchy().Find({link.elementKind, link.element});
        }

        const ObjectHandle component = slot.component;
        const PrimitiveInstanceId instance = slot.instance;
        const uint64 generation = slot.meshGeneration;
        const ControlRigLinkState found = Find(world, self, rig, link, slot);
        isChanged_ = isChanged_ || found != slot.found || component != slot.component ||
                     !(instance == slot.instance) || generation != slot.meshGeneration;
        slot.found = found;
        // 가중이 0이면 잇지 않은 것과 같으므로 메시의 재생을 바꾸지 않는다.
        slot.givesPose = slot.usesPose && found == ControlRigLinkState::Linked &&
                         direction == ControlRigLinkDirection::Output &&
                         RigLinkWeight(link.weight) > 0.0f;
    }
}

void ControlRigLinkTable::NoteMesh(ObjectHandle self, const ControlRigInstance& rig,
                                   const ControlRigMeshLink& link, ControlRigMeshLinkSlot& slot,
                                   ControlRigLinkState state) const noexcept {
    slot.state = state;
    if (state == slot.reported) {
        return;
    }

    slot.reported = state;
    if (const char* const reason = control_rig_link_table::ReasonOf(state)) {
        const auto component = rig.Rig().program->Names().Acquire(link.componentName);
        Log::Warning(LogControlRigAnimation,
                     "Control rig component #{Slot}: the link to mesh \"{Component}\" is not used: "
                     "{Reason}",
                     self.slot, component ? component.Value().View() : StringView("root"),
                     StringView(reason));
    }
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
