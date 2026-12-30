#pragma once

namespace rocks {

class StateTreeInstanceData;

// 약한 실행 문맥이 instance data를 찾는 연결점이다(Docs/Design/StateTree 9.13절).
// StateTreeInstanceData가 Initialize에서 만들어 혼자 쥐고, StateTreeWeakExecutionContext가
// WeakPtr로 본다. instance data는 움직이지 않으므로 살아 있는 동안 주소가 맞다.
struct StateTreeInstanceAnchor {
    StateTreeInstanceData* data = nullptr;
};

} // namespace rocks
