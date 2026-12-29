#include "ControlRigLog.h"
#include "RigBoneParent.h"
#include "RigKeptControls.h"

#include <ControlRig/ControlRigInstance.h>
#include <ControlRig/RigNodeError.h>
#include <ControlRig/RigProgramRunner.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Platform/Atomics.h>

namespace rocks {

namespace control_rig_instance {

// 만들 때마다 하나씩 오른다. 인스턴스를 다른 인스턴스의 사본으로 바꿔도 같은 수는 같은 계층이다.
uint64 constructionCount = 0;

// 이벤트가 명령의 한도에 걸렸다.
struct StoppedEvent {
    RigEvent event = RigEvent::Forward;
    Name name;

    friend bool operator==(const StoppedEvent&, const StoppedEvent&) noexcept = default;
};

StringView EventText(RigEvent event) noexcept {
    switch (event) {
    case RigEvent::Construction:
        return "Construction";
    case RigEvent::Forward:
        return "Forward";
    case RigEvent::Backward:
        return "Backward";
    case RigEvent::Interaction:
        return "Interaction";
    case RigEvent::PostConstruction:
        return "PostConstruction";
    case RigEvent::PreForward:
        return "PreForward";
    case RigEvent::PostForward:
        return "PostForward";
    case RigEvent::Named:
        break;
    }

    return "";
}

// 밖에서 event를 부르면 차례로 도는 이벤트다(18.7절).
Span<const RigEvent> StepsOf(const RigEvent& event) noexcept {
    static constexpr RigEvent Constructions[] = {RigEvent::Construction,
                                                 RigEvent::PostConstruction};
    static constexpr RigEvent Forwards[] = {RigEvent::PreForward, RigEvent::Forward,
                                            RigEvent::PostForward};
    return event == RigEvent::Construction ? Span<const RigEvent>(Constructions)
           : event == RigEvent::Forward    ? Span<const RigEvent>(Forwards)
                                           : Span<const RigEvent>(&event, 1);
}

// 이어서 돈 것의 결과를 하나로 모은다. 처음 난 오류가 남는다.
void AddResult(const RigExecuteResult& added, RigExecuteResult& result) noexcept {
    if (result.failureCount == 0) {
        result.firstFailure = added.firstFailure;
    }

    result.isComplete = added.isComplete;
    result.isOutOfMemory = result.isOutOfMemory || added.isOutOfMemory;
    result.failureCount += added.failureCount;
    result.instructionCount += added.instructionCount;
}

// 메시와 이름이 같은 본의 Initial에 메시의 기준 자세를 넣는다. 오류: OutOfMemory.
Result<void> PlaceMeshPose(RigHierarchy& hierarchy, const ControlRigBones& bones,
                           Allocator& allocator) noexcept {
    struct Placed {
        uint32 element = 0;
        uint32 bone = 0;
    };

    Array<Placed> list(allocator);
    for (uint32 bone = 0; bone < bones.PoseBoneCount(); ++bone) {
        const RigElementKey key{RigElementKind::Bone, bones.Bones()[bone].name};
        const uint32 element = hierarchy.Find(key);
        if (element == RigHierarchy::NoElement) {
            continue;
        }

        if (auto added = list.TryPushBack(Placed{element, bone}); !added) {
            return added;
        }
    }

    // 부모를 먼저 놓는다.
    algo::Sort(list.View(), [&](const Placed& left, const Placed& right) noexcept {
        return hierarchy.ParentRank(left.element, RigPoseKind::Initial) <
               hierarchy.ParentRank(right.element, RigPoseKind::Initial);
    });
    for (const Placed& placed : list) {
        const bool isLocal =
            HasSameParent(hierarchy, placed.element, bones, placed.bone, RigPoseKind::Initial);
        (void)hierarchy.SetTransform(
            placed.element,
            isLocal ? bones.Bones()[placed.bone].local : bones.ComponentPose()[placed.bone],
            isLocal ? RigSpace::Local : RigSpace::Global, RigPoseKind::Initial);
    }

    return Result<void>::Success();
}

} // namespace control_rig_instance

using control_rig_instance::StoppedEvent;

struct ControlRigInstance::Body {
    enum class State : uint8 {
        Ready,
        // 만들기를 기다린다.
        Requested,
        // 만들기가 명령의 한도에 걸렸다. 다시 요청하거나 한도를 올릴 때까지 쓰지 못한다.
        Stopped,
        // CopyFrom이 실패했다.
        Broken
    };

    explicit Body(Allocator& allocator) noexcept
        : hierarchy(allocator), runner(allocator), kept(allocator), reported(allocator),
          dropped(allocator), stopped(allocator) {
    }

