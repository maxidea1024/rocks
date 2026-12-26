#include "StateTreeExecutionCore.h"
#include "StateTreeExpressionStack.h"
#include "../StateTreeLog.h"

#include <Core/Math/MathUtility.h>
#include <Platform/Fatal.h>
#include <StateTree/Runtime/StateTreeRuntimeConsideration.h>

// 상태의 utility 점수와, 무작위·utility로 자식 고르기다(UE EvaluateUtilityWithValidation·
// SelectStateInternal_TrySelectChildrenAtRandom·WithHighestUtility·AtRandomWeightedByUtility —
// Docs/Design/StateTree 10.3·10.4절).
namespace rocks {

namespace {

float StateTreeCombineScores(StateTreeExpressionOperand operand, float left, float right) noexcept {
    switch (operand) {
    case StateTreeExpressionOperand::Or:
        return left > right ? left : right;
    case StateTreeExpressionOperand::Multiply:
        return left * right;
    default:
        return left < right ? left : right;
    }
}

} // namespace

StateTreeExecutionCore::CandidateScope::CandidateScope(
    Array<StateTreeSelectionCandidate>& candidates) noexcept
    : candidates_(candidates), begin_(candidates.Size()) {
}

StateTreeExecutionCore::CandidateScope::~CandidateScope() noexcept {
    // 줄이기는 실패하지 않는다. 용량은 다음 선택이 다시 쓴다.
    static_cast<void>(candidates_.TryResize(begin_));
}

uint32 StateTreeExecutionCore::CandidateScope::Count() const noexcept {
    return static_cast<uint32>(candidates_.Size() - begin_);
}

float StateTreeExecutionCore::CandidateScope::ScoreAt(uint32 index) const noexcept {
    return candidates_[begin_ + index].score;
}

StateTreeStateHandle StateTreeExecutionCore::CandidateScope::Take(uint32 index) noexcept {
    const StateTreeStateHandle state = candidates_[begin_ + index].state;
    if (!candidates_.TryRemoveAt(begin_ + index)) {
        platform::Fatal("StateTree selection candidate can't be removed");
    }

    return state;
}

bool StateTreeExecutionCore::EvaluateUtility(StateTreeStateHandle handle, float& score) noexcept {
    score = 0.0f;
    const StateTreeCompactState& state = StateOf(handle);
    const uint32 begin = state.considerationsBegin;
    const uint32 count = state.considerationsNum;
    // consideration이 없으면 weight를 보지 않고 0이다(UE).
    if (count == 0) {
        return true;
    }

    const StateTreeDebugPhaseScope phase(*this, StateTreeDebugPhase::EvaluateUtility, handle);
    const EvaluationScopeLease lease(data_);
    uint32 made = 0;
    if (!MakeScopeInstances(data_.evaluationScope_.Data(), begin, count, made)) {
        DestroyScopeInstances(data_.evaluationScope_.Data(), begin, made);
        RequestStop(StateTreeRunStatus::Failed);
        return false;
    }

    StateTreeExpressionStack<float> expression;
    bool forcedZero = false;
    for (uint32 offset = 0; offset < count; ++offset) {
        const StateTreeRuntimeConsideration& consideration = ConsiderationAt(begin + offset);
        if (!CopyInputs(consideration)) {
            Log::Warning(LogStateTree,
                         "State Tree ({Asset}) state ({State}): utility score is 0 because source "
                         "data cannot be accessed",
                         templ_->AssetName(), StateNameOf(handle));
            forcedZero = true;
            break;
        }

        const float value = CallNode(handle, consideration, [&]() noexcept {
            return consideration.NormalizedScore(context_);
        });
        // NaN 하나가 다른 자식의 선택까지 망가뜨리지 않게 한다(SRD74).
        if (math::IsNaN(value)) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) consideration ({Node}) returned a score that is not "
                       "a number",
                       templ_->AssetName(), consideration.NodeName());
            forcedZero = true;
            break;
        }

        expression.Push(consideration.Operand(), consideration.DeltaIndent(), value,
                        StateTreeCombineScores);
    }

    DestroyScopeInstances(data_.evaluationScope_.Data(), begin, count);
    if (!forcedZero) {
        score = state.weight * expression.Result();
    }

    ReportUtility(handle, score);

    return true;
}

