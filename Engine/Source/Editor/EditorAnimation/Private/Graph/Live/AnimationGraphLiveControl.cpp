#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphLiveControl.h"

#include "../../EditorAnimationLog.h"
#include "AnimationGraphLive.h"
#include "AnimationGraphLiveFrame.h"
#include "AnimationGraphLiveValueText.h"

#include <AnimationGraph/AnimationGraphBinding.h>
#include <AnimationGraph/AnimationGraphData.h>
#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraphTools/AnimationSourceValue.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Localization/Loc.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

#include <Base/InitializerList.h>

namespace rocks::editor {

namespace animation_graph_live_control {

// 기억한 캐릭터를 다시 찾는 간격(Update의 수)이다. 게임이 시작하고 캐릭터가 늦게 생기거나 그래프를
// 늦게 로드하기도 한다. 못 찾을 때마다 두 배로 늘려, 없는 캐릭터를 찾느라 큰 World를 계속 훑지
// 않는다.
constexpr uint32 FirstSearchInterval = 30;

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

    if (args.live == nullptr || args.finder.window == nullptr || !args.visit.IsBound() ||
        !args.redraw.IsBound() || !args.targetChanged.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto finder =
        UniquePtr<AnimationGraphTargetFinder>::TryMake(allocator_, allocator_, args.finder);
    if (!finder) {
        return Result<void>::Failure(finder.Error());
    }

    finder_ = Move(finder.Value());
    args_ = Move(args);
    target_.kind = AnimationGraphLiveTargetKind::Preview;
    return Result<void>::Success();
}

void AnimationGraphLiveControl::Stop() noexcept {
    args_ = {};
    finder_.Reset();
    target_ = AnimationGraphLiveTarget(allocator_);
    remembered_.Reset();
    isPaused_ = false;
    trace_.Clear();
}

void AnimationGraphLiveControl::ChooseTarget(AnimationGraphLiveTarget&& target) noexcept {
    if (args_.live == nullptr) {
        return;
    }

    remembered_.Reset();
    if (!target.IsSame(target_)) {
        SetTarget(Move(target));
    }
}

void AnimationGraphLiveControl::ChooseTarget(AnimationGraphLiveTargetKind kind) noexcept {
    ChooseTarget(AnimationGraphLiveTarget(allocator_, kind));
}

void AnimationGraphLiveControl::SetTarget(AnimationGraphLiveTarget&& target) noexcept {
    target_ = Move(target);
    isPaused_ = false;
    args_.live->ChangeTarget(target_.kind != AnimationGraphLiveTargetKind::None);
    // 멈춘 캐릭터도 다시 모은다.
    RedrawTarget();
    args_.targetChanged.Execute();
}

Result<void> AnimationGraphLiveControl::ListTargets(Array<AnimationGraphLiveTarget>& out) noexcept {
    return finder_ ? finder_->List(out) : Result<void>::Failure(ErrorCode::NotReady);
}

void AnimationGraphLiveControl::Update() noexcept {
    if (args_.live == nullptr) {
        return;
    }

    if (!NeedsUpdate()) {
        FindRemembered();
        return;
    }

    if (const Optional<bool> isPaused = finder_->IsPaused(target_);
        isPaused && *isPaused != isPaused_) {
        isPaused_ = *isPaused;
        // 자료가 같아도 슬라이더의 툴팁이 달라진다.
        args_.live->ExpectChange();
    }

    finder_->KeepPlaying(target_);
    const AnimationGraphTracedPlace place = Place();
    const AnimationGraphTargetFinder::Reach reach = finder_->Visit(
        target_, Visitor::CreateLambda([this, &place](SkeletalMeshComponent& mesh,
                                                      SkeletalMeshGraphRole role) noexcept {
            const AnimationGraphLiveTaken taken = args_.live->Take(mesh, role, place);
            args_.taken.ExecuteIfBound(mesh, role, taken);
            args_.follow.ExecuteIfBound(mesh);
        }));
    // 지금 볼 수 없는 것은 사라진 것이 아니다. 표시를 그대로 둔다.
    if (reach != AnimationGraphTargetFinder::Reach::Gone) {
        return;
    }

    remembered_.Reset();
    if (target_.kind == AnimationGraphLiveTargetKind::Tryout) {
        searchedSession_ = target_.session;
        remembered_ = Optional<AnimationGraphLiveTarget>(Move(target_));
    }

    SetTarget(AnimationGraphLiveTarget(allocator_, AnimationGraphLiveTargetKind::Preview));
}

void AnimationGraphLiveControl::FindRemembered() noexcept {
    using namespace animation_graph_live_control;
    if (!remembered_) {
        return;
    }

    // 번호는 다시 쓰지 않고 커진다. 캐릭터가 사라진 게임에서는 찾지 않는다.
    const uint32 session = finder_->LastSession();
    if (session <= remembered_->session) {
        return;
    }

    if (session != searchedSession_) {
        searchedSession_ = session;
        searchInterval_ = FirstSearchInterval;
        searchWait_ = 0;
    }

    if (searchWait_ > 0) {
        --searchWait_;
        return;
    }

    Array<AnimationGraphLiveTarget> targets(allocator_);
    const Result<void> listed = finder_->List(targets);
    if (!listed && listed.Error() == ErrorCode::Busy) {
        // 다음 프레임에 다시 본다.
        return;
    }

    // 그 밖의 오류면 목록이 비어 있다. 못 찾은 것처럼 간격을 두고 다시 찾는다.
    AnimationGraphLiveTarget* found = nullptr;
    for (AnimationGraphLiveTarget& target : targets) {
        if (target.session <= remembered_->session || !target.IsNamedLike(*remembered_)) {
            continue;
        }

        if (found != nullptr) {
            // 어느 것인지 알 수 없다.
            remembered_.Reset();
            return;
        }

        found = &target;
    }

    if (found != nullptr) {
        remembered_.Reset();
        SetTarget(Move(*found));
        return;
    }

    searchWait_ = searchInterval_;
    searchInterval_ =
        searchInterval_ < NumericLimits<uint32>::Max() / 2 ? searchInterval_ * 2 : searchInterval_;
}

AnimationGraphTracedPlace AnimationGraphLiveControl::Place() const noexcept {
    if (!finder_) {
        return {};
    }

    return NeedsUpdate() ? finder_->PlaceOf(target_) : finder_->OwnPlace();
}

void AnimationGraphLiveControl::RedrawTarget() noexcept {
    if (args_.live == nullptr) {
        return;
    }

    if (NeedsUpdate()) {
        finder_->RequestRedraw(target_);
    } else {
        args_.redraw.Execute();
    }
}

Result<void> AnimationGraphLiveControl::VisitTarget(const Visitor& visitor) noexcept {
    using Reach = AnimationGraphTargetFinder::Reach;
    if (args_.live == nullptr || target_.kind == AnimationGraphLiveTargetKind::None) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (target_.kind == AnimationGraphLiveTargetKind::Preview) {
        return args_.visit.Execute(visitor);
    }

    const Reach reach = finder_->Visit(target_, visitor);
    return reach == Reach::Reached
               ? Result<void>::Success()
               : Result<void>::Failure(reach == Reach::Busy ? ErrorCode::Busy
                                                            : ErrorCode::NotReady);
}

Result<void> AnimationGraphLiveControl::VisitShown(const Visitor& visitor) noexcept {
    if (args_.live == nullptr || !args_.live->IsShowing()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Result<void> read = Result<void>::Failure(ErrorCode::NotReady);
    const AnimationGraphTracedPlace place = Place();
    const Result<void> visited = VisitTarget(
        Visitor::CreateLambda([this, &visitor, &read, &place](SkeletalMeshComponent& mesh,
                                                              SkeletalMeshGraphRole role) noexcept {
            read = mesh.CollectAnimationTrace(role, trace_);
            if (!read) {
                return;
            }

            // 화면의 자료를 모은 뒤에 다른 판이 들어왔으면 번호의 뜻이 다르다.
            graph_ = place.Find(trace_);
            const bool isShown =
                graph_ != NoAnimationGraphLiveIndex && !trace_.updateFailed &&
                trace_.graphs[graph_].binding->Data().programHash == args_.live->Shown().program;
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

bool AnimationGraphLiveControl::IsTargetOlder() const noexcept {
    if (args_.live == nullptr || !NeedsUpdate()) {
        return false;
    }

    const AnimationGraphLive& live = *args_.live;
    return live.Shown().isValid && live.Maps().LastVersion() != 0 &&
           live.Maps().Find(live.Shown().program) == nullptr;
}

bool AnimationGraphLiveControl::Finish(const Result<void>& changed, StringView action) noexcept {
    if (changed) {
        args_.live->ExpectChange();
        RedrawTarget();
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
    if (!pose || playback == nullptr) {
        return false;
    }

    const uint32 index = *pose;
    const double position = static_cast<double>(ratio) * playback->length;
    Result<void> moved = Result<void>::Failure(ErrorCode::NotReady);
    // 다른 판이 도는지는 함수가 본다.
    const Result<void> visited = VisitTarget(
        Visitor::CreateLambda([&live, &moved, index, position](SkeletalMeshComponent& mesh,
                                                               SkeletalMeshGraphRole) noexcept {
            moved = mesh.DebugSetPlaybackPosition(live.Shown().path, live.Shown().program, index,
                                                  position);
        }));
    return Finish(visited ? moved : visited, "move the playback position");
}

uint64 AnimationGraphLiveControl::TakesBeforeChange() const noexcept {
    const uint64 taken = args_.live != nullptr ? args_.live->TakeCount() : 0;
    return target_.kind == AnimationGraphLiveTargetKind::Window ? taken + 1 : taken;
}

bool AnimationGraphLiveControl::CanSetState(Guid node) const noexcept {
    if (args_.live == nullptr) {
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
            const Name state = trace_.graphs[graph_].binding->Data().program->FindStateName(
                found.machine, found.state);
            for (const AnimationTracedMachine& machine : trace_.machines) {
                if (machine.machine == found.machine &&
                    trace_.nodes[machine.node].graph == graph_) {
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
                mesh.TracedAnimationValue(role, graph_, value.value);
            if (!slot) {
                shown = Text(NotEvaluatedText);
                return;
            }

            const Text text = MakeAnimationGraphLiveValueText(
                value.type, *slot, trace_.graphs[graph_].binding->Data().program->Names(),
                allocator_);
            shown = text.IsEmpty() ? Text() : Text::Format(ValueText, {{"Value", text}});
        }));
    return shown;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
