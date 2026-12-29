#include "ControlRigComponentState.h"
#include "ControlRigDriverSubsystem.h"
#include "ControlRigGameValues.h"
#include "ControlRigVariableWriter.h"

#include <ControlRig/ControlRigInstance.h>
#include <ControlRig/RigProgram.h>
#include <ControlRig/RigTransformMath.h>
#include <ControlRig/RigValueTraits.h>
#include <ControlRigAnimation/ControlRigComponent.generated.h>
#include <ControlRigAnimation/ControlRigComponent.h>
#include <Core/Math/MathUtility.h>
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
template <class Slot>
bool IsOrdered(const Slot& slot) noexcept {
    return !slot.component.IsNull() && (slot.state == ControlRigLinkState::Linked ||
                                        slot.state == ControlRigLinkState::UnusableTransform ||
                                        slot.state == ControlRigLinkState::NotReady);
}

} // namespace control_rig_component

ControlRigComponent::ControlRigComponent(Allocator& allocator) noexcept
    : SceneComponent(allocator), beforeConstruction(allocator), constructionFinished(allocator),
      beforeSolve(allocator), solveFinished(allocator), rig_(allocator), links_(allocator),
      meshLinks_(allocator), allocator_(&allocator) {
    PrimaryTick().tick = true;
}

ControlRigComponent::~ControlRigComponent() noexcept = default;

Result<void> ControlRigComponent::OnRegister() noexcept {
    if (auto registered = SceneComponent::OnRegister(); !registered) {
        return registered;
    }

    if (auto* const drivers = GetWorld().GetSubsystem<ControlRigDriverSubsystem>()) {
        if (auto added = drivers->AddRig(Handle()); !added) {
            return added;
        }
    }

    isActive_ = true;
    ReloadRig();
    return Result<void>::Success();
}

void ControlRigComponent::OnEnable() noexcept {
    SceneComponent::OnEnable();
    isSwitchedOn_ = true;
}

void ControlRigComponent::OnStart() noexcept {
    SceneComponent::OnStart();
    // 첫 프레임부터 입력 뒤에 돌게 한다. 실패하면 첫 프레임에 다시 한다.
    if (state_ && !state_->needsBind) {
        (void)RefreshLinks();
    }
}

void ControlRigComponent::OnDisable() noexcept {
    isSwitchedOn_ = false;
    if (state_) {
        state_->isInterrupted = true;
        ReleasePoses();
    }

    SceneComponent::OnDisable();
}

