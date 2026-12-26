#include "StateTreeExecutionCore.h"
#include "StateTreeExpressionStack.h"
#include "../StateTreeLog.h"

#include <Object/RuntimeTypeOps.h>
#include <Platform/Fatal.h>
#include <StateTree/Runtime/StateTreeRuntimeCondition.h>

// condition 평가와 상태 변화 event다(UE TestAllConditionsInternal·RunAllConditionsInternal —
// Docs/Design/StateTree 4.12절). 평가 범위 instance는 목록 하나를 평가하는 동안만 산다(SRD27).
namespace rocks {

namespace {

// Multiply는 컴파일이 막는다(3.7절 6).
bool StateTreeCombineConditions(StateTreeExpressionOperand operand, bool left,
                                bool right) noexcept {
    return operand == StateTreeExpressionOperand::Or ? left || right : left && right;
}

} // namespace

StateTreeExecutionCore::EvaluationScopeLease::EvaluationScopeLease(
    StateTreeInstanceData& data) noexcept
    : data_(data) {
    if (data_.evaluationScopeInUse_) {
        platform::Fatal("StateTree evaluation scope buffer is already in use");
    }

    data_.evaluationScopeInUse_ = true;
}

StateTreeExecutionCore::EvaluationScopeLease::~EvaluationScopeLease() noexcept {
    data_.evaluationScopeInUse_ = false;
}

bool StateTreeExecutionCore::TestConditions(StateTreeStateHandle owner, uint32 begin, uint32 count,
                                            StateTreeDebugPhase phase) noexcept {
    if (count == 0) {
        return true;
    }

    const StateTreeDebugPhaseScope testing(*this, phase, owner);

    const EvaluationScopeLease lease(data_);
    uint32 made = 0;
    if (!MakeScopeInstances(data_.evaluationScope_.Data(), begin, count, made)) {
        DestroyScopeInstances(data_.evaluationScope_.Data(), begin, made);
        RequestStop(StateTreeRunStatus::Failed);
        return false;
    }

    // 단락 평가가 없다 — 모든 condition을 평가한다(UE 그대로). 단 binding 소스를 읽지 못하면 목록이
    // 거짓이고 남은 condition은 평가하지 않는다(7.9절 — UE break).
    StateTreeExpressionStack<bool> expression;
    bool forcedFalse = false;
    for (uint32 offset = 0; offset < count; ++offset) {
        const StateTreeRuntimeCondition& condition = ConditionAt(begin + offset);
        bool value = false;
        if (condition.EvaluationMode() == StateTreeConditionEvaluationMode::Evaluated) {
            if (!CopyInputs(condition)) {
                Log::Warning(LogStateTree,
                             "State Tree ({Asset}): Evaluation forced to false: source data cannot "
                             "be accessed (e.g. enter conditions trying to access inactive parent "
                             "state)",
                             templ_->AssetName());
                ReportNode(StateTreeDebugEventKind::Condition,
                           StateTreeDebugEventType::InternalForcedFailure, owner, begin + offset,
                           StateTreeRunStatus::Unset, false);
                forcedFalse = true;
                break;
            }

            value = CallNode(owner, condition,
                             [&]() noexcept { return condition.TestCondition(context_); });
            ReportNode(StateTreeDebugEventKind::Condition,
                       value ? StateTreeDebugEventType::Passed : StateTreeDebugEventType::Failed,
                       owner, begin + offset);
        } else {
            value = condition.EvaluationMode() == StateTreeConditionEvaluationMode::ForcedTrue;
            ReportNode(StateTreeDebugEventKind::Condition,
                       value ? StateTreeDebugEventType::ForcedSuccess
                             : StateTreeDebugEventType::ForcedFailure,
                       owner, begin + offset, StateTreeRunStatus::Unset, false);
        }

        expression.Push(condition.Operand(), condition.DeltaIndent(), value,
                        StateTreeCombineConditions);
    }

    DestroyScopeInstances(data_.evaluationScope_.Data(), begin, count);
    return !forcedFalse && expression.Result();
}

bool StateTreeExecutionCore::MakeScopeInstances(void* scope, uint32 begin, uint32 count,
                                                uint32& made) noexcept {
    const Span<const StateTreeInstanceValue> templates = templ_->InstanceTemplates();
    for (made = 0; made < count; ++made) {
        const StateTreeRuntimeNode& node = templ_->Node(begin + made);
        if (node.InstanceDataHandle().source !=
            StateTreeDataSourceType::EvaluationScopeInstanceData) {
            continue;
        }

        const StateTreeInstanceValue& source = templates[node.InstanceTemplateIndex().value];
        const RuntimeStructOps& ops = source.Type().StructOps();
        void* memory = static_cast<uint8*>(scope) + node.EvaluationScopeOffset();
        Result<void> built = detail::ConstructValue(ops, memory, data_.allocator_);
        if (built) {
            built = ops.copy != nullptr ? ops.copy(memory, source.Data(), data_.allocator_)
                                        : Result<void>::Failure(ErrorCode::Unsupported);
            if (!built) {
                ops.destroy(memory);
            }
        }

        if (!built) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) node ({Node}) instance can't be made: {Code}",
                       templ_->AssetName(), node.NodeName(), ErrorCodeName(built.Error()));
            return false;
        }
    }

    return true;
}

