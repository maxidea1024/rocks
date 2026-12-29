#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphLiveControl.h"

#include "../../EditorAnimationLog.h"
#include "AnimationGraphLive.h"
#include "AnimationGraphLiveValueText.h"

#include <AnimationGraph/AnimationGraphBinding.h>
#include <AnimationGraph/AnimationGraphData.h>
#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraphTools/AnimationSourceValue.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Localization/Loc.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

#include <Base/InitializerList.h>

namespace rocks::editor {

namespace animation_graph_live_control {

constexpr TextLiteral ValueText =
    Loc("AnimationGraphEditor.Live.PinValue", "Value: {Value}",
        {.note = "The current value of a pin while the animation graph runs."});
constexpr TextLiteral NotEvaluatedText =
    Loc("AnimationGraphEditor.Live.PinNotEvaluated", "Not evaluated",
        {.note = "The animation graph is running but did not need the value of this pin."});

} // namespace animation_graph_live_control

Result<void> AnimationGraphLiveControl::Start(Args&& args) noexcept {
    if (args_.live != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.live == nullptr || !args.visit.IsBound() || !args.redraw.IsBound() ||
        !args.targetChanged.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    return Result<void>::Success();
}

void AnimationGraphLiveControl::Stop() noexcept {
    args_ = {};
    trace_.Clear();
}

AnimationGraphLiveTarget AnimationGraphLiveControl::Target() const noexcept {
    return args_.live != nullptr && args_.live->HasTarget() ? AnimationGraphLiveTarget::Preview
                                                            : AnimationGraphLiveTarget::None;
}

void AnimationGraphLiveControl::ChooseTarget(AnimationGraphLiveTarget target) noexcept {
    if (args_.live == nullptr || target == Target()) {
        return;
    }

    args_.live->SetHasTarget(target != AnimationGraphLiveTarget::None);
    // 멈춘 캐릭터도 다시 모은다.
    args_.redraw.Execute();
    args_.targetChanged.Execute();
}

Result<void> AnimationGraphLiveControl::VisitShown(const Visitor& visitor) noexcept {
    if (args_.live == nullptr || !args_.live->HasTarget() || !args_.live->IsShowing()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Result<void> read = Result<void>::Failure(ErrorCode::NotReady);
    const Result<void> visited = args_.visit.Execute(Visitor::CreateLambda(
        [this, &visitor, &read](SkeletalMeshComponent& mesh, SkeletalMeshGraphRole role) noexcept {
            read = mesh.CollectAnimationTrace(role, trace_);
            if (!read) {
                return;
            }

            // 화면의 자료를 모은 뒤에 다른 판이 들어왔으면 번호의 뜻이 다르다.
            const bool isShown =
                !trace_.graphs.IsEmpty() && !trace_.updateFailed &&
                trace_.graphs[0].binding->Data().programHash == args_.live->Shown().program;
            if (isShown) {
                visitor.Execute(mesh, role);
            } else {
                read = Result<void>::Failure(ErrorCode::NotReady);
            }
        }));
    // 연결의 포인터를 두지 않는다.
    trace_.Clear();
    return visited ? Move(read) : Result<void>::Failure(visited.Error());
}

bool AnimationGraphLiveControl::Finish(const Result<void>& changed, StringView action) noexcept {
    if (changed) {
        args_.live->ExpectChange();
        args_.redraw.Execute();
        return true;
    }

    if (changed.Error() != ErrorCode::NotReady) {
        Log::Warning(LogEditorAnimation, "The running animation graph could not {Action} ({Error})",
                     action, ErrorCodeName(changed.Error()));
    }

    return false;
}

bool AnimationGraphLiveControl::MovePlayback(Guid node, float ratio) noexcept {
    if (args_.live == nullptr) {
        return false;
    }

    const AnimationGraphLive& live = *args_.live;
    const Optional<uint32> pose = live.FindPose(node);
    const AnimationGraphLiveFrame::Playback* const playback = live.FindPlayback(node);
    if (!live.HasTarget() || !pose || playback == nullptr) {
        return false;
    }

    const uint32 index = *pose;
    const double position = static_cast<double>(ratio) * playback->length;
    Result<void> moved = Result<void>::Failure(ErrorCode::NotReady);
    // 다른 판이 도는지는 함수가 본다.
    const Result<void> visited = args_.visit.Execute(
        Visitor::CreateLambda([&live, &moved, index, position](SkeletalMeshComponent& mesh,
                                                               SkeletalMeshGraphRole) noexcept {
            moved = mesh.DebugSetPlaybackPosition(live.Shown().path, live.Shown().program, index,
                                                  position);
        }));
    return Finish(visited ? moved : visited, "move the playback position");
}

bool AnimationGraphLiveControl::CanSetState(Guid node) const noexcept {
    if (args_.live == nullptr || !args_.live->HasTarget()) {
        return false;
    }

    const Optional<AnimationGraphLive::State> found = args_.live->FindState(node);
    if (!found) {
        return false;
    }

    for (const AnimationGraphLiveFrame::Machine& machine : args_.live->Shown().machines) {
        if (machine.machine == found->machine) {
            return true;
        }
    }

    return false;
}

bool AnimationGraphLiveControl::SetState(Guid node) noexcept {
    if (!CanSetState(node)) {
        return false;
    }

    const AnimationGraphLive::State found = *args_.live->FindState(node);
    Result<void> entered = Result<void>::Failure(ErrorCode::NotReady);
    const Result<void> visited = VisitShown(Visitor::CreateLambda(
        [this, &entered, &found](SkeletalMeshComponent& mesh, SkeletalMeshGraphRole) noexcept {
            const Name state =
                trace_.graphs[0].binding->Data().program->FindStateName(found.machine, found.state);
            for (const AnimationTracedMachine& machine : trace_.machines) {
                if (machine.machine == found.machine && trace_.nodes[machine.node].graph == 0) {
                    entered = mesh.DebugSetAnimationState(machine.path, state);
                    return;
                }
            }
        }));
    return Finish(visited ? entered : visited, "enter the state");
}

Text AnimationGraphLiveControl::DescribeValue(const AnimationSourceValue& value) noexcept {
    using namespace animation_graph_live_control;
    Text shown;
    // 읽지 못하면 줄이 없다. 프레임마다 불리므로 알리지 않는다.
    (void)VisitShown(Visitor::CreateLambda(
        [this, &shown, &value](SkeletalMeshComponent& mesh, SkeletalMeshGraphRole role) noexcept {
            const Optional<AnimationValueSlot> slot =
                mesh.TracedAnimationValue(role, 0, value.value);
            if (!slot) {
                shown = Text(NotEvaluatedText);
                return;
            }

            const Text text = MakeAnimationGraphLiveValueText(
                value.type, *slot, trace_.graphs[0].binding->Data().program->Names(), allocator_);
            shown = text.IsEmpty() ? Text() : Text::Format(ValueText, {{"Value", text}});
        }));
    return shown;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