void ControlRigComponent::OnUnregister() noexcept {
    isActive_ = false;
    ReleaseRig();
    StopRig();
    if (HasWorld()) {
        if (auto* const drivers = GetWorld().GetSubsystem<ControlRigDriverSubsystem>()) {
            drivers->RemoveRig(Handle());
        }
    }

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

        for (detail::ControlRigMeshLinkSlot& slot : state_->links.Meshes()) {
            changed += RemapRegenerationHandle(slot.component, remap, user);
        }

        state_->meshes.ForEachComponent([&](ObjectHandle& component) noexcept {
            changed += RemapRegenerationHandle(component, remap, user);
        });
        changed += RemapRegenerationHandle(state_->reference.Component(), remap, user);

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

    OrderChangedLinks();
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

Result<void> ControlRigComponent::SetLinkWeight(uint32 index, float weight) noexcept {
    if (IsRunning()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (index >= links_.Size() || !math::IsFinite(weight)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (links_[index].weight == weight) {
        return Result<void>::Success();
    }

    links_[index].weight = weight;
    if (state_) {
        state_->links.NoteEdited();
        state_->needsSolve =
            state_->needsSolve || links_[index].direction == ControlRigLinkDirection::Input;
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

    OrderChangedLinks();
    return Result<void>::Success();
}

ControlRigLinkState ControlRigComponent::LinkState(uint32 index) const noexcept {
    if (!state_ || state_->needsLinks || index >= links_.Size()) {
        return ControlRigLinkState::NotReady;
    }

    return state_->links.Slots()[index].state;
}

Result<uint32> ControlRigComponent::AddMeshLink(const ControlRigMeshLink& link) noexcept {
    if (IsRunning()) {
        return Result<uint32>::Failure(ErrorCode::Busy);
    }

    if (auto added = meshLinks_.TryPushBack(link); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    OnMeshLinksChanged();
    OrderChangedLinks();
    return Result<uint32>::Success(static_cast<uint32>(meshLinks_.Size() - 1));
}

Result<void> ControlRigComponent::RemoveMeshLink(uint32 index) noexcept {
    if (IsRunning()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (index >= meshLinks_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    (void)meshLinks_.TryRemoveAt(index);
    OnMeshLinksChanged();
    return Result<void>::Success();
}

Result<void> ControlRigComponent::SetMeshLinks(Span<const ControlRigMeshLink> links) noexcept {
    if (IsRunning()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    Array<ControlRigMeshLink> copy(meshLinks_.GetAllocator());
    if (auto copied = copy.TryAppend(links); !copied) {
        return copied;
    }

    meshLinks_ = Move(copy);
    OnMeshLinksChanged();
    OrderChangedLinks();
    return Result<void>::Success();
}

void ControlRigComponent::OnMeshLinksChanged() noexcept {
    if (state_) {
        state_->needsMeshLinks = true;
        state_->needsSolve = true;
    }

    if (auto notified = NotifyChanged<&ControlRigComponent::meshLinks_>(); !notified) {
        WarnFieldNotify(notified.Error());
    }
}

ControlRigLinkState ControlRigComponent::MeshLinkState(uint32 index) const noexcept {
    if (!state_ || state_->needsLinks || state_->needsMeshLinks || index >= meshLinks_.Size()) {
        return ControlRigLinkState::NotReady;
    }

    return state_->links.Meshes()[index].state;
}

void ControlRigComponent::ReleasePoses() noexcept {
    if (!state_ || !HasWorld()) {
        return;
    }

    // 메시를 놓으면 게임의 코드가 돌아 이 컴포넌트를 다시 부를 수 있다. 놓는 동안에는 도는 중으로
    // 보고, 그 사이에 rig를 놓았으면 여기서 지운다.
    const bool isIdle = !IsRunning();
    if (isIdle) {
        state_->phase = ControlRigRunPhase::Working;
    }

    state_->meshes.Release(GetWorld(), Handle());
    if (isIdle) {
        state_->phase = ControlRigRunPhase::Idle;
        if (!data_) {
            state_.Reset();
        }
    }
}

void ControlRigComponent::OrderChangedLinks() noexcept {
    if (!state_ || state_->needsBind || GetState() != ComponentState::Playing) {
        return;
    }

    // 메모리가 모자라면 다음에 돌 때 다시 한다. 메시를 잡고 놓는 것도 그때 한다.
    if (RefreshLinkTable()) {
        (void)UpdateTickOrder();
    }
}

Result<void> ControlRigComponent::RefreshLinkTable() noexcept {
    if (state_->needsLinks || state_->needsMeshLinks) {
        // 메시 잇기에는 지킬 바탕이 없으므로 언제나 처음부터 찾는다.
        if (auto reset = state_->links.ResetMeshes(meshLinks_.Size()); !reset) {
            return reset;
        }

        state_->needsMeshLinks = false;
    }

    if (state_->needsLinks) {
        if (auto reset = state_->links.Reset(links_.Size()); !reset) {
            return reset;
        }

        state_->needsLinks = false;
    }

    return state_->links.Refresh(GetWorld(), Handle(), state_->rig, links_.View(),
                                 meshLinks_.View());
}

Result<void> ControlRigComponent::RefreshLinks() noexcept {
    if (auto refreshed = RefreshLinkTable(); !refreshed) {
        return refreshed;
    }

    if (auto matched = state_->meshes.Refresh(GetWorld(), Handle(), state_->rig, state_->links,
                                              links_.View(), meshLinks_.View());
        !matched) {
        return matched;
    }

    return UpdateTickOrder();
}

Result<void> ControlRigComponent::UpdateTickOrder() noexcept {
    Array<ObjectHandle>& inputs = state_->inputComponents;
    Array<ObjectHandle>& outputs = state_->outputComponents;
    Array<ObjectHandle>& posed = state_->posedMeshes;
    inputs.Clear();
    outputs.Clear();
    posed.Clear();
    // 자세를 주는 메시는 rig가 거기에 붙어 있어도 rig 뒤에 돈다.
    const auto addPosed = [&](ObjectHandle mesh) noexcept {
        auto added = outputs.TryPushBack(mesh);
        return added ? posed.TryPushBack(mesh) : Move(added);
    };
    const Span<const detail::ControlRigLinkSlot> slots = state_->links.Slots();
    for (usize index = 0; index < slots.Size(); ++index) {
        if (!control_rig_component::IsOrdered(slots[index])) {
            continue;
        }

        const ObjectHandle component = slots[index].component;
        const bool isInput = links_[index].direction == ControlRigLinkDirection::Input;
        if (auto added = isInput                 ? inputs.TryPushBack(component)
                         : slots[index].usesPose ? addPosed(component)
                                                 : outputs.TryPushBack(component);
            !added) {
            return added;
        }
    }

    const Span<const detail::ControlRigMeshLinkSlot> meshes = state_->links.Meshes();
    for (usize index = 0; index < meshes.Size(); ++index) {
        if (!control_rig_component::IsOrdered(meshes[index])) {
            continue;
        }

        const ObjectHandle component = meshes[index].component;
        const bool isInput = meshLinks_[index].direction == ControlRigLinkDirection::Input;
        if (auto added = isInput ? inputs.TryPushBack(component) : addPosed(component); !added) {
            return added;
        }
    }

    World& world = GetWorld();
    bool isDrivenChanged = false;
    if (auto* const drivers = world.GetSubsystem<ControlRigDriverSubsystem>()) {
        const uint64 serial = drivers->Serial();
        if (auto set = drivers->SetDriven(Handle(), outputs.View()); !set) {
            return set;
        }

        isDrivenChanged = serial != drivers->Serial();
    }

    auto updated =
        state_->order.Update(world, Handle(), inputs.View(), outputs.View(), posed.View());
    if (isDrivenChanged) {
        RefreshReaders();
    }

    return updated;
}

void ControlRigComponent::RefreshReaders() noexcept {
    World& world = GetWorld();
    const auto* const drivers = world.GetSubsystem<ControlRigDriverSubsystem>();
    Array<ObjectHandle>& readers = state_->readers;
    // 모으지 못하면 읽는 rig가 다음에 돌 때 스스로 맞춘다. 한 프레임 늦을 뿐이다.
    if (drivers == nullptr || !drivers->CollectReaders(Handle(), readers)) {
        return;
    }

    for (const ObjectHandle reader : readers) {
        (void)world.With<ControlRigComponent>(reader, [](ControlRigComponent& rig) noexcept {
            // 자기가 움직이는 것은 그대로라 여기로 다시 오지 않는다.
            if (rig.Instance() != nullptr && !rig.IsRunning() && !rig.state_->needsLinks &&
                !rig.state_->needsMeshLinks) {
                (void)rig.UpdateTickOrder();
            }
        });
    }
}

// --- 값 ---

bool ControlRigComponent::IsLoadingAnotherRig() const noexcept {
    return data_ && !held_.IsNull() && held_ != data_->asset;
}

bool ControlRigComponent::CanKeepValues() const noexcept {
    return data_ || (!rig_.IsNull() && (!isActive_ || IsRigLoadPending()));
}

bool ControlRigComponent::IsConstructed() const noexcept {
    return Instance() != nullptr && !state_->rig.IsConstructionRequested() &&
           !state_->rig.IsConstructionStopped();
}

Result<detail::ControlRigGameValues*> ControlRigComponent::GameValues() noexcept {
    using Values = Result<detail::ControlRigGameValues*>;
    if (!values_) {
        auto made = UniquePtr<detail::ControlRigGameValues>::TryMake(*allocator_, *allocator_);
        if (!made) {
            return Values::Failure(made.Error());
        }

        values_ = Move(made.Value());
    }

    values_->UseRig(rig_.asset);
    return Values::Success(values_.Get());
}

Result<void> ControlRigComponent::SetControlValue(Name control, RigControlType type,
                                                  const RigControlValue& value) noexcept {
    if (!CanKeepValues()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (control.IsNone()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    for (uint32 index = 0; index < RigControlNumberCount(type); ++index) {
        if (!math::IsFinite(value.numbers[index])) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const bool isConstructed = IsConstructed();
    if (isConstructed) {
        // 읽고 있는 rig에 준 값이면 지금 도는 rig에 맞지 않아도 된다.
        auto written = WriteControlValue(control, type, value);
        if (!written && !IsLoadingAnotherRig()) {
            return written;
        }
    }

    auto values = GameValues();
    return values ? values.Value()->KeepControl(control, type, value, !isConstructed)
                  : Result<void>::Failure(values.Error());
}

Result<void> ControlRigComponent::WriteControlValue(Name control, RigControlType type,
                                                    const RigControlValue& value) noexcept {
    ControlRigInstance& rig = state_->rig;
    const uint32 element = rig.Hierarchy().Find({RigElementKind::Control, control});
    if (element == RigHierarchy::NoElement) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const RigControlType actual = rig.Hierarchy().ControlSettings(element).type;
    if (!detail::FitsRigControl(type, actual)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    // 게임이 프레임마다 같은 값을 주어도 rig는 쉴 수 있다.
    const RigControlValue before = rig.Hierarchy().ControlValue(element);
    auto set = rig.SetControlValue(control, actual, value);
    state_->needsSolve = state_->needsSolve || !(rig.Hierarchy().ControlValue(element) == before);
    return set;
}

Result<void> ControlRigComponent::SetVariable(Name variable, const RigValueView& value) noexcept {
    if (!CanKeepValues()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (variable.IsNone()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!detail::IsUsableRigValue(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Instance() != nullptr) {
        auto written = WriteVariable(variable, value);
        if (!written && !IsLoadingAnotherRig()) {
            return written;
        }
    }

    auto values = GameValues();
    return values ? values.Value()->KeepVariable(variable, value)
                  : Result<void>::Failure(values.Error());
}

Result<void> ControlRigComponent::WriteVariable(Name variable, const RigValueView& value) noexcept {
    const uint32 index = state_->rig.FindVariable(variable);
    if (index == RigProgram::NoIndex) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!state_->rig.Rig().IsSettable(index)) {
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

    if (!isControl || options.pose != RigPoseKind::Current) {
        return Result<void>::Success();
    }

    // 컨트롤의 자리는 값이다. 먼저 준 값보다 이것이 뒤다.
    auto values = GameValues();
    return values
               ? values.Value()->KeepControl(element.name, rig.ControlSettings(found.Value()).type,
                                             rig.ControlValue(found.Value()), !IsConstructed())
               : Result<void>::Failure(values.Error());
}

} // namespace rocks
