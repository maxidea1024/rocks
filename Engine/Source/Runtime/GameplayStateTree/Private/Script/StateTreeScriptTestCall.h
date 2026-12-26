#pragma once

#include "StateTreeScriptHost.h"
#include "StateTreeScriptInstance.h"

#include <Core/Move.h>
#include <GameplayStateTree/Script/StateTreeScriptTestInstanceData.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptTestRuntimeData.generated.h>

namespace rocks {

// 스크립트 condition과 consideration의 property ref들이다(13.11절).
inline StateTreeScriptHost::References
FindStateTreeScriptTestReferences(StateTreeExecutionContext& context,
                                  const StateTreeRuntimeNode& node) noexcept {
    const auto& data = *context.InstanceDataAs<StateTreeScriptTestInstanceData>(node);
    const auto& runtime = *context.ExecutionRuntimeDataAs<StateTreeScriptTestRuntimeData>(node);
    return {runtime.object, data.references.View()};
}

// 스크립트 condition과 consideration이 값 하나를 얻는 한 번의 평가다(Docs/Design/StateTree
// 13.5·13.6절). 객체는 실행마다 하나이고 처음 평가할 때 만든다. 평가마다 inputs를 모두 쓴다.
// 재정의가 없거나 부르지 못했거나 스크립트가 오류를 돌려줬으면 fallback이다.
//
// T는 스크립트 기반, Value는 bool이나 float다. invoke(T&)는 ScriptCallOutcome<Result<Value>>를
// 돌려준다.
template <class T, class Value, class Invoke>
Value EvaluateStateTreeScript(StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                              const StateTreeScriptHost& host, StringView name, Value fallback,
                              Invoke&& invoke) noexcept {
    const StateTreeScriptNodeSetup& setup = host.Setup();
    const auto& data = *context.InstanceDataAs<StateTreeScriptTestInstanceData>(node);
    auto& runtime = *context.ExecutionRuntimeDataAs<StateTreeScriptTestRuntimeData>(node);
    if (!runtime.object) {
        const uint32 revision = StateTreeScriptInstance::ClassRevision(context, setup.scriptClass);
        if (runtime.failed && runtime.failedRevision == revision) {
            return fallback;
        }

        runtime.object =
            StateTreeScriptInstance::Make(context, node, setup, data.inputs, nullptr, true);
        runtime.failed = !runtime.object;
        runtime.failedRevision = revision;
        if (runtime.failed) {
            return fallback;
        }
    } else if (!runtime.object->WriteInputs(context, node, data.inputs, nullptr)) {
        return fallback;
    }

    // 부르는 동안 놓이지 않게 붙잡는다.
    const SharedPtr<StateTreeScriptInstance> object = runtime.object;
    object->BindEvaluation(context, node, host);
    Result<Value> value = Result<Value>::Success(fallback);
    const StateTreeScriptCall called =
        object->Call<T>(context, node, setup, 0, name, [&](T& target) noexcept {
            auto outcome = invoke(target);
            if (outcome.called) {
                value = Move(outcome.value.Value());
            }

            return outcome;
        });
    object->CancelPending();
    object->Unbind();
    if (called == StateTreeScriptCall::Called) {
        object->ReportResult(context, node, name, value ? ErrorCode::None : value.Error());
    }

    return value ? value.Value() : fallback;
}

} // namespace rocks
