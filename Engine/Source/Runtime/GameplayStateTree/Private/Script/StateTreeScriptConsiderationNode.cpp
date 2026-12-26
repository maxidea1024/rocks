#include "StateTreeScriptTestCall.h"

#include <GameplayStateTree/Script/StateTreeScriptConsideration.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptConsiderationNode.h>
#include <StateTree/Runtime/StateTreeRuntimeConsideration.h>
#include <StateTree/StateTreeBuildContext.h>

// 스크립트 consideration 노드다(UE StateTreeConsiderationBlueprintBase.cpp —
// Docs/Design/StateTree 13.5–13.7절).
namespace rocks {

namespace {

constexpr StringView ConsiderationFunctionNames[] = {"ReceiveGetScore"};

class ScriptRuntimeConsideration final : public StateTreeRuntimeConsideration,
                                         public StateTreeScriptHost {
public:
    explicit ScriptRuntimeConsideration(StateTreeScriptNodeSetup setup) noexcept
        : setup_(Move(setup)) {
    }

    const StateTreeScriptNodeSetup& Setup() const noexcept override {
        return setup_;
    }

    References FindReferences(StateTreeExecutionContext& context) const noexcept override {
        return FindStateTreeScriptTestReferences(context, *this);
    }

protected:
    float Score(StateTreeExecutionContext& context) const noexcept override {
        return EvaluateStateTreeScript<StateTreeScriptConsideration, float>(
            context, *this, *this, ConsiderationFunctionNames[0], 0.0f,
            [](StateTreeScriptConsideration& object) noexcept {
                return GeneratedType<StateTreeScriptConsideration>::RocksScriptCall_ReceiveGetScore(
                    object);
            });
    }

private:
    StateTreeScriptNodeSetup setup_;
};

} // namespace

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeScriptConsiderationNode::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    const StateTreeScriptNodeSetup::Request request{scriptClass.Id(),
                                                    TypeIdOf<StateTreeScriptConsideration>(),
                                                    "StateTreeScriptConsideration",
                                                    ConsiderationFunctionNames,
                                                    instance.inputs,
                                                    nullptr,
                                                    instance.references.View(),
                                                    stateLinks.View()};
    auto setup = StateTreeScriptNodeSetup::Make(context, request);
    if (!setup) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(setup.Error());
    }

    return context.MakeNode<ScriptRuntimeConsideration>(Move(setup.Value()));
}

StateTreeInstanceDefaults StateTreeScriptConsiderationNode::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults
StateTreeScriptConsiderationNode::ExecutionRuntimeDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(runtime_);
}

} // namespace rocks
