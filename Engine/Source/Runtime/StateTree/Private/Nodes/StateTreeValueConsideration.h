#pragma once

#include <Core/Move.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Runtime/StateTreeRuntimeConsideration.h>
#include <StateTree/StateTreeBuildContext.h>

namespace rocks {

// 표준 consideration 실행 노드다(Docs/Design/StateTree 11장). instance data를 받아 답하는 함수
// 하나를 가진다.
template <class Data, class Function>
class StateTreeValueConsideration final : public StateTreeRuntimeConsideration {
public:
    explicit StateTreeValueConsideration(Function function) noexcept : function_(Move(function)) {
    }

protected:
    float Score(StateTreeExecutionContext& context) const noexcept override {
        return function_(*context.InstanceDataAs<Data>(*this));
    }

private:
    Function function_;
};

// function(data)으로 답하는 실행 노드를 만든다.
template <class Data, class Function>
Result<UniquePtr<StateTreeRuntimeNode>>
MakeStateTreeValueConsideration(StateTreeBuildContext& context, Function function) noexcept {
    return context.MakeNode<StateTreeValueConsideration<Data, Function>>(Move(function));
}

} // namespace rocks