void StateTreeExecutionCore::DestroyScopeInstances(void* scope, uint32 begin,
                                                   uint32 made) noexcept {
    const Span<const StateTreeInstanceValue> templates = templ_->InstanceTemplates();
    for (uint32 offset = made; offset != 0; --offset) {
        const StateTreeRuntimeNode& node = templ_->Node(begin + offset - 1);
        if (node.InstanceDataHandle().source !=
            StateTreeDataSourceType::EvaluationScopeInstanceData) {
            continue;
        }

        const RuntimeStructOps& ops =
            templates[node.InstanceTemplateIndex().value].Type().StructOps();
        ops.destroy(static_cast<uint8*>(scope) + node.EvaluationScopeOffset());
    }
}

bool StateTreeExecutionCore::CallStateChangeConditions(
    StateTreeStateHandle handle, ConditionEvent event, const StateTreeTransitionResult& transition,
    StateTreeRunStatus completionStatus) noexcept {
    const StateTreeCompactState& state = StateOf(handle);
    const uint32 begin = state.enterConditionsBegin;
    const uint32 count = state.enterConditionsNum;
    const EvaluationScopeLease lease(data_);
    uint32 made = 0;
    if (!MakeScopeInstances(data_.evaluationScope_.Data(), begin, count, made)) {
        DestroyScopeInstances(data_.evaluationScope_.Data(), begin, made);
        RequestStop(StateTreeRunStatus::Failed);
        return false;
    }

    // 들어가기는 순서대로, 나가기·상태 완료는 역순이다(4.9절).
    const bool forward = event == ConditionEvent::EnterState;
    for (uint32 step = 0; step < count; ++step) {
        const uint32 offset = forward ? step : count - 1 - step;
        const StateTreeRuntimeCondition& condition = ConditionAt(begin + offset);
        if (!condition.ShouldCallStateChangeEvents()) {
            continue;
        }

        // 7.8절: 각 호출 앞에 복사한다. 결과는 보지 않는다(UE RunAllConditionsInternal).
        if (event == ConditionEvent::StateCompleted) {
            static_cast<void>(CopyInputs(condition));
            CallNode(handle, condition, [&]() noexcept {
                condition.StateCompleted(context_, completionStatus, state_.activeStates);
            });
            ReportNode(StateTreeDebugEventKind::ConditionChange, StateTreeDebugEventType::Completed,
                       handle, begin + offset, completionStatus);
            continue;
        }

        const bool call = transition.changeType == StateTreeStateChangeType::Changed ||
                          (transition.changeType == StateTreeStateChangeType::Sustained &&
                           condition.ShouldStateChangeOnReselect());
        if (!call) {
            continue;
        }

        static_cast<void>(CopyInputs(condition));
        if (event == ConditionEvent::EnterState) {
            CallNode(handle, condition,
                     [&]() noexcept { condition.EnterState(context_, transition); });
        } else {
            CallNode(handle, condition,
                     [&]() noexcept { condition.ExitState(context_, transition); });
        }

        ReportNode(StateTreeDebugEventKind::ConditionChange,
                   event == ConditionEvent::EnterState ? StateTreeDebugEventType::Entered
                                                       : StateTreeDebugEventType::Exited,
                   handle, begin + offset);
    }

    DestroyScopeInstances(data_.evaluationScope_.Data(), begin, count);
    return true;
}

} // namespace rocks
