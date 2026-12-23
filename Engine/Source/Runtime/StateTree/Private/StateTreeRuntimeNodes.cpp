#include <Core/Math/MathUtility.h>
#include <Object/ObjectRegistry.h>
#include <StateTree/Runtime/StateTreeRuntimeCondition.h>
#include <StateTree/Runtime/StateTreeRuntimeConsideration.h>
#include <StateTree/Runtime/StateTreeRuntimeEvaluator.h>
#include <StateTree/Runtime/StateTreeRuntimePropertyFunction.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>
#include <StateTree/StateTreeBuildContext.h>
#include <StateTree/StateTreeNode.h>
#include <StateTree/StateTreePropertyBinding.h>

// 실행 노드 기반의 UE 기본 구현이다(Docs/Design/StateTree 3.6절): task EnterState·Tick은 Running,
// condition TestCondition은 거짓, consideration Score는 0, 나머지는 아무것도 하지 않는다. 실행 문맥
// 인자는 Docs/Design/StateTree 4.2절이다.
namespace rocks {

StateTreeRuntimeNode::~StateTreeRuntimeNode() noexcept = default;

StateTreeRuntimeTask::~StateTreeRuntimeTask() noexcept = default;

StateTreeRunStatus
StateTreeRuntimeTask::EnterState(StateTreeExecutionContext& context,
                                 const StateTreeTransitionResult& transition) const noexcept {
    static_cast<void>(context);
    static_cast<void>(transition);
    return StateTreeRunStatus::Running;
}

void StateTreeRuntimeTask::ExitState(StateTreeExecutionContext& context,
                                     const StateTreeTransitionResult& transition) const noexcept {
    static_cast<void>(context);
    static_cast<void>(transition);
}

void StateTreeRuntimeTask::StateCompleted(
    StateTreeExecutionContext& context, StateTreeRunStatus completionStatus,
    const StateTreeActiveStates& completedActiveStates) const noexcept {
    static_cast<void>(context);
    static_cast<void>(completionStatus);
    static_cast<void>(completedActiveStates);
}

StateTreeRunStatus StateTreeRuntimeTask::Tick(StateTreeExecutionContext& context,
                                              float deltaTime) const noexcept {
    static_cast<void>(context);
    static_cast<void>(deltaTime);
    return StateTreeRunStatus::Running;
}

void StateTreeRuntimeTask::TriggerTransitions(StateTreeExecutionContext& context) const noexcept {
    static_cast<void>(context);
}

StateTreeRuntimePropertyFunction::~StateTreeRuntimePropertyFunction() noexcept = default;

void StateTreeRuntimePropertyFunction::Execute(StateTreeExecutionContext& context) const noexcept {
    static_cast<void>(context);
}

StateTreeRuntimeCondition::~StateTreeRuntimeCondition() noexcept = default;

bool StateTreeRuntimeCondition::TestCondition(StateTreeExecutionContext& context) const noexcept {
    static_cast<void>(context);
    return false;
}

void StateTreeRuntimeCondition::EnterState(
    StateTreeExecutionContext& context,
    const StateTreeTransitionResult& transition) const noexcept {
    static_cast<void>(context);
    static_cast<void>(transition);
}

void StateTreeRuntimeCondition::ExitState(
    StateTreeExecutionContext& context,
    const StateTreeTransitionResult& transition) const noexcept {
    static_cast<void>(context);
    static_cast<void>(transition);
}

void StateTreeRuntimeCondition::StateCompleted(
    StateTreeExecutionContext& context, StateTreeRunStatus completionStatus,
    const StateTreeActiveStates& completedActiveStates) const noexcept {
    static_cast<void>(context);
    static_cast<void>(completionStatus);
    static_cast<void>(completedActiveStates);
}

StateTreeRuntimeConsideration::~StateTreeRuntimeConsideration() noexcept = default;

float StateTreeRuntimeConsideration::NormalizedScore(
    StateTreeExecutionContext& context) const noexcept {
    const float score = Score(context);
    if (math::IsNaN(score)) {
        return score;
    }

    if (score < 0.0f) {
        return 0.0f;
    }

    return score > 1.0f ? 1.0f : score;
}

float StateTreeRuntimeConsideration::Score(StateTreeExecutionContext& context) const noexcept {
    static_cast<void>(context);
    return 0.0f;
}

StateTreeRuntimeEvaluator::~StateTreeRuntimeEvaluator() noexcept = default;

void StateTreeRuntimeEvaluator::TreeStart(StateTreeExecutionContext& context) const noexcept {
    static_cast<void>(context);
}

void StateTreeRuntimeEvaluator::TreeStop(StateTreeExecutionContext& context) const noexcept {
    static_cast<void>(context);
}

void StateTreeRuntimeEvaluator::Tick(StateTreeExecutionContext& context,
                                     float deltaTime) const noexcept {
    static_cast<void>(context);
    static_cast<void>(deltaTime);
}

Result<void>
StateTreeBuildContext::RequireObjectService(const StateTreeObjectService& service) noexcept {
    needsObjectAccess_ = true;
    for (const StateTreeObjectService& known : *objectServices_) {
        if (known.key == service.key) {
            return Result<void>::Success();
        }
    }

    return objectServices_->TryPushBack(service);
}

Result<bool> StateTreeBuildContext::HasBinding(StringView member) const noexcept {
    const auto count = CountBindings(member);
    return count ? Result<bool>::Success(count.Value() != 0) : Result<bool>::Failure(count.Error());
}

Result<bool> StateTreeBuildContext::HasBinding(StringView member,
                                               const Guid& property) const noexcept {
    const auto count = CountTargets(member, [&](const StateTreeBindingPath& target) noexcept {
        return target.segments.Size() == 1 || target.segments[1].field == property;
    });
    return count ? Result<bool>::Success(count.Value() != 0) : Result<bool>::Failure(count.Error());
}

Result<bool> StateTreeBuildContext::HasBinding(StringView member, usize element,
                                               const Guid& field) const noexcept {
    const auto count = CountTargets(member, [&](const StateTreeBindingPath& target) noexcept {
        return target.segments.Size() == 2 &&
               target.segments[0].arrayIndex == static_cast<int32>(element) &&
               target.segments[1].field == field &&
               target.segments[1].arrayIndex == StateTreeBindingNoIndex;
    });
    return count ? Result<bool>::Success(count.Value() != 0) : Result<bool>::Failure(count.Error());
}

Result<uint32> StateTreeBuildContext::CountBindings(StringView member) const noexcept {
    return CountTargets(member, [](const StateTreeBindingPath&) noexcept { return true; });
}

template <class Matches>
Result<uint32> StateTreeBuildContext::CountTargets(StringView member,
                                                   Matches&& matches) const noexcept {
    if (node_ == nullptr) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

    const auto type = Types().AcquireValueType(node_->InstanceDefaults().type, TypeKind::Struct);
    if (!type) {
        return Result<uint32>::Failure(type.Error());
    }

    const FieldSchema* found = nullptr;
    for (const FieldSchema& field : type.Value().Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == member) {
            found = &field;
            break;
        }
    }

    if (found == nullptr) {
        return Result<uint32>::Failure(ErrorCode::NotFound);
    }

    uint32 count = 0;
    for (const StateTreePropertyBinding& binding : bindings_) {
        const StateTreeBindingPath& target = binding.target;
        if (target.structId == node_->id && !target.segments.IsEmpty() &&
            target.segments[0].field == found->id && matches(target)) {
            ++count;
        }
    }

    return Result<uint32>::Success(count);
}

TypeRegistry& StateTreeBuildContext::Types() const noexcept {
    return assets_.Types();
}

} // namespace rocks
