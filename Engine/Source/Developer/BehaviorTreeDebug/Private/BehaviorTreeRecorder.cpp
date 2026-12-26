#include <BehaviorTreeDebug/BehaviorTreeRecorder.h>

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <World/ObjectName.h>

namespace rocks {

namespace {

// 앞 단계에서도 뿌리부터 이 자리까지 같은 트리가 쌓여 있었는지다.
bool IsSameStack(const BehaviorTreeStep& previous, const BehaviorTreeStep& step,
                 usize tree) noexcept {
    if (tree >= previous.StackSize()) {
        return false;
    }

    for (usize index = 0; index <= tree; ++index) {
        if (previous.trees[index].info->asset != step.trees[index].info->asset) {
            return false;
        }
    }

    return true;
}

} // namespace

BehaviorTreeRecorder::BehaviorTreeRecorder(Allocator& allocator,
                                           const BehaviorTreeRecorderOptions& options) noexcept
    : allocator_(&allocator), options_(options), timelines_(allocator), breakpoints_(allocator) {
}

BehaviorTreeRecorder::~BehaviorTreeRecorder() noexcept = default;

const BehaviorTreeTimeline* BehaviorTreeRecorder::Find(ObjectHandle component) const noexcept {
    for (const BehaviorTreeTimeline& timeline : timelines_) {
        if (timeline.Component() == component) {
            return &timeline;
        }
    }

    return nullptr;
}

BehaviorTreeTimeline* BehaviorTreeRecorder::FindMutable(ObjectHandle component) noexcept {
    return const_cast<BehaviorTreeTimeline*>(Find(component));
}

void BehaviorTreeRecorder::Clear() noexcept {
    timelines_.Clear();
    lostSteps_ = 0;
}

// --- 기록 ---

void BehaviorTreeRecorder::OnBehaviorTreeStep(
    const BehaviorTreeComponent& tree, const SharedPtr<const BehaviorTreeStep>& step) noexcept {
    SharedPtr<const BehaviorTreeStep> previous;
    const auto found = TimelineOf(tree);
    if (found) {
        BehaviorTreeTimeline& timeline = *found.Value();
        // 번호가 되돌아갔으면 같은 handle을 가진 다른 component다.
        if (!timeline.steps_.IsEmpty() && (timeline.steps_.Last()->run != step->run ||
                                           timeline.steps_.Last()->number >= step->number)) {
            timeline.steps_.Clear();
        }

        if (!timeline.steps_.IsEmpty()) {
            previous = timeline.steps_.Last();
        }

        // 자리를 먼저 비우므로 상한에 닿은 뒤에는 배열이 자라지 않는다.
        timeline.Trim(StepLimit() - 1);
        if (!timeline.steps_.TryPushBack(step)) {
            ++lostSteps_;
            // 빈 기록은 두지 않는다.
            if (timeline.steps_.IsEmpty()) {
                (void)timelines_.TryRemoveAt(static_cast<usize>(&timeline - timelines_.Data()));
            }
        }
    } else {
        ++lostSteps_;
    }

    CheckBreakpoints(tree.Handle(), previous.Get(), *step);
}

Result<BehaviorTreeTimeline*>
BehaviorTreeRecorder::TimelineOf(const BehaviorTreeComponent& tree) noexcept {
    using Found = Result<BehaviorTreeTimeline*>;
    if (BehaviorTreeTimeline* const known = FindMutable(tree.Handle()); known != nullptr) {
        return Found::Success(known);
    }

    BehaviorTreeTimeline timeline(tree.Handle(), *allocator_);
    timeline.owner_ = tree.GetOwner();
    StringBuilder<> name(*allocator_);
    AppendObjectName(tree.GetWorld(), timeline.owner_, name);
    auto named = name.Status();
    if (named) {
        named = timeline.ownerName_.TryAssign(name.View());
    }

    if (!named) {
        return Found::Failure(named.Error());
    }

    if (timelines_.Size() >= math::Max(options_.components, usize{1})) {
        DropOldest();
    }

    if (auto added = timelines_.TryPushBack(Move(timeline)); !added) {
        return Found::Failure(added.Error());
    }

    // component가 늘어 몫이 줄었다.
    for (BehaviorTreeTimeline& other : timelines_) {
        other.Trim(StepLimit());
    }

    return Found::Success(&timelines_.Last());
}

usize BehaviorTreeRecorder::StepLimit() const noexcept {
    const usize share = math::Max(options_.totalSteps / math::Max(timelines_.Size(), usize{1}),
                                  BehaviorTreeRecorderOptions::MinStepsPerComponent);
    return math::Max(math::Min(options_.stepsPerComponent, share), usize{1});
}

void BehaviorTreeRecorder::DropOldest() noexcept {
    usize oldest = 0;
    double oldestTime = NumericLimits<double>::Max();
    for (usize index = 0; index < timelines_.Size(); ++index) {
        const double time = timelines_[index].steps_.Last()->worldTime;
        if (time < oldestTime) {
            oldest = index;
            oldestTime = time;
        }
    }

    (void)timelines_.TryRemoveAt(oldest);
}

// --- 중단점 ---

Result<void>
BehaviorTreeRecorder::AddBreakpoint(const BehaviorTreeBreakpoint& breakpoint) noexcept {
    return breakpoints_.Contains(breakpoint) ? Result<void>::Success()
                                             : breakpoints_.TryPushBack(breakpoint);
}

bool BehaviorTreeRecorder::RemoveBreakpoint(const BehaviorTreeBreakpoint& breakpoint) noexcept {
    for (usize index = 0; index < breakpoints_.Size(); ++index) {
        if (breakpoints_[index] == breakpoint) {
            (void)breakpoints_.TryRemoveAt(index);
            return true;
        }
    }

    return false;
}

void BehaviorTreeRecorder::ClearBreakpoints() noexcept {
    breakpoints_.Clear();
}

void BehaviorTreeRecorder::CheckBreakpoints(ObjectHandle component,
                                            const BehaviorTreeStep* previous,
                                            const BehaviorTreeStep& step) noexcept {
    if (breakpoints_.IsEmpty() || hit_.HasValue() ||
        (!breakpointComponent_.IsNull() && breakpointComponent_ != component)) {
        return;
    }

    // 안쪽 트리의 활성 노드부터 본다.
    for (usize depth = step.StackSize(); depth > 0; --depth) {
        const usize tree = depth - 1;
        const BehaviorTreeStepTree& shown = step.trees[tree];
        const BehaviorTreeStepTree* const before =
            previous != nullptr && IsSameStack(*previous, step, tree) ? &previous->trees[tree]
                                                                      : nullptr;
        for (const BtExecutionIndex node : shown.activePath) {
            const BehaviorTreeBreakpoint breakpoint{shown.info->asset, node};
            if ((before != nullptr && before->activePath.Contains(node)) ||
                !breakpoints_.Contains(breakpoint)) {
                continue;
            }

            hit_ = BehaviorTreeBreakpointHit{breakpoint, component, step.number, tree};
            (void)onBreakpoint.ExecuteIfBound(*hit_);
            return;
        }
    }
}

} // namespace rocks