bool StateTreeExecutionCore::AddCandidate(StateTreeStateHandle child, float score) noexcept {
    auto added = data_.selectionCandidates_.TryPushBack(StateTreeSelectionCandidate{child, score});
    if (!added) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) state ({State}) can't be added to the selection: {Code}",
                   templ_->AssetName(), StateNameOf(child), ErrorCodeName(added.Error()));
        RequestStop(StateTreeRunStatus::Failed);
        return false;
    }

    return true;
}

bool StateTreeExecutionCore::AddScoredCandidates(StateTreeStateHandle parent,
                                                 bool positiveOnly) noexcept {
    const StateTreeCompactState& state = StateOf(parent);
    for (uint32 child = state.childrenBegin; child < state.childrenEnd;
         child = StateOf(StateTreeStateHandle{static_cast<uint16>(child)}).childrenEnd) {
        const StateTreeStateHandle handle{static_cast<uint16>(child)};
        float score = 0.0f;
        if (!EvaluateUtility(handle, score)) {
            return false;
        }

        if ((!positiveOnly || score > 0.0f) && !AddCandidate(handle, score)) {
            return false;
        }
    }

    return true;
}

bool StateTreeExecutionCore::SelectChildrenAtRandom(const SelectArgs& args, const WalkArgs& next,
                                                    StateTreeStateHandle parent,
                                                    StateTreeSelectionResult& out) noexcept {
    const StateTreeCompactState& state = StateOf(parent);
    if (state.childrenBegin == state.childrenEnd) {
        return true;
    }

    CandidateScope candidates(data_.selectionCandidates_);
    for (uint32 child = state.childrenBegin; child < state.childrenEnd;
         child = StateOf(StateTreeStateHandle{static_cast<uint16>(child)}).childrenEnd) {
        if (!AddCandidate(StateTreeStateHandle{static_cast<uint16>(child)}, 0.0f)) {
            return false;
        }
    }

    while (candidates.Count() != 0) {
        const uint32 chosen = state_.random.NextUInt32Below(candidates.Count());
        if (SelectChild(args, next, candidates.Take(chosen), out)) {
            return true;
        }
    }

    return false;
}

bool StateTreeExecutionCore::SelectChildrenWithHighestUtility(
    const SelectArgs& args, const WalkArgs& next, StateTreeStateHandle parent,
    StateTreeSelectionResult& out) noexcept {
    const StateTreeCompactState& state = StateOf(parent);
    if (state.childrenBegin == state.childrenEnd) {
        return true;
    }

    CandidateScope candidates(data_.selectionCandidates_);
    if (!AddScoredCandidates(parent, false)) {
        return false;
    }

    while (candidates.Count() != 0) {
        // 같은 점수는 앞의 자식이다(SRD75 — Take가 순서를 지킨다).
        uint32 highest = 0;
        for (uint32 index = 1; index < candidates.Count(); ++index) {
            if (candidates.ScoreAt(index) > candidates.ScoreAt(highest)) {
                highest = index;
            }
        }

        if (SelectChild(args, next, candidates.Take(highest), out)) {
            return true;
        }
    }

    return false;
}

bool StateTreeExecutionCore::SelectChildrenWeightedByUtility(
    const SelectArgs& args, const WalkArgs& next, StateTreeStateHandle parent,
    StateTreeSelectionResult& out) noexcept {
    const StateTreeCompactState& state = StateOf(parent);
    if (state.childrenBegin == state.childrenEnd) {
        return true;
    }

    CandidateScope candidates(data_.selectionCandidates_);
    if (!AddScoredCandidates(parent, true)) {
        return false;
    }

    while (candidates.Count() != 0) {
        // 합은 남은 후보에서 다시 더한다(빼면 오차가 쌓인다).
        double total = 0.0;
        for (uint32 index = 0; index < candidates.Count(); ++index) {
            total += static_cast<double>(candidates.ScoreAt(index));
        }

        const double drawn = state_.random.NextDouble01() * total;
        // 반올림으로 어느 구간에도 들지 않으면 마지막 후보다(UE).
        uint32 chosen = candidates.Count() - 1;
        double reached = 0.0;
        for (uint32 index = 0; index < candidates.Count(); ++index) {
            reached += static_cast<double>(candidates.ScoreAt(index));
            if (drawn < reached) {
                chosen = index;
                break;
            }
        }

        if (SelectChild(args, next, candidates.Take(chosen), out)) {
            return true;
        }
    }

    return false;
}

} // namespace rocks
