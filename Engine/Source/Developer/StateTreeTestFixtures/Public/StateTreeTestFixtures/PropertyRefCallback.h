#pragma once

#include <StateTreeTestFixtures/TestCallLog.h>

namespace rocks {

class StateTreeExecutionContext;
class StateTreeRuntimeNode;

} // namespace rocks

namespace rocks::state_tree_fixture {

// PropertyRefTask·PropertyRefCondition·ProbeTask·ProbeConsideration·ProbeFunction 실행 노드가
// 콜백마다 부르는 시험 hook이다(리플렉션 없는 C++ — Docs/Design/StateTree 8.8·9.9절). 시험이 파생해
// context.InstanceDataAs<T>(node)의 property ref를 읽고 쓰거나 event를 보낸다.
class PropertyRefCallback {
public:
    virtual ~PropertyRefCallback() noexcept = default;

    // call은 EnterState·Tick·ExitState·TestCondition·TriggerTransitions(ProbeTask만)·
    // Score(ProbeConsideration만)·Execute(ProbeFunction만) 가운데 하나다.
    virtual void Call(StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                      TestCall call) noexcept = 0;
};

} // namespace rocks::state_tree_fixture
