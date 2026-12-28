#include <BehaviorTreeDebug/BehaviorTreeDebugger.h>

#include <BehaviorTreeDebug/BehaviorTreeRecorder.h>
#include <BehaviorTreeDebug/BehaviorTreeTimeline.h>

namespace rocks {

namespace {

// 가장 안쪽 활성 트리다. 활성 노드가 없는 단계면 뿌리다.
usize InnermostTree(const BehaviorTreeStep& step) noexcept {
    for (usize index = step.trees.Size(); index > 0; --index) {
        if (step.trees[index - 1].IsActive()) {
            return index - 1;
        }
    }

    return 0;
}

// step이 current의 tree번 트리에서 부른 하위 트리 안인지다.
bool IsInsideSubtree(const BehaviorTreeStep& step, const BehaviorTreeStep& current,
                     usize tree) noexcept {
    return step.StackSize() > tree + 1 &&
           step.trees[tree].info->asset == current.trees[tree].info->asset;
}

} // namespace

BehaviorTreeDebugger::BehaviorTreeDebugger(const BehaviorTreeRecorder& recorder) noexcept
    : recorder_(&recorder) {
}

// --- 고르기 ---

void BehaviorTreeDebugger::SelectComponent(ObjectHandle component) noexcept {
    component_ = component;
    FollowLatest();
}

void BehaviorTreeDebugger::FollowLatest() noexcept {
    isFollowing_ = true;
}

bool BehaviorTreeDebugger::GoTo(const Optional<usize>& index) noexcept {
    if (!index.HasValue()) {
        return false;
    }

    const BehaviorTreeStep& step = *Timeline()->Steps()[*index];
    step_ = step.number;
    tree_ = InnermostTree(step);
    isFollowing_ = false;
    return true;
}

bool BehaviorTreeDebugger::SelectStep(uint64 number) noexcept {
    const BehaviorTreeTimeline* const timeline = Timeline();
    return timeline != nullptr && GoTo(timeline->Find(number));
}

bool BehaviorTreeDebugger::SelectTime(double seconds) noexcept {
    const BehaviorTreeTimeline* const timeline = Timeline();
    return timeline != nullptr && GoTo(timeline->FindAt(seconds));
}

bool BehaviorTreeDebugger::SelectTree(usize index) noexcept {
    const BehaviorTreeStep* const step = Step();
    if (step == nullptr || index >= step->trees.Size()) {
        return false;
    }

    step_ = step->number;
    tree_ = index;
    isFollowing_ = false;
    return true;
}

// --- 보이는 것 ---

const BehaviorTreeTimeline* BehaviorTreeDebugger::Timeline() const noexcept {
    return component_.IsNull() ? nullptr : recorder_->Find(component_);
}

Optional<usize> BehaviorTreeDebugger::StepIndex() const noexcept {
    const BehaviorTreeTimeline* const timeline = Timeline();
    if (timeline == nullptr || timeline->Steps().IsEmpty()) {
        return {};
    }

    return isFollowing_ ? Optional<usize>(timeline->Steps().Size() - 1) : timeline->Find(step_);
}

const BehaviorTreeStep* BehaviorTreeDebugger::Step() const noexcept {
    const Optional<usize> index = StepIndex();
    return index.HasValue() ? Timeline()->Steps()[*index].Get() : nullptr;
}

bool BehaviorTreeDebugger::IsLatest() const noexcept {
    const Optional<usize> index = StepIndex();
    return index.HasValue() && *index + 1 == Timeline()->Steps().Size();
}

usize BehaviorTreeDebugger::TreeIndex() const noexcept {
    const BehaviorTreeStep* const step = Step();
    if (step == nullptr) {
        return 0;
    }

    return isFollowing_ ? InnermostTree(*step) : tree_;
}

const BehaviorTreeStepTree* BehaviorTreeDebugger::Tree() const noexcept {
    const BehaviorTreeStep* const step = Step();
    const usize index = TreeIndex();
    return step != nullptr && index < step->trees.Size() ? &step->trees[index] : nullptr;
}

BehaviorTreeNodeState BehaviorTreeDebugger::NodeState(BtExecutionIndex node) const noexcept {
    return NodeState(node, node);
}

BehaviorTreeNodeState BehaviorTreeDebugger::NodeState(BtExecutionIndex first,
                                                      BtExecutionIndex last) const noexcept {
    BehaviorTreeNodeState state;
    const BehaviorTreeStepTree* const tree = Tree();
    if (tree == nullptr) {
        return state;
    }

    for (const BtExecutionIndex node : tree->activePath) {
        state.isOnActivePath = state.isOnActivePath || (node >= first && node <= last);
    }

    for (const BtExecutionIndex node : tree->activeNodes) {
        state.isActiveAuxiliary = state.isActiveAuxiliary || (node >= first && node <= last);
    }

    usize searched = 0;
    for (const BehaviorTreeStepFlow& flow : tree->flow) {
        const bool isMatch = flow.node >= first && flow.node <= last;
        if (flow.IsRequest()) {
            // 요청이 여럿이면 마지막 것이 남는다.
            if (isMatch) {
                state.isTrigger = flow.kind == BehaviorTreeStepFlowKind::Trigger;
                state.isDiscardedTrigger = !state.isTrigger;
            }

            continue;
        }

        if (isMatch) {
            state.wasSearched = true;
            state.hasPassed = flow.kind == BehaviorTreeStepFlowKind::Passed;
            state.searchIndex = searched;
        }

        ++searched;
    }

    return state;
}

StringView BehaviorTreeDebugger::NodeValue(BtExecutionIndex node) const noexcept {
    if (const BehaviorTreeStepTree* const tree = Tree(); tree != nullptr) {
        for (const BehaviorTreeNodeValue& value : tree->values) {
            if (value.node == node) {
                return value.text.View();
            }
        }
    }

    return {};
}

// --- 옮기기 ---

Optional<usize> BehaviorTreeDebugger::FindOver(bool isForward) const noexcept {
    const Optional<usize> shown = StepIndex();
    if (!shown.HasValue()) {
        return {};
    }

    const auto steps = Timeline()->Steps();
    const BehaviorTreeStep& current = *steps[*shown];
    const usize tree = TreeIndex();
    Optional<usize> found;
    usize index = *shown;
    while (isForward ? index + 1 < steps.Size() : index > 0) {
        index = isForward ? index + 1 : index - 1;
        found = index;
        if (!IsInsideSubtree(*steps[index], current, tree)) {
            break;
        }
    }

    return found;
}

Optional<usize> BehaviorTreeDebugger::FindOut() const noexcept {
    const Optional<usize> shown = StepIndex();
    const BehaviorTreeStepTree* const left = Tree();
    if (!shown.HasValue() || left == nullptr || !left->IsActive()) {
        return {};
    }

    const auto steps = Timeline()->Steps();
    const usize tree = TreeIndex();
    for (usize index = *shown + 1; index < steps.Size(); ++index) {
        const BehaviorTreeStep& step = *steps[index];
        if (step.StackSize() <= tree || step.trees[tree].info->asset != left->info->asset) {
            return index;
        }
    }

    return {};
}

bool BehaviorTreeDebugger::CanStepBackInto() const noexcept {
    const Optional<usize> shown = StepIndex();
    return shown.HasValue() && *shown > 0;
}

bool BehaviorTreeDebugger::CanStepForwardInto() const noexcept {
    return StepIndex().HasValue() && !IsLatest();
}

bool BehaviorTreeDebugger::CanStepBackOver() const noexcept {
    return FindOver(false).HasValue();
}

bool BehaviorTreeDebugger::CanStepForwardOver() const noexcept {
    return FindOver(true).HasValue();
}

bool BehaviorTreeDebugger::CanStepOut() const noexcept {
    return FindOut().HasValue();
}

bool BehaviorTreeDebugger::StepBackInto() noexcept {
    return CanStepBackInto() && GoTo(*StepIndex() - 1);
}

bool BehaviorTreeDebugger::StepForwardInto() noexcept {
    return CanStepForwardInto() && GoTo(*StepIndex() + 1);
}

bool BehaviorTreeDebugger::StepBackOver() noexcept {
    return GoTo(FindOver(false));
}

bool BehaviorTreeDebugger::StepForwardOver() noexcept {
    return GoTo(FindOver(true));
}

bool BehaviorTreeDebugger::StepOut() noexcept {
    return GoTo(FindOut());
}

} // namespace rocks
