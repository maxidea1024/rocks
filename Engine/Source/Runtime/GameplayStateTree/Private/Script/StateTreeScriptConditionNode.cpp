#include "StateTreeScriptTestCall.h"

#include <GameplayStateTree/Script/StateTreeScriptCondition.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptConditionNode.h>
#include <StateTree/Runtime/StateTreeRuntimeCondition.h>
#include <StateTree/StateTreeBuildContext.h>

// 스크립트 condition 노드다(UE StateTreeConditionBlueprintBase.cpp —
// Docs/Design/StateTree 13.5–13.7절).
namespace rocks {

namespace {

constexpr StringView ConditionFunctionNames[] = {"ReceiveTestCondition"};

class ScriptRuntimeCondition final : public StateTreeRuntimeCondition, public StateTreeScriptHost {
public:
    explicit ScriptRuntimeCondition(StateTreeScriptNodeSetup setup) noexcept : setup_(Move(setup)) {
    }

    bool TestCondition(StateTreeExecutionContext& context) const noexcept override {
        return EvaluateStateTreeScript<StateTreeScriptCondition, bool>(
            context, *this, *this, ConditionFunctionNames[0], false,
            [](StateTreeScriptCondition& object) noexcept {
                return GeneratedType<
                    StateTreeScriptCondition>::RocksScriptCall_ReceiveTestCondition(object);
            });
    }

    const StateTreeScriptNodeSetup& Setup() const noexcept override {
        return setup_;
    }

    References FindReferences(StateTreeExecutionContext& context) const noexcept override {
        return FindStateTreeScriptTestReferences(context, *this);
    }

private:
    StateTreeScriptNodeSetup setup_;
};

} // namespace

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeScriptConditionNode::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    const StateTreeScriptNodeSetup::Request request{scriptClass.Id(),
                                                    TypeIdOf<StateTreeScriptCondition>(),
                                                    "StateTreeScriptCondition",
                                                    ConditionFunctionNames,
                                                    instance.inputs,
                                                    nullptr,
                                                    instance.references.View(),
                                                    stateLinks.View()};
    auto setup = StateTreeScriptNodeSetup::Make(context, request);
    if (!setup) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(setup.Error());
    }

    return context.MakeNode<ScriptRuntimeCondition>(Move(setup.Value()));
}

StateTreeInstanceDefaults StateTreeScriptConditionNode::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeScriptConditionNode::ExecutionRuntimeDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(runtime_);
}

} // namespace rocks
