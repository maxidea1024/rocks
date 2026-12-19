#pragma once

#include <StateTree/StateTreeExternalDataHandle.h>

namespace rocks {

class StateTreeExecutionContext;

} // namespace rocks

namespace rocks::state_tree_fixture {

// TestExternalDataTask 실행 노드가 콜백에서 부르는 시험 hook이다(리플렉션 없는 C++ — Docs/Design/
// StateTree 6.7절). 시험이 파생해 외부 data를 읽거나 새 문맥을 만든다.
class TestDataCallback {
public:
    virtual ~TestDataCallback() noexcept = default;

    virtual void Enter(StateTreeExecutionContext& context, const StateTreeExternalDataHandle& first,
                       const StateTreeExternalDataHandle& second) noexcept {
        (void)context;
        (void)first;
        (void)second;
    }

    virtual void Tick(StateTreeExecutionContext& context, const StateTreeExternalDataHandle& first,
                      const StateTreeExternalDataHandle& second) noexcept {
        (void)context;
        (void)first;
        (void)second;
    }
};

} // namespace rocks::state_tree_fixture
