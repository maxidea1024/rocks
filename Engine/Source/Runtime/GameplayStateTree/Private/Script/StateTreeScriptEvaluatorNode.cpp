#include "StateTreeScriptHost.h"
#include "StateTreeScriptInstance.h"

#include <Core/Move.h>
#include <GameplayStateTree/Script/StateTreeScriptEvaluator.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptEvaluatorNode.h>
#include <GameplayStateTree/Script/StateTreeScriptNodeInstanceData.generated.h>
#include <StateTree/Runtime/StateTreeRuntimeEvaluator.h>
#include <StateTree/StateTreeBuildContext.h>

// 스크립트 evaluator 노드다(UE StateTreeEvaluatorBlueprintBase.cpp — Docs/Design/StateTree
// 13.5–13.7절).
namespace rocks {

namespace {

using EvaluatorNodeData = StateTreeScriptNodeInstanceData;

constexpr StringView EvaluatorFunctionNames[] = {"ReceiveTreeStart", "ReceiveTreeStop",
                                                 "ReceiveTick"};

// EvaluatorFunctionNames의 순서와 같다.
enum class EvaluatorFunction : uint8 {
    TreeStart,
    TreeStop,
    Tick
};

class ScriptRuntimeEvaluator final : public StateTreeRuntimeEvaluator, public StateTreeScriptHost {
public:
    explicit ScriptRuntimeEvaluator(StateTreeScriptNodeSetup setup) noexcept : setup_(Move(setup)) {
    }

    void TreeStart(StateTreeExecutionContext& context) const noexcept override {
        auto& data = *context.InstanceDataAs<EvaluatorNodeData>(*this);
        if (data.object) {
            // 뿌리로 되돌아가 전역 노드를 다시 시작했다. 객체의 나머지 값은 그대로 둔다.
            static_cast<void>(data.object->WriteInputs(context, *this, data.inputs, &setup_));
        } else {
            data.object = StateTreeScriptInstance::Make(context, *this, setup_, data.inputs,
                                                        &data.outputs, true);
            if (!data.object) {
                return;
            }
        }

        data.object->Bind(context, *this, *this);
        Call(context, data, EvaluatorFunction::TreeStart,
             [](StateTreeScriptEvaluator& object) noexcept {
                 return GeneratedType<StateTreeScriptEvaluator>::RocksScriptCall_ReceiveTreeStart(
                     object);
             });
    }

    void Tick(StateTreeExecutionContext& context, float deltaTime) const noexcept override {
        auto& data = *context.InstanceDataAs<EvaluatorNodeData>(*this);
        if (!data.object) {
            return;
        }

        static_cast<void>(data.object->WriteInputs(context, *this, data.inputs, &setup_));
        Call(context, data, EvaluatorFunction::Tick,
             [&](StateTreeScriptEvaluator& object) noexcept {
                 return GeneratedType<StateTreeScriptEvaluator>::RocksScriptCall_ReceiveTick(
                     object, deltaTime);
             });
    }

    void TreeStop(StateTreeExecutionContext& context) const noexcept override {
        auto& data = *context.InstanceDataAs<EvaluatorNodeData>(*this);
        const SharedPtr<StateTreeScriptInstance> object = data.object;
        if (!object) {
            return;
        }

        static_cast<void>(object->WriteInputs(context, *this, data.inputs, &setup_));
        Call(context, data, EvaluatorFunction::TreeStop,
             [](StateTreeScriptEvaluator& value) noexcept {
                 return GeneratedType<StateTreeScriptEvaluator>::RocksScriptCall_ReceiveTreeStop(
                     value);
             });
        object->CancelPending();
        object->Unbind();
    }

    const StateTreeScriptNodeSetup& Setup() const noexcept override {
        return setup_;
    }

    References FindReferences(StateTreeExecutionContext& context) const noexcept override {
        const auto& data = *context.InstanceDataAs<EvaluatorNodeData>(*this);
        return {data.object, data.references.View()};
    }

    void PullOutputs(StateTreeExecutionContext& context) const noexcept override {
        auto& data = *context.InstanceDataAs<EvaluatorNodeData>(*this);
        if (data.object) {
            data.object->ReadOutputs(context, *this, data.outputs);
            // 건너뛴 복사는 실행기가 알린다.
            static_cast<void>(context.CopyOutputBindings());
        }
    }

private:
    template <class Invoke>
    void Call(StateTreeExecutionContext& context, EvaluatorNodeData& data,
              EvaluatorFunction function, Invoke&& invoke) const noexcept {
        const SharedPtr<StateTreeScriptInstance> object = data.object;
        const usize index = static_cast<usize>(function);
        static_cast<void>(object->Call<StateTreeScriptEvaluator>(
            context, *this, setup_, index, EvaluatorFunctionNames[index], invoke));
        object->ReadOutputs(context, *this, data.outputs);
    }

    StateTreeScriptNodeSetup setup_;
};

} // namespace

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeScriptEvaluatorNode::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    const StateTreeScriptNodeSetup::Request request{scriptClass.Id(),
                                                    TypeIdOf<StateTreeScriptEvaluator>(),
                                                    "StateTreeScriptEvaluator",
                                                    EvaluatorFunctionNames,
                                                    instance.inputs,
                                                    &instance.outputs,
                                                    instance.references.View(),
                                                    stateLinks.View()};
    auto setup = StateTreeScriptNodeSetup::Make(context, request);
    if (!setup) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(setup.Error());
    }

    return context.MakeNode<ScriptRuntimeEvaluator>(Move(setup.Value()));
}

StateTreeInstanceDefaults StateTreeScriptEvaluatorNode::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

} // namespace rocks
