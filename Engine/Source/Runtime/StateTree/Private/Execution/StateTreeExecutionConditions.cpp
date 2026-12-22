#include "StateTreeExecutionCore.h"
#include "../StateTreeLog.h"

#include <Object/RuntimeTypeOps.h>
#include <Platform/Fatal.h>
#include <StateTree/Runtime/StateTreeRuntimeCondition.h>

// condition 평가와 상태 변화 event다(UE TestAllConditionsInternal·RunAllConditionsInternal —
// Docs/Design/StateTree 4.12절). 평가 범위 instance는 목록 하나를 평가하는 동안만 산다(SRD27).
namespace rocks {

namespace {

// 식 값 단계 수다. 들여쓰기 상한 + 열린 괄호 하나(UE는 편집기가 들여쓰기를 3까지 막아 +1 칸 —
// Rocks 컴파일은 4까지 받는다).
constexpr uint32 StateTreeExpressionLevels = StateTreeMaxExpressionIndent + 2;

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

bool StateTreeExecutionCore::TestConditions(StateTreeStateHandle owner, uint32 begin,
                                            uint32 count) noexcept {
    if (count == 0) {
        return true;
    }

    const EvaluationScopeLease lease(data_);
    uint32 made = 0;
    if (!MakeScopeInstances(begin, count, made)) {
        DestroyScopeInstances(begin, made);
        RequestStop(StateTreeRunStatus::Failed);
        return false;
    }

    StateTreeExpressionOperand operands[StateTreeExpressionLevels];
    bool values[StateTreeExpressionLevels];
    for (uint32 level = 0; level < StateTreeExpressionLevels; ++level) {
        operands[level] = StateTreeExpressionOperand::Copy;
        values[level] = false;
    }

    // 단락 평가가 없다 — 모든 condition을 평가한다(UE 그대로). 단 binding 소스를 읽지 못하면 목록이
    // 거짓이고 남은 condition은 평가하지 않는다(7.9절 — UE break).
    uint32 level = 0;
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
                             templ_.AssetName());
                forcedFalse = true;
                break;
            }

            value = CallNode(owner, condition,
                             [&]() noexcept { return condition.TestCondition(context_); });
        } else {
            value = condition.EvaluationMode() == StateTreeConditionEvaluationMode::ForcedTrue;
        }

        const int32 delta = condition.DeltaIndent();
        const uint32 open = static_cast<uint32>(delta > 0 ? delta : 0) + 1;
        const uint32 close = static_cast<uint32>(delta < 0 ? -delta : 0) + 1;
        operands[level] = offset == 0 ? StateTreeExpressionOperand::Copy : condition.Operand();
        level += open;
        if (level >= StateTreeExpressionLevels) {
            platform::Fatal("StateTree condition expression is deeper than its indent limit");
        }

        values[level] = value;
        for (uint32 paren = 0; paren < close; ++paren) {
            if (level == 0) {
                platform::Fatal("StateTree condition expression closes more than it opened");
            }

            --level;
            switch (operands[level]) {
            case StateTreeExpressionOperand::And:
                values[level] = values[level] && values[level + 1];
                break;
            case StateTreeExpressionOperand::Or:
                values[level] = values[level] || values[level + 1];
                break;
            default:
                // Copy(Multiply는 컴파일이 막는다 — 3.7절 6).
                values[level] = values[level + 1];
                break;
            }

            operands[level] = StateTreeExpressionOperand::Copy;
        }
    }

    DestroyScopeInstances(begin, count);
    return !forcedFalse && values[0];
}

bool StateTreeExecutionCore::MakeScopeInstances(uint32 begin, uint32 count, uint32& made) noexcept {
    const Span<const StateTreeInstanceValue> templates = templ_.InstanceTemplates();
    for (made = 0; made < count; ++made) {
        const StateTreeRuntimeCondition& condition = ConditionAt(begin + made);
        if (condition.InstanceDataHandle().source !=
            StateTreeDataSourceType::EvaluationScopeInstanceData) {
            continue;
        }

        const StateTreeInstanceValue& source = templates[condition.InstanceTemplateIndex().value];
        const RuntimeStructOps& ops = source.Type().StructOps();
        void* memory =
            static_cast<uint8*>(data_.evaluationScope_) + condition.EvaluationScopeOffset();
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
                       "State Tree ({Asset}) condition ({Node}) instance can't be made: {Code}",
                       templ_.AssetName(), condition.NodeName(), ErrorCodeName(built.Error()));
            return false;
        }
    }

    return true;
}

void StateTreeExecutionCore::DestroyScopeInstances(uint32 begin, uint32 made) noexcept {
    const Span<const StateTreeInstanceValue> templates = templ_.InstanceTemplates();
    for (uint32 offset = made; offset != 0; --offset) {
        const StateTreeRuntimeCondition& condition = ConditionAt(begin + offset - 1);
        if (condition.InstanceDataHandle().source !=
            StateTreeDataSourceType::EvaluationScopeInstanceData) {
            continue;
        }

        const RuntimeStructOps& ops =
            templates[condition.InstanceTemplateIndex().value].Type().StructOps();
        ops.destroy(static_cast<uint8*>(data_.evaluationScope_) +
                    condition.EvaluationScopeOffset());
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
    if (!MakeScopeInstances(begin, count, made)) {
        DestroyScopeInstances(begin, made);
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
                condition.StateCompleted(context_, completionStatus, state_.frame.activeStates);
            });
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
    }

    DestroyScopeInstances(begin, count);
    return true;
}

} // namespace rocks
