#pragma once

namespace rocks {

class StateTreeExecutionCore;

// 호출 동안 문맥이 실행 핵심을 가리키게 한다(바로 처리 요청과 콜백이 쓴다 — Docs/Design/StateTree
// 5.6절). 콜백 안에서 다시 부른 Start·Tick도 끝나면 바깥 핵심으로 되돌린다.
class StateTreeActiveCoreScope {
public:
    StateTreeActiveCoreScope(StateTreeExecutionCore*& slot, StateTreeExecutionCore& core) noexcept
        : slot_(slot), previous_(slot) {
        slot_ = &core;
    }

    ~StateTreeActiveCoreScope() noexcept {
        slot_ = previous_;
    }

    StateTreeActiveCoreScope(const StateTreeActiveCoreScope&) = delete;
    StateTreeActiveCoreScope& operator=(const StateTreeActiveCoreScope&) = delete;

private:
    StateTreeExecutionCore*& slot_;
    StateTreeExecutionCore* previous_;
};

} // namespace rocks