    // 걸린 요소는 보지 않는다. 실행기의 목록도 노드와 오류로 하나씩이다.
    bool IsReported(const RigNodeFailure& failure) const noexcept {
        for (const RigNodeFailure& known : reported) {
            if (known.node == failure.node && known.error == failure.error) {
                return true;
            }
        }

        return false;
    }

    void NoteStop(RigEvent event, Name name) noexcept {
        const StoppedEvent stop{event, name};
        for (const StoppedEvent& known : stopped) {
            if (known == stop) {
                return;
            }
        }

        // 적지 못하면 알리지 못할 뿐이다.
        (void)stopped.TryPushBack(stop);
    }

    RigHierarchy hierarchy;
    RigProgramRunner runner;
    RigKeptControls kept;
    // 로그에 적은 노드의 오류다.
    Array<RigNodeFailure> reported;
    // 만든 뒤에도 넣을 곳이 없던 컨트롤이다.
    Array<Name> dropped;
    Array<StoppedEvent> stopped;
    // 앞에서부터 로그에 적은 수다. 오류는 만들 때마다 비우고 처음부터 본다.
    usize loggedFailures = 0;
    usize loggedDropped = 0;
    usize loggedStops = 0;
    uint64 serial = 0;
    // 마지막으로 만든 결과다.
    RigExecuteResult construction;
    // Stopped인 만들기가 걸린 한도다.
    uint64 stoppedLimit = 0;
    State state = State::Requested;
};

ControlRigInstance::ControlRigInstance(Allocator& allocator) noexcept : allocator_(allocator) {
}

ControlRigInstance::~ControlRigInstance() noexcept = default;

Result<void> ControlRigInstance::Bind(const SharedPtr<const ControlRigData>& rig,
                                      const SharedPtr<const ControlRigBones>& bones,
                                      const ControlRigInstanceOptions& options) noexcept {
    ROCKS_ASSERT(rig && rig->program);
    auto made = UniquePtr<Body>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Body& body = *made.Value();
    if (auto copied = body.hierarchy.CopyFrom(rig->hierarchy); !copied) {
        return copied;
    }

    if (auto created = body.runner.Create(*rig->program, body.hierarchy); !created) {
        return created;
    }

    body.kept.KeepNothing();
    // 실행기가 앞의 rig의 프로그램을 가리키므로 몸을 먼저 바꾼다.
    body_ = Move(made.Value());
    rig_ = rig;
    bones_ = bones;
    options_ = options;
    return Result<void>::Success();
}

const ControlRigData& ControlRigInstance::Rig() const noexcept {
    ROCKS_ASSERT(IsBound());
    return *rig_;
}

uint32 ControlRigInstance::FindVariable(Name name) const noexcept {
    ROCKS_ASSERT(IsBound());
    return rig_->program->FindVariable(name);
}

RigValueSlot ControlRigInstance::Variable(uint32 variable) noexcept {
    ROCKS_ASSERT(IsBound());
    return body_->runner.Variable(variable);
}

Result<void> ControlRigInstance::SetControlValue(Name control, RigControlType type,
                                                 const RigControlValue& value) noexcept {
    ROCKS_ASSERT(IsBound());
    for (uint32 index = 0; index < RigControlNumberCount(type); ++index) {
        if (!math::IsFinite(value.numbers[index])) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (body_->state != Body::State::Ready) {
        return body_->kept.Add(control, type, value);
    }

    RigHierarchy& hierarchy = body_->hierarchy;
    const uint32 element = hierarchy.Find(RigElementKey{RigElementKind::Control, control});
    if (element == RigHierarchy::NoElement) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (hierarchy.ControlSettings(element).type != type) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return hierarchy.SetControlValue(element, value)
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

void ControlRigInstance::RequestConstruction() noexcept {
    ROCKS_ASSERT(IsBound());
    if (body_->state != Body::State::Broken) {
        body_->state = Body::State::Requested;
    }
}

bool ControlRigInstance::ConstructIfRequested(const RigExecuteInput& input) noexcept {
    ROCKS_ASSERT(IsBound());
    Body& body = *body_;
    if (body.state == Body::State::Stopped && input.maxInstructions > body.stoppedLimit) {
        body.state = Body::State::Requested;
    }

    if (body.state != Body::State::Requested) {
        return body.state == Body::State::Ready;
    }

    body.construction = RigExecuteResult();
    body.construction.isComplete = false;
    // 만들기와 다른 이벤트가 함께 부르는 노드가 앞의 프레임을 이어받지 않게 한다.
    body.runner.ClearFailures();
    body.runner.ResetState();
    body.loggedFailures = 0;
    if (!body.kept.Collect(body.hierarchy)) {
        return false;
    }

    // 여기부터 끝까지 만들 때까지는 계층이 온전하지 않다. 앞의 요소의 번호를 쓰지 못하게 한다.
    body.serial = 0;
    if (!body.hierarchy.CopyFrom(rig_->hierarchy)) {
        return false;
    }

    if (options_.usesMeshReferencePose && bones_ &&
        !control_rig_instance::PlaceMeshPose(body.hierarchy, *bones_, allocator_)) {
        return false;
    }

    body.hierarchy.ResetToInitial();
    RigExecuteInput construction = input;
    construction.deltaSeconds = 0.0;
    const RigExecuteResult result = RunSteps(RigEvent::Construction, Name(), construction);
    if (!result.isComplete) {
        body.construction = result;
        body.state = Body::State::Stopped;
        body.stoppedLimit = input.maxInstructions;
        return false;
    }

    // 본이 빠진 rig로 도는 대신 메모리가 돌아오면 다시 만든다.
    if (result.isOutOfMemory) {
        body.construction = result;
        body.construction.isComplete = false;
        return false;
    }

    body.hierarchy.ResetToInitial();
    if (!body.kept.Restore(body.hierarchy, body.dropped)) {
        return false;
    }

    body.runner.ResetState();
    body.construction = result;
    body.serial = platform::AtomicFetchAdd(&control_rig_instance::constructionCount, uint64{1}) + 1;
    body.state = Body::State::Ready;
    return true;
}

bool ControlRigInstance::IsConstructionRequested() const noexcept {
    ROCKS_ASSERT(IsBound());
    return body_->state == Body::State::Requested;
}

bool ControlRigInstance::IsConstructionStopped() const noexcept {
    ROCKS_ASSERT(IsBound());
    return body_->state == Body::State::Stopped;
}

uint64 ControlRigInstance::ConstructionSerial() const noexcept {
    ROCKS_ASSERT(IsBound());
    return body_->serial;
}

bool ControlRigInstance::HasEvent(RigEvent event, Name name) const noexcept {
    ROCKS_ASSERT(IsBound());
    for (const RigEvent step : control_rig_instance::StepsOf(event)) {
        if (rig_->program->FindEvent(step, name) != RigProgram::NoIndex) {
            return true;
        }
    }

    return false;
}

RigExecuteResult ControlRigInstance::Execute(RigEvent event,
                                             const RigExecuteInput& input) noexcept {
    ROCKS_ASSERT(IsBound() && event < RigEvent::Named);
    if (event != RigEvent::Construction) {
        return ExecuteEvent(event, Name(), input);
    }

    if (body_->state == Body::State::Broken) {
        // 마지막으로 만든 결과는 지금의 rig와 맞지 않는다.
        RigExecuteResult result;
        result.isComplete = false;
        return result;
    }

    RequestConstruction();
    (void)ConstructIfRequested(input);
    return body_->construction;
}

RigExecuteResult ControlRigInstance::Execute(Name event, const RigExecuteInput& input) noexcept {
    return ExecuteEvent(RigEvent::Named, event, input);
}

RigExecuteResult ControlRigInstance::ExecuteEvent(RigEvent event, Name name,
                                                  const RigExecuteInput& input) noexcept {
    if (!ConstructIfRequested(input)) {
        RigExecuteResult result;
        result.isComplete = false;
        return result;
    }

    return RunSteps(event, name, input);
}

RigExecuteResult ControlRigInstance::RunSteps(RigEvent event, Name name,
                                              const RigExecuteInput& input) noexcept {
    RigExecuteInput run = input;
    run.bones = bones_.Get();
    RigExecuteResult result;
    for (const RigEvent step : control_rig_instance::StepsOf(event)) {
        const uint32 found = rig_->program->FindEvent(step, name);
        if (found == RigProgram::NoIndex) {
            continue;
        }

        // 밖에서 부른 실행 하나가 한도 하나를 나눠 쓴다.
        run.maxInstructions = input.maxInstructions - result.instructionCount;
        control_rig_instance::AddResult(body_->runner.Execute(found, run), result);
        if (!result.isComplete) {
            body_->NoteStop(step, name);
            break;
        }

        // 만들기는 메모리가 모자라면 처음부터 다시 한다.
        if (result.isOutOfMemory && IsConstructionEvent(step)) {
            break;
        }
    }

    return result;
}

void ControlRigInstance::InterruptState() noexcept {
    ROCKS_ASSERT(IsBound());
    body_->runner.InterruptState();
}

void ControlRigInstance::ResetSimulation() noexcept {
    ROCKS_ASSERT(IsBound());
    body_->runner.ResetState();
}

Result<void> ControlRigInstance::Reset() noexcept {
    ROCKS_ASSERT(IsBound());
    if (auto reset = body_->runner.ResetVariables(); !reset) {
        return reset;
    }

    body_->kept.KeepNothing();
    RequestConstruction();
    return Result<void>::Success();
}

Result<void> ControlRigInstance::CopyFrom(const ControlRigInstance& source) noexcept {
    ROCKS_ASSERT(source.IsBound());
    if (this == &source) {
        return Result<void>::Success();
    }

    if (!IsBound() || rig_.Get() != source.rig_.Get() || bones_.Get() != source.bones_.Get()) {
        if (auto bound = Bind(source.rig_, source.bones_, source.options_); !bound) {
            return bound;
        }
    }

    options_ = source.options_;
    Body& body = *body_;
    const Body& from = *source.body_;
    body.state = Body::State::Broken;
    body.serial = 0;
    if (auto copied = body.hierarchy.CopyFrom(from.hierarchy); !copied) {
        return copied;
    }

    if (auto copied = body.runner.CopyFrom(from.runner); !copied) {
        return copied;
    }

    if (auto copied = body.kept.CopyFrom(from.kept); !copied) {
        return copied;
    }

    body.reported.Clear();
    if (auto copied = body.reported.TryAppend(from.reported.View()); !copied) {
        return copied;
    }

    body.dropped.Clear();
    if (auto copied = body.dropped.TryAppend(from.dropped.View()); !copied) {
        return copied;
    }

    body.stopped.Clear();
    if (auto copied = body.stopped.TryAppend(from.stopped.View()); !copied) {
        return copied;
    }

    body.loggedFailures = from.loggedFailures;
    body.loggedDropped = from.loggedDropped;
    body.loggedStops = from.loggedStops;
    body.serial = from.serial;
    body.construction = from.construction;
    body.stoppedLimit = from.stoppedLimit;
    body.state = from.state;
    return Result<void>::Success();
}

RigHierarchy& ControlRigInstance::Hierarchy() noexcept {
    ROCKS_ASSERT(IsBound());
    return body_->hierarchy;
}

const RigHierarchy& ControlRigInstance::Hierarchy() const noexcept {
    ROCKS_ASSERT(IsBound());
    return body_->hierarchy;
}

void ControlRigInstance::LogNewFailures() noexcept {
    ROCKS_ASSERT(IsBound());
    Body& body = *body_;
    const RigProgram& program = *rig_->program;
    const auto textOf = [&](Name name) noexcept {
        auto lease =
            name.IsNone() ? Result<NameLease>::Success(NameLease()) : program.Names().Acquire(name);
        return lease ? Move(lease.Value()) : NameLease();
    };

    const Span<const RigNodeFailure> failures = body.runner.Failures();
    for (; body.loggedFailures < failures.Size(); ++body.loggedFailures) {
        const RigNodeFailure& failure = failures[body.loggedFailures];
        if (body.IsReported(failure)) {
            continue;
        }

        // 적지 못하면 다시 만든 뒤에 또 알릴 뿐이다.
        (void)body.reported.TryPushBack(failure);
        const NameLease element = textOf(failure.element.name);
        if (failure.node == RigNodeFailure::NoNode) {
            Log::Warning(LogControlRig, "Control rig {Asset}: a value was not copied: {Error}",
                         rig_->asset, DescribeRigNodeError(failure.error));
        } else {
            Log::Warning(LogControlRig,
                         "Control rig {Asset}: node {Index} ({Node}) failed: {Error} "
                         "(item \"{Item}\")",
                         rig_->asset, failure.node, program.NodeKey(failure.node),
                         DescribeRigNodeError(failure.error), element.View());
        }
    }

    for (; body.loggedDropped < body.dropped.Size(); ++body.loggedDropped) {
        const NameLease control = textOf(body.dropped[body.loggedDropped]);
        Log::Warning(LogControlRig,
                     "Control rig {Asset}: the value of control \"{Control}\" is not used: the rig "
                     "has no such control of this type",
                     rig_->asset, control.View());
    }

    for (; body.loggedStops < body.stopped.Size(); ++body.loggedStops) {
        const StoppedEvent& stop = body.stopped[body.loggedStops];
        const NameLease name = textOf(stop.name);
        Log::Warning(LogControlRig,
                     "Control rig {Asset}: event {Event} stopped at the instruction limit",
                     rig_->asset,
                     stop.event == RigEvent::Named ? name.View()
                                                   : control_rig_instance::EventText(stop.event));
    }
}

} // namespace rocks
