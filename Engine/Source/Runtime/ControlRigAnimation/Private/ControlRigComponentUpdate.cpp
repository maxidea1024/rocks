#include "ControlRigAnimationLog.h"
#include "ControlRigAnimationSettings.h"
#include "ControlRigComponentState.h"
#include "ControlRigGameValues.h"
#include "ControlRigLinkMath.h"
#include "ControlRigMoveCheck.h"

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <ControlRig/RigExecuteInput.h>
#include <ControlRig/RigTransformMath.h>
#include <ControlRigAnimation/ControlRigComponent.generated.h>
#include <ControlRigAnimation/ControlRigComponent.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <World/Physics/ActorCollisionQuery.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>

// 한 프레임이다(Docs/Design/ControlRig 12.3절).
namespace rocks {

using detail::ControlRigLinkSlot;
using detail::ControlRigRunPhase;

namespace control_rig_component_update {

// 커브의 입력이 이보다 많이 달라야 다시 푼다(12.5절).
constexpr double CurveThreshold = 0.001;

template <class Slot>
bool IsUsable(const Slot& slot) noexcept {
    return slot.state == ControlRigLinkState::Linked ||
           slot.state == ControlRigLinkState::UnusableTransform;
}

// 이만큼 다른 것은 이미 그 자리로 본다. 견주는 것은 늘 목표라 차이가 쌓이지 않는다.
bool IsSamePlace(const Transform3d& left, const Transform3d& right) noexcept {
    constexpr double DistanceTolerance = 1.0e-6;
    constexpr double RatioTolerance = 1.0e-10;
    const Quatd& a = left.rotation;
    const Quatd& b = right.rotation;
    return (left.translation - right.translation).IsNearlyZero(DistanceTolerance) &&
           (left.scale - right.scale).IsNearlyZero(RatioTolerance) &&
           math::Abs(a.x - b.x) <= RatioTolerance && math::Abs(a.y - b.y) <= RatioTolerance &&
           math::Abs(a.z - b.z) <= RatioTolerance && math::Abs(a.w - b.w) <= RatioTolerance;
}

detail::ControlRigElementValue ValueOf(const Transform& transform) noexcept {
    detail::ControlRigElementValue value;
    value.local = transform.ToTransform3d();
    return value;
}

uint32 AttachmentDepth(World& world, ObjectHandle scene) noexcept {
    uint32 depth = 0;
    while (true) {
        const auto parent = world.With<SceneComponent>(
            scene, [](const SceneComponent& value) noexcept { return value.Parent(); });
        if (!parent || parent.Value().IsNull()) {
            return depth;
        }

        scene = parent.Value();
        ++depth;
    }
}

} // namespace control_rig_component_update

// --- 돌 수 있는지 ---

bool ControlRigComponent::CanRun() const noexcept {
    return state_ && state_->rig.IsBound() && !state_->needsBind && data_ &&
           IsControlRigEnabled() && isSwitchedOn_ && GetState() == ComponentState::Playing &&
           !HasZeroRigScale(WorldScale3D());
}

bool ControlRigComponent::CanContinue() const noexcept {
    return !state_->isStopped && !state_->needsLinks && HasWorld() && IsRegistered() &&
           isSwitchedOn_ && GetState() == ComponentState::Playing;
}

void ControlRigComponent::OnTick(const TickContext& context) noexcept {
    SceneComponent::OnTick(context);
    if (updatesOnTick) {
        (void)RunFrame(context.paused ? 0.0 : context.deltaSeconds);
    } else if (!IsControlRigEnabled()) {
        ReleasePoses();
    }
}

Result<void> ControlRigComponent::Update(double seconds) noexcept {
    if (IsRunning()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!math::IsFinite(seconds) || seconds < 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return RunFrame(seconds) ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotReady);
}

Result<RigExecuteResult> ControlRigComponent::Execute(Name event, double seconds) noexcept {
    return ExecuteEvent(event, StringView(), seconds);
}

Result<RigExecuteResult> ControlRigComponent::ExecuteEvent(Name name, StringView text,
                                                           double seconds) noexcept {
    using Ran = Result<RigExecuteResult>;
    const bool isIdle = !IsRunning();
    if (!isIdle && state_->phase != ControlRigRunPhase::BeforeSolve &&
        state_->phase != ControlRigRunPhase::AfterSolve) {
        return Ran::Failure(ErrorCode::Busy);
    }

    if (!math::IsFinite(seconds) || seconds < 0.0) {
        return Ran::Failure(ErrorCode::InvalidArgument);
    }

    if (isIdle && !BeginRun()) {
        return Ran::Failure(ErrorCode::NotReady);
    }

    auto ran = Ran::Failure(ErrorCode::NotFound);
    const ControlRigData& data = state_->rig.Rig();
    const ControlRigEventTarget target =
        name.IsNone() ? data.FindEvent(text) : data.FindEvent(name);
    if (target.IsFound()) {
        state_->needsSolve = true;
        // 프레임과 같은 차례다. 잇기를 새로 바꿨으면 여기서 먼저 맞춘다.
        const bool isReady =
            !isIdle || (CheckMemory(RefreshLinks()) && CanContinue() && Construct(seconds));
        const ActorCollisionQuery collision(GetWorld(), GetOwner());
        ran = isReady ? Ran::Success(state_->rig.Execute(target, MakeInput(seconds, collision)))
                      : Ran::Failure(ErrorCode::NotReady);
    }

    if (isIdle) {
        EndRun();
    }

    return ran;
}

void ControlRigComponent::RequestConstruction() noexcept {
    if (Instance() == nullptr) {
        return;
    }

    // 도는 중에 만들면 요소의 번호가 바뀐다.
    if (state_->phase == ControlRigRunPhase::Idle ||
        state_->phase == ControlRigRunPhase::BeforeConstruction) {
        state_->rig.RequestConstruction();
    } else {
        state_->wantsConstruction = true;
    }
}

void ControlRigComponent::ResetSimulation() noexcept {
    if (Instance() != nullptr) {
        state_->rig.ResetSimulation();
        state_->needsSolve = true;
    }
}

// --- 한 프레임 ---

bool ControlRigComponent::BeginRun() noexcept {
    if (data_ && state_ && !state_->needsBind) {
        RefreshReference();
    }

    if (data_ && (!state_ || state_->needsBind)) {
        BindRig();
    }

    if (!CanRun()) {
        if (state_) {
            state_->isInterrupted = true;
            // 메모리가 모자라거나 크기가 0인 동안에는 마지막 자세가 남는다.
            if (!IsControlRigEnabled() || !isSwitchedOn_) {
                ReleasePoses();
            }
        }

        return false;
    }

    state_->isStopped = false;
    state_->isRecording = false;
    state_->phase = ControlRigRunPhase::Working;
    return true;
}

void ControlRigComponent::EndRun() noexcept {
    state_->phase = ControlRigRunPhase::Idle;
    state_->rig.LogNewFailures();
    // 도는 중에 rig를 놓았다.
    if (!data_) {
        state_.Reset();
    }
}

bool ControlRigComponent::RunFrame(double seconds) noexcept {
    if (!BeginRun()) {
        return false;
    }

    if (RunSteps(seconds)) {
        state_->hasReportedMemory = false;
    } else {
        state_->isInterrupted = true;
    }

    EndRun();
    return true;
}

bool ControlRigComponent::RunSteps(double seconds) noexcept {
    // 이제 자세를 주지 않는 메시를 놓으며 게임의 코드가 돌 수 있다.
    if (!CheckMemory(RefreshLinks()) || !CanContinue() || !Construct(seconds)) {
        return false;
    }

    detail::ControlRigComponentState& state = *state_;
    const bool isInterrupted = state.isInterrupted || wasTeleported_;
    state.isInterrupted = false;
    wasTeleported_ = false;
    if (isInterrupted) {
        state.rig.InterruptState();
        state.needsSolve = true;
    }

    if (!CheckMemory(ReadInputs())) {
        return false;
    }

    const bool isSolving = NeedsSolve();
    if (isSolving && !Solve(seconds)) {
        return false;
    }

    KeepOutputs(isSolving);
    if (!CheckMemory(SortOutputs())) {
        return false;
    }

    WriteOutputs(isInterrupted ? TeleportMode::TeleportPhysics : TeleportMode::None);
    return CanContinue() && WritePoses();
}

bool ControlRigComponent::Solve(double seconds) noexcept {
    detail::ControlRigComponentState& state = *state_;
    RigHierarchy& rig = state.rig.Hierarchy();
    RememberInputs();
    if (resetsToInitial) {
        (void)rig.ResetToInitial(RigElementKind::Bone);
    }

    WriteInputs();
    if (!Notify(beforeSolve, ControlRigRunPhase::BeforeSolve)) {
        return false;
    }

    // beforeSolve까지 바꾼 것은 이번 풀이가 읽는다. 뒤에 바꾼 것은 다음에 푼다.
    state.needsSolve = !CanRest();
    const ActorCollisionQuery collision(GetWorld(), GetOwner());
    const RigExecuteResult result =
        state.rig.Execute(RigEvent::Forward, MakeInput(seconds, collision));
    state.isSolved = result.isComplete;
    state.failureCount = result.failureCount;
    if (state.isSolved) {
        return Notify(solveFinished, ControlRigRunPhase::AfterSolve);
    }

    // 반만 풀린 자세를 다음 프레임이 이어받지 않게 한다. 출력은 앞에 적어 둔 것이다.
    (void)rig.ResetToInitial(RigElementKind::Bone);
    state.rig.InterruptState();
    state.needsSolve = true;
    return true;
}

bool ControlRigComponent::CanRest() noexcept {
    if (!evaluatesOnlyWhenMoved) {
        return false;
    }

    const bool changes = state_->rig.Rig().ChangesWithoutInput();
    if (!changes && resetsToInitial) {
        return true;
    }

    if (!state_->hasReportedNoRest) {
        state_->hasReportedNoRest = true;
        Log::Warning(LogControlRigAnimation, "Control rig {Asset} is solved every frame: {Reason}",
                     state_->rig.Rig().asset,
                     changes ? StringView("its result changes over time, or it writes a variable")
                             : StringView("its bones are not reset to the initial pose"));
    }

    return false;
}

bool ControlRigComponent::NeedsSolve() noexcept {
    // 켜고 끄는 것과 resetsToInitial은 언제든 바뀐다.
    // 쉬는 동안 표시를 켜면 한 번 풀어 그린다.
    if (state_->needsSolve || !CanRest() || (RecordsDebug() && !state_->isRecorded)) {
        return true;
    }

    const detail::ControlRigMoveThresholds thresholds{positionThreshold, rotationThreshold,
                                                      scaleThreshold};
    if (detail::HasMoved(state_->solvedPlace, WorldTransformOrComponents().ToTransform3d(),
                         thresholds)) {
        return true;
    }

    usize solved = state_->meshes.SolvedCount();
    for (const ControlRigLinkSlot& slot : state_->links.Slots()) {
        solved += slot.solved.isSolved ? 1 : 0;
    }

    // 이어지거나 끊긴 입력이 있으면 수가 다르거나, 견줄 것이 없다.
    bool isChanged = solved != state_->inputs.Size() + state_->curves.Size();
    for (const detail::ControlRigElementInput& input : state_->inputs) {
        isChanged = isChanged || !input.solved->isSolved ||
                    detail::HasMoved(input.solved->place, input.target, thresholds);
    }

    for (const detail::ControlRigCurveInput& input : state_->curves) {
        // 수가 아니면 바뀐 것이다.
        isChanged = isChanged || !input.solved->isSolved ||
                    !(math::Abs(input.solved->curve - input.value) <=
                      control_rig_component_update::CurveThreshold);
    }

    return isChanged;
}

void ControlRigComponent::RememberInputs() noexcept {
    state_->solvedPlace = WorldTransformOrComponents().ToTransform3d();
    state_->meshes.ForgetSolved();
    for (ControlRigLinkSlot& slot : state_->links.Slots()) {
        slot.solved.isSolved = false;
    }

    for (const detail::ControlRigElementInput& input : state_->inputs) {
        input.solved->place = input.target;
        input.solved->isSolved = true;
    }

    for (const detail::ControlRigCurveInput& input : state_->curves) {
        input.solved->curve = input.value;
        input.solved->isSolved = true;
    }
}

bool ControlRigComponent::CheckMemory(const Result<void>& result) noexcept {
    if (!result && !state_->hasReportedMemory) {
        state_->hasReportedMemory = true;
        Log::Warning(LogControlRigAnimation, "Control rig {Asset} did not run this frame: {Error}",
                     state_->rig.Rig().asset, ErrorCodeName(result.Error()));
    }

    return result.IsOk();
}

bool ControlRigComponent::RecordsDebug() const noexcept {
    return ROCKS_DEBUG_DRAWING != 0 && (drawsDebug || DrawsControlRigs());
}

RigExecuteInput ControlRigComponent::MakeInput(double seconds,
                                               const CollisionQuery& collision) noexcept {
    // 만들기와 풀기가 그린 것을 함께 남긴다.
    if (!state_->isRecording) {
        state_->isRecording = true;
        state_->isRecorded = RecordsDebug();
        state_->recorder.Clear();
    }

    RigExecuteInput input;
    input.debug = state_->isRecorded ? &state_->recorder : nullptr;
    input.deltaSeconds = seconds;
    input.worldSeconds = GetWorld().Clock().GameTimeSeconds();
    input.rigToWorld = WorldTransformOrComponents().ToTransform3d();
    input.maxInstructions = MaxControlRigInstructions();
    input.collision = &collision;
    return input;
}

bool ControlRigComponent::Notify(Event<WeakObjectRef<ControlRigComponent>>& event,
                                 ControlRigRunPhase phase) noexcept {
    World& world = GetWorld();
    state_->phase = phase;
    event.Broadcast(EventContext{world.Objects(), world.Access(), Handle()},
                    WeakObjectRef<ControlRigComponent>(Handle()));
    state_->phase = ControlRigRunPhase::Working;
    return CanContinue();
}

bool ControlRigComponent::Construct(double seconds) noexcept {
    ControlRigInstance& rig = state_->rig;
    if (state_->wantsConstruction) {
        state_->wantsConstruction = false;
        rig.RequestConstruction();
    }

    if (rig.IsConstructionRequested() &&
        !Notify(beforeConstruction, ControlRigRunPhase::BeforeConstruction)) {
        return false;
    }

    if (!rig.IsConstructionRequested() && !rig.IsConstructionStopped()) {
        return true;
    }

    const ActorCollisionQuery collision(GetWorld(), GetOwner());
    if (!rig.ConstructIfRequested(MakeInput(seconds, collision))) {
        // 한도에 걸린 것은 인스턴스가 알린다.
        if (!rig.IsConstructionStopped()) {
            (void)CheckMemory(Result<void>::Failure(ErrorCode::OutOfMemory));
        }

        return false;
    }

    if (values_) {
        values_->WriteControls(rig);
    }

    // 다시 만든 계층에는 푼 결과가 없다.
    state_->needsSolve = true;
    state_->isSolved = false;
    return CheckMemory(RefreshLinks()) && CanContinue() &&
           Notify(constructionFinished, ControlRigRunPhase::AfterConstruction);
}

// --- 입력 ---

Result<void> ControlRigComponent::ReadInputs() noexcept {
    Array<detail::ControlRigElementInput>& inputs = state_->inputs;
    const Span<ControlRigLinkSlot> slots = state_->links.Slots();
    inputs.Clear();
    state_->curves.Clear();
    if (auto reserved = inputs.TryReserve(slots.Size()); !reserved) {
        return reserved;
    }

    const Transform3d rigToWorld = WorldTransformOrComponents().ToTransform3d();
    for (usize index = 0; index < slots.Size(); ++index) {
        const ControlRigLink& link = links_[index];
        ControlRigLinkSlot& slot = slots[index];
        if (link.direction != ControlRigLinkDirection::Input || slot.usesPose ||
            !control_rig_component_update::IsUsable(slot)) {
            continue;
        }

        const bool isWorld = link.space == ControlRigLinkSpace::World;
        Transform place;
        bool isRead = false;
        if (link.instance >= 0) {
            (void)GetWorld().With<InstancedStaticMeshComponent>(
                slot.component, [&](const InstancedStaticMeshComponent& mesh) noexcept {
                    const auto instance = mesh.FindInstance(slot.instance);
                    const auto read = instance
                                          ? mesh.GetInstanceTransform(instance.Value(), isWorld)
                                          : Result<Transform>::Failure(instance.Error());
                    isRead = read.IsOk();
                    place = read ? read.Value() : place;
                });
        } else {
            isRead = GetWorld()
                         .With<SceneComponent>(slot.component,
                                               [&](const SceneComponent& scene) noexcept {
                                                   place = isWorld
                                                               ? scene.WorldTransformOrComponents()
                                                               : scene.RelativeTransform();
                                               })
                         .IsOk();
        }

        if (!isRead) {
            continue;
        }

        detail::ControlRigElementInput input;
        input.element = slot.element;
        input.target = detail::ElementPlaceFrom(place.ToTransform3d(), link.offset.ToTransform3d(),
                                                rigToWorld, link.space);
        input.weight = detail::RigLinkWeight(link.weight);
        input.base = &slot.base;
        input.solved = &slot.solved;
        input.link = static_cast<uint32>(index);
        (void)inputs.TryPushBack(input);
    }

    return state_->meshes.Read(GetWorld(), rigToWorld, state_->links, inputs, state_->curves);
}

void ControlRigComponent::WriteInputs() noexcept {
    RigHierarchy& rig = state_->rig.Hierarchy();
    detail::WriteRigInputs(rig, state_->inputs.View());
    ClearRefusedMeshes(ControlRigLinkDirection::Input);
    for (const detail::ControlRigElementInput& input : state_->inputs) {
        if (input.link != detail::ControlRigElementInput::NoLink) {
            state_->links.NoteTransform(Handle(), state_->rig, links_[input.link],
                                        state_->links.Slots()[input.link], !input.isRefused);
        } else if (input.isRefused) {
            state_->links.Meshes()[input.meshLink].hasRefused = true;
        }
    }

    NoteMeshes(ControlRigLinkDirection::Input);
    for (const detail::ControlRigCurveInput& input : state_->curves) {
        double value = input.value;
        if (input.base != nullptr) {
            const double base = input.base->Take(rig.CurveValue(input.element));
            value = base + (value - base) * input.weight;
        }

        (void)rig.SetCurveValue(input.element, value);
        if (input.base != nullptr) {
            input.base->Remember(rig.CurveValue(input.element));
        }
    }
}

void ControlRigComponent::ClearRefusedMeshes(ControlRigLinkDirection direction) noexcept {
    const Span<detail::ControlRigMeshLinkSlot> meshes = state_->links.Meshes();
    for (usize index = 0; index < meshes.Size(); ++index) {
        meshes[index].hasRefused =
            meshes[index].hasRefused && meshLinks_[index].direction != direction;
    }
}

void ControlRigComponent::NoteMeshes(ControlRigLinkDirection direction) noexcept {
    const Span<detail::ControlRigMeshLinkSlot> meshes = state_->links.Meshes();
    for (usize index = 0; index < meshes.Size(); ++index) {
        detail::ControlRigMeshLinkSlot& slot = meshes[index];
        if (meshLinks_[index].direction == direction &&
            control_rig_component_update::IsUsable(slot)) {
            state_->links.NoteMesh(Handle(), state_->rig, meshLinks_[index], slot,
                                   slot.hasRefused ? ControlRigLinkState::UnusableTransform
                                                   : ControlRigLinkState::Linked);
        }
    }
}

// --- 출력 ---

void ControlRigComponent::KeepOutputs(bool isSolvedNow) noexcept {
    // 풀지 않은 프레임에도 한다. 그 사이에 이어진 출력이 있을 수 있다.
    if (!state_->isSolved) {
        return;
    }

    const RigHierarchy& rig = state_->rig.Hierarchy();
    const Span<ControlRigLinkSlot> slots = state_->links.Slots();
    for (usize index = 0; index < slots.Size(); ++index) {
        ControlRigLinkSlot& slot = slots[index];
        if (links_[index].direction == ControlRigLinkDirection::Output && !slot.usesPose &&
            control_rig_component_update::IsUsable(slot)) {
            slot.value = rig.Transform(slot.element, RigSpace::Global);
            slot.hasValue = true;
        }
    }

    state_->meshes.Keep(state_->rig, isSolvedNow);
}

bool ControlRigComponent::WritePoses() noexcept {
    detail::ControlRigMeshRows& meshes = state_->meshes;
    const Transform3d rigToWorld = WorldTransformOrComponents().ToTransform3d();
    ClearRefusedMeshes(ControlRigLinkDirection::Output);
    for (usize index = 0; index < meshes.OutputCount(); ++index) {
        const auto written = meshes.Write(GetWorld(), Handle(), index, rigToWorld);
        // 메시가 하던 재생을 끝내면서 게임의 코드가 돌았을 수 있다.
        if (!CheckMemory(written) || !CanContinue()) {
            return false;
        }

        for (const detail::ControlRigMeshRow& row : meshes.OutputRows(index)) {
            if (row.link != detail::ControlRigElementInput::NoLink) {
                state_->links.NoteTransform(Handle(), state_->rig, links_[row.link],
                                            state_->links.Slots()[row.link], !row.isRefused);
            } else if (row.isRefused) {
                state_->links.Meshes()[row.meshLink].hasRefused = true;
            }
        }
    }

    NoteMeshes(ControlRigLinkDirection::Output);
    return true;
}

Result<void> ControlRigComponent::SortOutputs() noexcept {
    Array<detail::ControlRigOutputOrder>& outputs = state_->outputs;
    const Span<const ControlRigLinkSlot> slots = state_->links.Slots();
    outputs.Clear();
    if (auto reserved = outputs.TryReserve(slots.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < slots.Size(); ++index) {
        const ControlRigLink& link = links_[index];
        if (link.direction != ControlRigLinkDirection::Output || slots[index].usesPose ||
            !slots[index].hasValue || !control_rig_component_update::IsUsable(slots[index])) {
            continue;
        }

        detail::ControlRigOutputOrder output;
        output.link = static_cast<uint32>(index);
        output.depth =
            link.instance >= 0
                ? NumericLimits<uint32>::Max()
                : control_rig_component_update::AttachmentDepth(GetWorld(), slots[index].component);
        (void)outputs.TryPushBack(output);
    }

    algo::Sort(outputs.View(), [](const detail::ControlRigOutputOrder& left,
                                  const detail::ControlRigOutputOrder& right) noexcept {
        return left.depth != right.depth ? left.depth < right.depth : left.link < right.link;
    });
    return Result<void>::Success();
}

void ControlRigComponent::WriteOutputs(TeleportMode teleport) noexcept {
    // 출력을 옮기면 겹침과 transform의 알림에서 게임의 코드가 돈다.
    for (const detail::ControlRigOutputOrder& output : state_->outputs) {
        const bool isUsable = links_[output.link].instance >= 0
                                  ? WriteInstance(output.link, teleport)
                                  : WriteComponent(output.link, teleport);
        if (!CanContinue()) {
            return;
        }

        state_->links.NoteTransform(Handle(), state_->rig, links_[output.link],
                                    state_->links.Slots()[output.link], isUsable);
    }
}

bool ControlRigComponent::WriteComponent(uint32 index, TeleportMode teleport) noexcept {
    const ControlRigLink& link = links_[index];
    ControlRigLinkSlot& slot = state_->links.Slots()[index];
    const float weight = detail::RigLinkWeight(link.weight);
    const bool isWorld = link.space == ControlRigLinkSpace::World;
    const Transform3d place =
        detail::ComponentPlaceFrom(slot.value, link.offset.ToTransform3d(),
                                   WorldTransformOrComponents().ToTransform3d(), link.space);
    bool isUsable = place.IsValid();
    (void)GetWorld().With<SceneComponent>(slot.component, [&](SceneComponent& scene) noexcept {
        const Transform current = scene.RelativeTransform();
        const Transform3d base =
            slot.base.Take(control_rig_component_update::ValueOf(current)).local;
        Transform3d target = base;
        if (weight > 0.0f) {
            auto relative = Result<Transform>::Failure(ErrorCode::InvalidArgument);
            if (isUsable) {
                relative = isWorld ? scene.TryRelativeComponentsForWorld(place.ToTransform())
                                   : Result<Transform>::Success(place.ToTransform());
            }

            isUsable = relative && relative.Value().IsValid();
            if (!isUsable) {
                return;
            }

            target = detail::BlendRigTransforms(base, relative.Value().ToTransform3d(), weight);
        }

        const Transform wanted = target.ToTransform();
        if (control_rig_component_update::IsSamePlace(current.ToTransform3d(), target)) {
            slot.base.Remember(control_rig_component_update::ValueOf(current));
            return;
        }

        isUsable = scene.SetRelativeTransform(wanted, teleport).IsOk();
        // 옮긴 알림에서 게임의 코드가 다시 옮겼으면 그것은 남이 옮긴 것이다. 다음에 새 바탕이 된다.
        const Transform now = scene.RelativeTransform();
        const bool isKept = !isUsable || control_rig_component_update::IsSamePlace(
                                             now.ToTransform3d(), wanted.ToTransform3d());
        slot.base.Remember(control_rig_component_update::ValueOf(isKept ? now : wanted));
    });
    return isUsable;
}

bool ControlRigComponent::WriteInstance(uint32 index, TeleportMode teleport) noexcept {
    const ControlRigLink& link = links_[index];
    ControlRigLinkSlot& slot = state_->links.Slots()[index];
    const float weight = detail::RigLinkWeight(link.weight);
    const bool isWorld = link.space == ControlRigLinkSpace::World;
    const Transform3d place =
        detail::ComponentPlaceFrom(slot.value, link.offset.ToTransform3d(),
                                   WorldTransformOrComponents().ToTransform3d(), link.space);
    bool isUsable = place.IsValid();
    (void)GetWorld().With<InstancedStaticMeshComponent>(
        slot.component, [&](InstancedStaticMeshComponent& mesh) noexcept {
            const auto instance = mesh.FindInstance(slot.instance);
            const auto read = instance ? mesh.GetInstanceTransform(instance.Value(), false)
                                       : Result<Transform>::Failure(instance.Error());
            // 앞의 출력을 쓰는 동안 지워졌다. 다음 프레임에 끊긴다.
            if (!read) {
                return;
            }

            const Transform3d current = read.Value().ToTransform3d();
            const Transform3d base =
                slot.base.Take(control_rig_component_update::ValueOf(read.Value())).local;
            Transform3d target = base;
            if (weight > 0.0f) {
                if (!isUsable) {
                    return;
                }

                target =
                    isWorld ? RemoveRigTransform(
                                  place, mesh.WorldTransformOrComponents().ToTransform3d(), current)
                            : place;
                target = detail::BlendRigTransforms(base, target, weight);
            }

            isUsable = control_rig_component_update::IsSamePlace(current, target) ||
                       mesh.UpdateInstanceTransform(instance.Value(), target.ToTransform(), false,
                                                    teleport)
                           .IsOk();
            if (const auto written = mesh.GetInstanceTransform(instance.Value(), false)) {
                slot.base.Remember(control_rig_component_update::ValueOf(written.Value()));
            }
        });
    return isUsable;
}

} // namespace rocks
