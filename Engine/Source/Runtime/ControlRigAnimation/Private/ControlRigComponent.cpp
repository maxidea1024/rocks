#include "ControlRigComponentState.h"
#include "ControlRigDriverSubsystem.h"
#include "ControlRigVariableWriter.h"

#include <ControlRig/ControlRigInstance.h>
#include <ControlRig/RigProgram.h>
#include <ControlRig/RigTransformMath.h>
#include <ControlRig/RigValueTraits.h>
#include <ControlRigAnimation/ControlRigComponent.generated.h>
#include <ControlRigAnimation/ControlRigComponent.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

// 등록, 잇기, 값을 주고받는 함수다(Docs/Design/ControlRig 12.2, 12.6절).
namespace rocks {

using detail::ControlRigRunPhase;

namespace control_rig_component {

// 순서를 정하는 데 쓰는 잇기인지다. 만들기를 기다리는 동안에도 컴포넌트는 안다.
bool IsOrdered(const detail::ControlRigLinkSlot& slot) noexcept {
    return !slot.component.IsNull() && (slot.state == ControlRigLinkState::Linked ||
                                        slot.state == ControlRigLinkState::UnusableTransform ||
                                        slot.state == ControlRigLinkState::NotReady);
}

} // namespace control_rig_component

ControlRigComponent::ControlRigComponent(Allocator& allocator) noexcept
    : SceneComponent(allocator), beforeConstruction(allocator), constructionFinished(allocator),
      beforeSolve(allocator), solveFinished(allocator), rig_(allocator), links_(allocator),
      allocator_(&allocator) {
    PrimaryTick().tick = true;
}

ControlRigComponent::~ControlRigComponent() noexcept = default;

Result<void> ControlRigComponent::OnRegister() noexcept {
    if (auto registered = SceneComponent::OnRegister(); !registered) {
        return registered;
    }

    isActive_ = true;
    ReloadRig();
    return Result<void>::Success();
}

void ControlRigComponent::OnStart() noexcept {
    SceneComponent::OnStart();
    // 첫 프레임부터 입력 뒤에 돌게 한다. 실패하면 첫 프레임에 다시 한다.
    if (state_ && !state_->needsBind) {
        (void)RefreshLinks();
    }
}

void ControlRigComponent::OnDisable() noexcept {
    if (state_) {
        state_->isInterrupted = true;
    }

    SceneComponent::OnDisable();
}

void ControlRigComponent::OnUnregister() noexcept {
    isActive_ = false;
    ReleaseRig();
    StopRig();
    SceneComponent::OnUnregister();
}

void ControlRigComponent::OnTransformUpdated() noexcept {
    SceneComponent::OnTransformUpdated();
    wasTeleported_ = wasTeleported_ || CurrentMoveTeleport() != TeleportMode::None;
}

uint32 ControlRigComponent::RemapRegenerationHandles(ActorRegenerationRemap remap,
                                                     void* user) noexcept {
    uint32 changed = SceneComponent::RemapRegenerationHandles(remap, user);
    if (state_) {
        for (detail::ControlRigLinkSlot& slot : state_->links.Slots()) {
            changed += RemapRegenerationHandle(slot.component, remap, user);
        }

        state_->order.Invalidate();
    }

    return changed;
}

const ControlRigInstance* ControlRigComponent::Instance() const noexcept {
    return state_ && state_->rig.IsBound() ? &state_->rig : nullptr;
}

bool ControlRigComponent::IsRunning() const noexcept {
    return state_ && state_->phase != ControlRigRunPhase::Idle;
}

// --- 잇기 ---

void ControlRigComponent::OnLinksAssigned() noexcept {
    if (state_) {
        state_->needsLinks = true;
        state_->needsSolve = true;
    }
}

Result<uint32> ControlRigComponent::AddLink(const ControlRigLink& link) noexcept {
    if (IsRunning()) {
        return Result<uint32>::Failure(ErrorCode::Busy);
    }

    if (auto added = links_.TryPushBack(link); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    // 표에 더하지 못하면 다음에 처음부터 만든다.
    if (state_) {
        state_->needsLinks = state_->needsLinks || !state_->links.Append();
        state_->needsSolve = true;
    }

    if (auto notified = NotifyChanged<&ControlRigComponent::links_>(); !notified) {
        WarnFieldNotify(notified.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(links_.Size() - 1));
}

Result<void> ControlRigComponent::RemoveLink(uint32 index) noexcept {
    if (IsRunning()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (index >= links_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    (void)links_.TryRemoveAt(index);
    if (state_) {
        state_->needsSolve = true;
        if (!state_->needsLinks) {
            state_->links.Remove(index);
        }
    }

    if (auto notified = NotifyChanged<&ControlRigComponent::links_>(); !notified) {
        WarnFieldNotify(notified.Error());
    }

    return Result<void>::Success();
}

Result<void> ControlRigComponent::SetLinks(Span<const ControlRigLink> links) noexcept {
    if (IsRunning()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    Array<ControlRigLink> copy(links_.GetAllocator());
    if (auto copied = copy.TryAppend(links); !copied) {
        return copied;
    }

    if (state_ && !state_->needsLinks) {
        if (auto kept = state_->links.Rearrange(links_.View(), links); !kept) {
            return kept;
        }
    }

    if (state_) {
        state_->needsSolve = true;
    }

    links_ = Move(copy);
    if (auto notified = NotifyChanged<&ControlRigComponent::links_>(); !notified) {
        WarnFieldNotify(notified.Error());
    }

    return Result<void>::Success();
}

ControlRigLinkState ControlRigComponent::LinkState(uint32 index) const noexcept {
    if (!state_ || state_->needsLinks || index >= links_.Size()) {
        return ControlRigLinkState::NotReady;
    }

    return state_->links.Slots()[index].state;
}

Result<void> ControlRigComponent::RefreshLinks() noexcept {
    if (state_->needsLinks) {
        if (auto reset = state_->links.Reset(links_.Size()); !reset) {
            return reset;
        }

        state_->needsLinks = false;
    }

    if (auto refreshed = state_->links.Refresh(GetWorld(), Handle(), state_->rig, links_.View());
        !refreshed) {
        return refreshed;
    }

    return UpdateTickOrder();
}

Result<void> ControlRigComponent::UpdateTickOrder() noexcept {
    Array<ObjectHandle>& inputs = state_->inputComponents;
    Array<ObjectHandle>& outputs = state_->outputComponents;
    inputs.Clear();
    outputs.Clear();
    const Span<const detail::ControlRigLinkSlot> slots = state_->links.Slots();
    for (usize index = 0; index < slots.Size(); ++index) {
        if (!control_rig_component::IsOrdered(slots[index])) {
            continue;
        }

        const bool isInput = links_[index].direction == ControlRigLinkDirection::Input;
        if (auto added = (isInput ? inputs : outputs).TryPushBack(slots[index].component); !added) {
            return added;
        }
    }

    World& world = GetWorld();
    if (auto* const drivers = world.GetSubsystem<ControlRigDriverSubsystem>()) {
        if (auto set = drivers->SetDriven(Handle(), outputs.View()); !set) {
            return set;
        }
    }

    return state_->order.Update(world, Handle(), inputs.View(), outputs.View());
}

// --- 값 ---

Result<void> ControlRigComponent::SetControlValue(Name control, RigControlType type,
                                                  const RigControlValue& value) noexcept {
    if (Instance() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 만들기를 기다리는 동안의 값은 만든 뒤에 들어가고, 만들면 어차피 푼다.
    ControlRigInstance& rig = state_->rig;
    const uint32 element = rig.IsConstructionRequested()
                               ? RigHierarchy::NoElement
                               : rig.Hierarchy().Find({RigElementKind::Control, control});
    if (element == RigHierarchy::NoElement) {
        return rig.SetControlValue(control, type, value);
    }

    // 게임이 프레임마다 같은 값을 주어도 rig는 쉴 수 있다.
    const RigControlValue before = rig.Hierarchy().ControlValue(element);
    auto set = rig.SetControlValue(control, type, value);
    state_->needsSolve = state_->needsSolve || !(rig.Hierarchy().ControlValue(element) == before);
    return set;
}

Result<void> ControlRigComponent::SetVariable(Name variable, const RigValueView& value) noexcept {
    if (Instance() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const uint32 index = state_->rig.FindVariable(variable);
    if (index == RigProgram::NoIndex) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!state_->rig.Rig().program->Variables()[index].isPublic) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const RigValueSlot slot = state_->rig.Variable(index);
    const bool isSame =
        !value.IsArray() && !slot.IsArray() && value.Type() == slot.Type() &&
        platform::MemoryEquals(value.Data(), slot.Data(), RigValueLayoutOf(slot.Type()).size);
    auto written = detail::WriteRigVariable(value, slot);
    state_->needsSolve = state_->needsSolve || (written && !isSame);
    return written;
}

Result<uint32> ControlRigComponent::FindPlacedElement(const RigElementKey& key) const noexcept {
    using Found = Result<uint32>;
    if (Instance() == nullptr || state_->rig.ConstructionSerial() == 0) {
        return Found::Failure(ErrorCode::NotReady);
    }

    const RigHierarchy& rig = state_->rig.Hierarchy();
    const uint32 element = rig.Find(key);
    if (element == RigHierarchy::NoElement) {
        return Found::Failure(ErrorCode::NotFound);
    }

    return HasRigTransform(key.kind) && !rig.IsChannel(element)
               ? Found::Success(element)
               : Found::Failure(ErrorCode::TypeMismatch);
}

Transform3d ControlRigComponent::OriginOf(ControlRigSpace space) const noexcept {
    if (space == ControlRigSpace::World) {
        return Transform3d::Identity();
    }

    Transform3d origin = WorldTransformOrComponents().ToTransform3d();
    if (space == ControlRigSpace::Actor && HasWorld()) {
        const auto root = GetWorld().With<Actor>(
            GetOwner(), [](const Actor& actor) noexcept { return actor.RootComponent(); });
        if (root) {
            (void)GetWorld().With<SceneComponent>(
                root.Value(), [&](const SceneComponent& scene) noexcept {
                    origin = scene.WorldTransformOrComponents().ToTransform3d();
                });
        }
    }

    return origin;
}

Result<Transform> ControlRigComponent::ElementTransform(const RigElementKey& element,
                                                        ControlRigSpace space,
                                                        RigPoseKind pose) const noexcept {
    const auto found = FindPlacedElement(element);
    if (!found) {
        return Result<Transform>::Failure(found.Error());
    }

    const RigHierarchy& rig = state_->rig.Hierarchy();
    const bool isLocal = space == ControlRigSpace::Parent;
    Transform3d place =
        rig.Transform(found.Value(), isLocal ? RigSpace::Local : RigSpace::Global, pose);
    if (space == ControlRigSpace::World || space == ControlRigSpace::Actor) {
        place = RemoveRigTransform(PlaceRigTransform(place, OriginOf(ControlRigSpace::Component)),
                                   OriginOf(space), place);
    }

    return Result<Transform>::Success(place.ToTransform());
}

Result<void>
ControlRigComponent::SetElementTransform(const RigElementKey& element, const Transform& transform,
                                         ControlRigSpace space,
                                         const ControlRigSetOptions& options) noexcept {
    const auto found = FindPlacedElement(element);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    const bool isControl = element.kind == RigElementKind::Control;
    const bool isWaiting = state_->rig.IsConstructionRequested();
    if (isWaiting && !(isControl && options.pose == RigPoseKind::Current)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    RigHierarchy& rig = state_->rig.Hierarchy();
    detail::RigElementMove move;
    move.target = transform.ToTransform3d();
    move.space = space == ControlRigSpace::Parent ? RigSpace::Local : RigSpace::Global;
    move.weight = detail::RigLinkWeight(options.weight);
    move.pose = options.pose;
    move.children = options.children;
    if (space == ControlRigSpace::World || space == ControlRigSpace::Actor) {
        // 0인 회전을 항등으로 바꾸기 전에 거른다.
        if (!transform.IsValid()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        move.target = RemoveRigTransform(
            PlaceRigTransform(move.target, OriginOf(space)), OriginOf(ControlRigSpace::Component),
            rig.Transform(found.Value(), RigSpace::Global, options.pose));
    }

    const detail::ControlRigElementValue before = detail::ReadRigElement(rig, found.Value());
    if (!detail::MoveRigElement(rig, found.Value(), move)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // solveFinished에서 옮긴 본은 이번 출력만 바꾼다. 다음 풀이가 처음 자세로 되돌린다.
    const bool isOutputOnly = state_->phase == ControlRigRunPhase::AfterSolve &&
                              element.kind == RigElementKind::Bone &&
                              options.pose == RigPoseKind::Current;
    const bool isChanged = options.pose != RigPoseKind::Current ||
                           !(detail::ReadRigElement(rig, found.Value()) == before);
    state_->needsSolve = state_->needsSolve || (isChanged && !isOutputOnly);

    // 만들기를 기다리는 동안 먼저 준 값보다 이것이 뒤다.
    return isWaiting
               ? state_->rig.SetControlValue(element.name, rig.ControlSettings(found.Value()).type,
                                             rig.ControlValue(found.Value()))
               : Result<void>::Success();
}

} // namespace rocks
