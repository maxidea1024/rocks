#pragma once

#include <Core/Move.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Runtime/StateTreeRuntimeCondition.h>
#include <StateTree/StateTreeBuildContext.h>

namespace rocks {

// 표준 condition 실행 노드다(Docs/Design/StateTree 11장). instance data를 받아 답하는 함수 하나를
// 가진다.
template <class Data, class Function>
class StateTreeValueCondition final : public StateTreeRuntimeCondition {
public:
    explicit StateTreeValueCondition(Function function) noexcept : function_(Move(function)) {
    }

    bool TestCondition(StateTreeExecutionContext& context) const noexcept override {
        return function_(*context.InstanceDataAs<Data>(*this), context);
    }

private:
    Function function_;
};

// function(data, context)으로 답하는 실행 노드를 만든다.
template <class Data, class Function>
Result<UniquePtr<StateTreeRuntimeNode>> MakeStateTreeValueCondition(StateTreeBuildContext& context,
                                                                    Function function) noexcept {
    return context.MakeNode<StateTreeValueCondition<Data, Function>>(Move(function));
}

} // namespace rocks
