#include <GameplayStateTree/PropertyFunctions/StateTreeGetActorLocationPropertyFunction.h>
#include <GameplayStateTree/PropertyFunctions/StateTreeGetActorLocationPropertyFunctionInstanceData.generated.h>
#include <GameplayStateTree/StateTreeWorldAccess.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Runtime/StateTreeRuntimePropertyFunction.h>
#include <StateTree/StateTreeBuildContext.h>

// Actor property function이다(UE StateTreeActorPropertyFunctions.cpp — Docs/Design/StateTree
// 12.5절).
namespace rocks {

namespace {

class GetActorLocationRuntime final : public StateTreeRuntimePropertyFunction {
public:
    void Execute(StateTreeExecutionContext& context) const noexcept override {
        auto& data =
            *context.InstanceDataAs<StateTreeGetActorLocationPropertyFunctionInstanceData>(*this);
        data.output = StateTreeWorldAccess::Of(context).ActorLocation(data.input.Handle());
    }
};

} // namespace

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeGetActorLocationPropertyFunction::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    auto needed = StateTreeWorldAccess::Require(context);
    if (!needed) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(needed.Error());
    }

    return context.MakeNode<GetActorLocationRuntime>();
}

StateTreeInstanceDefaults
StateTreeGetActorLocationPropertyFunction::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

} // namespace rocks
