#pragma once

#include <Base/Types.h>
#include <StateTree/Debugger/StateTreeDebugPhase.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

class StateTreeExecutionCore;
class StateTreeTemplate;

// 실행 사건의 단계 범위다(Docs/Design/StateTree 14.3절). 안에서 다른 사건이 날 때 바깥 범위부터
// Push를 내고, 낸 범위만 Pop을 낸다. 관찰자가 없으면 아무 일도 하지 않는다. 가장 안쪽 범위는
// instance data가 가리킨다: 콜백 안에서 새로 만든 문맥과 나란히 도는 tree의 사건도 밀린 Push 뒤에
// 온다.
class StateTreeDebugPhaseScope {
public:
    StateTreeDebugPhaseScope(StateTreeExecutionCore& core, StateTreeDebugPhase phase,
                             StateTreeStateHandle state = StateTreeStateHandle::Invalid()) noexcept;

    ~StateTreeDebugPhaseScope() noexcept {
        Close();
    }

    StateTreeDebugPhaseScope(const StateTreeDebugPhaseScope&) = delete;
    StateTreeDebugPhaseScope& operator=(const StateTreeDebugPhaseScope&) = delete;

    // 범위를 먼저 끝낸다. 안쪽 범위가 모두 끝난 뒤에만 부른다.
    void Close() noexcept;

private:
    friend class StateTreeExecutionCore;

    // 끝났거나 알리지 않는 범위면 nullptr이다.
    StateTreeExecutionCore* core_ = nullptr;
    StateTreeDebugPhaseScope* outer_ = nullptr;
    const StateTreeTemplate* templ_ = nullptr;
    StateTreeStateHandle state_;
    StateTreeDebugPhase phase_;
    bool reported_ = false;
};

} // namespace rocks
